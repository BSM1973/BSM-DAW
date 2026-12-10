#pragma once
#include "LibertyMusesCore.h"
#include <algorithm>
#include <cmath>
namespace liberty::muses {
// Four-bar, 4/4, explicit key: never guess a project's key from its notes.
enum class PhraseKind{Melody,Harmony,Bass};
struct PhraseSettings{int root=0;bool minor=false;PhraseKind kind=PhraseKind::Melody;int variant=0;int energy=65;int family=0;int articulation=0;bool intelligent=false;};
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
// Select a close triad inversion without altering pitch classes or the bass part.
inline std::array<int,3> closestMusesVoicing(std::array<int,3> chord,const std::array<int,3>& previous){
    std::array<int,3> best=chord;int bestCost=10000;
    for(int a=-1;a<=1;++a)for(int b=-1;b<=1;++b)for(int c=-1;c<=1;++c){
        std::array<int,3> candidate{{chord[0]+12*a,chord[1]+12*b,chord[2]+12*c}};
        std::sort(candidate.begin(),candidate.end());
        if(candidate.front()<48||candidate.back()>83||candidate.back()-candidate.front()>16)continue;
        int cost=0;for(size_t i=0;i<3;++i)cost+=std::abs(candidate[i]-previous[i]);
        if(cost<bestCost){bestCost=cost;best=candidate;}
    }
    return best;
}
inline Phrase generatePhrase(PhraseSettings settings){
    Phrase out;
    if(settings.root<0||settings.root>11||settings.variant<0||settings.variant>2||unsigned(settings.kind)>2||settings.family<0||settings.family>2||settings.articulation<0||settings.articulation>2)return out;
    const auto scale=phraseScale(settings.minor);const int energy=std::clamp(settings.energy,0,100);
    const auto progression=phraseProgression(settings.family,settings.variant);
    auto degree=[&](int n,int octave){return octave+settings.root+scale[size_t(n%7)]+12*(n/7);};
    auto add=[&](int tick,int pitch,int duration,int accent,int slotOverride=0){
        const int articulation=settings.articulation;
        if(articulation==1){duration=std::max(1,duration*55/100);accent+=((tick%960)==0?9:-4);}
        if(articulation==2){
            const int slot=slotOverride>0?slotOverride:settings.kind==PhraseKind::Harmony?(settings.variant==1?1920:3840):settings.kind==PhraseKind::Bass?960:480;
            duration=slot-30;accent+=((tick%3840)==0?6:-3);
        }
        out.notes.push_back({tick,pitch,std::clamp(55+energy/3+accent,1,127),duration});
    };
    std::array<int,3> previousChord{};int previousMelody=-1;
    for(int bar=0;bar<4;++bar){
        const int base=bar*3840,d=progression[size_t(bar)];
        if(settings.kind==PhraseKind::Harmony){
            // Diatonic triads; optional inversion minimizes motion from the previous chord.
            std::array<int,3> chord{{degree(d,48),degree(d+2,48),degree(d+4,48)}};
            if(settings.intelligent&&bar>0)chord=closestMusesVoicing(chord,previousChord);
            previousChord=chord;
            for(int step=0;step<(settings.variant==1?2:1);++step)
                for(int tone=0;tone<3;++tone)
                    add(base+step*1920,chord[size_t(tone)],settings.variant==1?1800:3720,6-tone*2);
        }else if(settings.kind==PhraseKind::Bass){
            if(settings.intelligent){
                const int next=bar<3?progression[size_t(bar+1)]:progression[0];
                const std::array<int,4> offsets=settings.variant==0?std::array<int,4>{{0,960,1920,3360}}:settings.variant==1?std::array<int,4>{{0,1440,2400,3360}}:std::array<int,4>{{0,480,1920,3360}};
                const std::array<int,4> degrees{{d,d+4,d, next}};
                for(size_t i=0;i<4;++i){
                    const int slot=(i==3?3840:offsets[i+1])-offsets[i];
                    add(base+offsets[i],degree(degrees[i],36),std::min(slot-30,settings.variant==2?420:840),i==0?10:0,slot);
                }
            }else for(int beat=0;beat<4;++beat)
                add(base+beat*960,degree(d+(beat==2&&settings.variant!=0?4:0),36),settings.variant==2?420:840,beat==0?10:0);
        }else{
            constexpr int pattern[3][8]={{0,2,4,2,0,4,2,0},{0,1,2,4,3,2,1,0},{4,2,0,2,4,5,4,2}};
            for(int step=0;step<8;++step){
                if(settings.variant==1&&step==6)continue;
                int pitch=degree(d+pattern[settings.variant][step],60);
                if(settings.intelligent){
                    // Strong beats and phrase endings use chord tones; preserve explicit key.
                    if(step%2==0||step==7){
                        const int original=pitch;const int target=previousMelody<0?original:previousMelody;
                        int cost=10000;
                        for(int tone=0;tone<3;++tone)for(int octave=-1;octave<=1;++octave){
                            const int p=degree(d+2*tone,60)+12*octave;
                            if(p<60||p>88)continue;
                            const int distance=2*std::abs(p-target)+std::abs(p-original);
                            if(distance<cost){cost=distance;pitch=p;}
                        }
                    }else if(previousMelody>=0){
                        const int original=pitch;int best=10000;
                        for(int octave=-1;octave<=1;++octave){
                            const int p=original+12*octave;if(p<60||p>88)continue;
                            const int distance=std::abs(p-previousMelody);
                            if(distance<best){best=distance;pitch=p;}
                        }
                    }
                    previousMelody=pitch;
                }
                add(base+step*480,pitch,step==7?420:360,step%2==0?8:-5);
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
