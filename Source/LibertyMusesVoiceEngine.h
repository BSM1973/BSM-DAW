#pragma once
#include "LibertyMusesSpeechSynth.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <future>
#include <chrono>
namespace liberty::muses {
struct VoiceStatus{Muse speaker=Muse::Luma;bool preparing=false,playing=false;double envelope=0.;juce::String message;};
inline float outputEnvelope(const juce::AudioSourceChannelInfo& info)noexcept{
    if(!info.buffer||info.numSamples<=0||info.buffer->getNumChannels()==0)return 0.f;
    double sum=0.;
    for(int ch=0;ch<info.buffer->getNumChannels();++ch){
        const auto* samples=info.buffer->getReadPointer(ch,info.startSample);
        for(int i=0;i<info.numSamples;++i){const float x=samples[i];if(std::isfinite(x))sum+=double(x)*x;}
    }
    return float(std::clamp(std::sqrt(sum/(double(info.numSamples)*info.buffer->getNumChannels()))*5.,0.,1.));
}
class VoiceMeter final:public juce::AudioSource{
public:
    explicit VoiceMeter(juce::AudioTransportSource& t):transport(t){}
    void prepareToPlay(int block,double rate)override{transport.prepareToPlay(block,rate);}
    void releaseResources()override{transport.releaseResources();}
    void getNextAudioBlock(const juce::AudioSourceChannelInfo& info)override{
        transport.getNextAudioBlock(info);
        envelope.store(outputEnvelope(info),std::memory_order_relaxed);
        blocks.fetch_add(1,std::memory_order_relaxed);
    }
    void reset()noexcept{blocks.store(0);envelope.store(0.f);}
    std::atomic<float> envelope{0.f};std::atomic<unsigned> blocks{0};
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
            cancel=std::make_shared<std::atomic<bool>>(false);
            future=std::async(std::launch::async,[speaker,speed,flag=cancel,text=std::move(spokenText)]{return synthesizeMuse(speaker,speed,*flag,text);});
            status.preparing=true;status.message=utf8("Synthèse vocale en cours…");
        }catch(...){status.message=utf8("Impossible de préparer la voix.");}
    }
    void setGain(float value){gain=std::clamp(value,0.f,.5f);transport.setGain(gain);}
    void stop(){
        if(cancel)cancel->store(true);
        detach();status.preparing=false;status.playing=false;status.envelope=0.;status.message.clear();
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
                        if(result.voiceCount<5)status.message+=" ("+juce::String(result.voiceCount)+utf8("/5 voix installées)");
                    }
                }
            }
            if(attached&&(!ready()||!transport.isPlaying())){detach();status.playing=false;status.envelope=0.;}
            if(attached&&meter.blocks.load(std::memory_order_relaxed)>0){
                status.playing=true;status.envelope=meter.envelope.load(std::memory_order_relaxed);
            }
        }catch(...){stop();status.message=utf8("Erreur du moteur vocal.");}
        return status;
    }
private:
    bool ready()const{auto* d=device.getCurrentAudioDevice();return d&&d->isOpen()&&d->getActiveOutputChannels().countNumberOfSetBits()>0;}
    bool attach(std::unique_ptr<juce::AudioBuffer<float>> pcm,double rate){
        buffer=std::move(pcm);source=std::make_unique<juce::MemoryAudioSource>(*buffer,false,false);
        transport.setSource(source.get(),0,nullptr,rate);transport.setGain(gain);
        meter.reset();player.setSource(&meter);device.addAudioCallback(&player);attached=true;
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
    VoiceStatus status;float gain=.35f;bool attached=false;
};
}
