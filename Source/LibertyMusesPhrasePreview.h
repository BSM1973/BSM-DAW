#pragma once
#include "LibertyMusesPhraseRender.h"
#include "LibertyMusesSpecialists.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <future>
#include <chrono>
namespace liberty::muses {
class PhrasePreview final{
public:
    explicit PhrasePreview(juce::AudioDeviceManager& d):device(d){}
    ~PhrasePreview(){stop();if(job.valid())job.wait();}
    bool play(Phrase phrase,double bpm){return playEnsemble({std::move(phrase),Phrase{},Phrase{}},1,bpm);}
    bool playEnsemble(std::array<Phrase,3> parts,unsigned mask,double bpm,std::array<float,3> levels={{1.f,1.f,1.f}}){
        stop();
        if(!ready()||!validPhrasePreviewMix(mask,levels)||!std::isfinite(bpm)||bpm<20.||bpm>400.)return false;
        for(size_t i=0;i<parts.size();++i)if((mask&(1u<<i))&&!validPhrase(parts[i]))return false;
        if(job.valid()){
            if(job.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
            try{(void)job.get();}catch(...){}
        }
        try{
            flag=std::make_shared<std::atomic<bool>>(false);
            jobRate=44100;
            job=std::async(std::launch::async,[parts=std::move(parts),mask,bpm,levels,c=flag]{return renderPhraseEnsemble(parts,mask,bpm,*c,levels);});
            pending=true;return true;
        }catch(...){stop();return false;}
    }
    bool playPatch(int profile,int brightness){
        stop();
        if(!ready()||profile<0||profile>=int(nexusPatches.size())||brightness<0||brightness>100)return false;
        if(job.valid()){
            if(job.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
            try{(void)job.get();}catch(...){}
        }
        try {
            flag=std::make_shared<std::atomic<bool>>(false);jobRate=44100;
            job=std::async(std::launch::async,[profile,brightness,c=flag]{return renderNexusPatch(profile,brightness,*c);});
            pending=true;return true;
        }catch(...){stop();return false;}
    }
    bool playSong(CustomSong song,SongMix mix,double bpm){
        stop();
        const int rate=songPlaybackRate(song.bars,bpm);
        if(!ready()||!validCustomSong(song)||!validSongMix(mix)||!rate)return false;
        if(job.valid()){
            if(job.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
            try{(void)job.get();}catch(...){}
        }
        try{
            flag=std::make_shared<std::atomic<bool>>(false);
            jobRate=rate;
            job=std::async(std::launch::async,[song=std::move(song),mix,bpm,rate,c=flag]{return renderCustomSongPreview(song,mix,bpm,*c,rate);});
            pending=true;return true;
        }catch(...){stop();return false;}
    }
    bool poll(){
        try{
            if(job.valid()&&job.wait_for(std::chrono::seconds(0))==std::future_status::ready){
                auto pcm=job.get();const bool accept=pending&&flag&&!flag->load();pending=false;
                if(accept&&pcm&&ready()){
                    buffer=std::move(pcm);source=std::make_unique<juce::MemoryAudioSource>(*buffer,false,false);
                    transport.setSource(source.get(),0,nullptr,double(jobRate));transport.setGain(.35f);
                    player.setSource(&transport);device.addAudioCallback(&player);attached=true;transport.start();
                }
            }
            if(!ready()||(attached&&!transport.isPlaying()))stop();
            return pending||attached;
        }catch(...){stop();return false;}
    }
    void stop(){
        pending=false;if(flag)flag->store(true);
        if(attached){if(transport.isPlaying())transport.stop();device.removeAudioCallback(&player);attached=false;}
        player.setSource(nullptr);transport.setSource(nullptr);source.reset();buffer.reset();
    }
private:
    bool ready()const{auto* d=device.getCurrentAudioDevice();return d&&d->isOpen()&&d->getActiveOutputChannels().countNumberOfSetBits()>0;}
    juce::AudioDeviceManager& device;juce::AudioTransportSource transport;juce::AudioSourcePlayer player;
    std::unique_ptr<juce::AudioBuffer<float>> buffer;std::unique_ptr<juce::MemoryAudioSource> source;
    std::shared_ptr<std::atomic<bool>> flag;std::future<std::unique_ptr<juce::AudioBuffer<float>>> job;
    int jobRate=44100;
    bool pending=false,attached=false;
};
}
