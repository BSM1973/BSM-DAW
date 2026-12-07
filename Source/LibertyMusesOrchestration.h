#pragma once
#include "LibertyMusesCustomSong.h"
#include <limits>
namespace liberty::muses {
// Candidate orchestration engine. Pure MIDI transformation, no plugin selection,
// track creation, project mutation, or inference about the user's instruments.
enum class OrchestrationProfile {Balanced,Pop,Soul,Cinematic};
struct OrchestrationRange {int low=0,high=127,center=60,accent=0;};
using OrchestrationRanges=std::array<OrchestrationRange,4>;
inline bool validOrchestrationRanges(const OrchestrationRanges& ranges) noexcept{
    for(const auto& r:ranges)
        if(r.low<0||r.high>127||r.high-r.low<11||r.center<r.low||r.center>r.high||r.accent<-24||r.accent>24)return false;
    return true;
}
inline OrchestrationRanges orchestrationRanges(OrchestrationProfile profile) noexcept{
    switch(profile){
        case OrchestrationProfile::Balanced:return {{{60,95,76,0},{48,83,60,-4},{24,59,40,0},{55,90,67,-5}}};
        case OrchestrationProfile::Pop:return {{{67,95,79,6},{48,83,64,-5},{24,59,36,3},{55,90,67,-9}}};
        case OrchestrationProfile::Soul:return {{{60,95,72,2},{48,83,60,2},{28,63,43,4},{55,90,67,-3}}};
        case OrchestrationProfile::Cinematic:return {{{60,100,84,5},{43,83,59,-2},{24,59,31,2},{60,95,76,-4}}};
    }
    return {{{-1,0,0,0},{},{},{}}};
}
struct OrchestrationResult{
    CustomSong song;
    bool available=false;
    size_t octaveChanges=0;
    size_t counterpointUnisons=0;
};
// Earlier tracks have already been assigned. Per-pitch intervals avoid a
// quadratic scan across unrelated notes when scoring the counterpoint.
using OrchestrationIntervals=std::array<std::vector<std::pair<int,int>>,128>;
inline bool orchestraUnison(const OrchestrationIntervals& intervals,int pitch,int begin,int end){
    const auto& v=intervals[size_t(pitch)];
    const auto it=std::lower_bound(v.begin(),v.end(),begin,[](const auto& range,int t){return range.second<=t;});
    return it!=v.end()&&it->first<end;
}
inline OrchestrationResult orchestrateCustomSong(const CustomSong& source,const OrchestrationRanges& ranges){
    if(!validCustomSong(source)||!validOrchestrationRanges(ranges))return {};
    OrchestrationResult result;result.song.sections=source.sections;result.song.bars=source.bars;
    OrchestrationIntervals melody;
    for(size_t k=0;k<4;++k){
        const auto& range=ranges[k];auto& dest=result.song.tracks[k];dest.reserve(source.tracks[k].size());
        std::array<int,128> ends{};
        int previous=-1,previousTick=-1,sectionEnd=source.sections.front().bars*3840;size_t section=0;
        for(auto n:source.tracks[k]){
            while(n.tick>=sectionEnd&&section+1<source.sections.size()){++section;sectionEnd+=source.sections[section].bars*3840;}
            if(n.duration>sectionEnd-n.tick)return {}; // never change a note duration or section boundary
            const int original=n.pitch,end=n.tick+n.duration;int chosen=-1,best=std::numeric_limits<int>::max();
            for(int p=original%12;p<=range.high;p+=12){
                if(p<range.low||ends[size_t(p)]>n.tick)continue;
                int score=2*std::abs(p-range.center)+std::abs(p-original);
                if(k!=1&&previous>=0&&n.tick!=previousTick)score+=2*std::abs(p-previous);
                if(k==3&&orchestraUnison(melody,p,n.tick,end))score+=96;
                if(score<best){best=score;chosen=p;}
            }
            if(chosen<0)return {}; // no dropping notes or altering pitch classes
            result.octaveChanges+=chosen!=original;
            if(k==3)result.counterpointUnisons+=orchestraUnison(melody,chosen,n.tick,end);
            n.pitch=chosen;ends[size_t(chosen)]=end;previous=chosen;previousTick=n.tick;
            const auto role=source.sections[section].role;
            const int sectionAccent=role==SongRole::Chorus?4:role==SongRole::Intro?-4:role==SongRole::Outro?-6:0;
            n.velocity=std::clamp(n.velocity+range.accent+sectionAccent,1,127);
            dest.push_back(n);
            if(k==0)melody[size_t(chosen)].emplace_back(n.tick,end);
        }
    }
    if(!validCustomSong(result.song))return {};
    result.available=true;return result;
}
inline OrchestrationResult orchestrateCustomSong(const CustomSong& source,OrchestrationProfile profile){
    return orchestrateCustomSong(source,orchestrationRanges(profile));
}
// UI choices intentionally reserve zero for the bit-for-bit original score.
enum class SongOrchestrationChoice {Original,Balanced,Pop,Soul,Cinematic};
inline bool validSongOrchestrationChoice(SongOrchestrationChoice choice) noexcept{
    return unsigned(choice)<=unsigned(SongOrchestrationChoice::Cinematic);
}
inline CustomSong applySongOrchestration(CustomSong source,SongOrchestrationChoice choice){
    if(!validCustomSong(source)||!validSongOrchestrationChoice(choice))return {};
    if(choice==SongOrchestrationChoice::Original)return source;
    auto result=orchestrateCustomSong(source,OrchestrationProfile(int(choice)-1));
    return result.available?std::move(result.song):CustomSong{};
}
}
