#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "RockmanCore.h"
#include <array>
class RockmanProcessor final : public juce::AudioProcessor {
 using APVTS=juce::AudioProcessorValueTreeState;
 static APVTS::ParameterLayout layout() {
  APVTS::ParameterLayout l;
  auto add=[&](const char* id,const char* name,float lo,float hi,float def){l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},name,juce::NormalisableRange<float>{lo,hi,.001f},def));};
  add("gain1","Gain 1 - Trim",0,1,.25f); add("gain2","Gain 2 - Channel",0,1,.25f); add("bass","Bass",-1,1,0); add("treble","Treble",-1,1,0); add("master","Master Volume",0,1,.5f); return l;
 }
 APVTS state{*this,nullptr,"RockmanState",layout()};
 std::array<rockman::Core,2> cores;
 std::unique_ptr<juce::dsp::Oversampling<float>> os;
 int capacity=0;
 rockman::Params params() { auto get=[&](const char* id){return state.getRawParameterValue(id)->load();}; return {get("gain1"),get("gain2"),get("bass"),get("treble"),get("master")}; }
public:
 RockmanProcessor():AudioProcessor(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)){}
 const juce::String getName() const override {return "Rockman Preamp";}
 bool acceptsMidi() const override{return false;} bool producesMidi() const override{return false;} bool isMidiEffect() const override{return false;}
 double getTailLengthSeconds() const override{return .2;}
 int getNumPrograms() override{return 1;} int getCurrentProgram() override{return 0;} void setCurrentProgram(int) override{} const juce::String getProgramName(int) override{return {}; } void changeProgramName(int,const juce::String&) override{}
 bool isBusesLayoutSupported(const BusesLayout& l) const override {auto s=l.getMainOutputChannelSet();return s==l.getMainInputChannelSet()&&(s==juce::AudioChannelSet::mono()||s==juce::AudioChannelSet::stereo());}
 void prepareToPlay(double fs,int block) override {
  capacity=juce::jmax(1,block); os=std::make_unique<juce::dsp::Oversampling<float>>(getTotalNumInputChannels(),2,juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR,true,true);
  os->initProcessing(static_cast<size_t>(capacity)); os->reset(); setLatencySamples(juce::roundToInt(os->getLatencyInSamples()));
  for(auto& c:cores)c.prepare(fs*4,params());
 }
 void releaseResources() override {if(os)os->reset();}
 void processBlock(juce::AudioBuffer<float>& buffer,juce::MidiBuffer&) override {
  juce::ScopedNoDenormals guard; if(!os||capacity<=0)return;
  for(int ch=getTotalNumInputChannels();ch<buffer.getNumChannels();++ch)buffer.clear(ch,0,buffer.getNumSamples());
  auto p=params(); for(auto& c:cores)c.set(p);
  juce::dsp::AudioBlock<float> all(buffer);
  for(int offset=0;offset<buffer.getNumSamples();offset+=capacity){
   auto block=all.getSubBlock(static_cast<size_t>(offset),static_cast<size_t>(juce::jmin(capacity,buffer.getNumSamples()-offset)));
   auto up=os->processSamplesUp(block);
   for(size_t ch=0;ch<up.getNumChannels();++ch){auto* x=up.getChannelPointer(ch);for(size_t n=0;n<up.getNumSamples();++n)x[n]=cores[ch].process(x[n]);}
   os->processSamplesDown(block);
  }
 }
 bool hasEditor() const override{return true;}
 juce::AudioProcessorEditor* createEditor() override{return new juce::GenericAudioProcessorEditor(*this);}
 void getStateInformation(juce::MemoryBlock& dest) override {if(auto xml=state.copyState().createXml())copyXmlToBinary(*xml,dest);}
 void setStateInformation(const void* data,int size) override {if(auto xml=getXmlFromBinary(data,size))if(xml->hasTagName(state.state.getType()))state.replaceState(juce::ValueTree::fromXml(*xml));}
};
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new RockmanProcessor();}
