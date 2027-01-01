#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Measurement.h"
#include "Routing.h"
#include "Guide.h"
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
    void start(Plan p, unsigned approvedGeneration) {
        if(status.load()==Status::running)throw std::runtime_error("Measurement already running");
        if(!authorizedRoute(true,approvedGeneration,generation.load(),rate.load())||p.rate!=rate.load())
            throw std::runtime_error("Audio device changed; apply routing again.");
        runningGeneration=approvedGeneration;
        plan=std::move(p);capture.assign(plan.stimulus.size(),0); pos=0;
        progress=0;peak=0;failure=0;stop=false;
        status.store(Status::running,std::memory_order_release);
        // A restart while preparing the plan must not authorize a new device.
        if(!authorizedRoute(true,runningGeneration,generation.load(),rate.load()))abort(3);
    }
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override {
        ++generation;abort(3);rate.store(juce::roundToInt(device->getCurrentSampleRate()));
    }
    void audioDeviceStopped() override { ++generation;rate=0;abort(3); }
    void audioDeviceError(const juce::String&) override { ++generation;rate=0;abort(3); }
    void audioDeviceIOCallbackWithContext(const float* const* in,int ni,float* const* out,int no,int n,const juce::AudioIODeviceCallbackContext&) override {
        silenceOutputs(out,no,n);
        if(status.load(std::memory_order_acquire)!=Status::running)return;
        if(!authorizedRoute(true,runningGeneration,generation.load(),rate.load())){abort(3);return;}
        if(stop.load()){abort(1);return;}
        const float* input=onlyActiveChannel(in,ni);
        float* output=onlyActiveChannel(out,no);
        if(!input||!output){abort(4);return;}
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
    unsigned runningGeneration=0;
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
juce::String clockText(double travel){
    const auto minutes=approximateClockMinutes(travel);
    const auto hours=minutes/60;
    const auto mins=minutes%60;
    return juce::String(hours==0?12:hours)+":"+(mins<10?"0":"")+juce::String(mins);
}
std::array<double,5> physicalTargets(const rockman::Params& p){
    return travelTargets(p.gain1,p.gain2,p.bass,p.treble,p.master);
}

class PedalGuide final : public juce::Component {
    std::array<double,5> dialPositions{};
public:
    void setTargets(const rockman::Params& p){dialPositions=physicalTargets(p);repaint();}
    void paint(juce::Graphics& g) override {
        auto area=getLocalBounds().reduced(1);
        g.setColour(juce::Colour(0xff242b26));g.fillRoundedRectangle(area.toFloat(),8.f);
        area.reduce(8,3);
        auto footer=area.removeFromBottom(21);
        const auto width=area.getWidth()/5;
        for(size_t i=0;i<dialPositions.size();++i){
            auto cell=area.removeFromLeft(i==dialPositions.size()-1?area.getWidth():width).reduced(4,0);
            const auto travel=dialPositions[i];
            auto name=cell.removeFromTop(20);
            g.setColour(juce::Colour(0xffedf1e9));g.setFont(15.f);
            g.drawText(controlNames[i],name,juce::Justification::centred);
            auto caption=cell.removeFromBottom(22);
            const auto centre=cell.getCentre().toFloat();
            const auto radius=std::min(28.f,float(cell.getHeight())*.40f);
            const auto point=[&](double v,float r){
                const auto angle=(-135.0+270.0*v)*pi/180.0;
                return juce::Point<float>(centre.x+float(std::sin(angle))*r,centre.y-float(std::cos(angle))*r);
            };
            for(int tick=0;tick<5;++tick){
                const auto a=point(tick*.25,radius+4.f),b=point(tick*.25,radius+8.f);
                g.setColour(juce::Colour(0xff91a296));g.drawLine(a.x,a.y,b.x,b.y,1.5f);
            }
            const auto knob=juce::Rectangle<float>(centre.x-radius,centre.y-radius,2*radius,2*radius);
            g.setColour(juce::Colour(0xff111713));g.fillEllipse(knob);
            g.setColour(juce::Colour(0xff67776c));g.drawEllipse(knob,1.5f);
            const auto tip=point(travel,radius-4.f);
            g.setColour(juce::Colour(0xffb4d18c));g.drawLine(centre.x,centre.y,tip.x,tip.y,3.8f);
            g.fillEllipse(centre.x-2.f,centre.y-2.f,4.f,4.f);
            g.setFont(14.f);
            auto percent=travel*100.0;
            const auto number=juce::String(percent,std::abs(percent-std::round(percent))<.001?0:1)+"%";
            const auto desc=(travel<=.00001?juce::String("MIN ~"):travel>=.99999?juce::String("MAX ~"):juce::String("~"))+clockText(travel);
            g.drawText(number+" | "+desc,caption,juce::Justification::centred);
        }
        g.setColour(juce::Colour(0xffaebeb1));g.setFont(12.f);
        g.drawFittedText(juce::String::fromUTF8("0% = skrajnie w lewo, 50% = środek, 100% = skrajnie w prawo. Zegar orientacyjny; VOLUME = Master."),
                         footer,juce::Justification::centred,1);
    }
};

class Panel final : public juce::Component, private juce::Timer {
    juce::AudioDeviceManager devices;
    Recorder rec;
    juce::Component deviceSettings;
    juce::Label driverLabel, endpointInLabel, endpointOutLabel, rateLabel, bufferLabel;
    juce::ComboBox driverType, endpointIn, endpointOut, rateChoice, bufferChoice;
    juce::TextButton openDevice{"Open device"}, applyFormat{"Apply format"}, driverPanel{"Driver control panel"};
    juce::StringArray inputDevices, outputDevices;
    juce::Array<double> rates;
    juce::Array<int> buffers;
    juce::Label routeInLabel, routeOutLabel, routeStatus;
    juce::ComboBox routeIn, routeOut;
    juce::TextButton applyRoute{"Apply routing"};
    bool routeConfirmed=false;
    unsigned confirmedGeneration=0, displayedGeneration=0;
    int approvedInput=-1, approvedOutput=-1;
    juce::String approvedType, approvedDevice, approvedInputName, approvedOutputName;
    juce::StringArray inputNames, outputNames;
    juce::String recordedType, recordedDevice, recordedInputName, recordedOutputName;
    int recordedInput=-1, recordedOutput=-1, recordedBuffer=0;
    juce::Label title, setup, safety, message, gainText, modeText, levelText, toneText, eqText, guideInstruction;
    PedalGuide pedalGuide;
    juce::ToggleButton positionsConfirmed{juce::String::fromUTF8("Potwierdzam: JHS 424 włączony, wszystkie 5 pokręteł ustawione jak wyżej.")};
    juce::TextButton start{"Start measurement"}, calibrate{"Loopback calibration"}, stop{"STOP"}, save{"Export session"}, previous{"Previous"}, next{"Next"}, settings{"Audio device settings"};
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
    rockman::Params params() const {
        const auto gain=gainTargets(step);
        return {float(gain[0]),float(gain[1]),float(bass.getValue()/100),float(treble.getValue()/100),float(master.getValue()/100)};
    }
    bool calibrated() const {return !baseline.empty()&&calibrationGeneration==rec.generation.load();}
    void invalidatePedalSettings(){
        positionsConfirmed.setToggleState(false,juce::dontSendNotification);
        armed.setToggleState(false,juce::dontSendNotification);
    }
    void invalidateRoute(){
        routeConfirmed=false;exported=false;invalidatePedalSettings();
    }
    bool captureMatchesTargets() const {
        return rec.status.load()==Status::complete&&rec.plan.mode!=Mode::calibration&&
            recordedStep==step&&recordedGeneration==rec.generation.load()&&
            physicalTargets(recordedParams)==physicalTargets(params());
    }
    void updateTargetControls(){
        invalidatePedalSettings();exported=false;
        if(rec.status.load()==Status::running)rec.stop=true;
        pedalGuide.setTargets(params());
    }
    static int singleChannel(const juce::BigInteger& mask){
        return mask.countNumberOfSetBits()==1?mask.findNextSetBit(0):-1;
    }
    static juce::String channelName(const juce::StringArray& names,int index){
        if(index<0||index>=names.size())return "none / multiple";
        return juce::String(index+1)+": "+names[index];
    }
    bool routeReady() const {
        if(deviceSettings.isVisible()||
           !authorizedRoute(routeConfirmed,confirmedGeneration,rec.generation.load(),rec.rate.load()))return false;
        auto* device=devices.getCurrentAudioDevice();
        if(!device||device->getTypeName()!=approvedType||device->getName()!=approvedDevice)return false;
        const auto in=device->getInputChannelNames(),out=device->getOutputChannelNames();
        return approvedInput>=0&&approvedInput<in.size()&&approvedOutput>=0&&approvedOutput<out.size()
            &&in[approvedInput]==approvedInputName&&out[approvedOutput]==approvedOutputName
            &&singleChannel(device->getActiveInputChannels())==approvedInput
            &&singleChannel(device->getActiveOutputChannels())==approvedOutput;
    }
    void refreshRouteMenus(bool force=false){
        auto* device=devices.getCurrentAudioDevice();
        const auto generation=rec.generation.load();
        const auto in=device?device->getInputChannelNames():juce::StringArray{};
        const auto out=device?device->getOutputChannelNames():juce::StringArray{};
        if(!force&&generation==displayedGeneration&&in==inputNames&&out==outputNames)return;
        invalidateRoute();
        displayedGeneration=generation;inputNames=in;outputNames=out;
        routeIn.clear(juce::dontSendNotification);routeOut.clear(juce::dontSendNotification);
        for(int i=0;i<in.size();++i)routeIn.addItem(channelName(in,i),i+1);
        for(int i=0;i<out.size();++i)routeOut.addItem(channelName(out,i),i+1);
    }
    void applyRouting(){
        if(rec.status.load()==Status::running||deviceSettings.isVisible()||chooser)return;
        invalidateRoute();
        auto* device=devices.getCurrentAudioDevice();
        const int in=routeIn.getSelectedId()-1,out=routeOut.getSelectedId()-1;
        if(!device||in<0||in>=inputNames.size()||out<0||out>=outputNames.size()){
            say("Choose both the measurement input and generator output first.");return;
        }
        // Never reinterpret stale indices after a driver or channel-list change.
        if(displayedGeneration!=rec.generation.load()||inputNames!=device->getInputChannelNames()||
           outputNames!=device->getOutputChannelNames()){
            refreshRouteMenus(true);say("Audio device changed; select both channels again.");return;
        }
        const auto type=device->getTypeName(),name=device->getName();
        const auto selectedIn=inputNames[in],selectedOut=outputNames[out];
        auto config=devices.getAudioDeviceSetup();
        config.useDefaultInputChannels=false;config.useDefaultOutputChannels=false;
        config.inputChannels.clear();config.inputChannels.setBit(in);
        config.outputChannels.clear();config.outputChannels.setBit(out);
        try {
            const auto error=devices.setAudioDeviceSetup(config,true);
            refreshRouteMenus(true);
            device=devices.getCurrentAudioDevice();
            if(error.isNotEmpty()){
                say("Routing failed: "+error);return;
            }
            if(!device||device->getTypeName()!=type||device->getName()!=name||
               in>=inputNames.size()||out>=outputNames.size()||inputNames[in]!=selectedIn||outputNames[out]!=selectedOut||
               singleChannel(device->getActiveInputChannels())!=in||
               singleChannel(device->getActiveOutputChannels())!=out||rec.rate.load()<=0){
                say("Driver did not activate exactly the selected channels. Generator locked.");return;
            }
            routeIn.setSelectedId(in+1,juce::dontSendNotification);
            routeOut.setSelectedId(out+1,juce::dontSendNotification);
            if(approvedType!=type||approvedDevice!=name||approvedInput!=in||approvedOutput!=out||
               approvedInputName!=selectedIn||approvedOutputName!=selectedOut)baseline.clear();
            approvedInput=in;approvedOutput=out;approvedType=type;approvedDevice=name;
            approvedInputName=selectedIn;approvedOutputName=selectedOut;
            confirmedGeneration=rec.generation.load();routeConfirmed=true;
            say("Routing confirmed. Check physical cables and levels; arm before calibration or measurement.");
        }catch(const std::exception& e){say("Routing failed: "+juce::String(e.what()));}
        catch(...){say("Routing failed with an unknown error.");}
    }
    juce::AudioIODeviceType* selectedDriver(){
        auto& types=devices.getAvailableDeviceTypes();
        const int index=driverType.getSelectedId()-1;
        return index>=0&&index<types.size()?types[index]:nullptr;
    }
    void refreshFormats(){
        auto* device=devices.getCurrentAudioDevice();
        rates=device?device->getAvailableSampleRates():juce::Array<double>{};
        buffers=device?device->getAvailableBufferSizes():juce::Array<int>{};
        rateChoice.clear(juce::dontSendNotification);bufferChoice.clear(juce::dontSendNotification);
        for(int i=0;i<rates.size();++i){
            rateChoice.addItem(juce::String(rates[i],0)+" Hz",i+1);
            if(device&&std::abs(rates[i]-device->getCurrentSampleRate())<.5)
                rateChoice.setSelectedId(i+1,juce::dontSendNotification);
        }
        for(int i=0;i<buffers.size();++i){
            bufferChoice.addItem(juce::String(buffers[i])+" samples",i+1);
            if(device&&buffers[i]==device->getCurrentBufferSizeSamples())
                bufferChoice.setSelectedId(i+1,juce::dontSendNotification);
        }
        rateChoice.setEnabled(!rates.isEmpty());bufferChoice.setEnabled(!buffers.isEmpty());
        applyFormat.setEnabled(device!=nullptr);driverPanel.setEnabled(device&&device->hasControlPanel());
    }
    void refreshEndpoints(){
        auto* type=selectedDriver();
        const bool separate=type&&type->hasSeparateInputsAndOutputs();
        inputDevices=type?type->getDeviceNames(true):juce::StringArray{};
        outputDevices=type?type->getDeviceNames(false):juce::StringArray{};
        endpointIn.clear(juce::dontSendNotification);endpointOut.clear(juce::dontSendNotification);
        for(int i=0;i<inputDevices.size();++i)endpointIn.addItem(inputDevices[i],i+1);
        for(int i=0;i<outputDevices.size();++i)endpointOut.addItem(outputDevices[i],i+1);
        const auto config=devices.getAudioDeviceSetup();
        endpointIn.setSelectedId(inputDevices.indexOf(config.inputDeviceName)+1,juce::dontSendNotification);
        endpointOut.setSelectedId(outputDevices.indexOf(config.outputDeviceName)+1,juce::dontSendNotification);
        endpointInLabel.setText(separate?"INPUT DEVICE":"INPUT DEVICE (shared)",juce::dontSendNotification);
        endpointOutLabel.setText(separate?"OUTPUT DEVICE":"AUDIO DEVICE",juce::dontSendNotification);
        endpointIn.setEnabled(separate);endpointOut.setEnabled(type!=nullptr);
        openDevice.setEnabled(type!=nullptr);
        refreshFormats();refreshRouteMenus(true);
    }
    void changeDriver(){
        if(!deviceSettings.isVisible()||rec.status.load()==Status::running)return;
        invalidateRoute();baseline.clear();
        try {
            if(auto* type=selectedDriver()){
                const auto typeName=type->getTypeName();
                devices.setCurrentAudioDeviceType(typeName,true);
                refreshEndpoints();say("Choose the audio device and click Open device.");
            }
        }catch(const std::exception& e){say("Driver selection failed: "+juce::String(e.what()));}
        catch(...){say("Driver selection failed.");}
    }
    void openSelectedDevice(){
        if(!deviceSettings.isVisible()||rec.status.load()==Status::running)return;
        invalidateRoute();baseline.clear();
        auto* type=selectedDriver();
        if(!type)return;
        const int in=endpointIn.getSelectedId()-1,out=endpointOut.getSelectedId()-1;
        const bool separate=type->hasSeparateInputsAndOutputs();
        if(out<0||out>=outputDevices.size()||(separate&&(in<0||in>=inputDevices.size()))){
            say("Select an input and output device (or one shared ASIO device).");return;
        }
        const auto outName=outputDevices[out],inName=separate?inputDevices[in]:outName;
        try {
            if(devices.getCurrentAudioDeviceType()!=type->getTypeName())
                devices.setCurrentAudioDeviceType(type->getTypeName(),true);
            auto config=devices.getAudioDeviceSetup();
            config.inputDeviceName=inName;config.outputDeviceName=outName;
            config.useDefaultInputChannels=true;config.useDefaultOutputChannels=true;
            config.sampleRate=0;config.bufferSize=0;
            const auto error=devices.setAudioDeviceSetup(config,true);
            refreshEndpoints();
            say(error.isNotEmpty()?"Audio device: "+error:juce::String("Device opened. Set format if needed, close settings and apply routing."));
        }catch(const std::exception& e){say("Device open failed: "+juce::String(e.what()));}
        catch(...){say("Device open failed.");}
    }
    void applyAudioFormat(){
        if(!deviceSettings.isVisible()||rec.status.load()==Status::running)return;
        invalidateRoute();baseline.clear();
        auto* device=devices.getCurrentAudioDevice();
        const int r=rateChoice.getSelectedId()-1,b=bufferChoice.getSelectedId()-1;
        if(!device||r<0||r>=rates.size()||b<0||b>=buffers.size()){
            say("Select a sample rate and buffer size first.");return;
        }
        try {
            auto config=devices.getAudioDeviceSetup();config.sampleRate=rates[r];config.bufferSize=buffers[b];
            const auto error=devices.setAudioDeviceSetup(config,true);
            refreshFormats();refreshRouteMenus(true);
            say(error.isNotEmpty()?"Audio format: "+error:juce::String("Audio format applied. Routing must be confirmed again."));
        }catch(const std::exception& e){say("Audio format failed: "+juce::String(e.what()));}
        catch(...){say("Audio format failed.");}
    }
    void showDriverPanel(){
        if(!deviceSettings.isVisible()||rec.status.load()==Status::running)return;
        invalidateRoute();baseline.clear();
        try {
            if(auto* device=devices.getCurrentAudioDevice();device&&device->hasControlPanel()){
                if(device->showControlPanel()){
                    devices.closeAudioDevice();devices.restartLastAudioDevice();
                }
                refreshEndpoints();
                say("Driver settings closed. Apply routing again.");
            }
        }catch(const std::exception& e){say("Driver panel failed: "+juce::String(e.what()));}
        catch(...){say("Driver panel failed.");}
    }
    void updateStep(){
        gainText.setText(juce::String::fromUTF8("KROK ")+juce::String(step+1)+"/25 | "+juce::String::fromUTF8("Docelowe ustawienia JHS 424"),juce::dontSendNotification);
        pedalGuide.setTargets(params());
        previous.setEnabled(step>0);next.setEnabled(step<24&&exported);
    }
    void updateGuideInstruction(bool ready,bool busy){
        const auto state=guideStage(ready,calibrated(),busy,busy&&rec.plan.mode==Mode::calibration,
            captureMatchesTargets(),exported,positionsConfirmed.getToggleState(),armed.getToggleState(),step);
        const char* instruction="";
        switch(state){
            case GuideStage::route: instruction="1. Wybierz sterownik oraz fizyczne wejście i wyjście SSL. Kliknij Apply routing.";break;
            case GuideStage::calibrate: instruction="2. Odłącz efekt: połącz wybrane wyjście z wejściem liniowym. Sprawdź poziomy, uzbrój i kliknij Loopback calibration.";break;
            case GuideStage::calibrating: instruction="2. Trwa kalibracja bez efektu. Nie zmieniaj połączeń ani poziomów.";break;
            case GuideStage::setPedal: instruction="3. Wycisz wyjście. SSL OUT → JHS IN; JHS OUT → SSL IN. Włącz efekt, ustaw pokrętła i potwierdź.";break;
            case GuideStage::arm: instruction="4. Sprawdź kable, wycisz monitoring, zacznij od niskiego poziomu. Zaznacz potwierdzenie bezpieczeństwa.";break;
            case GuideStage::measure: instruction="4. Kliknij Start measurement. Nie ruszaj potencjometrów aż do zakończenia.";break;
            case GuideStage::capture: instruction="4. Trwa pomiar. Nie dotykaj żadnego pokrętła ani okablowania.";break;
            case GuideStage::exportCapture: instruction="5. Kliknij Export session, zapisz WAV/CSV/JSON dla tych ustawień. Dopiero wtedy przejdź dalej.";break;
            case GuideStage::next: instruction="5. Pomiar zapisany. Kliknij Next, ustaw nowe pozycje i potwierdź. Zachowaj EQ i VOLUME dla porównywalności.";break;
            case GuideStage::finished: instruction="Zapisano ostatni krok (25/25). Sprawdź kompletność wszystkich 25 folderów pomiarowych.";break;
        }
        guideInstruction.setText(juce::String::fromUTF8(instruction),juce::dontSendNotification);
    }
    void say(const juce::String& s){message.setText(s,juce::dontSendNotification);}
    void begin(bool cal){
        if(rec.status.load()==Status::running||chooser)return;
        if(!armed.getToggleState()){say("Confirm wiring, low hardware output and muted monitoring first.");return;}
        if(!routeReady()){invalidateRoute();say("Select and apply both physical channels before arming.");return;}
        if(!cal&&!calibrated()){say("Run a direct line-output to line-input loopback calibration first, then reconnect JHS.");return;}
        if(!cal&&!positionsConfirmed.getToggleState()){
            say(juce::String::fromUTF8("Potwierdź fizyczne pozycje pięciu pokręteł przed pomiarem."));return;
        }
        if(cal){baseline.clear();latency=0;calibrationGeneration=0;}
        auto m=cal?Mode::calibration:static_cast<Mode>(mode.getSelectedId()-1);
        try {
            recordedParams=params();recordedStep=step;recordedGeneration=confirmedGeneration;
            recordedType=approvedType;recordedDevice=approvedDevice;
            recordedInput=approvedInput;recordedOutput=approvedOutput;
            recordedInputName=approvedInputName;recordedOutputName=approvedOutputName;
            recordedBuffer=devices.getCurrentAudioDevice()->getCurrentBufferSizeSamples();
            calibrationUsed=!cal&&calibrated();usedLatency=calibrationUsed?latency:0;
            rows.clear();fft.clear();modelFft.clear();model.clear();thd={};modelThd={};
            exported=false;handled=false;
            auto plan=makePlan(rec.rate.load(),cal?-40:level.getValue(),m,tone.getValue());
            if(!routeReady())throw std::runtime_error("Audio route changed before capture.");
            rec.start(std::move(plan),recordedGeneration);
            // Require explicit arming each run, including after changing physical patch.
            invalidatePedalSettings();
            say(cal?"Calibrating loopback at -40 dBFS peak...":"Capturing hardware response; do not touch controls.");
            updateStep();
        } catch(const std::exception& e){
            invalidatePedalSettings();
            if(rec.status.load()!=Status::running)rec.status=Status::aborted;
            say(e.what());handled=true;
        }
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
            put("version","0.1.5");put("audio_device_generation",int(recordedGeneration));
            put("audio_driver_type",recordedType);put("audio_device_name",recordedDevice);
            put("input_channel_index_1based",recordedInput+1);put("input_channel_name",recordedInputName);
            put("output_channel_index_1based",recordedOutput+1);put("output_channel_name",recordedOutputName);
            put("audio_buffer_samples",recordedBuffer);put("sample_rate",p.rate);put("signal_type",int(p.mode));put("level_dbfs_peak",p.levelDb);
            put("gain1",recordedParams.gain1);put("gain2",recordedParams.gain2);put("bass",recordedParams.bass);put("treble",recordedParams.treble);put("master",recordedParams.master);
            put("pedal_settings_confirmed_by_user",p.mode!=Mode::calibration);
            if(p.mode!=Mode::calibration){
                juce::DynamicObject::Ptr controls=new juce::DynamicObject();
                const auto travel=physicalTargets(recordedParams);
                for(size_t i=0;i<travel.size();++i){
                    juce::DynamicObject::Ptr knob=new juce::DynamicObject();
                    knob->setProperty("travel_percent",travel[i]*100.0);
                    knob->setProperty("clock_approx",clockText(travel[i]));
                    controls->setProperty(controlKeys[i],juce::var(knob.get()));
                }
                put("pedal_control_targets",juce::var(controls.get()));
                put("pedal_control_note","User-confirmed positions, not sensor readings. Clock assumes schematic 270-degree travel.");
            }
            put("wizard_step",recordedStep+1);put("loopback_correction_used",calibrationUsed);put("latency_samples",int(p.mode==Mode::calibration?latency:usedLatency));
            put("input_peak_dbfs",db(rec.peak.load()));put("thd_h2_to_h10_percent",p.mode==Mode::sine?num(thd.thdPercent):juce::var());
            put("model_thd_percent",p.mode==Mode::sine?num(modelThd.thdPercent):juce::var());
            juce::Array<juce::var> h,m;for(double a:thd.amplitudes)h.add(a);for(double a:modelThd.amplitudes)m.add(a);put("harmonics_peak",h);put("model_harmonics_peak",m);
            juce::Array<juce::var> seg;for(auto s:p.segments){juce::DynamicObject::Ptr obj=new juce::DynamicObject;obj->setProperty("hz",s.hz);obj->setProperty("begin",juce::int64(s.begin));obj->setProperty("end",juce::int64(s.end));seg.add(juce::var(obj.get()));}put("analysis_segments",seg);
            put("note","Digital levels only. No absolute voltage or impedance calibration; hardware and model level mismatch is possible.");
            if(!path.getChildFile("session.json").replaceWithText(juce::JSON::toString(juce::var(meta.get()))))throw std::runtime_error("JSON write failed");
            exported=captureMatchesTargets();updateStep();say("Saved: "+path.getFullPathName());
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
        refreshRouteMenus();
        const bool ready=routeReady();
        if(!ready&&routeConfirmed)invalidateRoute();
        const bool canConfigure=!busy&&!chooser&&!deviceSettings.isVisible();
        routeIn.setEnabled(canConfigure&&!inputNames.isEmpty());
        routeOut.setEnabled(canConfigure&&!outputNames.isEmpty());
        applyRoute.setEnabled(canConfigure&&routeIn.getSelectedId()>0&&routeOut.getSelectedId()>0);
        armed.setEnabled(!busy&&!chooser&&ready);
        positionsConfirmed.setEnabled(!busy&&!chooser&&ready&&calibrated());
        const bool canRun=!busy&&!chooser&&ready&&armed.getToggleState();
        start.setEnabled(canRun&&calibrated()&&positionsConfirmed.getToggleState());calibrate.setEnabled(canRun);stop.setEnabled(busy);save.setEnabled(!busy&&handled&&rec.status.load()==Status::complete&&!chooser);
        previous.setEnabled(!busy&&step>0&&!chooser);next.setEnabled(!busy&&step<24&&exported&&!chooser);
        settings.setEnabled(!busy&&!chooser);deviceSettings.setEnabled(!busy);mode.setEnabled(!busy);level.setEnabled(!busy);tone.setEnabled(!busy);bass.setEnabled(!busy);treble.setEnabled(!busy);master.setEnabled(!busy);
        if(busy){auto total=rec.plan.stimulus.size();auto done=rec.progress.load();say("Capturing "+juce::String(int(100*done/std::max<size_t>(total,1)))+"% | input peak "+juce::String(db(rec.peak.load()),1)+" dBFS");}
        auto* device=devices.getCurrentAudioDevice();
        setup.setText((device?device->getTypeName()+" / "+device->getName()+" / "+juce::String(rec.rate.load())+" Hz":"No device")+" | "+(calibrated()?"loopback ready":"calibration needed"),juce::dontSendNotification);
        routeStatus.setText((ready?"CONFIRMED | ":"GENERATOR LOCKED | ")+juce::String("Active input: ")+
            (device?channelName(inputNames,singleChannel(device->getActiveInputChannels())):"none")+
            " | Active output: "+(device?channelName(outputNames,singleChannel(device->getActiveOutputChannels())):"none"),
            juce::dontSendNotification);
        routeStatus.setColour(juce::Label::textColourId,juce::Colour(ready?colorGreen:colorGold));
        updateGuideInstruction(ready,busy);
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
        configureLabel(title,"ROCKMAN 424  /  ANALYZER",26);configureLabel(setup,"No audio device");configureLabel(safety,"Start with hardware output at minimum; no speakers / headphones / direct monitoring. Line input, phantom power OFF.",13);
        configureLabel(message,"Open audio device settings, choose a driver, then apply both routing channels.");
        configureLabel(routeInLabel,"MEASUREMENT INPUT (return from JHS)",13);
        configureLabel(routeOutLabel,"GENERATOR OUTPUT (send to JHS)",13);
        configureLabel(routeStatus,"GENERATOR LOCKED | No routing confirmed",13);
        routeIn.setTextWhenNothingSelected("Select input channel");
        routeOut.setTextWhenNothingSelected("Select output channel");
        routeIn.onChange=[this]{if(rec.status.load()==Status::running)rec.stop=true;invalidateRoute();say("Input changed. Apply routing, then arm.");};
        routeOut.onChange=[this]{if(rec.status.load()==Status::running)rec.stop=true;invalidateRoute();say("Output changed. Apply routing, then arm.");};
        applyRoute.onClick=[this]{applyRouting();};configureLabel(gainText,"");
        configureLabel(modeText,"SIGNAL");configureLabel(levelText,"LEVEL (dBFS peak)");configureLabel(toneText,"SINE (Hz)");
        configureLabel(eqText,juce::String::fromUTF8("Zmień cel: BASS (-100..100) / TREBLE (-100..100) / VOLUME (0..100). Do siatki 25 zachowaj te wartości."),13);
        configureLabel(guideInstruction,"",14);
        guideInstruction.setColour(juce::Label::textColourId,juce::Colour(colorGreen));
        positionsConfirmed.onClick=[this]{
            armed.setToggleState(false,juce::dontSendNotification);
        };
        mode.addItem("Stepped sine sweep",1);mode.addItem("Sine / THD",2);mode.addItem("Multitone",3);mode.addItem("Impulse",4);mode.setSelectedId(1);
        configureSlider(level,-80,-18,-40,1);configureSlider(tone,20,10000,1000,1);configureSlider(bass,-100,100,0,1);configureSlider(treble,-100,100,0,1);configureSlider(master,0,100,50,1);
        bass.onValueChange=[this]{updateTargetControls();};
        treble.onValueChange=[this]{updateTargetControls();};
        master.onValueChange=[this]{updateTargetControls();};
        for(auto* c:std::initializer_list<juce::Component*>{&title,&setup,&safety,&message,&gainText,&modeText,&levelText,&toneText,&eqText,&mode,&level,&tone,&bass,&treble,&master,&start,&calibrate,&stop,&save,&previous,&next,&settings,&armed,&routeInLabel,&routeOutLabel,&routeStatus,&routeIn,&routeOut,&applyRoute,&guideInstruction,&pedalGuide,&positionsConfirmed})addAndMakeVisible(c);
        // Use our own device settings instead of JUCE's selector: its built-in
        // Test button can bypass the measurement generator's routing interlock.
        addChildComponent(deviceSettings);
        configureLabel(driverLabel,"DRIVER TYPE",13);
        configureLabel(endpointInLabel,"INPUT DEVICE",13);configureLabel(endpointOutLabel,"OUTPUT DEVICE",13);
        configureLabel(rateLabel,"SAMPLE RATE",13);configureLabel(bufferLabel,"BUFFER SIZE",13);
        driverType.setTextWhenNothingSelected("Select audio driver");
        endpointOut.setTextWhenNothingSelected("Select device");endpointIn.setTextWhenNothingSelected("Select input / shared device");
        for(auto* c:std::initializer_list<juce::Component*>{&driverLabel,&endpointInLabel,&endpointOutLabel,&rateLabel,&bufferLabel,&driverType,&endpointIn,&endpointOut,&rateChoice,&bufferChoice,&openDevice,&applyFormat,&driverPanel})deviceSettings.addAndMakeVisible(c);
        driverType.onChange=[this]{changeDriver();};
        openDevice.onClick=[this]{openSelectedDevice();};applyFormat.onClick=[this]{applyAudioFormat();};
        driverPanel.onClick=[this]{showDriverPanel();};
        settings.onClick=[this]{
            if(rec.status.load()==Status::running||chooser)return;
            invalidateRoute();baseline.clear();
            if(deviceSettings.isVisible()){
                deviceSettings.setVisible(false);settings.setButtonText("Audio device settings");
                refreshRouteMenus(true);say("Select measurement input and generator output, then Apply routing.");
                resized();return;
            }
            try {
                juce::String initializationError;
                if(!audioInitialized){
                    initializationError=devices.initialise(1,1,nullptr,true);
                    devices.addAudioCallback(&rec);audioInitialized=true;
                }
                driverType.clear(juce::dontSendNotification);
                auto& types=devices.getAvailableDeviceTypes();
                for(int i=0;i<types.size();++i){
                    driverType.addItem(types[i]->getTypeName(),i+1);
                    if(types[i]->getTypeName()==devices.getCurrentAudioDeviceType())
                        driverType.setSelectedId(i+1,juce::dontSendNotification);
                }
                deviceSettings.setVisible(true);settings.setButtonText("Close device settings");
                refreshEndpoints();resized();
                say(initializationError.isNotEmpty()?"Audio setup: "+initializationError:juce::String("Select the driver and device. Generator remains locked."));
            }catch(const std::exception& e){say("Audio initialization failed: "+juce::String(e.what()));}
            catch(...){say("Audio initialization failed with an unknown error.");}
        };
        start.onClick=[this]{begin(false);};calibrate.onClick=[this]{begin(true);};stop.onClick=[this]{rec.stop=true;};save.onClick=[this]{chooseExport();};
        previous.onClick=[this]{if(rec.status.load()!=Status::running&&step>0){--step;updateTargetControls();updateStep();}};
        next.onClick=[this]{if(rec.status.load()!=Status::running&&step<24&&exported){++step;updateTargetControls();updateStep();}};
        // Set bounds only after every child has been configured.
        setSize(1100,940);updateStep();timerCallback();startTimerHz(12);
    }
    ~Panel() override {
        stopTimer();rec.stop=true;
        if(audioInitialized)devices.removeAudioCallback(&rec);devices.closeAudioDevice();
    }
    void resized() override {
        auto r=getLocalBounds().reduced(18);auto top=r.removeFromTop(42);title.setBounds(top.removeFromLeft(650));settings.setBounds(top.removeFromRight(190));
        setup.setBounds(r.removeFromTop(25));safety.setBounds(r.removeFromTop(28));
        if(deviceSettings.isVisible()){
            deviceSettings.setBounds(r.removeFromTop(174));
            auto d=deviceSettings.getLocalBounds();
            auto row=d.removeFromTop(25);driverLabel.setBounds(row.removeFromLeft(200));
            driverType.setBounds(row.removeFromLeft(630));
            d.removeFromTop(7);row=d.removeFromTop(22);
            endpointInLabel.setBounds(row.removeFromLeft(410));row.removeFromLeft(10);
            endpointOutLabel.setBounds(row.removeFromLeft(410));
            row=d.removeFromTop(30);
            endpointIn.setBounds(row.removeFromLeft(410));row.removeFromLeft(10);
            endpointOut.setBounds(row.removeFromLeft(410));row.removeFromLeft(10);
            openDevice.setBounds(row.removeFromLeft(185));
            d.removeFromTop(5);row=d.removeFromTop(22);
            rateLabel.setBounds(row.removeFromLeft(250));row.removeFromLeft(10);
            bufferLabel.setBounds(row.removeFromLeft(250));
            row=d.removeFromTop(30);
            rateChoice.setBounds(row.removeFromLeft(250));row.removeFromLeft(10);
            bufferChoice.setBounds(row.removeFromLeft(250));row.removeFromLeft(10);
            applyFormat.setBounds(row.removeFromLeft(160));row.removeFromLeft(10);
            driverPanel.setBounds(row.removeFromLeft(240));
        }
        auto routeLabels=r.removeFromTop(22);
        routeInLabel.setBounds(routeLabels.removeFromLeft(420));routeLabels.removeFromLeft(10);
        routeOutLabel.setBounds(routeLabels.removeFromLeft(420));
        auto routeControls=r.removeFromTop(32);
        routeIn.setBounds(routeControls.removeFromLeft(420));routeControls.removeFromLeft(10);
        routeOut.setBounds(routeControls.removeFromLeft(420));routeControls.removeFromLeft(10);
        applyRoute.setBounds(routeControls.removeFromLeft(180));
        routeStatus.setBounds(r.removeFromTop(24));
        auto wizard=r.removeFromTop(35);gainText.setBounds(wizard.removeFromLeft(690));previous.setBounds(wizard.removeFromLeft(95));next.setBounds(wizard.removeFromLeft(95));
        guideInstruction.setBounds(r.removeFromTop(30));
        const auto guideVisible=!deviceSettings.isVisible();
        pedalGuide.setVisible(guideVisible);positionsConfirmed.setVisible(guideVisible);
        if(guideVisible){
            pedalGuide.setBounds(r.removeFromTop(135));
            positionsConfirmed.setBounds(r.removeFromTop(27));
        }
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
        Window():DocumentWindow("Rockman 424 Analyzer",juce::Colour(0xff171c19),DocumentWindow::allButtons){
            setUsingNativeTitleBar(true);setContentOwned(new Panel,true);setResizable(true,false);
            setResizeLimits(1000,700,1920,1400);
            int w=1100,h=940;
            if(auto* display=juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()){
                w=std::clamp(display->userArea.getWidth()-24,1000,1100);
                h=std::clamp(display->userArea.getHeight()-30,700,940);
            }
            centreWithSize(w,h);setVisible(true);
        }
        void closeButtonPressed() override {juce::JUCEApplication::getInstance()->systemRequestedQuit();}
    };
    std::unique_ptr<Window> window;
public:
    const juce::String getApplicationName() override{return "Rockman 424 Analyzer";}
    const juce::String getApplicationVersion() override{return "0.1.5";}
    void initialise(const juce::String&) override{window=std::make_unique<Window>();}
    void shutdown() override{window.reset();}
};
}
START_JUCE_APPLICATION(Application)

