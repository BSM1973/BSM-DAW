#include "LibertyMusesPhrase.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    int checks=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int kind=0;kind<3;++kind)
    for(int variant=0;variant<3;++variant)for(int energy:{0,25,65,100}){
        const auto p=generatePhrase({root,minor,PhraseKind(kind),variant,energy});
        assert(validPhrase(p));
        const auto scale=phraseScale(minor);
        for(const auto& n:p.notes){
            const int pc=(n.pitch-root+120)%12;
            assert(std::find(scale.begin(),scale.end(),pc)!=scale.end());
            assert(n.tick%480==0);
        }
        const auto q=generatePhrase({root,minor,PhraseKind(kind),variant,energy});
        assert(p.notes.size()==q.notes.size());
        for(size_t i=0;i<p.notes.size();++i){
            const auto& a=p.notes[i];const auto& b=q.notes[i];
            assert(a.tick==b.tick&&a.pitch==b.pitch&&a.duration==b.duration&&a.velocity==b.velocity);
        }
        ++checks;
    }
    assert(generatePhrase({-1,false,PhraseKind::Melody,0,65}).notes.empty());
    assert(generatePhrase({12,false,PhraseKind::Melody,0,65}).notes.empty());
    assert(generatePhrase({0,false,PhraseKind::Melody,3,65}).notes.empty());
    auto bad=generatePhrase({});bad.notes.front().duration=Phrase::length+1;assert(!validPhrase(bad));
    bad=generatePhrase({});bad.notes.insert(bad.notes.begin(),bad.notes.front());assert(!validPhrase(bad));
    std::cout<<"MUSES PHRASE: "<<checks<<" deterministic scale, rhythm and duration scenarios passed\n";
}
