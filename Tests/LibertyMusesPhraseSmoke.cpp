#include "LibertyMusesPhraseBank.h"
#include "LibertyMusesSong.h"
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
    // Exercise actual clip analysis, not only manually populated facts.
    struct TestNote{std::int64_t startTick,lengthTicks;int pitch,velocity;bool muted;int probability;};
    const std::vector<TestNote> contextNotes{{0,240,60,100,false,100},{0,240,64,100,false,100},{0,240,67,100,false,100},{241,120,62,80,false,100},{480,120,61,80,true,100},{480,120,127,100,false,0},{480,120,0,0,false,100}};
    const auto context=analyzeMusesClip(contextNotes,960,false);
    assert(context.available&&context.notes==4&&context.offGrid==1&&context.simultaneous==2&&context.density==4.);
    assert(context.lowPitch==60&&context.highPitch==67&&context.meanVelocity==95.);
    assert(std::abs(context.meanDurationBeats-.21875)<1.e-9&&std::abs(context.durationWeights[0]-2./7.)<1.e-9);
    double weightSum=0.;for(double w:context.durationWeights)weightSum+=w;assert(std::abs(weightSum-1.)<1.e-9);
    const auto percussionContext=analyzeMusesClip(contextNotes,960,true);
    assert(percussionContext.available&&percussionContext.meanVelocity==95.&&percussionContext.meanDurationBeats==context.meanDurationBeats);
    for(double w:percussionContext.durationWeights)assert(w==0.);
    auto invalidContext=contextNotes;invalidContext[0].pitch=-1;assert(!analyzeMusesClip(invalidContext,960,false).available);
    invalidContext=contextNotes;invalidContext[0].lengthTicks=961;assert(!analyzeMusesClip(invalidContext,960,false).available);
    const auto singleContext=analyzeMusesClip(std::vector<TestNote>{{0,1,127,1,false,100}},960,false);
    assert(singleContext.available&&singleContext.lowPitch==127&&singleContext.highPitch==127&&singleContext.durationWeights[7]==1.);
    // Reject malformed active note data and bound adaptive analysis.
    auto badVelocity=contextNotes;badVelocity[0].velocity=128;assert(!analyzeMusesClip(badVelocity,960,false).available);
    badVelocity[0].velocity=-1;assert(!analyzeMusesClip(badVelocity,960,false).available);
    auto badProbability=contextNotes;badProbability[0].probability=101;assert(!analyzeMusesClip(badProbability,960,false).available);
    badProbability[0].probability=-1;assert(!analyzeMusesClip(badProbability,960,false).available);
    assert(hasWeightedMusesContext(context));assert(!hasWeightedMusesContext(percussionContext));
    auto malformed=context;malformed.notes=513;assert(!hasWeightedMusesContext(malformed));
    malformed=context;malformed.durationWeights[0]=-1.;assert(!hasWeightedMusesContext(malformed));
    // Chromatic sample: equal note counts across all scales, sustained notes decide ties.
    std::vector<TestNote> chromatic;
    for(int pc=0;pc<12;++pc)chromatic.push_back({0,pc==1?900:60,60+pc,80,false,100});
    const auto chromaticFacts=analyzeMusesClip(chromatic,960,false);
    const auto ranked=suggestPhraseKeys(chromaticFacts);assert(ranked.size()==24);
    assert(ranked.front().covered==7&&ranked.back().covered==7);
    assert(ranked.front().durationCoverage>ranked.back().durationCoverage);
    for(size_t i=1;i<ranked.size();++i)assert(ranked[i-1].durationCoverage+1.e-9>=ranked[i].durationCoverage);
    auto unweighted=chromaticFacts;unweighted.durationWeights.fill(0.);
    const auto fallback=suggestPhraseKeys(unweighted);assert(fallback.size()==24&&fallback.front().root==0&&!fallback.front().minor);
    for(const auto& key:fallback)assert(key.durationCoverage==0.);
    int intelligentParts=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)for(int articulation=0;articulation<3;++articulation)for(int energy:{0,100}){
        const auto bank=makePhraseBank(root,minor,energy,family,articulation,true);
        const auto repeat=makePhraseBank(root,minor,energy,family,articulation,true);
        assert(bank.available&&repeat.available);
        const auto scale=phraseScale(minor);
        for(int v=0;v<3;++v)for(int k=0;k<3;++k){
            const auto* part=bank.get(k,v);const auto* again=repeat.get(k,v);assert(part&&again&&validPhrase(*part));
            assert(part->notes.size()==again->notes.size());
            const auto progression=phraseProgression(family,v);
            bool syncopated=false;
            for(size_t i=0;i<part->notes.size();++i){
                const auto& n=part->notes[i];const auto& m=again->notes[i];
                assert(n.tick==m.tick&&n.pitch==m.pitch&&n.duration==m.duration&&n.velocity==m.velocity);
                assert(std::find(scale.begin(),scale.end(),(n.pitch-root+120)%12)!=scale.end());
                assert(n.tick%480==0);
                const int bar=n.tick/3840,degree=progression[size_t(bar)],pc=(n.pitch-root+120)%12;
                if(k==1||(k==0&&(n.tick%960==0||n.tick%3840==3360))){
                    assert(pc==scale[size_t(degree)]||pc==scale[size_t((degree+2)%7)]||pc==scale[size_t((degree+4)%7)]);
                }
                if(k==2&&n.tick%3840==0)assert(pc==scale[size_t(degree)]);
                if(k==2&&n.tick%960!=0)syncopated=true;
                if(k==2&&i+1<part->notes.size())assert(n.tick+n.duration<=part->notes[i+1].tick);
            }
            if(k==2)assert(syncopated);
            ++intelligentParts;
        }
    }
    assert((closestMusesVoicing({{55,59,62}},{{60,64,67}})==std::array<int,3>{{59,62,67}}));
    std::cout<<"MUSES INTELLIGENT: "<<intelligentParts<<" deterministic coordinated parts passed\n";
    int styledParts=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)
    for(int articulation=0;articulation<3;++articulation)for(int energy:{0,100})for(int s=1;s<=3;++s){
        const auto style=MusesStyle(s);
        const auto bank=makePhraseBank(root,minor,energy,family,articulation,true,style);
        const auto repeat=makePhraseBank(root,minor,energy,family,articulation,true,style);
        assert(bank.available&&repeat.available);
        for(int v=0;v<3;++v){
            const std::array<Phrase,3> parts{{*bank.get(0,v),*bank.get(1,v),*bank.get(2,v)}};
            assert(coherentMusesArrangement(parts,root,minor,family,v,style));
            for(int k=0;k<3;++k){
                const auto& notes=parts[size_t(k)].notes;const auto& other=repeat.get(k,v)->notes;
                assert(notes.size()==other.size());bool shifted=false;
                for(size_t i=0;i<notes.size();++i){
                    const auto& n=notes[i];const auto& m=other[i];
                    assert(n.tick==m.tick&&n.pitch==m.pitch&&n.duration==m.duration&&n.velocity==m.velocity);
                    assert(n.tick%480<=32&&n.tick+n.duration<=((n.tick/3840)+1)*3840);
                    shifted|=n.tick%480!=0;
                    if(k!=1&&i+1<notes.size())assert(n.tick+n.duration<=notes[i+1].tick);
                }
                if(k!=1)assert(shifted);
                if(k==1)assert(notes.size()==size_t((v==1?8:4)*(s==1?3:4)));
                ++styledParts;
            }
        }
    }
    assert(!makePhraseBank(0,false,65,0,0,true,MusesStyle(99)).available);
    std::cout<<"MUSES STYLE: "<<styledParts<<" coordinated deterministic style parts passed\n";
    int compositionParts=0,counterpoints=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)
    for(int articulation=0;articulation<3;++articulation)for(int energy:{0,100}){
        const auto bank=makePhraseBank(root,minor,energy,family,articulation,true,MusesStyle::Soul,true);
        const auto repeat=makePhraseBank(root,minor,energy,family,articulation,true,MusesStyle::Soul,true);
        assert(bank.available&&repeat.available);
        const auto scale=phraseScale(minor);
        for(int v=0;v<3;++v){
            const auto progression=phraseProgression(family,v);
            for(int k=0;k<3;++k){
                const auto* part=bank.get(k,v);const auto* other=repeat.get(k,v);assert(part&&other&&validPhrase(*part));
                assert(part->notes.size()==other->notes.size());
                for(size_t i=0;i<part->notes.size();++i){
                    const auto& n=part->notes[i];const auto& m=other->notes[i];
                    assert(n.tick==m.tick&&n.pitch==m.pitch&&n.duration==m.duration&&n.velocity==m.velocity);
                    assert(std::find(scale.begin(),scale.end(),(n.pitch-root+120)%12)!=scale.end());
                    assert(n.tick+n.duration<=((n.tick/3840)+1)*3840);
                    if(k!=1&&i+1<part->notes.size())assert(n.tick+n.duration<=part->notes[i+1].tick);
                }
                if(k==1){
                    assert(part->notes.size()==size_t((v==1?8:4)*5));
                    for(int bar=0;bar<4;++bar){
                        const int ninth=scale[size_t((progression[size_t(bar)]+8)%7)];
                        assert(std::any_of(part->notes.begin(),part->notes.end(),[&](const auto& n){return n.tick==bar*3840&&(n.pitch-root+120)%12==ninth;}));
                    }
                }
                ++compositionParts;
            }
            const auto answer=makeMusesCounterpoint(*bank.get(0,v),root,minor,family,v);
            assert(validPhrase(answer)&&answer.notes.size()<=8);
            for(const auto& n:answer.notes){
                assert(n.tick%960==0&&n.pitch>=48&&n.pitch<=67);
                assert(std::find(scale.begin(),scale.end(),(n.pitch-root+120)%12)!=scale.end());
            }
            ++counterpoints;
        }
        const auto plan=makeMusesSongPlan(energy);
        for(size_t i=0;i<plan.size();++i){assert(plan[i].startBar==int(i)*4&&plan[i].variant>=0&&plan[i].variant<3&&plan[i].energy>=0&&plan[i].energy<=100);}
    }
    assert(!makePhraseBank(0,false,65,0,0,true,MusesStyle::Pop,true).available);
    assert(!validPhrase(makeMusesCounterpoint({},0,false,0,0)));
    std::cout<<"MUSES COMPOSITION: "<<compositionParts<<" parts, "<<counterpoints<<" counterpoints passed\n";
    int songs=0;
    for(int root=0;root<12;++root)for(bool minor:{false,true})for(int family=0;family<3;++family)
    for(int articulation=0;articulation<3;++articulation)for(int energy:{0,100})for(bool bridge:{false,true}){
        const auto song=makeMusesSong(root,minor,energy,family,articulation,bridge);
        const auto repeat=makeMusesSong(root,minor,energy,family,articulation,bridge);
        assert(validMusesSong(song)&&validMusesSong(repeat)&&song.bars==(bridge?20:16));
        const auto scale=phraseScale(minor);
        for(size_t k=0;k<song.tracks.size();++k){
            const auto& notes=song.tracks[k];const auto& other=repeat.tracks[k];assert(notes.size()==other.size());
            for(size_t i=0;i<notes.size();++i){
                const auto& n=notes[i];const auto& m=other[i];
                assert(n.tick==m.tick&&n.pitch==m.pitch&&n.duration==m.duration&&n.velocity==m.velocity);
                assert(std::find(scale.begin(),scale.end(),(n.pitch-root+120)%12)!=scale.end());
                assert(n.tick+n.duration<=(n.tick/Phrase::length+1)*Phrase::length);
                if(k==3)assert(n.tick>=Phrase::length&&n.tick<(song.bars/4-1)*Phrase::length);
            }
        }
        ++songs;
    }
    assert(!validMusesSong(makeMusesSong(-1,false,65,0,0,false)));
    auto broken=makeMusesSong(0,false,65,0,0,false);broken.tracks[0][0].duration=broken.bars*3840+1;assert(!validMusesSong(broken));
    std::cout<<"MUSES SONG: "<<songs<<" deterministic multitrack arrangements passed\n";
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
