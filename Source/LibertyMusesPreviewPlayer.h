#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "LibertyMusesPreviewRender.h"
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
        source=std::make_unique<juce::MemoryAudioSource>(buffer,true,false);
        transport.setSource(source.get(),0,nullptr,previewRate);
        transport.setGain(.35f);
        player.setSource(&transport);
        device.addAudioCallback(&player);
        attached=true;
        transport.start();
        return transport.isPlaying();
    }catch(...){stop();return false;}
 }
 void stop(){
    if(attached){
        if(transport.isPlaying())transport.stop();
        device.removeAudioCallback(&player);attached=false;
    }
    player.setSource(nullptr);transport.setSource(nullptr);source.reset();
 }
 bool isPlaying()const {auto* d=device.getCurrentAudioDevice();return attached&&d&&d->isOpen()&&transport.isPlaying();}
private:
 juce::AudioDeviceManager& device;
 std::unique_ptr<juce::MemoryAudioSource> source;
 juce::AudioTransportSource transport;
 juce::AudioSourcePlayer player;
 bool attached=false;
};
}
