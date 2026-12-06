#pragma once
#include "LibertyMusesPhrase.h"
#include "LibertyMusesSongAudio.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>
namespace liberty::muses {
// One bounded stereo accumulator for the whole ensemble, never a full PCM
// allocation per part. Oscillators use a recurrence, not trigonometry per sample.
inline std::unique_ptr<juce::AudioBuffer<float>> renderPhraseEnsemble(const std::array<Phrase,3>& parts,unsigned mask,double bpm,const std::atomic<bool>& cancel,std::array<float,3> levels={{1.f,1.f,1.f}}){
    for(float level:levels)if(!std::isfinite(level)||level<0.f||level>1.f)return {};
    if(mask==0||mask>7||!std::isfinite(bpm)||bpm<20.||bpm>400.||cancel.load())return {};
    for(size_t k=0;k<parts.size();++k)if((mask&(1u<<k))&&!validPhrase(parts[k]))return {};
    constexpr double rate=44100.;
    const double factor=rate*60./(bpm*Phrase::ppq);
    const int frames=int(std::lround(Phrase::length*factor));
    auto out=std::make_unique<juce::AudioBuffer<float>>(2,frames);out->clear();
    auto* left=out->getWritePointer(0);auto* right=out->getWritePointer(1);
    const bool multiple=(mask&(mask-1u))!=0;
    constexpr double pans[3][2]={{.85,.55},{.55,.85},{.7,.7}};
    for(size_t k=0;k<parts.size();++k){
        if(!(mask&(1u<<k)))continue;
        const double l=multiple?pans[k][0]:1.,r=multiple?pans[k][1]:1.;
        for(const auto& note:parts[k].notes){
            if(cancel.load())return {};
            const int start=int(std::lround(note.tick*factor)),end=std::min(frames,int(std::lround((note.tick+note.duration)*factor)));
            const double frequency=440.*std::pow(2.,(note.pitch-69)/12.);
            const double phase=6.283185307179586*frequency/rate;
            const double deltaSin=std::sin(phase),deltaCos=std::cos(phase);
            double sn=0.,cs=1.;
            const double gain=.12*note.velocity/127.*levels[k];
            for(int i=start;i<end;++i){
                const int pos=i-start;
                if((pos&1023)==0){
                    if(cancel.load())return {};
                    sn=std::sin(phase*pos);cs=std::cos(phase*pos);
                }
                const double envelope=std::min({1.,double(pos)/220.,double(end-1-i)/440.});
                // Avoid a second harmonic above Nyquist.
                const double x=gain*envelope*(sn+(frequency*2.<rate*.5?.36*sn*cs:0.));
                left[i]+=float(l*x);right[i]+=float(r*x);
                const double next=sn*deltaCos+cs*deltaSin;
                cs=cs*deltaCos-sn*deltaSin;sn=next;
            }
        }
    }
    const float peak=std::max(out->getMagnitude(0,frames),out->getMagnitude(1,frames));
    if(cancel.load()||!std::isfinite(peak)||peak<=0.f)return {};
    if(peak>.7f)out->applyGain(.7f/peak);
    return out;
}
inline std::unique_ptr<juce::AudioBuffer<float>> renderCustomSongPreview(const CustomSong& song,const SongMix& mix,double bpm,const std::atomic<bool>& cancel){
    const int frames=songPreviewFrames(song.bars,bpm);
    if(!frames||!validCustomSong(song)||!validSongMix(mix)||cancel.load())return {};
    auto out=std::make_unique<juce::AudioBuffer<float>>(2,frames);
    if(!renderCustomSongPcm(song,mix,bpm,44100,out->getWritePointer(0),out->getWritePointer(1),frames,cancel))return {};
    return out;
}
inline std::unique_ptr<juce::AudioBuffer<float>> renderPhrasePreview(const Phrase& phrase,double bpm,const std::atomic<bool>& cancel){
    return renderPhraseEnsemble({phrase,Phrase{},Phrase{}},1,bpm,cancel);
}
}
