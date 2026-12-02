#pragma once
#include "LibertyMusesCore.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace liberty::muses {
// UI-thread model only; receives transport snapshots, never reads the audio engine.
struct TransportSnapshot { double bpm=120.0, ppq=0.0; bool playing=false; };
struct Motion { double beat=0.0, glow=0.0, blink=0.0, mouth=0.0; };
inline Motion characterMotion(Activity state, TransportSnapshot transport, double elapsed, bool reducedMotion=false) noexcept {
    if (reducedMotion) return {0.0,0.35,0.0,0.0};
    const double bpm=std::isfinite(transport.bpm)?std::clamp(transport.bpm,20.0,400.0):120.0;
    const double t=std::isfinite(elapsed)?std::max(0.0,elapsed):0.0;
    const double pos=transport.playing&&std::isfinite(transport.ppq)?transport.ppq:std::fmod(t,60.0)*bpm/60.0;
    const double beat=pos-std::floor(pos);
    const double pulse=std::exp(-5.0*beat);
    const double blinkPhase=std::fmod(t,4.7);
    const double blink=blinkPhase<0.13?std::sin(3.141592653589793*blinkPhase/0.13):0.0;
    const bool active=state==Activity::Producing||state==Activity::Listening||transport.playing;
    return {beat,active?0.25+0.75*pulse:0.25+0.15*(1.0+std::sin(std::fmod(t,3.141592653589793)*2.0)),blink,
        state==Activity::Speaking?0.5+0.5*std::sin(std::fmod(t,6.283185307179586/17.0)*17.0):0.0};
}
class Session {
public:
    Muse selected() const noexcept { return selected_; }
    Activity activity() const noexcept { return activity_; }
    void select(Muse m) noexcept { if(static_cast<unsigned>(m)>=identities.size())return; selected_=m; activity_=Activity::Idle; }
    void setActivity(Activity a) noexcept { if(static_cast<unsigned>(a)<=static_cast<unsigned>(Activity::Satisfied))activity_=a; }
    Style style() const noexcept {return style_;}
    Variation variation() const noexcept {return variation_;}
    int energy() const noexcept {return energy_;}
    int human() const noexcept {return human_;}
    const Groove* proposal() const noexcept {return selected_==Muse::Pulse&&proposals_?&(*proposals_)[static_cast<size_t>(variation_)]:nullptr;}
    bool switchVariation(Variation v) noexcept {
        if(static_cast<unsigned>(v)>=3)return false;
        variation_=v;activity_=proposal()?Activity::Satisfied:Activity::Idle;return proposal()!=nullptr;
    }
    void configure(Style s, Variation v, int e, int h) noexcept {
        if(static_cast<unsigned>(s)>=8||static_cast<unsigned>(v)>=3)return;
        style_=s; variation_=v; energy_=std::clamp(e,0,100); human_=std::clamp(h,0,100); proposals_.reset(); activity_=Activity::Idle;
    }
    bool generate(std::uint32_t seed) {
        if(selected_!=Muse::Pulse)return false;
        activity_=Activity::Thinking;
        try { std::array<Groove,3> bank;
            for(size_t i=0;i<bank.size();++i){auto& g=bank[i];g=generateGroove(style_,Variation(i),energy_,human_,seed);std::stable_sort(g.notes.begin(),g.notes.end(),[](const Note& a,const Note& b){return a.tick<b.tick;});}
            proposals_=std::move(bank);activity_=Activity::Satisfied;return true; }
        catch (...) {proposals_.reset();activity_=Activity::Idle;throw;}
    }
private:
    Muse selected_=Muse::Luma;
    Activity activity_=Activity::Idle;
    Style style_=Style::Funk;
    Variation variation_=Variation::Essential;
    int energy_=65, human_=20;
    std::optional<std::array<Groove,3>> proposals_;
};
} // namespace liberty::muses
