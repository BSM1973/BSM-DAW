#pragma once
#include "LibertyMusesSong.h"
namespace liberty::muses {
// Candidate API: custom section plan is distinct from the existing 16/20-bar export.
enum class SongRole {Intro,Verse,Chorus,Bridge,Outro};
struct SongSection { SongRole role; int bars; int variant; int energy; };
using SongSections=std::vector<SongSection>;
inline int customSongBars(const SongSections& sections) noexcept{
    if(sections.size()<4||sections.size()>8)return 0;
    if(sections.front().role!=SongRole::Intro||sections.back().role!=SongRole::Outro)return 0;
    bool verse=false,chorus=false;int total=0;
    for(size_t i=0;i<sections.size();++i){
        const auto& s=sections[i];
        if(unsigned(s.role)>4||(s.bars!=2&&s.bars!=4&&s.bars!=8)||s.variant<0||s.variant>2||s.energy<0||s.energy>100)return 0;
        if((s.role==SongRole::Intro&&i!=0)||(s.role==SongRole::Outro&&i+1!=sections.size()))return 0;
        if(s.role==SongRole::Verse)verse=true;
        if(s.role==SongRole::Chorus){if(!verse)return 0;chorus=true;}
        if(s.role==SongRole::Bridge&&!chorus)return 0;
        total+=s.bars;
    }
    return verse&&chorus&&total<=40?total:0;
}
inline SongSections defaultCustomSongSections(int energy,bool bridge){
    energy=std::clamp(energy,0,100);
    SongSections s{{SongRole::Intro,4,0,std::max(0,energy-20)},{SongRole::Verse,4,1,energy},{SongRole::Chorus,4,2,std::min(100,energy+20)}};
    if(bridge)s.push_back({SongRole::Bridge,4,1,energy});
    s.push_back({SongRole::Outro,4,0,std::max(0,energy-15)});return s;
}
struct CustomSong {
    SongSections sections;
    std::array<std::vector<Note>,4> tracks;
    int bars=0;
};
inline bool validCustomSong(const CustomSong& song) noexcept {
    const int bars=customSongBars(song.sections);
    if(!bars||song.bars!=bars)return false;
    const int length=bars*3840;
    for(size_t k=0;k<song.tracks.size();++k){
        const auto& notes=song.tracks[k];
        if(notes.empty()||notes.size()>1600)return false;
        int previous=-1;std::array<int,128> ends{};
        for(const auto& n:notes){
            if(n.tick<previous||n.tick<0||n.tick>=length||n.duration<=0||n.duration>length-n.tick||n.pitch<0||n.pitch>127||n.velocity<1||n.velocity>127)return false;
            if(ends[size_t(n.pitch)]>n.tick)return false;
            ends[size_t(n.pitch)]=n.tick+n.duration;previous=n.tick;
        }
    }
    return true;
}
inline CustomSong makeCustomSong(int root,bool minor,int family,int articulation,const SongSections& sections){
    const int bars=customSongBars(sections);
    if(!bars||root<0||root>11||family<0||family>2||articulation<0||articulation>2)return {};
    CustomSong out;out.sections=sections;out.bars=bars;
    int offset=0;
    for(const auto& s:sections){
        const int chosenFamily=s.role==SongRole::Bridge?(family+1)%3:family;
        // A bank already contains every variant; reuse it for both blocks of an eight-bar section.
        const auto bank=makePhraseBank(root,minor,s.energy,chosenFamily,articulation,true,MusesStyle::Soul,true);
        if(!bank.available)return {};
        for(int block=0;block<s.bars;block+=4){
            const int count=std::min(4,s.bars-block),limit=count*3840;
            const int variant=block==0?s.variant:(s.variant+1)%3;
            std::array<Phrase,4> parts{{*bank.get(0,variant),*bank.get(1,variant),*bank.get(2,variant),{}}};
            parts[3]=makeMusesCounterpoint(parts[0],root,minor,chosenFamily,variant);
            for(size_t k=0;k<parts.size();++k){
                if(!validPhrase(parts[k]))return {};
                if(k==3&&(s.role==SongRole::Intro||s.role==SongRole::Outro))continue;
                for(auto n:parts[k].notes){
                    if(n.tick>=limit)continue;
                    if(k==0&&s.role==SongRole::Intro&&block==0&&n.tick<7680&&n.tick%3840>=1920)continue;
                    n.duration=std::min(n.duration,limit-n.tick);
                    if(s.role==SongRole::Outro&&block+count==s.bars&&n.tick>=limit-3840)n.velocity=std::max(1,n.velocity-18);
                    if(k==2&&block+count==s.bars&&s.role!=SongRole::Outro&&n.tick>=limit-960)n.duration=std::min(n.duration,std::max(1,limit-n.tick-60));
                    n.tick+=offset+block*3840;
                    out.tracks[k].push_back(n);
                }
            }
        }
        offset+=s.bars*3840;
    }
    return validCustomSong(out)?out:CustomSong{};
}
// Independent mix controls, with MIDI velocity rendering only (not real-time audio).
struct SongMix {std::array<bool,4> enabled{{true,true,true,true}};std::array<int,4> gain{{100,100,100,100}};};
inline bool validSongMix(const SongMix& mix) noexcept {
    bool audible=false;for(size_t i=0;i<4;++i){if(mix.gain[i]<0||mix.gain[i]>100)return false;audible|=mix.enabled[i]&&mix.gain[i]>0;}
    return audible;
}
inline std::array<std::vector<Note>,4> renderSongMixMidi(const CustomSong& song,const SongMix& mix){
    std::array<std::vector<Note>,4> result;
    if(!validCustomSong(song)||!validSongMix(mix))return result;
    for(size_t k=0;k<4;++k)if(mix.enabled[k]&&mix.gain[k]>0){
        result[k]=song.tracks[k];
        for(auto& n:result[k])n.velocity=std::clamp((n.velocity*mix.gain[k]+50)/100,1,127);
    }
    return result;
}
}
