#include "LibertyMusesProjectAwareness.h"
#include "LibertyMusesSongInsertion.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
struct TestNote{std::int64_t startTick,lengthTicks;int pitch,velocity,probability,channel;bool muted;};
int main(){
    ProjectTrackFacts t;t.instrument=true;t.lane=1;t.sound=ProjectTrackSound::Plugin;
    const std::vector<TestNote> notes{{0,240,48,100,100,1,false},{240,240,60,90,100,1,false},
        {480,240,36,100,100,10,false},{720,240,70,100,100,1,true}};
    assert(accumulateMusesProjectClip(t,notes,960,12));
    assert(t.clips==1&&t.notes==3&&t.melodicNotes==2&&t.percussionNotes==1&&t.lowPitch==60&&t.highPitch==72&&t.density()==3.);
    auto bad=notes;bad[0].lengthTicks=961;
    assert(!accumulateMusesProjectClip(t,bad,960,0)&&t.limited&&t.clips==1&&t.notes==3);
    ProjectTrackFacts drum;drum.sound=ProjectTrackSound::DrumKit;
    assert(accumulateMusesProjectClip(drum,notes,960,0)&&drum.melodicNotes==0&&drum.percussionNotes==3);
    size_t cases=0,checkedNotes=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family){
        const auto song=makeCustomSong(root,minor,family,0,defaultCustomSongSections(65,true));
        assert(validCustomSong(song));
        ProjectFacts p;p.available=true;p.inventoryAvailable=true;p.instruments=6;
        for(int i=0;i<6;++i){
            ProjectTrackFacts track;track.instrument=true;track.lane=i;
            track.sound=i==0?ProjectTrackSound::DrumKit:ProjectTrackSound::Plugin;
            if(i>=1&&i<=4){
                const auto range=songPartRegister(song.tracks[size_t(i-1)]);
                const int shift=range.high<=103?24:-12;
                std::vector<TestNote> fixture{{0,480,range.low+shift,90,100,1,false},{480,480,range.high+shift,90,100,1,false}};
                assert(accumulateMusesProjectClip(track,fixture,960,0));
            }
            p.tracks.push_back(track);
        }
        ProjectTrackFacts other;other.lane=0;other.melodicNotes=1;other.notes=1;other.clips=1;other.clipTicks=960;other.lowPitch=0;other.highPitch=127;p.tracks.push_back(other);
        const auto proposal=adaptSongToProject(song,p,1);
        assert(proposal.available&&proposal.loadedPlugins==4&&proposal.observedRegisters==4&&proposal.overlappingRegisters>=4);
        for(size_t k=0;k<4;++k){
            assert(proposal.song.tracks[k].size()==song.tracks[k].size()&&proposal.destinationDensity[k]==2.);
            for(size_t i=0;i<song.tracks[k].size();++i){
                const auto& a=song.tracks[k][i];const auto& b=proposal.song.tracks[k][i];
                assert(a.tick==b.tick&&a.duration==b.duration&&a.velocity==b.velocity&&b.pitch==a.pitch+proposal.octaveShift[k]&&a.pitch%12==b.pitch%12);
                ++checkedNotes;
            }
        }
        SongDestination dest;dest.firstLane=1;dest.laneCount=6;dest.melodic.fill(true);dest.locked.fill(false);
        assert(prepareSongInsertion(proposal.song,SongMix{},dest,0,{}).available);
        assert(!adaptSongToProject(song,p,0).available);
        const auto suggested=suggestProjectSongDestination(song,p);assert(suggested.available&&suggested.firstLane>=1);
        int selected=-2;
        const auto unchanged=applyContextualSong(song,p,false,&selected);assert(validCustomSong(unchanged)&&selected==-1);
        const auto contextual=applyContextualSong(song,p,true,&selected);assert(validCustomSong(contextual)&&selected==suggested.firstLane);
        int overlaps=0;for(int n:suggested.overlaps)overlaps+=n;assert(overlaps==suggested.overlappingRegisters);
        for(size_t k=0;k<4;++k){
            assert(suggested.proposed[k].available&&contextual.tracks[k].size()==song.tracks[k].size());
            for(size_t i=0;i<song.tracks[k].size();++i){
                assert(sameCollaborationNote(unchanged.tracks[k][i],song.tracks[k][i]));
                assert(sameCollaborationNote(contextual.tracks[k][i],suggested.song.tracks[k][i]));
            }
        }
        p.tracks[2].locked=true;assert(!adaptSongToProject(song,p,1).available);
        p.tracks[2].locked=false;p.tracks[2].percussionNotes=1;--p.tracks[2].melodicNotes;
        assert(!adaptSongToProject(song,p,1).available);
        p.inventoryAvailable=false;assert(!suggestProjectSongDestination(song,p).available);
        assert(!validCustomSong(applyContextualSong(song,p,true,&selected))&&selected==-1);
        assert(validCustomSong(applyContextualSong(song,p,false)));
        ++cases;
    }
    std::cout<<"MUSES PROJECT AWARENESS: "<<cases<<" contextual songs, "<<checkedNotes<<" notes, register fit, density, exclusions and insertion passed\n";
}
