#pragma once
#include "LibertyMusesProjectFacts.h"
#include "LibertyMusesCollaboration.h"
namespace liberty::muses {
struct ProjectRegister{int low=0,high=0;bool available=false;};
inline ProjectRegister songPartRegister(const std::vector<Note>& notes) noexcept{
    if(notes.empty())return {};
    ProjectRegister r{127,0,true};
    for(const auto& n:notes){if(n.pitch<0||n.pitch>127)return {};r.low=std::min(r.low,n.pitch);r.high=std::max(r.high,n.pitch);}
    return r;
}
inline int registerOverlap(ProjectRegister a,ProjectRegister b) noexcept{
    return a.available&&b.available?std::max(0,std::min(a.high,b.high)-std::max(a.low,b.low)+1):0;
}
inline ProjectRegister trackRegister(const ProjectTrackFacts& t)noexcept{
    return validProjectTrackFacts(t)&&t.melodicNotes&&!t.limited?ProjectRegister{t.lowPitch,t.highPitch,true}:ProjectRegister{};
}
inline const ProjectTrackFacts* contextualTrack(const ProjectFacts& p,int lane) noexcept{
    if(!p.available||!p.inventoryAvailable||p.tracks.size()>maxMusesProjectTracks||lane<0||lane>=p.instruments)return nullptr;
    const ProjectTrackFacts* found=nullptr;
    for(const auto& t:p.tracks)if(t.instrument&&t.lane==lane){
        if(found||!validProjectTrackFacts(t))return nullptr;
        found=&t;
    }
    return found;
}
struct ContextualSongProposal{
    CustomSong song;
    int firstLane=-1,loadedPlugins=0,observedRegisters=0,overlappingRegisters=0;
    std::array<int,4> octaveShift{};
    std::array<double,4> destinationDensity{};
    std::array<ProjectRegister,4> observed{},proposed{};
    std::array<int,4> overlaps{};
    bool available=false,partial=false;
};
inline ContextualSongProposal adaptSongToProject(const CustomSong& source,const ProjectFacts& project,int first){
    if(!validCustomSong(source)||!project.available||!project.inventoryAvailable||project.instruments<4||project.instruments>512||
       first<0||first>project.instruments-4||project.tracks.size()>maxMusesProjectTracks)return {};
    ContextualSongProposal out;out.song=source;out.firstLane=first;out.partial=project.inventoryLimited;
    for(size_t k=0;k<4;++k){
        const auto* track=contextualTrack(project,first+int(k));
        if(!track||track->locked||track->sound==ProjectTrackSound::DrumKit||track->percussionNotes)return {};
        out.loadedPlugins+=track->sound==ProjectTrackSound::Plugin;
        out.destinationDensity[k]=track->density();out.partial|=track->limited;
        const auto wanted=trackRegister(*track);
        out.observed[k]=wanted;
        const auto own=songPartRegister(source.tracks[k]);
        if(wanted.available){
            ++out.observedRegisters;
            int shift=0,best=100000;
            // Shift a whole voice only, preserving chord voicings, intervals,
            // note count, timing and pitch classes. No claim about actual timbre.
            for(int candidate:{0,-12,12,-24,24}){
                if(own.low+candidate<0||own.high+candidate>127)continue;
                const int cost=std::abs(own.low+own.high+2*candidate-wanted.low-wanted.high)+std::abs(candidate)/4;
                if(cost<best){best=cost;shift=candidate;}
            }
            out.octaveShift[k]=shift;
            for(auto& note:out.song.tracks[k])note.pitch+=shift;
        }
        const auto adjusted=songPartRegister(out.song.tracks[k]);out.proposed[k]=adjusted;
        for(const auto& other:project.tracks){
            if(other.instrument&&other.lane>=first&&other.lane<first+4)continue;
            if(registerOverlap(adjusted,trackRegister(other))>0){++out.overlappingRegisters;++out.overlaps[k];}
        }
    }
    out.available=validCustomSong(out.song);return out.available?out:ContextualSongProposal{};
}
inline ContextualSongProposal suggestProjectSongDestination(const CustomSong& source,const ProjectFacts& project){
    if(!validCustomSong(source)||!project.inventoryAvailable||project.instruments<4||project.instruments>512||
       project.tracks.size()>maxMusesProjectTracks)return {};
    ContextualSongProposal best;int bestScore=-1000000;
    for(const auto& t:project.tracks){
        if(!t.instrument)continue;
        auto candidate=adaptSongToProject(source,project,t.lane);
        if(!candidate.available)continue;
        int shiftCost=0;for(int shift:candidate.octaveShift)shiftCost+=std::abs(shift)/12;
        const int score=8*candidate.loadedPlugins+2*candidate.observedRegisters-2*candidate.overlappingRegisters-shiftCost;
        if(!best.available||score>bestScore||(score==bestScore&&candidate.firstLane<best.firstLane)){
            best=std::move(candidate);bestScore=score;
        }
    }
    return best;
}
// All actions consume the same candidate; no fallback to an unrelated score.
inline CustomSong applyContextualSong(CustomSong source,const ProjectFacts& p,bool adapt,int* first=nullptr){
    if(first)*first=-1;
    if(!validCustomSong(source))return {};
    if(!adapt)return source;
    auto proposal=suggestProjectSongDestination(source,p);
    if(!proposal.available)return {};
    if(first)*first=proposal.firstLane;
    return std::move(proposal.song);
}
}
