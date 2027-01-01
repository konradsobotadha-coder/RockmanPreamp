#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Measurement.h"
#include "../../Source/RockmanCore.h"
#include <atomic>
#include <array>
#include <iomanip>
#include <sstream>

namespace {
using namespace analyzer;
enum class Status { idle, running, complete, aborted };
class Recorder final : public juce::AudioIODeviceCallback {
public:
    std::atomic<int> rate{0};
    std::atomic<unsigned> generation{0};
    std::atomic<Status> status{Status::idle};
    std::atomic<bool> stop{false};
    std::atomic<size_t> progress{0};
    std::atomic<float> peak{0};
    Plan plan;
    std::vector<float> capture;
    std::atomic<int> failure{0};
    void start(Plan p) {
        if(status.load()==Status::running)throw std::runtime_error("Measurement already running");
        plan=std::move(p);capture.assign(plan.stimulus.size(),0); pos=0;
        progress=0;peak=0;failure=0;stop=false;
        status.store(Status::running,std::memory_order_release);
    }
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override {
        abort(3);rate.store(juce::roundToInt(device->getCurrentSampleRate())); ++generation;
    }
    void audioDeviceStopped() override { abort(3);rate=0;++generation; }
    void audioDeviceError(const juce::String&) override { abort(3);rate=0;++generation; }
    void audioDeviceIOCallbackWithContext(const float* const* in,int ni,float* const* out,int no,int n,const juce::AudioIODeviceCallbackContext&) override {
        for(int ch=0;ch<no;++ch)if(out[ch])std::fill_n(out[ch],n,0.f);
        if(status.load(std::memory_order_acquire)!=Status::running)return;
        if(stop.load()){abort(1);return;}
        const float* input=nullptr;float* output=nullptr;
        int ic=0,oc=0;
        for(int ch=0;ch<ni;++ch)if(in[ch]){input=in[ch];++ic;}
        for(int ch=0;ch<no;++ch)if(out[ch]){output=out[ch];++oc;}
        if(ic!=1||oc!=1||!input||!output){abort(4);return;}
        // No monitoring, feedback path or allocation: send only predetermined test samples.
        for(int i=0;i<n;++i){
            if(pos>=capture.size()){status.store(Status::complete,std::memory_order_release);return;}
            if(stop.load(std::memory_order_relaxed)){abort(1);return;}
            const float a=input[i];
            if(!std::isfinite(a)||std::abs(a)>=.98f){abort(2);return;}
            if(std::abs(a)>peak.load(std::memory_order_relaxed))peak.store(std::abs(a),std::memory_order_relaxed);
            capture[pos]=a;
            output[i]=plan.stimulus[pos];
            ++pos;
        }
        progress.store(pos,std::memory_order_relaxed);
        if(pos==capture.size())status.store(Status::complete,std::memory_order_release);
    }
private:
    size_t pos=0;
    void abort(int why){if(status.load()==Status::running){failure=why;status.store(Status::aborted,std::memory_order_release);}}
};

std::vector<float> renderModel(const Plan& plan, rockman::Params params) {
    std::vector<float> output=plan.stimulus;
    constexpr int blockSize=512;
    juce::dsp::Oversampling<float> os(1,2,juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR,true,true);
    os.initProcessing(blockSize); os.reset();
    rockman::Core core;core.prepare(plan.rate*4,params);
    auto* data=output.data();
    juce::dsp::AudioBlock<float> all(&data,1,output.size());
    for(size_t offset=0;offset<output.size();offset+=blockSize){
        auto block=all.getSubBlock(offset,std::min<size_t>(blockSize,output.size()-offset));
        auto up=os.processSamplesUp(block);auto* x=up.getChannelPointer(0);
        for(size_t n=0;n<up.getNumSamples();++n)x[n]=core.process(x[n]);
        os.processSamplesDown(block);
    }
    const auto delay=size_t(juce::roundToInt(os.getLatencyInSamples()));
    if(delay<output.size()){std::move(output.begin()+delay,output.end(),output.begin());std::fill(output.end()-delay,output.end(),0);}
    return output;
}
class Panel final : public juce::Component, private juce::Timer {
    juce::AudioDeviceManager devices;
    Recorder rec;
    std::unique_ptr<juce::AudioDeviceSelectorComponent> selector;
    juce::Label title, setup, safety, message, gainText, modeText, levelText, toneText, eqText;
    juce::TextButton start{"Start measurement"}, calibrate{"Loopback calibration"}, stop{"STOP"}, save{"Export session"}, previous{"Previous"}, next{"Next"}, settings{"Audio settings"};
    juce::ToggleButton armed{"I have checked the wiring and levels; monitors muted / direct monitoring off"};
    juce::Slider level, tone, bass, treble, master;
    juce::ComboBox mode;
    int step=0;
    unsigned calibrationGeneration=0;
    size_t latency=0;
    std::vector<Response> baseline, rows;
    std::vector<double> fft, modelFft;
    std::vector<float> model;
    Harmonics thd, modelThd;
    rockman::Params recordedParams;
    unsigned recordedGeneration=0;
    bool handled=true, exported=false;
    bool calibrationUsed=false;
    bool audioInitialized=false;
    size_t usedLatency=0;
    int recordedStep=0;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String appError;
    static constexpr int colorBg=0xff171c19, colorPanel=0xff242b26, colorGreen=0xffb4d18c, colorGold=0xffd7a862;
    static void configureLabel(juce::Label& l, const juce::String& s, float fs=14) {l.setText(s,juce::dontSendNotification);l.setFont(juce::Font(fs));l.setColour(juce::Label::textColourId,juce::Colour(0xffe5e9dd));}
    static void configureSlider(juce::Slider& s,double lo,double hi,double val,double interval) {
        s.setRange(lo,hi,interval);s.setValue(val,juce::dontSendNotification);s.setSliderStyle(juce::Slider::LinearHorizontal);s.setTextBoxStyle(juce::Slider::TextBoxRight,false,72,24);
    }
    rockman::Params params() const {return {float(step/5)/4, float(step%5)/4,float(bass.getValue()/100),float(treble.getValue()/100),float(master.getValue()/100)};}
    bool calibrated() const {return !baseline.empty()&&calibrationGeneration==rec.generation.load();}
    void updateStep(){
        gainText.setText("STEP "+juce::String(step+1)+"/25   |   GAIN 1: "+juce::String(step/5*25)+"%   GAIN 2: "+juce::String(step%5*25)+"%   (set physically)",juce::dontSendNotification);
        previous.setEnabled(step>0);next.setEnabled(step<24&&exported);
    }
    void say(const juce::String& s){message.setText(s,juce::dontSendNotification);}
    void begin(bool cal){
        if(rec.status.load()==Status::running||chooser)return;
        if(!armed.getToggleState()){say("Confirm wiring, low hardware output and muted monitoring first.");return;}
        if(rec.rate.load()==0){say("Select an audio device with one input and one output.");return;}
        if(!cal&&!calibrated()){say("Run a direct line-output to line-input loopback calibration first, then reconnect JHS.");return;}
        if(cal){baseline.clear();latency=0;calibrationGeneration=0;}
        auto m=cal?Mode::calibration:static_cast<Mode>(mode.getSelectedId()-1);
        try {
            recordedParams=params();recordedStep=step;recordedGeneration=rec.generation.load();
            calibrationUsed=!cal&&calibrated();usedLatency=calibrationUsed?latency:0;
            rows.clear();fft.clear();modelFft.clear();model.clear();thd={};modelThd={};
            exported=false;handled=false;
            rec.start(makePlan(rec.rate.load(),cal?-40:level.getValue(),m,tone.getValue()));
            // Require explicit arming each run, including after changing physical patch.
            armed.setToggleState(false,juce::dontSendNotification);
            say(cal?"Calibrating loopback at -40 dBFS peak...":"Capturing hardware response; do not touch controls.");
            updateStep();
        } catch(const std::exception& e){say(e.what());handled=true;}
    }
    void finish(){
        if(rec.status.load()==Status::aborted){
            const auto code=rec.failure.load();
            say(code==2?"ABORTED: input overload / invalid sample. Reduce analogue gain.":code==4?"ABORTED: exactly one active input and output required.":code==3?"ABORTED: audio device changed / stopped.":"Measurement stopped; partial capture not exported.");
            return;
        }
        try {
            const auto& p=rec.plan;const auto& y=rec.capture;
            if(rec.peak.load()<1e-5f)throw std::runtime_error("No meaningful input signal. Verify routing.");
            if(p.mode==Mode::calibration){latency=loopbackDelay(p,y);baseline=response(p,y,{},latency);calibrationGeneration=recordedGeneration;
                rows=baseline;say("Loopback complete; delay "+juce::String((int)latency)+" samples. Reconnect JHS, re-arm before Start.");}
            else {
                model=renderModel(p,recordedParams);rows=response(p,y,model,usedLatency,baseline);
                say("Capture complete. Export WAV + CSV + JSON to advance the wizard.");
            }
            if(!p.segments.empty()){
                const auto& s=p.segments.front();size_t begin=s.begin+usedLatency;
                // FFT of stable section for tones; use center of waveform for impulse.
                size_t n=8192;while(n>2&&n>s.end-s.begin)n/=2;
                size_t modelBegin=s.begin;
                if(p.mode==Mode::impulse){modelBegin=s.begin-size_t(p.rate*.5)-n/2;begin=modelBegin+usedLatency;}
                fft=spectrum(y,begin,n);if(!model.empty())modelFft=spectrum(model,modelBegin,n);
                if(p.mode==Mode::sine){thd=harmonics(y,begin,s.end+usedLatency,s.hz,p.rate);modelThd=harmonics(model,s.begin,s.end,s.hz,p.rate);}
            }
        } catch(const std::exception& e){say("Analysis failed: "+juce::String(e.what()));rec.status=Status::aborted;}
        repaint();
    }
    static juce::var num(double d){return std::isfinite(d)?juce::var(d):juce::var();}
    void exportTo(const juce::File& destination){
        try {
            auto path=destination.getChildFile("Rockman424_"+juce::Time::getCurrentTime().formatted("%Y%m%d_%H%M%S")+"_"+juce::String(recordedStep+1));
            path=path.getNonexistentSibling();if(path.createDirectory().failed())throw std::runtime_error("Cannot create export folder");
            auto file=[&](const char* n){return std::filesystem::path(path.getChildFile(n).getFullPathName().toWideCharPointer());};
            auto& p=rec.plan;writeFloatWav(file("stimulus.wav"),p.stimulus,p.rate);writeFloatWav(file("hardware.wav"),rec.capture,p.rate);
            if(!model.empty())writeFloatWav(file("rockman_model.wav"),model,p.rate);
            std::ofstream csv(file("response.csv"));csv<<"frequency_hz,hardware_raw_db,loopback_db,hardware_corrected_db,model_db\n"<<std::setprecision(10);
            for(auto& r:rows){csv<<r.hz<<','<<r.gainDb<<',';if(calibrationUsed&&std::isfinite(r.referenceDb))csv<<r.referenceDb;csv<<',';if(calibrationUsed&&std::isfinite(r.referenceDb))csv<<r.gainDb-r.referenceDb;csv<<',';if(std::isfinite(r.modelDb))csv<<r.modelDb;csv<<'\n';}
            csv.close();if(!csv)throw std::runtime_error("CSV write failed");
            std::ofstream spec(file("fft.csv"));spec<<"frequency_hz,hardware_dbfs,model_dbfs\n";
            for(size_t i=0;i<fft.size();++i){spec<<double(i)*p.rate/(2*(fft.size()-1))<<','<<fft[i]<<',';if(i<modelFft.size())spec<<modelFft[i];spec<<'\n';}spec.close();if(!spec)throw std::runtime_error("FFT CSV write failed");
            std::ofstream hc(file("harmonics.csv"));hc<<"harmonic,hardware_peak,model_peak\n";
            for(size_t i=0;i<thd.amplitudes.size();++i){hc<<i+1<<','<<thd.amplitudes[i]<<',';if(i<modelThd.amplitudes.size())hc<<modelThd.amplitudes[i];hc<<'\n';}
            hc.close();if(!hc)throw std::runtime_error("Harmonics CSV write failed");
            juce::DynamicObject::Ptr meta=new juce::DynamicObject();
            auto put=[&](const char* k,juce::var v){meta->setProperty(k,v);};
            put("version","0.1.2");put("audio_device_generation",int(recordedGeneration));put("sample_rate",p.rate);put("signal_type",int(p.mode));put("level_dbfs_peak",p.levelDb);
            put("gain1",recordedParams.gain1);put("gain2",recordedParams.gain2);put("bass",recordedParams.bass);put("treble",recordedParams.treble);put("master",recordedParams.master);
            put("wizard_step",recordedStep+1);put("loopback_correction_used",calibrationUsed);put("latency_samples",int(p.mode==Mode::calibration?latency:usedLatency));
            put("input_peak_dbfs",db(rec.peak.load()));put("thd_h2_to_h10_percent",p.mode==Mode::sine?num(thd.thdPercent):juce::var());
            put("model_thd_percent",p.mode==Mode::sine?num(modelThd.thdPercent):juce::var());
            juce::Array<juce::var> h,m;for(double a:thd.amplitudes)h.add(a);for(double a:modelThd.amplitudes)m.add(a);put("harmonics_peak",h);put("model_harmonics_peak",m);
            juce::Array<juce::var> seg;for(auto s:p.segments){juce::DynamicObject::Ptr obj=new juce::DynamicObject;obj->setProperty("hz",s.hz);obj->setProperty("begin",juce::int64(s.begin));obj->setProperty("end",juce::int64(s.end));seg.add(juce::var(obj.get()));}put("analysis_segments",seg);
            put("note","Digital levels only. No absolute voltage or impedance calibration; hardware and model level mismatch is possible.");
            if(!path.getChildFile("session.json").replaceWithText(juce::JSON::toString(juce::var(meta.get()))))throw std::runtime_error("JSON write failed");
            exported=p.mode!=Mode::calibration;updateStep();say("Saved: "+path.getFullPathName());
        }catch(const std::exception& e){say("Export failed: "+juce::String(e.what()));}
    }
    void chooseExport(){
        if(!handled||rec.status.load()!=Status::complete||chooser)return;
        chooser=std::make_unique<juce::FileChooser>("Choose an export directory",juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
        auto safe=juce::Component::SafePointer<Panel>(this);
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectDirectories,[safe](const juce::FileChooser& f){
            if(safe){auto folder=f.getResult();if(folder.isDirectory())safe->exportTo(folder);juce::MessageManager::callAsync([safe]{if(safe)safe->chooser.reset();});}
        });
    }
    void timerCallback() override {
        const auto status=rec.status.load(std::memory_order_acquire);
        if(!handled&&(status==Status::complete||status==Status::aborted)){handled=true;finish();}
        bool busy=status==Status::running;
        start.setEnabled(!busy&&!chooser);calibrate.setEnabled(!busy&&!chooser);stop.setEnabled(busy);save.setEnabled(!busy&&handled&&rec.status.load()==Status::complete&&!chooser);
        previous.setEnabled(!busy&&step>0&&!chooser);next.setEnabled(!busy&&step<24&&exported&&!chooser);
        settings.setEnabled(!busy);selector->setEnabled(!busy);mode.setEnabled(!busy);level.setEnabled(!busy);tone.setEnabled(!busy);bass.setEnabled(!busy);treble.setEnabled(!busy);master.setEnabled(!busy);
        if(busy){auto total=rec.plan.stimulus.size();auto done=rec.progress.load();say("Capturing "+juce::String(int(100*done/std::max<size_t>(total,1)))+"% | input peak "+juce::String(db(rec.peak.load()),1)+" dBFS");}
        auto* device=devices.getCurrentAudioDevice();
        setup.setText((device?device->getTypeName()+" / "+device->getName()+" / "+juce::String(rec.rate.load())+" Hz":"No device")+" | "+(calibrated()?"loopback ready":"calibration needed"),juce::dontSendNotification);
        repaint();
    }
    void drawGraph(juce::Graphics& g,juce::Rectangle<int> r,bool isResponse){
        g.setColour(juce::Colour(colorPanel));g.fillRoundedRectangle(r.toFloat(),8);g.setColour(juce::Colours::white);
        g.setFont(15);g.drawText(isResponse?"FREQUENCY RESPONSE — dB gain":"FFT — dBFS peak",r.removeFromTop(25),juce::Justification::centredLeft);
        r.reduce(38,13);auto x=[&](double f){return float(r.getX()+r.getWidth()*std::clamp(std::log10(std::max(f,20.0)/20.0)/3.0,0.0,1.0));};
        const double lo=isResponse?-60:-120,hi=isResponse?36:0;
        auto y=[&](double a){return float(r.getBottom()-r.getHeight()*std::clamp((a-lo)/(hi-lo),0.0,1.0));};
        g.setFont(11);
        for(double f:{20.,100.,1000.,10000.,20000.}){g.setColour(juce::Colour(0xff455047));g.drawVerticalLine(juce::roundToInt(x(f)),float(r.getY()),float(r.getBottom()));g.setColour(juce::Colours::lightgrey);g.drawText(juce::String(int(f)),int(x(f))-21,r.getBottom()+1,43,13,juce::Justification::centred);}
        for(double v=lo;v<=hi;v+=isResponse?24:30){g.setColour(juce::Colour(0xff455047));g.drawHorizontalLine(int(y(v)),float(r.getX()),float(r.getRight()));g.setColour(juce::Colours::lightgrey);g.drawText(juce::String(int(v)),r.getX()-35,int(y(v))-7,32,14,juce::Justification::centredRight);}
        for(int series=0;series<2;++series){juce::Path line;bool first=true;
            auto add=[&](double hz,double v){if(!std::isfinite(v)||hz<20||hz>20000)return;if(first){line.startNewSubPath(x(hz),y(v));first=false;}else line.lineTo(x(hz),y(v));};
            if(isResponse)for(auto& a:rows)add(a.hz,series?a.modelDb:a.gainDb-(calibrationUsed&&std::isfinite(a.referenceDb)?a.referenceDb:0));
            else {auto& data=series?modelFft:fft;for(size_t i=1;i<data.size();++i)add(double(i)*rec.plan.rate/(2*(data.size()-1)),data[i]);}
            g.setColour(juce::Colour(series?colorGold:colorGreen));g.strokePath(line,juce::PathStrokeType(1.7f));
        }
    }
public:
    Panel(){
        setSize(1100,820);
        configureLabel(title,"ROCKMAN 424  /  ANALYZER",26);configureLabel(setup,"No audio device");configureLabel(safety,"Start with hardware output at minimum; no speakers / headphones / direct monitoring. Line input, phantom power OFF.",13);
        configureLabel(message,"Select one input/output, connect a direct loopback and arm.");configureLabel(gainText,"");
        configureLabel(modeText,"SIGNAL");configureLabel(levelText,"LEVEL (dBFS peak)");configureLabel(toneText,"SINE (Hz)");configureLabel(eqText,"BASS / TREBLE / MASTER (physical positions)");
        mode.addItem("Stepped sine sweep",1);mode.addItem("Sine / THD",2);mode.addItem("Multitone",3);mode.addItem("Impulse",4);mode.setSelectedId(1);
        configureSlider(level,-80,-18,-40,1);configureSlider(tone,20,10000,1000,1);configureSlider(bass,-100,100,0,1);configureSlider(treble,-100,100,0,1);configureSlider(master,0,100,50,1);
        for(auto* c:std::initializer_list<juce::Component*>{&title,&setup,&safety,&message,&gainText,&modeText,&levelText,&toneText,&eqText,&mode,&level,&tone,&bass,&treble,&master,&start,&calibrate,&stop,&save,&previous,&next,&settings,&armed})addAndMakeVisible(c);
        selector=std::make_unique<juce::AudioDeviceSelectorComponent>(devices,1,1,1,1,false,false,false,false);addChildComponent(*selector);
        settings.onClick=[this]{
            armed.setToggleState(false,juce::dontSendNotification);
            if(!audioInitialized){
                try {
                    auto error=devices.initialise(1,1,nullptr,true);
                    devices.addAudioCallback(&rec);
                    audioInitialized=true;
                    if(error.isNotEmpty())say("Audio setup: "+error);
                    else say("Audio device initialized. Select exactly one input and one output.");
                } catch(const std::exception& e) {
                    say("Audio initialization failed: "+juce::String(e.what()));
                } catch(...) {
                    say("Audio initialization failed with an unknown error.");
                }
            }
            selector->setVisible(!selector->isVisible());resized();
        };
        start.onClick=[this]{begin(false);};calibrate.onClick=[this]{begin(true);};stop.onClick=[this]{rec.stop=true;};save.onClick=[this]{chooseExport();};
        previous.onClick=[this]{if(step>0){--step;exported=false;armed.setToggleState(false,juce::dontSendNotification);updateStep();}};next.onClick=[this]{if(step<24&&exported){++step;exported=false;armed.setToggleState(false,juce::dontSendNotification);updateStep();}};
        updateStep();startTimerHz(12);
    }
    ~Panel() override {stopTimer();rec.stop=true;if(audioInitialized)devices.removeAudioCallback(&rec);devices.closeAudioDevice();}
    void resized() override {
        auto r=getLocalBounds().reduced(18);auto top=r.removeFromTop(42);title.setBounds(top.removeFromLeft(650));settings.setBounds(top.removeFromRight(145));
        setup.setBounds(r.removeFromTop(25));safety.setBounds(r.removeFromTop(28));
        if(selector->isVisible())selector->setBounds(r.removeFromTop(250));
        auto wizard=r.removeFromTop(35);gainText.setBounds(wizard.removeFromLeft(690));previous.setBounds(wizard.removeFromLeft(95));next.setBounds(wizard.removeFromLeft(95));
        auto labels=r.removeFromTop(23);modeText.setBounds(labels.removeFromLeft(300));levelText.setBounds(labels.removeFromLeft(300));toneText.setBounds(labels.removeFromLeft(260));
        auto controls=r.removeFromTop(34);mode.setBounds(controls.removeFromLeft(290));controls.removeFromLeft(10);level.setBounds(controls.removeFromLeft(290));controls.removeFromLeft(10);tone.setBounds(controls.removeFromLeft(250));
        eqText.setBounds(r.removeFromTop(23));auto eq=r.removeFromTop(34);bass.setBounds(eq.removeFromLeft(320));treble.setBounds(eq.removeFromLeft(320));master.setBounds(eq.removeFromLeft(320));
        armed.setBounds(r.removeFromTop(28));
        auto buttons=r.removeFromTop(37);calibrate.setBounds(buttons.removeFromLeft(200));start.setBounds(buttons.removeFromLeft(210));stop.setBounds(buttons.removeFromLeft(110));save.setBounds(buttons.removeFromLeft(190));
        message.setBounds(r.removeFromTop(28)); plot=r;
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(colorBg));
        if(plot.getHeight()<120)return;auto bounds=plot;
        auto footer=bounds.removeFromBottom(30);auto left=bounds.removeFromLeft(bounds.getWidth()/2);left.removeFromRight(5);bounds.removeFromLeft(5);
        drawGraph(g,left,true);drawGraph(g,bounds,false);
        g.setColour(juce::Colour(colorGreen));g.drawText("Hardware (loopback-corrected response if calibrated)",footer.removeFromLeft(510),juce::Justification::centredLeft);
        g.setColour(juce::Colour(colorGold));g.drawText("Rockman model",footer.removeFromLeft(145),juce::Justification::centredLeft);
        g.setColour(juce::Colours::white);
        if(rec.status.load()==Status::complete&&rec.plan.mode==Mode::sine)g.drawText("THD H2–H10: "+juce::String(thd.thdPercent,3)+"% / model "+juce::String(modelThd.thdPercent,3)+"%",footer,juce::Justification::centredLeft);
    }
private: juce::Rectangle<int> plot;
};
class Application : public juce::JUCEApplication {
    class Window : public juce::DocumentWindow {
    public:
        Window():DocumentWindow("Rockman 424 Analyzer",juce::Colour(0xff171c19),DocumentWindow::allButtons){setUsingNativeTitleBar(true);setContentOwned(new Panel,true);setResizable(true,false);setResizeLimits(1050,760,1920,1400);centreWithSize(1100,820);setVisible(true);}
        void closeButtonPressed() override {juce::JUCEApplication::getInstance()->systemRequestedQuit();}
    };
    std::unique_ptr<Window> window;
public:
    const juce::String getApplicationName() override{return "Rockman 424 Analyzer";}
    const juce::String getApplicationVersion() override{return "0.1.2";}
    void initialise(const juce::String&) override{window=std::make_unique<Window>();}
    void shutdown() override{window.reset();}
};
}
START_JUCE_APPLICATION(Application)
