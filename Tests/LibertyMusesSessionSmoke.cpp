#include "LibertyMusesSession.h"
#include "LibertyMusesFace.h"
#include <cassert>
#include <iostream>
#include <limits>
int main(){using namespace liberty::muses; Session s; assert(s.selected()==Muse::Luma&&!s.generate(1)); int count=0;
for(auto id:identities){s.select(id.id);assert(s.selected()==id.id&&s.activity()==Activity::Idle);for(int a=0;a<6;++a){s.setActivity(Activity(a)); for(double bpm:{20.,60.,120.,300.,400.,std::numeric_limits<double>::quiet_NaN()})for(double ppq:{-1.25,0.,0.25,0.75,16.125,std::numeric_limits<double>::quiet_NaN()})for(bool play:{false,true}){auto m=characterMotion(s.activity(),{bpm,ppq,play},1.7);assert(m.beat>=0&&m.beat<1&&m.glow>=0&&m.glow<=1&&m.blink>=0&&m.blink<=1&&m.mouth>=0&&m.mouth<=1);auto reduced=characterMotion(s.activity(),{bpm,ppq,play},1.7,true);assert(reduced.beat==0&&reduced.blink==0&&reduced.mouth==0);++count;}}}
s.select(Muse::Pulse);for(int st=0;st<8;++st)for(int v=0;v<3;++v)for(int e:{-1,0,65,100,101})for(int h:{-1,0,20,100,101}){s.configure(Style(st),Variation(v),e,h);assert(!s.proposal());assert(s.generate(123));assert(s.activity()==Activity::Satisfied);auto g=s.proposal();assert(g&&!g->notes.empty());int previous=-1;for(auto n:g->notes){assert(n.tick>=previous&&n.tick>=0&&n.tick+n.duration<=Groove::length&&n.velocity>=1&&n.velocity<=127);previous=n.tick;}s.select(Muse::Aria);assert(!s.proposal()&&!s.generate(123));s.select(Muse::Pulse);++count;}
s.configure(Style::Rock,Variation::Essential,65,20);assert(s.generate(123));const auto original=*s.proposal();assert(s.switchVariation(Variation::Expressive));assert(s.switchVariation(Variation::Alternative));assert(s.switchVariation(Variation::Essential));assert(s.proposal()->notes.size()==original.notes.size());for(size_t i=0;i<original.notes.size();++i){auto a=original.notes[i],b=s.proposal()->notes[i];assert(a.tick==b.tick&&a.pitch==b.pitch&&a.velocity==b.velocity&&a.duration==b.duration);}s.configure(Style::Jazz,Variation::Essential,65,20);assert(!s.switchVariation(Variation::Alternative)&&!s.proposal());
// Stress A/B/C selection without regenerating or mutating saved proposals.
s.configure(Style::Metal,Variation::Essential,85,40);assert(s.generate(42));
std::array<Groove,3> bank;
for(int v=0;v<3;++v){assert(s.switchVariation(Variation(v)));bank[v]=*s.proposal();}
for(int i=0;i<3000;++i){const auto v=(i*17)%3;assert(s.switchVariation(Variation(v)));
const auto& g=*s.proposal();assert(g.notes.size()==bank[v].notes.size());
for(size_t n=0;n<g.notes.size();++n){const auto a=g.notes[n],b=bank[v].notes[n];assert(a.tick==b.tick&&a.pitch==b.pitch&&a.velocity==b.velocity&&a.duration==b.duration);}}
int faceChecks=0;
for(auto id:identities)for(int a=0;a<6;++a)for(bool reduced:{false,true})
for(double level:{0.,.25,.5,1.,-1.,2.,std::numeric_limits<double>::quiet_NaN()})
for(double age:{0.,.1,.25,.251,1.,-1.,std::numeric_limits<double>::infinity()}){
 const SpeechFrame speech{id.id,true,level,age};
 const auto motion=characterMotion(Activity(a),{120,4.25,true},17,reduced);
 const auto f=facePose(id.id,Activity(a),motion,reduced,speech);
 assert(std::isfinite(f.eyes)&&f.eyes>=0&&f.eyes<=1&&std::abs(f.gaze)<=1&&std::abs(f.brow)<=1&&std::abs(f.smile)<=1);
 assert(f.mouth==(!reduced&&validSpeech(id.id,speech)?level:0.));
 assert(facePose(id.id,Activity::Speaking,motion,reduced).mouth==0.);
 auto wrong=speech;wrong.speaker=Muse((int(id.id)+1)%5);
 assert(facePose(id.id,Activity::Speaking,motion,reduced,wrong).mouth==0.);
 auto stopped=speech;stopped.playing=false;
 assert(facePose(id.id,Activity::Speaking,motion,reduced,stopped).mouth==0.);
 ++faceChecks;
}
for(int i=0;i<=220;++i){
 const auto x=smoothTransition(i/1000.);
 assert(x>=0&&x<=1);
 if(i)assert(x>=smoothTransition((i-1)/1000.));
 const auto f=mixFace(FacePose{},FacePose{1.,1.,1.,1.,1.,1.},x);
 assert(f.mouth==x&&f.eyes>=.8&&f.eyes<=1.);
}
assert(smoothTransition(0.)==0.&&smoothTransition(.22)==1.);
assert(smoothTransition(-1.)==0.&&smoothTransition(std::numeric_limits<double>::quiet_NaN())==1.);
std::cout<<faceChecks<<" face and speech telemetry cases passed; 221 transition samples\\n";
auto m=characterMotion(Activity::Listening,{120,4.25,true},17);assert(std::abs(m.beat-.25)<1e-12);std::cout<<count<<" scenarios passed\n";}
