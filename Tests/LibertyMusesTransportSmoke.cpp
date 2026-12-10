#include "LibertyMusesSession.h"
#include <cassert>
#include <cmath>
#include <limits>
#include <iostream>
int main(){using namespace liberty::muses;
int count=0;
for(auto id:identities)for(int bpm:{20,40,60,90,120,180,240,300,400})for(int tick=0;tick<96;++tick){
 Session s;s.select(id.id);
 double ppq=tick/24.;auto m=characterMotion(s.activity(),{double(bpm),ppq,true},11.);
 assert(std::abs(m.beat-(ppq-std::floor(ppq)))<1e-12);
 assert(std::abs(m.glow-(0.25+0.75*std::exp(-5.*m.beat)))<1e-12);
 auto m2=characterMotion(s.activity(),{double(bpm),ppq,true},999.);
 assert(m.glow==m2.glow&&m.beat==m2.beat);
 auto r=characterMotion(s.activity(),{double(bpm),ppq,true},999.,true);
 assert(r.beat==0&&r.blink==0&&r.mouth==0&&r.glow==0.35);++count;
}
int extremes=0;
for(int activity=0;activity<6;++activity)for(double elapsed:{-1.0,0.0,1e100,std::numeric_limits<double>::max(),std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()})for(bool playing:{false,true})for(bool reduced:{false,true}){
 auto m=characterMotion(Activity(activity),{120,0,playing},elapsed,reduced);
 assert(std::isfinite(m.beat)&&std::isfinite(m.glow)&&std::isfinite(m.blink)&&std::isfinite(m.mouth));
 assert(m.beat>=0&&m.beat<1&&m.glow>=0&&m.glow<=1&&m.blink>=0&&m.blink<=1&&m.mouth>=0&&m.mouth<=1);++extremes;
}
std::cout<<extremes<<" extreme motion scenarios passed\n";
std::cout<<count<<" transport scenarios passed\n";return count==4320?0:1;
}
