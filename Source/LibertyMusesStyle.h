#pragma once
#include "LibertyMusesPhrase.h"
namespace liberty::muses {
// Explicit style profiles; none changes the selected key, progression or four-bar length.
enum class MusesStyle{Original,Pop,Soul,Ambient};
inline bool validMusesStyle(MusesStyle style) noexcept {return unsigned(style)<=3;}
inline Phrase styleMusesPhrase(Phrase phrase,int root,bool minor,PhraseKind kind,int family,int variant,MusesStyle style){
    if(!validPhrase(phrase)||!validMusesStyle(style)||root<0||root>11||family<0||family>2||variant<0||variant>2||unsigned(kind)>2)return {};
    if(style==MusesStyle::Original)return phrase;
    const auto scale=phraseScale(minor);const auto progression=phraseProgression(family,variant);
    // Soul and ambient add a diatonic seventh to each triad, in a distinct register.
    if(kind==PhraseKind::Harmony&&style!=MusesStyle::Pop){
        std::vector<Note> extended;extended.reserve(phrase.notes.size()*2);
        for(size_t i=0;i<phrase.notes.size();){
            size_t end=i+1;while(end<phrase.notes.size()&&phrase.notes[end].tick==phrase.notes[i].tick)++end;
            if(end-i!=3)return {};
            int high=0;for(size_t j=i;j<end;++j){extended.push_back(phrase.notes[j]);high=std::max(high,phrase.notes[j].pitch);}
            const int d=progression[size_t(phrase.notes[i].tick/3840)];
            int seventh=48+root+scale[size_t((d+6)%7)];
            while(seventh<=high)seventh+=12;
            extended.push_back({phrase.notes[i].tick,seventh,std::max(1,phrase.notes[i].velocity-8),phrase.notes[i].duration});
            i=end;
        }
        phrase.notes=std::move(extended);
    }
    // Weak melody beats can use a diatonic neighbor of the next strong note.
    if(kind==PhraseKind::Melody&&style!=MusesStyle::Pop){
        for(size_t i=0;i+1<phrase.notes.size();++i){
            auto& n=phrase.notes[i];const auto& next=phrase.notes[i+1];
            if(n.tick%960!=480||n.tick%3840==3360||next.tick!=n.tick+480)continue;
            int candidate=next.pitch;
            const int direction=style==MusesStyle::Soul?-1:1;
            for(int step=1;step<=2;++step){
                const int p=next.pitch+step*direction;
                if(p>=60&&p<=88&&std::find(scale.begin(),scale.end(),(p-root+120)%12)!=scale.end()){candidate=p;break;}
            }
            n.pitch=candidate;
        }
    }
    // Deterministic microtiming by onset group; bar anchors remain exact.
    // All simultaneous chord notes share the same offset, and durations are bounded.
    for(size_t i=0;i<phrase.notes.size();){
        size_t end=i+1;const int original=phrase.notes[i].tick;
        while(end<phrase.notes.size()&&phrase.notes[end].tick==original)++end;
        const int next=end<phrase.notes.size()?phrase.notes[end].tick:Phrase::length;
        const int barEnd=(original/3840+1)*3840;
        const int limit=std::min(next,barEnd);
        const int delay=original%3840==0?0:style==MusesStyle::Soul?(original%960==480?32:12):style==MusesStyle::Ambient?16:6;
        const int tick=std::min(original+delay,limit-1);
        for(size_t j=i;j<end;++j){
            auto& n=phrase.notes[j];n.tick=tick;
            const int accent=style==MusesStyle::Soul?(original%960==480?5:-2):style==MusesStyle::Ambient?-8:(original%1920==0?5:-3);
            n.velocity=std::clamp(n.velocity+accent,1,127);
            const int desired=style==MusesStyle::Ambient?std::max(n.duration,(limit-tick)*9/10):n.duration;
            n.duration=std::clamp(desired,1,limit-tick);
        }
        i=end;
    }
    return validPhrase(phrase)?phrase:Phrase{};
}
// Verify all parts share the explicit harmonic anchors and remain valid.
inline bool coherentMusesArrangement(const std::array<Phrase,3>& parts,int root,bool minor,int family,int variant,MusesStyle style){
    if(!validMusesStyle(style)||root<0||root>11||family<0||family>2||variant<0||variant>2)return false;
    const auto scale=phraseScale(minor);const auto progression=phraseProgression(family,variant);
    for(const auto& part:parts){
        if(!validPhrase(part))return false;
        for(const auto& n:part.notes)if(std::find(scale.begin(),scale.end(),(n.pitch-root+120)%12)==scale.end())return false;
    }
    for(int bar=0;bar<4;++bar){
        const int tick=bar*3840,d=progression[size_t(bar)];
        const auto bass=std::find_if(parts[2].notes.begin(),parts[2].notes.end(),[&](const auto& n){return n.tick==tick;});
        if(bass==parts[2].notes.end()||(bass->pitch-root+120)%12!=scale[size_t(d)])return false;
        std::array<bool,12> chord{};
        for(const auto& n:parts[1].notes)if(n.tick==tick)chord[size_t((n.pitch-root+120)%12)]=true;
        for(int tone=0;tone<(style==MusesStyle::Pop?3:4);++tone)if(!chord[size_t(scale[size_t((d+2*tone)%7)])])return false;
    }
    return true;
}
}
