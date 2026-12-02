#include "LibertyMusesSession.h"
#include <cassert>
#include <iostream>
#include <limits>
int main(){using namespace liberty::muses; Session s; assert(s.selected()==Muse::Luma&&!s.generate(1)); int count=0;
for(auto id:identities){s.select(id.id);assert(s.selected()==id.id&&s.activity()==Activity::Idle);for(int a=0;a<6;++a){s.setActivity(Activity(a)); for(double bpm:{20.,60.,120.,300.,400.,std::numeric_limits<double>::quiet_NaN()})for(double ppq:{-1.25,0.,0.25,0.75,16.125,std::numeric_limits<double>::quiet_NaN()})for(bool play:{false,true}){auto m=characterMotion(s.activity(),{bpm,ppq,play},1.7);assert(m.beat>=0&&m.beat<1&&m.glow>=0&&m.glow<=1&&m.blink>=0&&m.blink<=1&&m.mouth>=0&&m.mouth<=1);auto reduced=characterMotion(s.activity(),{bpm,ppq,play},1.7,true);assert(reduced.beat==0&&reduced.blink==0&&reduced.mouth==0);++count;}}}
s.select(Muse::Pulse);for(int st=0;st<8;++st)for(int v=0;v<3;++v)for(int e:{-1,0,65,100,101})for(int h:{-1,0,20,100,101}){s.configure(Style(st),Variation(v),e,h);assert(!s.proposal());assert(s.generate(123));assert(s.activity()==Activity::Satisfied);auto g=s.proposal();assert(g&&!g->notes.empty());int previous=-1;for(auto n:g->notes){assert(n.tick>=previous&&n.tick>=0&&n.tick+n.duration<=Groove::length&&n.velocity>=1&&n.velocity<=127);previous=n.tick;}s.select(Muse::Aria);assert(!s.proposal()&&!s.generate(123));s.select(Muse::Pulse);++count;}
auto m=characterMotion(Activity::Listening,{120,4.25,true},17);assert(std::abs(m.beat-.25)<1e-12);std::cout<<count<<" scenarios passed\n";}
