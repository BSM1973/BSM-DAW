#include "LibertyMusesCollaboration.h"
#include "LibertyMusesSongInsertion.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    size_t cases=0,notes=0,rhythm=0,melody=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)for(bool bridge:{false,true}){
        auto sections=defaultCustomSongSections(65,bridge);sections[1].bars=8;sections.front().bars=2;sections.back().bars=2;
        const auto source=makeCustomSong(root,minor,family,0,sections);
        assert(validCustomSong(source));
        for(auto style:{CollaborationStyle::Balanced,CollaborationStyle::Pop,CollaborationStyle::Soul,CollaborationStyle::Cinematic})
        for(int strength:{0,50,100}){
            const CollaborationSettings settings{root,minor,style,strength,strength,42};
            const auto a=collaborateCustomSong(source,settings),b=collaborateCustomSong(source,settings);
            assert(a.available&&b.available&&coherentCollaboration(source,a.song,settings));
            assert(a.rhythmicChanges==b.rhythmicChanges&&a.melodicChanges==b.melodicChanges);
            size_t actualR=0,actualM=0;
            for(size_t k=0;k<4;++k){
                assert(a.instruments[k].part==k&&a.instruments[k].muse==Muse::Nexus);
                for(size_t i=0;i<source.tracks[k].size();++i){
                    const auto& n=source.tracks[k][i];const auto& x=a.song.tracks[k][i];const auto& y=b.song.tracks[k][i];
                    assert(sameCollaborationNote(x,y));
                    if(strength==0)assert(sameCollaborationNote(n,x));
                    actualR+=n.tick!=x.tick;actualM+=n.pitch!=x.pitch;++notes;
                }
            }
            assert(actualR==a.rhythmicChanges&&actualM==a.melodicChanges);
            SongDestination dest;dest.laneCount=4;dest.melodic.fill(true);dest.locked.fill(false);
            const auto plan=prepareSongInsertion(a.song,SongMix{},dest,0,{});
            assert(plan.available&&plan.clips.size()==sections.size()*4-2);
            rhythm+=actualR;melody+=actualM;++cases;
        }
    }
    auto sections=defaultCustomSongSections(65,true);for(auto& section:sections)section.bars=8;
    const auto song=makeCustomSong(0,false,0,0,sections);
    const auto a=collaborateCustomSong(song,{0,false,CollaborationStyle::Soul,100,100,7});
    assert(a.available&&a.song.bars==40);
    auto broken=a.song;broken.tracks[1][0].velocity=broken.tracks[1][0].velocity==127?126:broken.tracks[1][0].velocity+1;
    assert(!coherentCollaboration(song,broken,{0,false,CollaborationStyle::Soul,100,100,7}));
    assert(!collaborateCustomSong(song,{12,false,CollaborationStyle::Soul,100,100,7}).available);
    assert(!collaborateCustomSong(song,{0,false,CollaborationStyle(99),100,100,7}).available);
    assert(!collaborateCustomSong(song,{0,false,CollaborationStyle::Soul,-1,100,7}).available);
    assert(!collaborateCustomSong(CustomSong{},{}).available);
    assert(rhythm>0&&melody>0);
    std::cout<<"MUSES COLLABORATION: "<<cases<<" deterministic scenarios, "<<notes<<" notes, "<<rhythm<<" rhythm changes, "<<melody<<" melody changes; anchors, harmony, duration and insertion passed\n";
}
