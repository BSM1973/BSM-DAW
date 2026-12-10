#pragma once
#include "LibertyMusesStyle.h"
namespace liberty::muses {
// Four-bar composition profile; deterministic, explicit key and no project mutation.
inline Phrase composeMusesPart(Phrase phrase,int root,bool minor,PhraseKind kind,int family,int variant){
    if(!validPhrase(phrase)||root<0||root>11||family<0||family>2||variant<0||variant>2||unsigned(kind)>2)return {};
    const auto scale=phraseScale(minor);const auto progression=phraseProgression(family,variant);
    if(kind==PhraseKind::Harmony){
        // Extend the existing seventh chord with its diatonic ninth.
        std::vector<Note> notes;notes.reserve(phrase.notes.size()+8);
        for(size_t i=0;i<phrase.notes.size();){
            size_t end=i+1;while(end<phrase.notes.size()&&phrase.notes[end].tick==phrase.notes[i].tick)++end;
            if(end-i!=4)return {};
            int high=0;for(size_t j=i;j<end;++j){notes.push_back(phrase.notes[j]);high=std::max(high,phrase.notes[j].pitch);}
            const int d=progression[size_t(phrase.notes[i].tick/3840)];
            int ninth=48+root+scale[size_t((d+8)%7)];
            while(ninth<=high)ninth+=12;
            if(ninth>108)return {};
            notes.push_back({phrase.notes[i].tick,ninth,std::max(1,phrase.notes[i].velocity-12),phrase.notes[i].duration});
            i=end;
        }
        phrase.notes=std::move(notes);
    }else if(kind==PhraseKind::Melody){
        // Repeat the first bar's weak-beat contour in bar three using octave-bounded scale steps.
        for(auto& n:phrase.notes){
            const int bar=n.tick/3840,offset=n.tick%3840;
            const int slot=offset/480;
            if(bar!=2||slot%2==0||slot==7)continue;
            const auto first=std::find_if(phrase.notes.begin(),phrase.notes.end(),[&](const auto& m){return m.tick/3840==0&&m.tick/480==slot;});
            if(first==phrase.notes.end())continue;
            const int pc=(first->pitch-root+120)%12;
            const auto it=std::find(scale.begin(),scale.end(),pc);if(it==scale.end())return {};
            const int index=int(it-scale.begin());
            const int targetPc=(root+scale[size_t((index+progression[2]-progression[0]+7)%7)])%12;
            int best=n.pitch,bestDistance=10000;
            for(int p=60;p<=88;++p)if(p%12==targetPc&&std::abs(p-n.pitch)<bestDistance){best=p;bestDistance=std::abs(p-n.pitch);}
            n.pitch=best;
        }
    }else{
        // Add a small delay to the second onset, keeping anchors and anticipations intact.
        for(size_t i=0;i<phrase.notes.size();++i){
            auto& n=phrase.notes[i];
            if(i%4!=1)continue;
            const int limit=i+1<phrase.notes.size()?phrase.notes[i+1].tick:Phrase::length;
            const int shift=std::min(24,std::max(0,limit-n.tick-1));
            n.tick+=shift;n.duration=std::min(n.duration,limit-n.tick);
        }
    }
    for(auto& n:phrase.notes){
        const int bar=n.tick/3840;
        const int contour=bar==0?-4:bar==1?2:bar==2?6:-2;
        n.velocity=std::clamp(n.velocity+contour,1,127);
    }
    return validPhrase(phrase)?phrase:Phrase{};
}
// Independent lower-register answer voice, not automatically inserted into a project.
inline Phrase makeMusesCounterpoint(const Phrase& melody,int root,bool minor,int family,int variant){
    Phrase out;
    if(!validPhrase(melody)||root<0||root>11||family<0||family>2||variant<0||variant>2)return out;
    const auto scale=phraseScale(minor);const auto progression=phraseProgression(family,variant);
    int previous=55;
    for(int bar=0;bar<4;++bar)for(int beat:{1,3}){
        const int start=bar*3840+beat*960;
        auto lead=std::find_if(melody.notes.begin(),melody.notes.end(),[&](const auto& n){return n.tick>=start&&n.tick<start+480;});
        if(lead==melody.notes.end())continue;
        int best=-1,cost=10000;
        const int d=progression[size_t(bar)];
        for(int p=48;p<=67;++p){
            if(p>=lead->pitch-2||p%12==lead->pitch%12)continue;
            bool chord=false;for(int t=0;t<3;++t)chord|=(p-root+120)%12==scale[size_t((d+2*t)%7)];
            if(!chord)continue;
            const int distance=std::abs(p-previous);if(distance<cost){best=p;cost=distance;}
        }
        if(best<0)continue;
        out.notes.push_back({start,best,64,600});previous=best;
    }
    return validPhrase(out)?out:Phrase{};
}
enum class MusesSection{Intro,Verse,Chorus,Outro};
struct MusesSectionPlan{MusesSection section;int startBar,variant,energy;};
// Read-only 16-bar arrangement plan; four-bar clips are not concatenated or inserted here.
inline std::array<MusesSectionPlan,4> makeMusesSongPlan(int energy) noexcept{
    energy=std::clamp(energy,0,100);
    return {{{MusesSection::Intro,0,0,std::max(0,energy-20)},
             {MusesSection::Verse,4,1,energy},
             {MusesSection::Chorus,8,2,std::min(100,energy+20)},
             {MusesSection::Outro,12,0,std::max(0,energy-15)}}};
}
}
