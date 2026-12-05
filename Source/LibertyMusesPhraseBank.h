#pragma once
#include "LibertyMusesPhrase.h"
#include "LibertyMusesStyle.h"
#include "LibertyMusesComposition.h"
#include "LibertyMusesProjectFacts.h"
namespace liberty::muses {
// Each column is an arrangement of three separate parts sharing one progression.
// No overlapping notes are merged and no project data is modified.
struct PhraseBank{
    std::array<std::array<Phrase,3>,3> parts{};
    bool available=false;
    const Phrase* get(int kind,int variant)const noexcept{
        if(!available||kind<0||kind>=3||variant<0||variant>=3)return nullptr;
        return &parts[size_t(kind)][size_t(variant)];
    }
};
// Only use a normalized, finite distribution from a bounded melodic clip.
inline bool hasWeightedMusesContext(const ClipFacts& clip) noexcept {
    if(!clip.available||clip.percussion||clip.notes<3||clip.notes>512)return false;
    double sum=0.;for(double w:clip.durationWeights){if(!std::isfinite(w)||w<0.||w>1.)return false;sum+=w;}
    return std::abs(sum-1.)<=1.e-6;
}
// Rank predefined diatonic progression families by sustained clip pitches.
inline int suggestProgressionFamily(int root,bool minor,const ClipFacts& clip){
    if(root<0||root>11||!hasWeightedMusesContext(clip))return 0;
    const auto scale=phraseScale(minor);
    double best=-1.;int selected=0;
    for(int family=0;family<3;++family){
        double score=0.;
        for(int variant=0;variant<3;++variant)for(int degree:phraseProgression(family,variant)){
            for(int tone=0;tone<3;++tone)score+=clip.durationWeights[size_t((root+scale[size_t((degree+2*tone)%7)])%12)]*(tone==0?1.5:1.);
        }
        if(score>best+1.e-9){best=score;selected=family;}
    }
    return selected;
}
inline PhraseBank makePhraseBank(int root,bool minor,int energy,int family=0,int articulation=0,bool intelligent=false,MusesStyle style=MusesStyle::Original,bool composition=false){
    PhraseBank result;
    if(!validMusesStyle(style)||(composition&&style!=MusesStyle::Soul))return result;
    for(int k=0;k<3;++k)for(int v=0;v<3;++v){
        auto phrase=generatePhrase({root,minor,PhraseKind(k),v,energy,family,articulation,intelligent});
        if(style!=MusesStyle::Original)phrase=styleMusesPhrase(std::move(phrase),root,minor,PhraseKind(k),family,v,style);
        if(composition)phrase=composeMusesPart(std::move(phrase),root,minor,PhraseKind(k),family,v);
        if(!validPhrase(phrase))return {};
        result.parts[size_t(k)][size_t(v)]=std::move(phrase);
    }
    if(style!=MusesStyle::Original)for(int v=0;v<3;++v){
        const std::array<Phrase,3> parts{{result.parts[0][size_t(v)],result.parts[1][size_t(v)],result.parts[2][size_t(v)]}};
        if(!coherentMusesArrangement(parts,root,minor,family,v,style))return {};
    }
    result.available=true;return result;
}
struct KeyCandidate{int root=0;bool minor=false;int covered=0,total=0;double durationCoverage=0.;};
inline std::vector<KeyCandidate> suggestPhraseKeys(const ClipFacts& clip){
    if(!clip.available||clip.percussion||clip.notes<3||clip.notes>512)return {};
    int total=0,distinct=0;
    for(int count:clip.pitchClasses){
        if(count<0||count>512)return {};
        total+=count;if(count>0)++distinct;
    }
    if(total!=clip.notes||distinct<3)return {};
    bool weighted=hasWeightedMusesContext(clip);
    for(size_t pc=0;pc<12;++pc)if(clip.pitchClasses[pc]==0&&clip.durationWeights[pc]>0.)weighted=false;
    std::vector<KeyCandidate> result;
    for(int root=0;root<12;++root)for(bool minor:{false,true}){
        int covered=0;double durationCoverage=0.;
        for(int pitch:phraseScale(minor)){
            const auto pc=size_t((root+pitch)%12);covered+=clip.pitchClasses[pc];
            if(weighted)durationCoverage+=clip.durationWeights[pc];
        }
        // Membership is primary; rounded sustained-note coverage breaks ties, not a key probability.
        result.push_back({root,minor,covered,total,std::clamp(durationCoverage,0.,1.)});
    }
    std::stable_sort(result.begin(),result.end(),[](auto a,auto b){
        if(a.covered!=b.covered)return a.covered>b.covered;
        return std::llround(a.durationCoverage*1000000.)>std::llround(b.durationCoverage*1000000.);
    });
    return result;
}
}
