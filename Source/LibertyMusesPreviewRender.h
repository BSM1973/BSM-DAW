#pragma once
#include "LibertyMusesCore.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace liberty::muses {
// Offline, local reference percussion. No project state or audio-thread allocation.
inline constexpr int previewRate=44100;
inline std::vector<float> renderPulsePreview(const Groove& groove,double bpm)
{
    if(!std::isfinite(bpm)||bpm<20.||bpm>400.||groove.notes.empty()||groove.notes.size()>512)
        throw std::invalid_argument("Unsupported PULSE preview");
    constexpr double pi=3.14159265358979323846;
    constexpr std::array<int,5> pitches{{36,38,42,51,64}};
    const double samplesPerTick=60.*previewRate/(bpm*Groove::ppq);
    std::vector<float> pcm(static_cast<std::size_t>(std::llround(Groove::length*samplesPerTick)),0.f);
    std::array<std::vector<float>,5> voices;
    for(std::size_t v=0;v<voices.size();++v){
        const double lengths[]={.24,.18,.065,.24,.14};
        auto& voice=voices[v];voice.resize(static_cast<std::size_t>(previewRate*lengths[v]));
        std::uint32_t rng=12345u+static_cast<std::uint32_t>(v)*7919u;
        float lastNoise=0.f;
        for(std::size_t i=0;i<voice.size();++i){
            const double seconds=double(i)/previewRate;
            rng=rng*1664525u+1013904223u;
            const float noise=float(rng>>8)/8388608.f-1.f;
            const float high=noise-lastNoise;lastNoise=noise;
            double sample=0.;
            switch(v){
                case 0:sample=.8*std::sin(2*pi*(48.*seconds+4.*(1.-std::exp(-seconds*35.))))*std::exp(-seconds*16.);break;
                case 1:sample=(.50*noise+.28*std::sin(2*pi*175.*seconds))*std::exp(-seconds*24.);break;
                case 2:sample=.25*high*std::exp(-seconds*65.);break;
                case 3:sample=(.14*high+.12*std::sin(2*pi*3179.*seconds)+.07*std::sin(2*pi*4241.*seconds))*std::exp(-seconds*17.);break;
                case 4:sample=.55*std::sin(2*pi*(226.*seconds+.8*(1.-std::exp(-seconds*28.))))*std::exp(-seconds*29.);break;
            }
            const double fade=std::min({1.,double(i)/48.,double(voice.size()-1-i)/128.});
            voice[i]=float(sample*fade);
        }
    }
    for(const auto& n:groove.notes){
        if(n.tick<0||n.tick>=Groove::length||n.velocity<1||n.velocity>127||n.duration<=0||n.duration>Groove::length-n.tick)
            throw std::invalid_argument("Invalid PULSE note");
        auto it=std::find(pitches.begin(),pitches.end(),n.pitch);
        if(it==pitches.end())throw std::invalid_argument("Unsupported percussion pitch");
        auto& voice=voices[static_cast<std::size_t>(it-pitches.begin())];
        const auto start=static_cast<std::size_t>(std::llround(n.tick*samplesPerTick));
        const float gain=float(n.velocity)/127.f;
        for(std::size_t i=0;i<voice.size()&&start+i<pcm.size();++i)pcm[start+i]+=voice[i]*gain;
    }
    float peak=0.f;for(auto x:pcm)peak=std::max(peak,std::abs(x));
    const float gain=peak>.7f?.7f/peak:1.f;
    for(std::size_t i=0;i<pcm.size();++i){
        const float fade=std::min(1.f,float(pcm.size()-1-i)/220.f);
        pcm[i]*=gain*fade;
    }
    return pcm;
}
}
