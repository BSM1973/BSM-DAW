#pragma once
#include "LibertyMusesFace.h"
#include <cstdint>
namespace liberty::muses {
// Acoustic mouth-shape estimation, NOT a phoneme/viseme alignment model.
// Features are derived only from PCM delivered by the voice audio source.
enum class Viseme : unsigned {Rest,Closed,Open,Rounded,Spread};
struct MouthCue{float envelope=0.f;Viseme shape=Viseme::Rest;};
inline MouthCue acousticMouth(double rms,double roughness)noexcept{
    if(!std::isfinite(rms)||!std::isfinite(roughness)||rms<.004||roughness<0.)return {};
    const float energy=float(std::clamp(rms*5.,0.,1.));
    if(energy<.075f)return {energy,Viseme::Closed};
    if(roughness<.065)return {energy,Viseme::Rounded};
    if(roughness>.38)return {energy,Viseme::Spread};
    return {energy,Viseme::Open};
}
inline std::uint32_t packMouth(MouthCue c)noexcept{
    const auto e=std::isfinite(c.envelope)?std::clamp(c.envelope,0.f,1.f):0.f;
    const auto shape=std::min(unsigned(c.shape),unsigned(Viseme::Spread));
    return (shape<<16)|std::uint32_t(e*65535.f+.5f);
}
inline MouthCue unpackMouth(std::uint32_t value)noexcept{
    return {float(value&65535u)/65535.f,Viseme(std::min(value>>16,unsigned(Viseme::Spread)))};
}
inline MouthCue freshMouth(MouthCue c,bool playing,double ageSeconds,bool reduced)noexcept{
    if(!playing||reduced||!std::isfinite(ageSeconds)||ageSeconds<0.||ageSeconds>.25||
       !std::isfinite(c.envelope)||c.envelope<0.f||c.envelope>1.f||unsigned(c.shape)>unsigned(Viseme::Spread))return {};
    return c;
}
struct MouthGeometry{float width=1.f,height=0.f;};
inline MouthGeometry mouthGeometry(MouthCue cue)noexcept{
    const float e=std::isfinite(cue.envelope)?std::clamp(cue.envelope,0.f,1.f):0.f;
    switch(cue.shape){
        case Viseme::Rest:return {1.f,0.f};
        case Viseme::Closed:return {1.05f,0.f};
        case Viseme::Rounded:return {.55f,e};
        case Viseme::Spread:return {1.35f,.48f*e};
        case Viseme::Open:return {.90f,e};
    }
    return {};
}
}
