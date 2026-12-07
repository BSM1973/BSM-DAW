#pragma once
#include "LibertyMusesOrchestration.h"
namespace liberty::muses {
// Musical contributions are explicit deterministic rules, not model inference.
// No plugin discovery, loading, project mutation, or automatic insertion.
enum class CollaborationStyle {Balanced,Pop,Soul,Cinematic};
enum class InstrumentFamily {Piano,ElectricPiano,AnalogLead,Strings,Pad,ElectricBass,SynthBass,AcousticBass,Woodwind,Pluck};
struct InstrumentSuggestion{Muse muse;size_t part;InstrumentFamily primary,alternate;};
using InstrumentSuggestions=std::array<InstrumentSuggestion,4>;
inline bool validCollaborationStyle(CollaborationStyle style) noexcept{return unsigned(style)<=3;}
inline InstrumentSuggestions suggestCollaborationInstruments(CollaborationStyle style) noexcept{
    using F=InstrumentFamily;
    switch(style){
        case CollaborationStyle::Balanced:return {{{Muse::Nexus,0,F::Piano,F::AnalogLead},{Muse::Nexus,1,F::ElectricPiano,F::Pad},{Muse::Nexus,2,F::ElectricBass,F::SynthBass},{Muse::Nexus,3,F::Pluck,F::Woodwind}}};
        case CollaborationStyle::Pop:return {{{Muse::Nexus,0,F::AnalogLead,F::Piano},{Muse::Nexus,1,F::Pad,F::Piano},{Muse::Nexus,2,F::SynthBass,F::ElectricBass},{Muse::Nexus,3,F::Pluck,F::Strings}}};
        case CollaborationStyle::Soul:return {{{Muse::Nexus,0,F::ElectricPiano,F::Woodwind},{Muse::Nexus,1,F::ElectricPiano,F::Piano},{Muse::Nexus,2,F::ElectricBass,F::AcousticBass},{Muse::Nexus,3,F::Woodwind,F::Strings}}};
        case CollaborationStyle::Cinematic:return {{{Muse::Nexus,0,F::Strings,F::Piano},{Muse::Nexus,1,F::Pad,F::Strings},{Muse::Nexus,2,F::AcousticBass,F::SynthBass},{Muse::Nexus,3,F::Woodwind,F::Pluck}}};
    }
    return {};
}
struct CollaborationSettings{int root=0;bool minor=false;CollaborationStyle style=CollaborationStyle::Balanced;int rhythm=50,melody=50;std::uint32_t seed=1;};
inline bool validCollaborationSettings(const CollaborationSettings& s) noexcept{
    return s.root>=0&&s.root<12&&validCollaborationStyle(s.style)&&s.rhythm>=0&&s.rhythm<=100&&s.melody>=0&&s.melody<=100;
}
inline bool collaborationPitchInKey(int pitch,const CollaborationSettings& s) noexcept{
    if(pitch<0||pitch>127||!validCollaborationSettings(s))return false;
    const auto scale=phraseScale(s.minor);
    return std::find(scale.begin(),scale.end(),(pitch-s.root+120)%12)!=scale.end();
}
inline bool sameCollaborationSections(const SongSections& a,const SongSections& b) noexcept{
    if(a.size()!=b.size())return false;
    for(size_t i=0;i<a.size();++i)if(a[i].role!=b[i].role||a[i].bars!=b[i].bars||a[i].variant!=b[i].variant||a[i].energy!=b[i].energy)return false;
    return true;
}
inline bool collaborationWeakBeat(int tick) noexcept{
    const int beat=tick%960;
    return beat>=360&&beat<=720; // exact and humanized downbeats remain immutable
}
inline bool sameCollaborationNote(const Note& a,const Note& b) noexcept{
    return a.tick==b.tick&&a.pitch==b.pitch&&a.velocity==b.velocity&&a.duration==b.duration;
}
inline bool collaborationChordTone(const std::vector<Note>& harmony,int pitch,int tick) noexcept{
    for(const auto& n:harmony){
        if(n.tick>tick)break;
        if(n.tick+n.duration>tick&&n.pitch%12==pitch%12)return true;
    }
    return false;
}
struct CollaborationResult{
    CustomSong song;
    InstrumentSuggestions instruments{};
    size_t rhythmicChanges=0,melodicChanges=0;
    bool available=false;
};
// ATLAS verifies structural integrity, fixed strong beats, exact harmony,
// unchanged bass/counterpoint pitches, and key membership for every voice.
inline bool coherentCollaboration(const CustomSong& source,const CustomSong& candidate,const CollaborationSettings& s) noexcept{
    if(!validCollaborationSettings(s)||!validCustomSong(source)||!validCustomSong(candidate)||source.bars!=candidate.bars||
       !sameCollaborationSections(source.sections,candidate.sections))return false;
    for(size_t k=0;k<4;++k){
        if(source.tracks[k].size()!=candidate.tracks[k].size())return false;
        int sectionEnd=source.sections.front().bars*3840;size_t section=0;
        for(size_t i=0;i<source.tracks[k].size();++i){
            const auto& a=source.tracks[k][i];const auto& b=candidate.tracks[k][i];
            while(a.tick>=sectionEnd&&section+1<source.sections.size()){++section;sectionEnd+=source.sections[section].bars*3840;}
            if(!collaborationPitchInKey(a.pitch,s)||!collaborationPitchInKey(b.pitch,s)||
               a.tick/3840!=b.tick/3840||b.tick+b.duration>sectionEnd||b.duration!=a.duration||a.velocity!=b.velocity)return false;
            if(k==1||k==3||!collaborationWeakBeat(a.tick)){
                if(!sameCollaborationNote(a,b))return false;
            }else{
                if(b.tick<a.tick||b.tick-a.tick>36)return false;
                if(k==2&&a.pitch!=b.pitch)return false;
                if(k==0&&a.pitch!=b.pitch&&(std::abs(a.pitch-b.pitch)>4||!collaborationChordTone(source.tracks[1],b.pitch,b.tick)))return false;
                if((s.rhythm==0&&b.tick!=a.tick)||(s.melody==0&&b.pitch!=a.pitch))return false;
            }
        }
    }
    return true;
}
inline CollaborationResult collaborateCustomSong(const CustomSong& source,const CollaborationSettings& s){
    if(!validCollaborationSettings(s)||!coherentCollaboration(source,source,s))return {};
    CollaborationResult out;out.song=source;out.instruments=suggestCollaborationInstruments(s.style);
    std::uint32_t state=s.seed;
    const auto random=[&state](){state=state*1664525u+1013904223u;return (state>>8)%100u;};
    const int maxDelay=s.style==CollaborationStyle::Soul?36:s.style==CollaborationStyle::Cinematic?24:s.style==CollaborationStyle::Pop?12:18;
    // PULSE: delay weak onsets within the available monophonic gap. Exact
    // duration, bar boundaries, strong beats and all harmony notes are retained.
    for(size_t k:{size_t(0),size_t(2)}){
        auto& notes=out.song.tracks[k];
        for(size_t i=0;i<notes.size();++i){
            auto& n=notes[i];
            if(!collaborationWeakBeat(n.tick)||s.rhythm==0||random()>=unsigned(s.rhythm))continue;
            if(i>0&&notes[i-1].tick+notes[i-1].duration>n.tick)continue;
            const int barEnd=(n.tick/3840+1)*3840;
            const int next=i+1<notes.size()?notes[i+1].tick:barEnd;
            const int room=std::min(next,barEnd)-n.tick-n.duration;
            const int shift=std::min(room,maxDelay*s.rhythm/100);
            if(shift>0){n.tick+=shift;++out.rhythmicChanges;}
        }
    }
    // ARIA: evolve weak melody notes toward the next note, but only with
    // currently sounding chord tones; preserve anchor notes and count.
    auto& melody=out.song.tracks[0];
    for(size_t i=0;i+1<melody.size();++i){
        auto& n=melody[i];const auto& next=melody[i+1];
        if(!collaborationWeakBeat(source.tracks[0][i].tick)||s.melody==0||random()>=unsigned(s.melody)||
           n.tick/3840!=next.tick/3840||n.tick+n.duration>next.tick||
           (i>0&&melody[i-1].tick+melody[i-1].duration>n.tick))continue;
        int chosen=n.pitch,best=std::abs(next.pitch-n.pitch);
        for(int p=std::max(0,n.pitch-4);p<=std::min(127,n.pitch+4);++p){
            if(p==n.pitch||!collaborationPitchInKey(p,s)||!collaborationChordTone(source.tracks[1],p,n.tick))continue;
            const int distance=std::abs(next.pitch-p);
            if(distance<best){best=distance;chosen=p;}
        }
        if(chosen!=n.pitch){n.pitch=chosen;++out.melodicChanges;}
    }
    if(!coherentCollaboration(source,out.song,s))return {};
    out.available=true;return out;
}
// Separate A/B proposal settings. A zero-strength proposal leaves the
// existing orchestration pipeline and the original score unchanged.
struct SongCollaborationSlot{
    CollaborationStyle style=CollaborationStyle::Balanced;
    int rhythm=0,melody=0;
    std::uint32_t seed=42;
    bool adaptContext=false;
};
struct SongCollaborationOptions{
    SongOrchestrationChoice orchestration=SongOrchestrationChoice::Original;
    SongCollaborationSlot collaboration;
};
inline bool validSongCollaborationOptions(const SongCollaborationOptions& o) noexcept{
    return validSongOrchestrationChoice(o.orchestration)&&validCollaborationStyle(o.collaboration.style)&&
        o.collaboration.rhythm>=0&&o.collaboration.rhythm<=100&&o.collaboration.melody>=0&&o.collaboration.melody<=100;
}
inline CustomSong applySongCollaboration(CustomSong source,int root,bool minor,const SongCollaborationOptions& o){
    if(!validCustomSong(source)||root<0||root>11||!validSongCollaborationOptions(o))return {};
    const auto& c=o.collaboration;
    if(c.rhythm||c.melody){
        auto result=collaborateCustomSong(source,{root,minor,c.style,c.rhythm,c.melody,c.seed});
        if(!result.available)return {};
        source=std::move(result.song);
    }
    return applySongOrchestration(std::move(source),o.orchestration);
}
inline const char* collaborationInstrumentName(InstrumentFamily family) noexcept{
    constexpr const char* names[]={"Piano","Piano électrique","Lead analogique","Cordes","Pad","Basse électrique","Basse synthétique","Basse acoustique","Bois","Pluck"};
    return unsigned(family)<10?names[unsigned(family)]:"?";
}
}
