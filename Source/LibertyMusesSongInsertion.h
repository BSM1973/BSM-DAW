#pragma once
#include "LibertyMusesCustomSong.h"
#include <limits>
namespace liberty::muses {
// Pure planning layer. Host must revalidate identity/transport and commit atomically.
struct SongClipPlan{
    int lane=0;
    std::int64_t start=0,length=0;
    SongRole role=SongRole::Intro;
    std::vector<Note> notes; // local PPQ 960 coordinates
};
struct SongOccupiedRange{int lane;std::int64_t start,length;};
struct SongDestination{int firstLane=0,laneCount=0;std::array<bool,4> melodic{{false,false,false,false}},locked{{true,true,true,true}};};
struct SongInsertionPlan{std::vector<SongClipPlan> clips;bool available=false;};
inline bool validSongRange(std::int64_t start,std::int64_t length) noexcept{
    return start>=0&&length>0&&start<=std::numeric_limits<std::int64_t>::max()-length;
}
inline bool songRangesOverlap(std::int64_t a,std::int64_t al,std::int64_t b,std::int64_t bl) noexcept{
    return validSongRange(a,al)&&validSongRange(b,bl)&&a<b+bl&&b<a+al;
}
inline SongInsertionPlan prepareSongInsertion(const CustomSong& song,const SongMix& mix,const SongDestination& dest,std::int64_t start,const std::vector<SongOccupiedRange>& occupied){
    if(!validCustomSong(song)||!validSongMix(mix)||dest.firstLane<0||dest.laneCount<4||dest.firstLane>dest.laneCount-4||
       !validSongRange(start,std::int64_t(song.bars)*3840)||occupied.size()>100000)return {};
    for(const auto& r:occupied)if(r.lane<0||r.lane>=dest.laneCount||!validSongRange(r.start,r.length))return {};
    const auto parts=renderSongMixMidi(song,mix);
    SongInsertionPlan out;
    for(size_t k=0;k<4;++k){
        if(!mix.enabled[k]||mix.gain[k]==0)continue;
        if(!dest.melodic[k]||dest.locked[k])return {};
        const int lane=dest.firstLane+int(k);
        int offset=0;
        for(const auto& section:song.sections){
            const int length=section.bars*3840;
            SongClipPlan clip{lane,start+offset,length,section.role,{}};
            for(auto n:parts[k]){
                if(n.tick<offset||n.tick>=offset+length)continue;
                if(n.duration>offset+length-n.tick)return {}; // reject cross-section notes; never silently truncate
                n.tick-=offset;clip.notes.push_back(n);
            }
            if(!clip.notes.empty()){
                for(const auto& r:occupied)if(r.lane==lane&&songRangesOverlap(clip.start,clip.length,r.start,r.length))return {};
                out.clips.push_back(std::move(clip));
            }
            offset+=length;
        }
    }
    out.available=!out.clips.empty();return out;
}
// Exact conversion of a plan to a host PPQ only when representable (no silent rounding).
inline bool scaleSongTick(std::int64_t tick,int ppq,std::int64_t& result) noexcept{
    if(tick<0||ppq<=0||ppq>15360||tick>std::numeric_limits<std::int64_t>::max()/ppq)return false;
    const auto numerator=tick*ppq;
    if(numerator%Phrase::ppq)return false;
    result=numerator/Phrase::ppq;return true;
}
}
