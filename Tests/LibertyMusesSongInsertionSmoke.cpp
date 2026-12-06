#include "LibertyMusesSongInsertion.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    SongDestination dest;dest.firstLane=2;dest.laneCount=6;dest.melodic.fill(true);dest.locked.fill(false);
    int cases=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(bool bridge:{false,true})for(int family=0;family<3;++family){
        auto sections=defaultCustomSongSections(65,bridge);sections.front().bars=2;sections[1].bars=8;sections.back().bars=2;
        const auto song=makeCustomSong(root,minor,family,0,sections);
        assert(validCustomSong(song));SongMix mix;
        const std::int64_t start=7680;
        const auto plan=prepareSongInsertion(song,mix,dest,start,{});
        assert(plan.available&&plan.clips.size()==sections.size()*4-2);
        const auto parts=renderSongMixMidi(song,mix);
        std::array<size_t,4> counts{};
        for(const auto& clip:plan.clips){
            assert(clip.lane>=2&&clip.lane<=5&&clip.start>=start&&clip.start+clip.length<=start+song.bars*3840);
            const auto k=size_t(clip.lane-2);
            for(const auto& n:clip.notes){
                assert(n.tick>=0&&n.tick+n.duration<=clip.length);
                assert(std::any_of(parts[k].begin(),parts[k].end(),[&](const auto& m){return m.tick==n.tick+clip.start-start&&m.pitch==n.pitch&&m.duration==n.duration&&m.velocity==n.velocity;}));
                ++counts[k];
            }
        }
        for(size_t k=0;k<4;++k)assert(counts[k]==parts[k].size());
        assert(prepareSongInsertion(song,mix,dest,start,{{2,0,start},{2,start+song.bars*3840,960}}).available);
        assert(!prepareSongInsertion(song,mix,dest,start,{{2,start+1,960}}).available);
        auto locked=dest;locked.locked[3]=true;assert(!prepareSongInsertion(song,mix,locked,start,{}).available);
        auto drums=dest;drums.melodic[1]=false;assert(!prepareSongInsertion(song,mix,drums,start,{}).available);
        mix.enabled[3]=false;assert(prepareSongInsertion(song,mix,locked,start,{}).available);
        ++cases;
    }
    const auto song=makeCustomSong(0,false,0,0,defaultCustomSongSections(65,false));
    assert(!prepareSongInsertion(song,SongMix{},dest,-1,{}).available);
    assert(!prepareSongInsertion(song,SongMix{},dest,std::numeric_limits<std::int64_t>::max(),{}).available);
    assert(!prepareSongInsertion(song,SongMix{},dest,0,{{2,0,0}}).available);
    auto shortDest=dest;shortDest.laneCount=5;assert(!prepareSongInsertion(song,SongMix{},shortDest,0,{}).available);
    SongMix mute;mute.enabled.fill(false);assert(!prepareSongInsertion(song,mute,dest,0,{}).available);
    std::int64_t tick=0;assert(scaleSongTick(960,480,tick)&&tick==480);
    assert(!scaleSongTick(1,480,tick)&&!scaleSongTick(-1,960,tick)&&!scaleSongTick(960,0,tick));
    std::cout<<"MUSES SONG INSERTION: "<<cases<<" plans, exact note inventory, collision, mute, locks and PPQ passed\n";
}
