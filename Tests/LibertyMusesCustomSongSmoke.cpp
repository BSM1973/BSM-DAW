#include "LibertyMusesCustomSong.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    int arrangements=0,mixes=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)for(int articulation=0;articulation<3;++articulation)for(int energy:{0,100})for(bool bridge:{false,true}){
        auto plan=defaultCustomSongSections(energy,bridge);
        plan.front().bars=2;plan[1].bars=8;plan.back().bars=2;
        const auto song=makeCustomSong(root,minor,family,articulation,plan);
        const auto repeat=makeCustomSong(root,minor,family,articulation,plan);
        assert(validCustomSong(song)&&validCustomSong(repeat)&&song.bars==(bridge?20:16));
        const auto scale=phraseScale(minor);
        for(size_t k=0;k<4;++k){
            const auto& notes=song.tracks[k];const auto& other=repeat.tracks[k];assert(notes.size()==other.size());
            for(size_t i=0;i<notes.size();++i){
                const auto& n=notes[i];const auto& m=other[i];
                assert(n.tick==m.tick&&n.pitch==m.pitch&&n.duration==m.duration&&n.velocity==m.velocity);
                assert(std::find(scale.begin(),scale.end(),(n.pitch-root+120)%12)!=scale.end());
                int end=0;for(const auto& section:plan){end+=section.bars*3840;if(n.tick<end)break;}
                assert(n.tick+n.duration<=end);
                if(k==3)assert(n.tick>=2*3840&&n.tick<(song.bars-2)*3840);
            }
        }
        SongMix mix;mix.enabled[1]=false;mix.gain[2]=50;
        const auto rendered=renderSongMixMidi(song,mix);
        assert(rendered[1].empty()&&rendered[0].size()==song.tracks[0].size()&&rendered[2].size()==song.tracks[2].size());
        for(size_t i=0;i<rendered[2].size();++i){
            const auto& n=rendered[2][i];const auto& m=song.tracks[2][i];
            assert(n.tick==m.tick&&n.pitch==m.pitch&&n.duration==m.duration&&n.velocity==std::max(1,(m.velocity+1)/2));
        }
        ++arrangements;++mixes;
    }
    auto plan=defaultCustomSongSections(65,true);
    for(auto& s:plan)s.bars=8;
    assert(customSongBars(plan)==40);
    assert(validCustomSong(makeCustomSong(11,true,2,2,plan)));
    plan[0].bars=3;assert(!customSongBars(plan));
    plan=defaultCustomSongSections(65,false);plan[1].role=SongRole::Chorus;assert(!customSongBars(plan));
    plan=defaultCustomSongSections(65,false);plan[1].energy=101;assert(!customSongBars(plan));
    plan=defaultCustomSongSections(65,false);plan[1].variant=-1;assert(!customSongBars(plan));
    assert(!validCustomSong(makeCustomSong(-1,false,0,0,plan)));
    const auto song=makeCustomSong(0,false,0,0,defaultCustomSongSections(65,false));
    assert(validCustomSong(song));
    SongMix mix;mix.gain.fill(0);assert(!validSongMix(mix));
    for(const auto& notes:renderSongMixMidi(song,mix))assert(notes.empty());
    mix.gain[0]=101;assert(!validSongMix(mix));
    std::cout<<"MUSES CUSTOM SONG: "<<arrangements<<" arrangements, "<<mixes<<" MIDI mix cases and invalid boundaries passed\n";
}
