#include "LibertyMusesPhraseBank.h"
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
    int banks=0,parts=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int energy:{0,25,65,100}){
        const auto bank=makePhraseBank(root,minor,energy);assert(bank.available);
        assert(!bank.get(-1,0)&&!bank.get(0,3));
        for(int v=0;v<3;++v){
            const auto* harmony=bank.get(1,v);const auto* bass=bank.get(2,v);
            assert(harmony&&bass);
            for(int bar=0;bar<4;++bar){
                const int start=bar*3840;
                const auto ch=std::find_if(harmony->notes.begin(),harmony->notes.end(),[&](const auto& n){return n.tick==start;});
                const auto bn=std::find_if(bass->notes.begin(),bass->notes.end(),[&](const auto& n){return n.tick==start;});
                assert(ch!=harmony->notes.end()&&bn!=bass->notes.end()&&ch->pitch%12==bn->pitch%12);
            }
            for(int k=0;k<3;++k){const auto* p=bank.get(k,v);assert(p&&validPhrase(*p));++parts;}
        }
        ++banks;
    }
    assert(!makePhraseBank(-1,false,65).available);
    int suggestions=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true}){
        ClipFacts clip;clip.available=true;clip.notes=7;
        for(int note:phraseScale(minor))clip.pitchClasses[size_t((root+note)%12)]=1;
        const auto keys=suggestPhraseKeys(clip);assert(keys.size()==24&&keys.front().covered==7);
        assert(std::any_of(keys.begin(),keys.end(),[&](auto c){return c.root==root&&c.minor==minor&&c.covered==7&&c.total==7;}));
        for(size_t i=1;i<keys.size();++i)assert(keys[i-1].covered>=keys[i].covered);
        clip.percussion=true;assert(suggestPhraseKeys(clip).empty());
        clip.percussion=false;clip.notes=8;assert(suggestPhraseKeys(clip).empty());++suggestions;
    }
    int creative=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)for(int articulation=0;articulation<3;++articulation)for(int energy:{0,100}){
        const auto bank=makePhraseBank(root,minor,energy,family,articulation);
        assert(bank.available);
        const auto scale=phraseScale(minor);
        for(int v=0;v<3;++v)for(int k=0;k<3;++k){
            const auto* part=bank.get(k,v);assert(part&&validPhrase(*part));
            for(const auto& n:part->notes){assert(std::find(scale.begin(),scale.end(),(n.pitch-root+120)%12)!=scale.end());}
            if(k==1||k==2)for(int bar=0;bar<4;++bar){
                const auto n=std::find_if(part->notes.begin(),part->notes.end(),[&](const auto& note){return note.tick==bar*3840;});
                assert(n!=part->notes.end());assert(n->pitch%12==(root+scale[size_t(phraseProgression(family,v)[size_t(bar)])])%12);
            }
            if(articulation==1){
                const auto original=generatePhrase({root,minor,PhraseKind(k),v,energy,family,0});
                assert(original.notes.size()==part->notes.size());
                for(size_t i=0;i<part->notes.size();++i)assert(part->notes[i].duration<original.notes[i].duration);
            }
            ++creative;
        }
    }
    assert(!makePhraseBank(0,false,65,3,0).available);
    assert(!makePhraseBank(0,false,65,0,-1).available);
    int adaptations=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int pc=0;pc<12;++pc){
        ClipFacts clip;clip.available=true;clip.notes=4;clip.durationWeights[size_t(pc)]=1.;
        const int chosen=suggestProgressionFamily(root,minor,clip);
        assert(chosen>=0&&chosen<3&&makePhraseBank(root,minor,65,chosen,0).available);
        assert(chosen==suggestProgressionFamily(root,minor,clip));
        clip.percussion=true;assert(suggestProgressionFamily(root,minor,clip)==0);++adaptations;
    }
    std::cout<<"MUSES CREATIVE: "<<creative<<" coordinated phrase cases, "<<adaptations<<" deterministic context rankings passed\n";
    std::cout<<"MUSES BANK: "<<banks<<" banks, "<<parts<<" coordinated parts, "<<suggestions<<" scale ranking cases passed\n";
    std::cout<<"MUSES PHRASE: "<<checks<<" deterministic scale, rhythm and duration scenarios passed\n";
}
