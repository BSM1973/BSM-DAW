#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "LibertyMusesPreviewRender.h"
#include "LibertyMusesNativeKitRender.h"
#include <memory>
namespace liberty::muses {
// Uses the DAW's existing device manager, as the browser preview does.
// All lifecycle calls are on the message thread; memory is owned by MemoryAudioSource.
class PreviewPlayer final {
public:
 explicit PreviewPlayer(juce::AudioDeviceManager& d):device(d){}
 ~PreviewPlayer(){stop();}
 bool play(const Groove& groove,double bpm){
    stop();
    auto* current=device.getCurrentAudioDevice();
    if(!current||!current->isOpen()||current->getActiveOutputChannels().countNumberOfSetBits()==0)return false;
    try{
        const auto pcm=renderPulsePreview(groove,bpm);
        juce::AudioBuffer<float> buffer(2,static_cast<int>(pcm.size()));
        for(int channel=0;channel<2;++channel)buffer.copyFrom(channel,0,pcm.data(),static_cast<int>(pcm.size()));
        return startBuffer(buffer);
    }catch(...){stop();return false;}
 }
 juce::String playKit(const LibertyDrumSampler& kit,const Groove& groove,double bpm){
    stop();
    auto* current=device.getCurrentAudioDevice();
    if(!current||!current->isOpen()||current->getActiveOutputChannels().countNumberOfSetBits()==0)
        return juce::String::fromUTF8("Sortie audio indisponible.");
    try{
        auto buffer=renderProjectKitPreview(kit,groove,bpm);
        if(startBuffer(buffer))return {};
        stop();return juce::String::fromUTF8("Lecture impossible.");
    }catch(const std::exception& e){stop();return juce::String::fromUTF8(e.what());}
    catch(...){stop();return juce::String::fromUTF8("Rendu du kit impossible.");}
 }
 void setGain(float value){gain=std::clamp(value,0.f,.35f);transport.setGain(gain);}
 double fraction()const{const auto length=transport.getLengthInSeconds();return length>0?std::clamp(transport.getCurrentPosition()/length,0.,1.):0.;}
 void stop(){
    if(attached){
        if(transport.isPlaying())transport.stop();
        device.removeAudioCallback(&player);attached=false;
    }
    player.setSource(nullptr);transport.setSource(nullptr);source.reset();
 }
 bool isPlaying()const {auto* d=device.getCurrentAudioDevice();return attached&&d&&d->isOpen()&&transport.isPlaying();}
private:
 bool startBuffer(juce::AudioBuffer<float>& buffer){
    source=std::make_unique<juce::MemoryAudioSource>(buffer,true,false);
    transport.setSource(source.get(),0,nullptr,previewRate);
    transport.setGain(gain);
    player.setSource(&transport);
    device.addAudioCallback(&player);
    attached=true;
    transport.start();
    if(!transport.isPlaying()){stop();return false;}
    return true;
 }
 float gain=.35f;
 juce::AudioDeviceManager& device;
 std::unique_ptr<juce::MemoryAudioSource> source;
 juce::AudioTransportSource transport;
 juce::AudioSourcePlayer player;
 bool attached=false;
};
}
