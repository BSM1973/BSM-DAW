#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
class MusesFixture final:public juce::AudioProcessor{
public:
    MusesFixture():AudioProcessor(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)){
        gain=new juce::AudioParameterFloat(juce::ParameterID{"gain",1},"Gain",0.f,1.f,.5f);
        addParameter(gain);setLatencySamples(256);
    }
    const juce::String getName()const override{return "Liberty Muses QA";}
    void prepareToPlay(double,int)override{for(auto& channel:delay)channel.fill(0.f);cursor=0;setLatencySamples(256);}
    void releaseResources()override{}
    bool isBusesLayoutSupported(const BusesLayout& l)const override{return l.getMainInputChannelSet()==juce::AudioChannelSet::stereo()&&l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo();}
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&)override{
        const float amount=gain->get();
        for(int i=0;i<b.getNumSamples();++i){
            for(int ch=0;ch<b.getNumChannels()&&ch<2;++ch){
                const float v=b.getSample(ch,i);b.setSample(ch,i,delay[size_t(ch)][cursor]*amount);delay[size_t(ch)][cursor]=v;
            }
            cursor=(cursor+1)%256;
        }
    }
    bool acceptsMidi()const override{return false;}bool producesMidi()const override{return false;}
    bool isMidiEffect()const override{return false;}double getTailLengthSeconds()const override{return 0.;}
    juce::AudioProcessorEditor* createEditor()override{return nullptr;}bool hasEditor()const override{return false;}
    int getNumPrograms()override{return 1;}int getCurrentProgram()override{return 0;}
    void setCurrentProgram(int)override{}const juce::String getProgramName(int)override{return {};}
    void changeProgramName(int,const juce::String&)override{}
    void getStateInformation(juce::MemoryBlock& b)override{b.reset();}
    void setStateInformation(const void*,int)override{}
private:juce::AudioParameterFloat* gain=nullptr;std::array<std::array<float,256>,2> delay{};size_t cursor=0;
};
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new MusesFixture();}
