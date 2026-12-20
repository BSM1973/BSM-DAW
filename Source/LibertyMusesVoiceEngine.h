#pragma once
#include "LibertyMusesSpeechSynth.h"
#include "LibertyMusesLipSync.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <future>
#include <chrono>
namespace liberty::muses {
struct VoiceStatus{Muse speaker=Muse::Luma;bool preparing=false,playing=false;double envelope=0.;juce::String message;Viseme viseme=Viseme::Rest;};
inline MouthCue measureSpeechBlock(const juce::AudioSourceChannelInfo& info)noexcept{
    if(!info.buffer||info.numSamples<=0||info.buffer->getNumChannels()==0)return {};
    double sum=0.,difference=0.;
    const int channels=info.buffer->getNumChannels();
    for(int ch=0;ch<channels;++ch){
        const auto* samples=info.buffer->getReadPointer(ch,info.startSample);
        double previous=0.;
        for(int i=0;i<info.numSamples;++i){
            const double x=std::isfinite(samples[i])?samples[i]:0.;
            sum+=x*x;
            if(i){const double delta=x-previous;difference+=delta*delta;}
            previous=x;
        }
    }
    const double rms=std::sqrt(sum/(double(info.numSamples)*channels));
    return acousticMouth(rms,sum>1.e-12?difference/sum:0.);
}
inline float outputEnvelope(const juce::AudioSourceChannelInfo& info)noexcept{
    return measureSpeechBlock(info).envelope;
}
class VoiceMeter final:public juce::AudioSource{
public:
    explicit VoiceMeter(juce::AudioTransportSource& t):transport(t){}
    void prepareToPlay(int block,double rate)override{transport.prepareToPlay(block,rate);}
    void releaseResources()override{transport.releaseResources();}
    void getNextAudioBlock(const juce::AudioSourceChannelInfo& info)override{
        transport.getNextAudioBlock(info);
        packed.store(packMouth(measureSpeechBlock(info)),std::memory_order_relaxed);
        blocks.fetch_add(1,std::memory_order_release);
    }
    void reset()noexcept{blocks.store(0);packed.store(0);}
    std::atomic<std::uint32_t> packed{0};std::atomic<unsigned> blocks{0};
private:
    juce::AudioTransportSource& transport;
};
// One bounded background job. Device, source and transport lifecycle is
// controlled only on the message thread, never by the synthesis worker.
class VoiceEngine final{
public:
    explicit VoiceEngine(juce::AudioDeviceManager& d):device(d),meter(transport){}
    ~VoiceEngine(){stop();if(future.valid())future.wait();}
    void start(Muse speaker,int speed,juce::String spokenText={}){
        stop();status.speaker=speaker;
        if(!ready()){status.message=utf8("Sortie audio indisponible.");return;}
        if(future.valid()){
            if(future.wait_for(std::chrono::seconds(0))!=std::future_status::ready){status.message=utf8("Annulation en cours. Réessayez.");return;}
            try{(void)future.get();}catch(...){}
        }
        try{
            const auto saved=LocalPreferences::load();
            // File probing and model validation stay off the message and audio threads.
            const auto prefs=saved;const auto index=static_cast<size_t>(speaker);
            const auto preferred=index<prefs.voices.size()?prefs.voices[index]:juce::String();
            cancel=std::make_shared<std::atomic<bool>>(false);
            future=std::async(std::launch::async,[speaker,speed,flag=cancel,text=std::move(spokenText),preferred,prefs]{const auto effective=effectiveVoicePreferences(prefs);return synthesizeMuse(speaker,speed,*flag,text,preferred,effective);});
            status.preparing=true;status.message=(prefs.useBundledVoice||prefs.neuralEnabled)?utf8("Synthèse neuronale locale…"):utf8("Synthèse vocale système…");
        }catch(...){status.message=utf8("Impossible de préparer la voix.");}
    }
    void setGain(float value){gain=std::clamp(value,0.f,.5f);transport.setGain(gain);}
    void stop(){
        if(cancel)cancel->store(true);
        detach();status.preparing=false;status.playing=false;status.envelope=0.;status.viseme=Viseme::Rest;status.message.clear();
    }
    VoiceStatus poll(){
        try{
            if(future.valid()&&future.wait_for(std::chrono::seconds(0))==std::future_status::ready){
                auto result=future.get();
                if(status.preparing&&cancel&&!cancel->load()){
                    status.preparing=false;
                    if(!result.pcm){status.message=result.error.isNotEmpty()?result.error:utf8("Voix indisponible.");}
                    else if(!ready()||!attach(std::move(result.pcm),result.sampleRate)){status.message=utf8("Lecture vocale impossible.");}
                    else{
                        status.message=result.voice;
                        if(result.voiceCount<5)status.message+=" ("+juce::String(result.voiceCount)+(result.neural?utf8("/5 voix neuronales configurées)"):utf8("/5 voix installées)"));
                    }
                }
            }
            if(attached&&(!ready()||!transport.isPlaying())){
                detach();status.preparing=false;status.playing=false;status.envelope=0.;status.viseme=Viseme::Rest;
            }
            if(attached){
                const auto now=juce::Time::getMillisecondCounterHiRes();
                const auto count=meter.blocks.load(std::memory_order_acquire);
                if(count!=lastBlock){lastBlock=count;lastBlockAt=now;}
                const double age=(now-lastBlockAt)/1000.;
                status.playing=count!=0&&age<=.25;
                status.preparing=!status.playing;
                const auto cue=freshMouth(unpackMouth(meter.packed.load(std::memory_order_relaxed)),status.playing,age,false);
                status.envelope=cue.envelope;status.viseme=cue.shape;
                if(age>2.){stop();status.message=utf8("Sortie vocale interrompue : aucun bloc audio.");}
            }
        }catch(...){stop();status.message=utf8("Erreur du moteur vocal.");}
        return status;
    }
private:
    bool ready()const{auto* d=device.getCurrentAudioDevice();return d&&d->isOpen()&&d->getActiveOutputChannels().countNumberOfSetBits()>0;}
    bool attach(std::unique_ptr<juce::AudioBuffer<float>> pcm,double rate){
        buffer=std::move(pcm);source=std::make_unique<juce::MemoryAudioSource>(*buffer,false,false);
        transport.setSource(source.get(),0,nullptr,rate);transport.setGain(gain);
        meter.reset();lastBlock=0;lastBlockAt=juce::Time::getMillisecondCounterHiRes();player.setSource(&meter);device.addAudioCallback(&player);attached=true;
        transport.start();if(!transport.isPlaying()){detach();return false;}return true;
    }
    void detach(){
        if(attached){
            if(transport.isPlaying())transport.stop();
            device.removeAudioCallback(&player);attached=false;
        }
        player.setSource(nullptr);transport.setSource(nullptr);source.reset();buffer.reset();meter.reset();
    }
    juce::AudioDeviceManager& device;
    juce::AudioTransportSource transport;VoiceMeter meter;juce::AudioSourcePlayer player;
    std::unique_ptr<juce::AudioBuffer<float>> buffer;std::unique_ptr<juce::MemoryAudioSource> source;
    std::shared_ptr<std::atomic<bool>> cancel;std::future<SpeechRender> future;
    VoiceStatus status;float gain=.35f;bool attached=false;unsigned lastBlock=0;double lastBlockAt=0.;
};
}
