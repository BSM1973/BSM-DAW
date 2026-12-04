#pragma once
#include "LibertyMusesCore.h"
#include <algorithm>
#include <cmath>
namespace liberty::muses {
// Four-bar, 4/4, explicit key: never guess a project's key from its notes.
enum class PhraseKind{Melody,Harmony,Bass};
struct PhraseSettings{int root=0;bool minor=false;PhraseKind kind=PhraseKind::Melody;int variant=0;int energy=65;int family=0;int articulation=0;};
struct Phrase{static constexpr int ppq=960,length=15360;std::vector<Note> notes;};
inline std::array<int,7> phraseScale(bool minor){return minor?std::array<int,7>{0,2,3,5,7,8,10}:std::array<int,7>{0,2,4,5,7,9,11};}
inline std::array<int,4> phraseProgression(int family,int variant){
    constexpr int progressions[3][3][4]={
        {{0,4,5,3},{0,3,1,4},{5,3,0,4}},
        {{0,5,1,4},{0,1,4,0},{3,0,1,4}},
        {{0,6,5,3},{5,4,3,0},{0,2,3,4}}
    };
    if(family<0||family>2||variant<0||variant>2)return {{0,0,0,0}};
    const auto& p=progressions[family][variant];return {{p[0],p[1],p[2],p[3]}};
}
inline Phrase generatePhrase(PhraseSettings settings){
    Phrase out;
    if(settings.root<0||settings.root>11||settings.variant<0||settings.variant>2||unsigned(settings.kind)>2||settings.family<0||settings.family>2||settings.articulation<0||settings.articulation>2)return out;
    const auto scale=phraseScale(settings.minor);const int energy=std::clamp(settings.energy,0,100);
    const auto progression=phraseProgression(settings.family,settings.variant);
    auto degree=[&](int n,int octave){return octave+settings.root+scale[size_t(n%7)]+12*(n/7);};
    auto add=[&](int tick,int pitch,int duration,int accent){
        const int articulation=settings.articulation;
        if(articulation==1){duration=std::max(1,duration*55/100);accent+=((tick%960)==0?9:-4);}
        if(articulation==2){
            const int slot=settings.kind==PhraseKind::Harmony?(settings.variant==1?1920:3840):settings.kind==PhraseKind::Bass?960:480;
            duration=slot-30;accent+=((tick%3840)==0?6:-3);
        }
        out.notes.push_back({tick,pitch,std::clamp(55+energy/3+accent,1,127),duration});
    };
    for(int bar=0;bar<4;++bar){
        const int base=bar*3840,d=progression[size_t(bar)];
        if(settings.kind==PhraseKind::Harmony){
            // Diatonic triads, independently voiced in a single MIDI channel.
            for(int step=0;step<(settings.variant==1?2:1);++step)
                for(int tone=0;tone<3;++tone)
                    add(base+step*1920,degree(d+2*tone,48),settings.variant==1?1800:3720,6-tone*2);
        }else if(settings.kind==PhraseKind::Bass){
            for(int beat=0;beat<4;++beat)
                add(base+beat*960,degree(d+(beat==2&&settings.variant!=0?4:0),36),settings.variant==2?420:840,beat==0?10:0);
        }else{
            constexpr int pattern[3][8]={{0,2,4,2,0,4,2,0},{0,1,2,4,3,2,1,0},{4,2,0,2,4,5,4,2}};
            for(int step=0;step<8;++step){
                if(settings.variant==1&&step==6)continue;
                add(base+step*480,degree(d+pattern[settings.variant][step],60),step==7?420:360,step%2==0?8:-5);
            }
        }
    }
    return out;
}
inline bool validPhrase(const Phrase& phrase)noexcept{
    if(phrase.notes.empty()||phrase.notes.size()>128)return false;
    int previous=-1;
    for(const auto& n:phrase.notes){
        if(n.tick<previous||n.tick<0||n.tick>=Phrase::length||n.duration<=0||n.duration>Phrase::length-n.tick||
           n.pitch<0||n.pitch>127||n.velocity<1||n.velocity>127)return false;
        previous=n.tick;
    }
    for(size_t i=0;i<phrase.notes.size();++i)for(size_t j=i+1;j<phrase.notes.size();++j){
        const auto& a=phrase.notes[i];const auto& b=phrase.notes[j];
        if(b.tick>=a.tick+a.duration)break;
        if(a.pitch==b.pitch)return false;
    }
    return true;
}
}
