#include "LibertyMusesSongStructure.h"
#include "LibertyMusesSongInsertion.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
static bool same(const SongSections& a,const SongSections& b){
    if(a.size()!=b.size())return false;
    for(size_t i=0;i<a.size();++i)if(a[i].role!=b[i].role||a[i].bars!=b[i].bars||a[i].variant!=b[i].variant||a[i].energy!=b[i].energy)return false;
    return true;
}
int main(){
    int cases=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)for(bool bridge:{false,true}){
        auto plan=defaultCustomSongSections(65,bridge);
        const auto initial=plan;
        assert(!removeSongSection(plan,0)&&!removeSongSection(plan,1)&&same(plan,initial));
        assert(!moveSongSection(plan,1,2)&&same(plan,initial));
        assert(!addSongSection(plan,1,{SongRole::Bridge,4,0,65})&&same(plan,initial));
        assert(addSongSection(plan,plan.size()-1,{SongRole::Verse,8,2,47}));
        assert(addSongSection(plan,plan.size()-1,{SongRole::Chorus,4,1,91}));
        const size_t verse=plan.size()-3;
        assert(moveSongSection(plan,verse,verse-1));
        assert(plan[verse-1].role==SongRole::Verse&&plan[verse-1].energy==47&&plan[verse-1].variant==2&&plan[verse-1].bars==8);
        const auto before=plan;
        assert(!moveSongSection(plan,verse-1,0)&&!addSongSection(plan,0,{SongRole::Verse,4,0,65})&&same(plan,before));
        const auto song=makeCustomSong(root,minor,family,0,plan);
        assert(validCustomSong(song)&&song.bars==customSongBars(plan));
        SongDestination dest;dest.laneCount=4;dest.melodic.fill(true);dest.locked.fill(false);
        const auto clips=prepareSongInsertion(song,SongMix{},dest,0,{});
        assert(clips.available&&clips.clips.size()==plan.size()*4-2);
        assert(removeSongSection(plan,verse-1)&&customSongBars(plan)>0);
        ++cases;
    }
    auto max=defaultCustomSongSections(65,true);for(auto& s:max)s.bars=8;
    const auto copy=max;assert(!addSongSection(max,2,{SongRole::Verse,2,0,65})&&same(max,copy));
    auto eight=defaultCustomSongSections(65,false);
    for(int i=0;i<4;++i)assert(addSongSection(eight,eight.size()-1,{SongRole::Chorus,2,0,65}));
    const auto full=eight;assert(!addSongSection(eight,2,{SongRole::Verse,2,0,65})&&same(eight,full));
    std::cout<<"MUSES STRUCTURE: "<<cases<<" edit, generation and insertion scenarios passed\n";
}
