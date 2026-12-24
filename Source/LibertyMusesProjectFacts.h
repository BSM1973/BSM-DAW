#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <utility>
namespace liberty::muses {
// Snapshot only: never changes note positions, selection, clip lengths or audio.
struct ClipFacts{
    bool available=false,percussion=false;
    int notes=0,offGrid=0,simultaneous=0;
    double density=0.;
    std::array<int,12> pitchClasses{};
    int lowPitch=0,highPitch=0;
    double meanVelocity=0.,meanDurationBeats=0.;
    std::array<double,12> durationWeights{};
    int distinctOnsets=0,maxNotesAtOnset=0,minVelocity=0,maxVelocity=0,probabilisticNotes=0;
    double lengthBeats=0.;
    // Nominal scheduled MIDI occupancy, not measured acoustic activity.
    bool temporalAvailable=false;
    int peakActiveEvents=0;
    double occupiedFraction=0.,longestGapBeats=0.;
};
template<class Notes> ClipFacts analyzeMusesClip(const Notes& source,std::int64_t lengthTicks,bool percussion){
    ClipFacts out;out.percussion=percussion;
    if(lengthTicks<=0||source.empty()||source.size()>512)return out;
    std::vector<std::int64_t> onsets;onsets.reserve(source.size());
    std::vector<std::pair<std::int64_t,int>> boundaries;boundaries.reserve(source.size()*2);
    double totalVelocity=0.,totalDuration=0.;
    for(const auto& n:source){
        if(n.muted||n.probability==0||n.velocity==0)continue;
        if(n.startTick<0||n.startTick>=lengthTicks||n.lengthTicks<1||n.lengthTicks>lengthTicks-n.startTick||int(n.pitch)<0||n.pitch>127)return {};
        if(int(n.velocity)<1||int(n.velocity)>127||int(n.probability)<1||int(n.probability)>100)return {};
        ++out.notes;
        if(out.notes==1)out.minVelocity=out.maxVelocity=int(n.velocity);
        else{out.minVelocity=std::min(out.minVelocity,int(n.velocity));out.maxVelocity=std::max(out.maxVelocity,int(n.velocity));}
        if(int(n.probability)<100)++out.probabilisticNotes;
        totalVelocity+=double(n.velocity);totalDuration+=double(n.lengthTicks);
        if(n.startTick%240!=0)++out.offGrid;
        if(!percussion){
            const int pitch=int(n.pitch);
            ++out.pitchClasses[pitch%12];
            out.durationWeights[pitch%12]+=double(n.lengthTicks);
            if(out.notes==1)out.lowPitch=out.highPitch=pitch;
            else {out.lowPitch=std::min(out.lowPitch,pitch);out.highPitch=std::max(out.highPitch,pitch);}
        }
        onsets.push_back(n.startTick);
        boundaries.emplace_back(n.startTick,1);
        boundaries.emplace_back(n.startTick+n.lengthTicks,-1);
    }
    if(!out.notes)return out;
    std::sort(onsets.begin(),onsets.end());
    // Count simultaneous starts, not overlapping durations or audible polyphony.
    out.distinctOnsets=1;out.maxNotesAtOnset=1;int run=1;
    for(size_t i=1;i<onsets.size();++i){
        if(onsets[i]==onsets[i-1]){++out.simultaneous;++run;out.maxNotesAtOnset=std::max(out.maxNotesAtOnset,run);}
        else{++out.distinctOnsets;run=1;}
    }
    // Sweep half-open note intervals [start,end): a release at the same
    // tick as a new onset never inflates the peak count. With probability
    // notes included these are potential events, not guaranteed playback.
    std::sort(boundaries.begin(),boundaries.end());
    std::int64_t previousTick=0,covered=0,currentGap=0,longestGap=0;
    int active=0;
    for(const auto& edge:boundaries){
        const auto delta=edge.first-previousTick;
        if(active>0){covered+=delta;currentGap=0;}
        else{currentGap+=delta;longestGap=std::max(longestGap,currentGap);}
        active+=edge.second;out.peakActiveEvents=std::max(out.peakActiveEvents,active);
        previousTick=edge.first;
    }
    currentGap+=lengthTicks-previousTick;
    longestGap=std::max(longestGap,currentGap);
    out.temporalAvailable=true;out.occupiedFraction=double(covered)/double(lengthTicks);
    out.longestGapBeats=double(longestGap)/960.;
    out.lengthBeats=double(lengthTicks)/960.;
    out.density=double(out.notes)*960./double(lengthTicks);
    out.meanVelocity=totalVelocity/out.notes;out.meanDurationBeats=totalDuration/(960.*out.notes);
    if(!percussion&&totalDuration>0.)for(double& weight:out.durationWeights)weight/=totalDuration;
    out.available=true;return out;
}
// Bounded inventory of saved/native ARRANGER MIDI clips. No audio analysis,
 // plugin state, file paths or track-name inference.
enum class ProjectTrackSound {Unknown,Plugin,DrumKit};
struct ProjectTrackFacts{
    bool instrument=false,locked=false,limited=false;
    int lane=0;
    ProjectTrackSound sound=ProjectTrackSound::Unknown;
    int clips=0,notes=0,melodicNotes=0,percussionNotes=0,lowPitch=0,highPitch=0;
    std::int64_t clipTicks=0;
    double density()const noexcept{return clipTicks>0?double(notes)*960./double(clipTicks):0.;}
};
inline constexpr size_t maxMusesProjectTracks=32,maxMusesProjectClips=512,maxMusesProjectNotes=8192;
template<class Notes> bool accumulateMusesProjectClip(ProjectTrackFacts& target,const Notes& notes,std::int64_t lengthTicks,int transpose){
    if(lengthTicks<=0||lengthTicks>1000000000||notes.size()>512||transpose<-127||transpose>127||
       target.clips>=int(maxMusesProjectClips)||target.notes>int(maxMusesProjectNotes)-int(notes.size())){target.limited=true;return false;}
    auto next=target;
    ++next.clips;next.clipTicks+=lengthTicks;
    for(const auto& n:notes){
        if(n.muted||n.probability==0||n.velocity==0)continue;
        if(n.startTick<0||n.startTick>=lengthTicks||n.lengthTicks<1||n.lengthTicks>lengthTicks-n.startTick||
           int(n.pitch)<0||int(n.pitch)>127||int(n.velocity)>127||int(n.probability)>100||int(n.probability)<1||
           int(n.channel)<1||int(n.channel)>16){target.limited=true;return false;}
        const int pitch=int(n.pitch)+transpose;
        if(pitch<0||pitch>127)continue; // native transposition drops out-of-range notes
        ++next.notes;
        if(target.sound==ProjectTrackSound::DrumKit||n.channel==10){++next.percussionNotes;continue;}
        ++next.melodicNotes;
        if(next.melodicNotes==1)next.lowPitch=next.highPitch=pitch;
        else{next.lowPitch=std::min(next.lowPitch,pitch);next.highPitch=std::max(next.highPitch,pitch);}
    }
    target=next;return true;
}
inline bool validProjectTrackFacts(const ProjectTrackFacts& t) noexcept{
    return t.lane>=0&&t.lane<512&&unsigned(t.sound)<=2&&t.clips>=0&&t.clips<=int(maxMusesProjectClips)&&
        t.notes>=0&&t.notes<=int(maxMusesProjectNotes)&&t.melodicNotes>=0&&t.percussionNotes>=0&&
        t.melodicNotes<=t.notes&&t.percussionNotes==t.notes-t.melodicNotes&&t.clipTicks>=0&&t.clipTicks<=512000000000LL&&
        (!t.notes||t.clipTicks>0)&&(!t.melodicNotes||(t.lowPitch>=0&&t.highPitch<=127&&t.lowPitch<=t.highPitch));
}
struct ProjectFacts{
    bool available=false;int audio=0,midi=0,instruments=0,numerator=4,denominator=4,selectedKind=0,selectedNumber=0;
    ClipFacts clip;
    bool inventoryAvailable=false,inventoryLimited=false;
    std::vector<ProjectTrackFacts> tracks{};
    std::uint64_t destinationRevision=0;
};
struct ProjectInventorySummary{
    bool available=false,partial=false;
    int observedTracks=0,tracksWithNotes=0,melodicTracks=0,percussionTracks=0,pluginTracks=0,drumKitTracks=0;
};
// Summarise only valid, uniquely identified track snapshots. Partial
// entries are counted as observed, but never treated as complete coverage.
inline ProjectInventorySummary summarizeMusesInventory(const ProjectFacts& p)noexcept{
    ProjectInventorySummary out;
    if(!p.available||!p.inventoryAvailable)return out;
    out.available=true;out.partial=p.inventoryLimited||p.tracks.size()>maxMusesProjectTracks;
    std::array<std::array<bool,512>,2> seen{};
    for(size_t i=0;i<std::min(p.tracks.size(),maxMusesProjectTracks);++i){
        const auto& t=p.tracks[i];
        if(!validProjectTrackFacts(t)){out.partial=true;continue;}
        auto& exists=seen[t.instrument?1:0][size_t(t.lane)];
        if(exists){out.partial=true;continue;}
        exists=true;++out.observedTracks;out.partial|=t.limited;
        if(t.notes>0)++out.tracksWithNotes;
        if(t.melodicNotes>0)++out.melodicTracks;
        if(t.percussionNotes>0)++out.percussionTracks;
        if(t.sound==ProjectTrackSound::Plugin)++out.pluginTracks;
        if(t.sound==ProjectTrackSound::DrumKit)++out.drumKitTracks;
    }
    return out;
}
struct ProjectReasoningSummary{
    bool available=false,partial=false;
    int completeNoteTracks=0,completeMelodicTracks=0,registerPairs=0,overlappingRegisterPairs=0;
    double weightedDensity=0.;
};
// Compare only validated, non-limited, uniquely identified track snapshots.
// Register intersection is a range comparison, not simultaneous playback.
inline ProjectReasoningSummary reasonMusesProject(const ProjectFacts& p)noexcept{
    ProjectReasoningSummary out;
    const auto inventory=summarizeMusesInventory(p);
    if(!inventory.available)return out;
    out.available=true;out.partial=inventory.partial;
    std::array<std::array<unsigned,512>,2> counts{};
    const auto limit=std::min(p.tracks.size(),maxMusesProjectTracks);
    for(size_t i=0;i<limit;++i){
        const auto& t=p.tracks[i];
        if(validProjectTrackFacts(t))++counts[t.instrument?1:0][size_t(t.lane)];
    }
    std::array<std::pair<int,int>,maxMusesProjectTracks> registers{};
    double notes=0.,ticks=0.;
    for(size_t i=0;i<limit;++i){
        const auto& t=p.tracks[i];
        if(!validProjectTrackFacts(t)||t.limited||counts[t.instrument?1:0][size_t(t.lane)]!=1)continue;
        if(t.clips>0&&t.clipTicks>0){notes+=double(t.notes);ticks+=double(t.clipTicks);}
        if(t.notes>0)++out.completeNoteTracks;
        if(t.melodicNotes>0)registers[size_t(out.completeMelodicTracks++)]={t.lowPitch,t.highPitch};
    }
    out.weightedDensity=ticks>0.?notes*960./ticks:0.;
    for(int i=0;i<out.completeMelodicTracks;++i)for(int j=i+1;j<out.completeMelodicTracks;++j){
        ++out.registerPairs;const auto a=registers[size_t(i)],b=registers[size_t(j)];
        if(std::max(a.first,b.first)<=std::min(a.second,b.second))++out.overlappingRegisterPairs;
    }
    return out;
}
}
