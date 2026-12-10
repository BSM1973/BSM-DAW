#include "LibertyMusesKitBridge.h"
#include <cassert>
#include <iostream>
#include <limits>
using namespace liberty::muses;
int main(){
 KitInventory kit;for(int i=0;i<16;++i)kit[i]={36+i,true};
 ExplicitRoutes routes{};routes[0]={64,47}; // fixture only, NOT a default production mapping
 int passed=0;
 for(int s=0;s<8;++s)for(int v=0;v<3;++v)for(int e:{0,25,50,75,100})for(int h:{0,25,50,75,100})for(double bpm:{20.,90.,120.,400.}){
  const auto g=generateGroove(Style(s),Variation(v),e,h,1234);
  const auto a=prepareKitGroove(g,kit,routes,bpm);assert(a);
  assert(a.notes.size()==g.notes.size()&&a.events.size()==2*g.notes.size());
  assert(a.frames==std::llround(16*60.*44100/bpm));
  for(const auto& n:g.notes){assert(std::any_of(a.notes.begin(),a.notes.end(),[&](auto x){return x.start960==2*n.tick&&x.length960==2*n.duration&&x.velocity==n.velocity&&x.pitch==(n.pitch==64?47:n.pitch);}));}
  for(std::size_t i=0;i<a.events.size();++i){auto x=a.events[i];assert(x.frame>=0&&x.frame<=a.frames&&x.pitch>=36&&x.pitch<=51);if(i){auto y=a.events[i-1];assert(x.frame>=y.frame);if(x.frame==y.frame)assert(!(y.on&&!x.on));}}
  ++passed;
 }
 auto check=[&](Groove g,KitInventory k,ExplicitRoutes m,double bpm,BridgeError err,int pitch=-1){auto r=prepareKitGroove(g,k,m,bpm);assert(!r&&r.error==err&&r.problemPitch==pitch&&r.notes.empty()&&r.events.empty());++passed;};
 auto g=generateGroove(Style::Afro,Variation::Essential,65,20,99);
 check(g,kit,{},120,BridgeError::MissingPad,64);
 auto bad=kit;bad[11].loaded=false;check(g,bad,routes,120,BridgeError::MissingPad,47);
 bad=kit;bad[15]={36,true};check(g,bad,routes,120,BridgeError::AmbiguousPad,36);
 auto duplicate=routes;duplicate[1]={64,49};check(g,kit,duplicate,120,BridgeError::InvalidRoute,64);
 auto invalid=routes;invalid[1]={42,128};check(g,kit,invalid,120,BridgeError::InvalidRoute,42);
 for(double bpm:{0.,19.,401.,std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::infinity()})check(g,kit,routes,bpm,BridgeError::InvalidTempo);
 auto invalidNote=g;invalidNote.notes[0].duration=0;check(invalidNote,kit,routes,120,BridgeError::InvalidGroove,invalidNote.notes[0].pitch);
 invalidNote=g;invalidNote.notes[0].tick=-1;check(invalidNote,kit,routes,120,BridgeError::InvalidGroove,invalidNote.notes[0].pitch);
 check({},kit,routes,120,BridgeError::InvalidGroove);
 bad=kit;bad[0].note=-1;check(g,bad,routes,120,BridgeError::InvalidKit,-1);
 bad=kit;bad[15]={36,false};check(g,bad,routes,120,BridgeError::AmbiguousPad,36);
 bad=kit;bad[0]={36,false};bad[15]={36,true};check(g,bad,routes,120,BridgeError::AmbiguousPad,36);
 bad=kit;bad[4].factoryTone=true;bad[11]={52,true};auto alias=routes;alias[0]={64,52};check(g,bad,alias,120,BridgeError::AmbiguousPad,52);
 bad=kit;bad[4].factoryTone=true;alias=routes;alias[0]={64,52};assert(prepareKitGroove(g,bad,alias,120));++passed;
 bad[4].loaded=false;check(g,bad,alias,120,BridgeError::MissingPad,52);
 assert(passed==2419);std::cout<<passed<<" scenarios passed\n";
}
