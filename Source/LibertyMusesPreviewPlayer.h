#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "LibertyMusesPreviewWorker.h"
#include <memory>
namespace liberty::muses {
// UI thread owns device callbacks and transport. The worker only renders PCM.
class PreviewPlayer final {
public:
 explicit PreviewPlayer(juce::AudioDeviceManager& d):device(d){}
 ~PreviewPlayer(){stop();}
 bool play(const Groove& groove,double bpm){
    stop();error.clear();
    if(!deviceReady())return false;
    try{worker.request(groove,bpm);return true;}
    catch(...){stop();return false;}
 }
 juce::String playKit(const LibertyDrumSampler& kit,const Groove& groove,double bpm){
    stop();error.clear();
    if(!deviceReady())return juce::String::fromUTF8("Sortie audio indisponible.");
    try{
        // Snapshot on UI thread: the original project kit is never read by
        // the worker while it may be edited or replaced.
        auto clone=kit.cloneForTrack(previewRate);
        worker.request(groove,bpm,std::move(clone));return {};
    }catch(...){stop();return juce::String::fromUTF8("Préparation du kit impossible.");}
 }
 void setGain(float value){gain=std::clamp(value,0.f,.35f);transport.setGain(gain);}
 double fraction()const{const auto length=transport.getLengthInSeconds();return length>0?std::clamp(transport.getCurrentPosition()/length,0.,1.):0.;}
 void stop(){
    worker.cancel();
    if(attached){
        if(transport.isPlaying())transport.stop();
        device.removeAudioCallback(&player);attached=false;
    }
    player.setSource(nullptr);transport.setSource(nullptr);source.reset();buffer.reset();
 }
 bool isPlaying(){
    try{
        if(auto result=worker.poll()){
            if(!result->audio){error=result->error.isNotEmpty()?result->error:juce::String::fromUTF8("Rendu impossible.");return false;}
            if(!deviceReady()||!startBuffer(std::move(result->audio))){
                stop();error=juce::String::fromUTF8("Sortie audio indisponible.");return false;
            }
        }
        if(!deviceReady()){stop();return false;}
        return worker.busy()||(attached&&transport.isPlaying());
    }catch(...){stop();error=juce::String::fromUTF8("Préécoute interrompue.");return false;}
 }
 bool isPreparing()const noexcept{return worker.busy();}
 juce::String takeError(){auto out=error;error.clear();return out;}
private:
 bool deviceReady()const{auto* d=device.getCurrentAudioDevice();return d&&d->isOpen()&&d->getActiveOutputChannels().countNumberOfSetBits()>0;}
 bool startBuffer(std::unique_ptr<juce::AudioBuffer<float>> pcm){
    buffer=std::move(pcm);
    // Keep PCM alive; avoid another full stereo copy on the UI thread.
    source=std::make_unique<juce::MemoryAudioSource>(*buffer,false,false);
    transport.setSource(source.get(),0,nullptr,previewRate);
    transport.setGain(gain);
    player.setSource(&transport);
    device.addAudioCallback(&player);attached=true;
    transport.start();
    if(!transport.isPlaying()){stop();return false;}
    return true;
 }
 PreviewWorker worker;
 float gain=.35f;
 juce::AudioDeviceManager& device;
 std::unique_ptr<juce::AudioBuffer<float>> buffer;
 std::unique_ptr<juce::MemoryAudioSource> source;
 juce::AudioTransportSource transport;
 juce::AudioSourcePlayer player;
 juce::String error;
 bool attached=false;
};
}
