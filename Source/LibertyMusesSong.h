#pragma once
#include "LibertyMusesPhraseBank.h"
namespace liberty::muses {
// Separate song representation: never reinterpret a four-bar Phrase as a long clip.
struct MusesSong{
    int bars=0;
    std::array<std::vector<Note>,4> tracks{};
    bool available=false;
};
inline bool validMusesSong(const MusesSong& song){
    if(!song.available||(song.bars!=16&&song.bars!=20))return false;
    const int length=song.bars*3840;
    for(const auto& track:song.tracks){
        if(track.empty()||track.size()>640)return false;
        int previous=-1;std::array<int,128> ends{};
        for(const auto& n:track){
            if(n.tick<previous||n.tick<0||n.tick>=length||n.duration<=0||n.duration>length-n.tick||
               n.pitch<0||n.pitch>127||n.velocity<1||n.velocity>127)return false;
            if(ends[size_t(n.pitch)]>n.tick)return false;
            ends[size_t(n.pitch)]=n.tick+n.duration;previous=n.tick;
        }
    }
    return true;
}
inline MusesSong makeMusesSong(int root,bool minor,int energy,int family,int articulation,bool bridge){
    if(root<0||root>11||family<0||family>2||articulation<0||articulation>2)return {};
    MusesSong song;song.bars=bridge?20:16;
    const auto plan=makeMusesSongPlan(energy);
    for(int section=0;section<song.bars/4;++section){
        const bool isBridge=bridge&&section==3;
        const auto p=plan[size_t(bridge&&section==4?3:std::min(section,3))];
        const int sectionFamily=isBridge?(family+1)%3:family;
        const int variant=isBridge?1:p.variant;
        const int level=isBridge?std::clamp(energy,0,100):p.energy;
        const auto bank=makePhraseBank(root,minor,level,sectionFamily,articulation,true,MusesStyle::Soul,true);
        if(!bank.available)return {};
        std::array<Phrase,4> parts{{*bank.get(0,variant),*bank.get(1,variant),*bank.get(2,variant),{}}};
        parts[3]=makeMusesCounterpoint(parts[0],root,minor,sectionFamily,variant);
        for(size_t k=0;k<parts.size();++k){
            if(!validPhrase(parts[k]))return {};
            // Intro and outro have no answer voice; chorus and bridge are fuller.
            if(k==3&&(section==0||section==song.bars/4-1))continue;
            for(auto n:parts[k].notes){
                const int bar=n.tick/3840;
                // Thin the intro melody and taper the final measure. No event crosses a section.
                if(k==0&&section==0&&bar<2&&n.tick%3840>=1920)continue;
                if(section==song.bars/4-1&&bar==3)n.velocity=std::max(1,n.velocity-18);
                if(k==2&&bar==3&&section<song.bars/4-1&&n.tick%3840>=2880)
                    n.duration=std::min(n.duration,3840-n.tick%3840-60);
                if(n.duration<=0)return {};
                n.tick+=section*Phrase::length;
                song.tracks[k].push_back(n);
            }
        }
    }
    song.available=true;return validMusesSong(song)?song:MusesSong{};
}
}
