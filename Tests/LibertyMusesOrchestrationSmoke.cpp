#include "LibertyMusesOrchestration.h"
#include "LibertyMusesSongInsertion.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    size_t cases=0,notes=0,changes=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)for(int articulation=0;articulation<3;++articulation)for(bool bridge:{false,true}){
        auto sections=defaultCustomSongSections(65,bridge);sections.front().bars=2;sections[1].bars=8;sections.back().bars=2;
        const auto source=makeCustomSong(root,minor,family,articulation,sections);
        assert(validCustomSong(source));
        for(auto profile:{OrchestrationProfile::Balanced,OrchestrationProfile::Pop,OrchestrationProfile::Soul,OrchestrationProfile::Cinematic}){
            const auto ranges=orchestrationRanges(profile);assert(validOrchestrationRanges(ranges));
            const auto a=orchestrateCustomSong(source,profile),b=orchestrateCustomSong(source,ranges);
            assert(a.available&&b.available&&validCustomSong(a.song)&&a.song.bars==source.bars&&a.song.sections.size()==sections.size());
            assert(a.octaveChanges==b.octaveChanges&&a.counterpointUnisons==b.counterpointUnisons);
            for(size_t k=0;k<4;++k){
                assert(a.song.tracks[k].size()==source.tracks[k].size());
                for(size_t i=0;i<source.tracks[k].size();++i){
                    const auto& n=source.tracks[k][i];const auto& x=a.song.tracks[k][i];const auto& y=b.song.tracks[k][i];
                    assert(x.tick==n.tick&&x.duration==n.duration&&x.pitch%12==n.pitch%12);
                    assert(x.pitch>=ranges[k].low&&x.pitch<=ranges[k].high&&x.velocity>=1&&x.velocity<=127);
                    assert(x.tick==y.tick&&x.duration==y.duration&&x.pitch==y.pitch&&x.velocity==y.velocity);
                    ++notes;
                }
            }
            SongDestination dest;dest.laneCount=4;dest.melodic.fill(true);dest.locked.fill(false);
            const auto plan=prepareSongInsertion(a.song,SongMix{},dest,0,{});
            assert(plan.available&&plan.clips.size()==sections.size()*4-2);
            changes+=a.octaveChanges;++cases;
        }
    }
    auto longSections=defaultCustomSongSections(65,true);for(auto& s:longSections)s.bars=8;
    const auto longSong=makeCustomSong(0,false,0,0,longSections);
    for(auto profile:{OrchestrationProfile::Balanced,OrchestrationProfile::Pop,OrchestrationProfile::Soul,OrchestrationProfile::Cinematic})
        assert(orchestrateCustomSong(longSong,profile).available);
    auto invalid=orchestrationRanges(OrchestrationProfile::Balanced);invalid[0].center=128;
    assert(!orchestrateCustomSong(longSong,invalid).available);
    assert(!orchestrateCustomSong(longSong,OrchestrationProfile(99)).available);
    assert(!orchestrateCustomSong(CustomSong{},OrchestrationProfile::Balanced).available);
    const auto original=applySongOrchestration(longSong,SongOrchestrationChoice::Original);
    assert(validCustomSong(original)&&original.bars==longSong.bars);
    for(size_t k=0;k<4;++k){
        assert(original.tracks[k].size()==longSong.tracks[k].size());
        for(size_t i=0;i<original.tracks[k].size();++i){
            const auto& a=original.tracks[k][i];const auto& b=longSong.tracks[k][i];
            assert(a.tick==b.tick&&a.pitch==b.pitch&&a.duration==b.duration&&a.velocity==b.velocity);
        }
    }
    for(int id=1;id<=4;++id){
        const auto chosen=applySongOrchestration(longSong,SongOrchestrationChoice(id));
        const auto expected=orchestrateCustomSong(longSong,OrchestrationProfile(id-1));
        assert(validCustomSong(chosen)&&expected.available);
        for(size_t k=0;k<4;++k){
            assert(chosen.tracks[k].size()==expected.song.tracks[k].size());
            for(size_t i=0;i<chosen.tracks[k].size();++i){
                const auto& a=chosen.tracks[k][i];const auto& b=expected.song.tracks[k][i];
                assert(a.tick==b.tick&&a.pitch==b.pitch&&a.duration==b.duration&&a.velocity==b.velocity);
            }
        }
    }
    assert(!validCustomSong(applySongOrchestration(longSong,SongOrchestrationChoice(99))));
    assert(changes>0);
    std::cout<<"MUSES ORCHESTRATION: "<<cases<<" deterministic profiles, "<<notes<<" notes, "<<changes<<" octave changes; pitch class, timing, duration, register and insertion fidelity passed\n";
}
