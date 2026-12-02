#pragma once
#include "LibertyMusesCore.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
namespace liberty::muses {
struct KitPad { int note=-1; bool loaded=false; bool factoryTone=false; };
using KitInventory=std::array<KitPad,16>;
struct PitchRoute { int source=-1, target=-1; };
using ExplicitRoutes=std::array<PitchRoute,5>;
enum class BridgeError { None, InvalidTempo, InvalidGroove, InvalidKit, MissingPad, AmbiguousPad, InvalidRoute };
struct PreparedNote { std::int64_t start960=0,length960=0; int pitch=0,velocity=0; };
struct PreviewEvent { int frame=0,pitch=0,velocity=0; bool on=false; };
struct PreparedGroove {
    BridgeError error=BridgeError::None; int problemPitch=-1, frames=0;
    std::vector<PreparedNote> notes; std::vector<PreviewEvent> events;
    explicit operator bool() const noexcept {return error==BridgeError::None;}
};
inline PreparedGroove prepareKitGroove(const Groove& groove,const KitInventory& kit,const ExplicitRoutes& routes,double bpm,int rate=44100) {
    auto fail=[](BridgeError e,int p=-1){PreparedGroove out;out.error=e;out.problemPitch=p;return out;};
    if(!std::isfinite(bpm)||bpm<20.||bpm>400.||rate<44100||rate>192000)return fail(BridgeError::InvalidTempo);
    if(groove.notes.empty()||groove.notes.size()>512)return fail(BridgeError::InvalidGroove);
    constexpr std::array<int,5> supported{{36,38,42,51,64}};
    auto known=[&](int n){return std::find(supported.begin(),supported.end(),n)!=supported.end();};
    std::array<int,128> loaded{},assigned{},mapping;mapping.fill(-1);
    for(std::size_t index=0;index<kit.size();++index) {
        const auto pad=kit[index];
        if(pad.note<0||pad.note>127)return fail(BridgeError::InvalidKit,pad.note);
        ++assigned[static_cast<std::size_t>(pad.note)];
        if(pad.loaded)++loaded[static_cast<std::size_t>(pad.note)];
        if(index==4&&pad.factoryTone&&pad.note!=52){++assigned[52];if(pad.loaded)++loaded[52];}
    }
    for(auto route:routes){
        if(route.source==-1&&route.target==-1)continue;
        if(!known(route.source)||route.target<0||route.target>127||mapping[route.source]!=-1)
            return fail(BridgeError::InvalidRoute,route.source);
        mapping[route.source]=route.target;
    }
    PreparedGroove out;
    const double samplesPerTick=60.*rate/(bpm*Groove::ppq);
    out.frames=static_cast<int>(std::llround(Groove::length*samplesPerTick));
    out.notes.reserve(groove.notes.size());out.events.reserve(groove.notes.size()*2);
    for(auto n:groove.notes){
        if(!known(n.pitch)||n.tick<0||n.tick>=Groove::length||n.duration<=0||n.duration>Groove::length-n.tick||n.velocity<1||n.velocity>127)return fail(BridgeError::InvalidGroove,n.pitch);
        const int pitch=mapping[n.pitch]<0?n.pitch:mapping[n.pitch];
        if(assigned[pitch]>1)return fail(BridgeError::AmbiguousPad,pitch);
        if(loaded[pitch]==0)return fail(BridgeError::MissingPad,pitch);
        out.notes.push_back({std::int64_t(n.tick)*2,std::int64_t(n.duration)*2,pitch,n.velocity});
        const int start=static_cast<int>(std::llround(n.tick*samplesPerTick));
        const int end=std::min(out.frames,std::max(start+1,static_cast<int>(std::llround((n.tick+n.duration)*samplesPerTick))));
        if(start>=out.frames||end<=start)return fail(BridgeError::InvalidGroove,n.pitch);
        out.events.push_back({start,pitch,n.velocity,true});out.events.push_back({end,pitch,0,false});
    }
    std::stable_sort(out.notes.begin(),out.notes.end(),[](auto a,auto b){return a.start960<b.start960;});
    std::stable_sort(out.events.begin(),out.events.end(),[](auto a,auto b){if(a.frame!=b.frame)return a.frame<b.frame;return a.on<b.on;});
    return out;
}
}
