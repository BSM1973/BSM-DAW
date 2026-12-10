#include "LibertyMusesCollaboration.h"
#include "LibertyMusesSongInsertion.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    size_t cases=0,notes=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true}){
        auto sections=defaultCustomSongSections(65,minor);
        sections[1].bars=8;
        const auto source=makeCustomSong(root,minor,root%3,root%3,sections);
        assert(validCustomSong(source));
        for(int style=0;style<4;++style)for(int profile=0;profile<5;++profile)for(int strength:{0,50,100}){
            const SongCollaborationOptions o{SongOrchestrationChoice(profile),{CollaborationStyle(style),strength,strength,42}};
            assert(validSongCollaborationOptions(o));
            const auto actual=applySongCollaboration(source,root,minor,o);
            auto stage=source;
            if(strength){
                const auto c=collaborateCustomSong(source,{root,minor,CollaborationStyle(style),strength,strength,42});
                assert(c.available);stage=c.song;
            }
            const auto expected=applySongOrchestration(stage,o.orchestration);
            assert(validCustomSong(actual)&&validCustomSong(expected)&&actual.bars==source.bars&&sameCollaborationSections(source.sections,actual.sections));
            for(size_t k=0;k<4;++k){
                assert(actual.tracks[k].size()==expected.tracks[k].size()&&actual.tracks[k].size()==source.tracks[k].size());
                for(size_t i=0;i<actual.tracks[k].size();++i){
                    assert(sameCollaborationNote(actual.tracks[k][i],expected.tracks[k][i]));
                    if(strength==0&&profile==0)assert(sameCollaborationNote(actual.tracks[k][i],source.tracks[k][i]));
                    ++notes;
                }
            }
            SongDestination dest;dest.laneCount=4;dest.melodic.fill(true);dest.locked.fill(false);
            assert(prepareSongInsertion(actual,SongMix{},dest,0,{}).available);
            ++cases;
        }
    }
    auto s=makeCustomSong(0,false,0,0,defaultCustomSongSections(65,true));
    assert(!validCustomSong(applySongCollaboration(s,0,false,{SongOrchestrationChoice::Original,{CollaborationStyle::Soul,101,0,42}})));
    assert(!validCustomSong(applySongCollaboration(s,12,false,{})));
    std::cout<<"MUSES COLLABORATION PIPELINE: "<<cases<<" composed profiles, "<<notes<<" notes, original identity and insertion passed\n";
}
