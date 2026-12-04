#pragma once
#include "LibertyMusesPhrase.h"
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
inline PhraseBank makePhraseBank(int root,bool minor,int energy){
    PhraseBank result;
    for(int k=0;k<3;++k)for(int v=0;v<3;++v){
        auto phrase=generatePhrase({root,minor,PhraseKind(k),v,energy});
        if(!validPhrase(phrase))return {};
        result.parts[size_t(k)][size_t(v)]=std::move(phrase);
    }
    result.available=true;return result;
}
struct KeyCandidate{int root=0;bool minor=false;int covered=0,total=0;};
inline std::vector<KeyCandidate> suggestPhraseKeys(const ClipFacts& clip){
    if(!clip.available||clip.percussion||clip.notes<3||clip.notes>512)return {};
    int total=0,distinct=0;
    for(int count:clip.pitchClasses){
        if(count<0||count>512)return {};
        total+=count;if(count>0)++distinct;
    }
    if(total!=clip.notes||distinct<3)return {};
    std::vector<KeyCandidate> result;
    for(int root=0;root<12;++root)for(bool minor:{false,true}){
        int covered=0;
        for(int pitch:phraseScale(minor))covered+=clip.pitchClasses[size_t((root+pitch)%12)];
        // This is a scale-membership score, NOT a key detection probability.
        result.push_back({root,minor,covered,total});
    }
    std::stable_sort(result.begin(),result.end(),[](auto a,auto b){return a.covered>b.covered;});
    return result;
}
}
