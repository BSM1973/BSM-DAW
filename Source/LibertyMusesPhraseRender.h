#pragma once
#include "LibertyMusesPhrase.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>
namespace liberty::muses {
inline std::unique_ptr<juce::AudioBuffer<float>> renderPhrasePreview(const Phrase& phrase,double bpm,const std::atomic<bool>& cancel){
    if(!validPhrase(phrase)||!std::isfinite(bpm)||bpm<20.||bpm>400.||cancel.load())return {};
    constexpr double rate=44100.;
    const double factor=rate*60./(bpm*Phrase::ppq);
    const int frames=int(std::lround(Phrase::length*factor));
    auto out=std::make_unique<juce::AudioBuffer<float>>(2,frames);out->clear();
    auto* samples=out->getWritePointer(0);
    for(const auto& note:phrase.notes){
        if(cancel.load())return {};
        const int start=int(std::lround(note.tick*factor)),end=std::min(frames,int(std::lround((note.tick+note.duration)*factor)));
        const double frequency=440.*std::pow(2.,(note.pitch-69)/12.);
        const double phase=6.283185307179586*frequency/rate;
        const double gain=.12*note.velocity/127.;
        for(int i=start;i<end;++i){
            if(((i-start)&1023)==0&&cancel.load())return {};
            const int pos=i-start;
            const double envelope=std::min({1.,double(pos)/220.,double(end-1-i)/440.});
            samples[i]+=float(gain*envelope*(std::sin(phase*pos)+.18*std::sin(2.*phase*pos)));
        }
    }
    const float peak=out->getMagnitude(0,frames);
    if(!std::isfinite(peak)||peak<=0.f)return {};
    if(peak>.7f)out->applyGain(0,0,frames,.7f/peak);
    out->copyFrom(1,0,*out,0,0,frames);
    return out;
}
}
