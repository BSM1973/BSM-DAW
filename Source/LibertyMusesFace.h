#pragma once
#include "LibertyMusesSession.h"
namespace liberty::muses {
// UI-only facial poses. No allocations or access to the project/audio engine.
// The future voice engine supplies an envelope from audio actually played,
// never a synthetic oscillator or a guessed phoneme.
struct SpeechFrame {Muse speaker=Muse::Luma;bool playing=false;double envelope=0.,ageSeconds=1.;};
inline bool validSpeech(Muse m,SpeechFrame speech)noexcept{
    return speech.playing&&speech.speaker==m&&std::isfinite(speech.envelope)&&
        speech.envelope>=0.&&speech.envelope<=1.&&std::isfinite(speech.ageSeconds)&&
        speech.ageSeconds>=0.&&speech.ageSeconds<=.25;
}
struct FacePose {double eyes=.8,gaze=0.,brow=0.,smile=.3,mouth=0.,width=.7;};
inline double smoothTransition(double seconds)noexcept{
    if(!std::isfinite(seconds))return 1.;
    const double x=std::clamp(seconds/.22,0.,1.);return x*x*(3.-2.*x);
}
inline FacePose mixFace(FacePose a,FacePose b,double mix)noexcept{
    const double x=std::isfinite(mix)?std::clamp(mix,0.,1.):1.;
    auto lerp=[x](double u,double v){return u+(v-u)*x;};
    return {lerp(a.eyes,b.eyes),lerp(a.gaze,b.gaze),lerp(a.brow,b.brow),lerp(a.smile,b.smile),lerp(a.mouth,b.mouth),lerp(a.width,b.width)};
}
inline FacePose facePose(Muse id,Activity state,Motion motion,bool reduced,SpeechFrame speech={})noexcept{
    const auto index=static_cast<unsigned>(id);
    constexpr std::array<FacePose,5> personalities{{
        {.84,0.,.20,.60,0.,.80}, // LUMA: warm
        {.93,0.,.35,.38,0.,.65}, // PULSE: energetic
        {.76,-.12,.10,.55,0.,.90}, // ARIA: gentle
        {.70,0.,-.10,.22,0.,.76}, // ATLAS: calm
        {.86,.12,.02,.08,0.,.55} // NEXUS: focused
    }};
    auto f=personalities[index<personalities.size()?index:0];
    const bool spoken=validSpeech(id,speech);
    if(state==Activity::Speaking&&!spoken)state=Activity::Idle;
    switch(state){
        case Activity::Listening:f.eyes+=.12;f.brow+=.22;f.smile*=.55;break;
        case Activity::Thinking:f.eyes-=.18;f.gaze+=.30;f.brow-=.34;f.smile=-.20;break;
        case Activity::Producing:f.eyes+=.10;f.brow+=.12;f.smile=.15;break;
        case Activity::Satisfied:f.eyes-=.10;f.brow+=.08;f.smile=.85;break;
        case Activity::Speaking: f.brow+=.12;break;
        case Activity::Idle:break;
    }
    const double blink=!reduced&&std::isfinite(motion.blink)?std::clamp(motion.blink,0.,1.):0.;
    const double pulse=!reduced&&state==Activity::Listening&&std::isfinite(motion.glow)?std::clamp(motion.glow,0.,1.)*.08:0.;
    f.eyes=std::clamp((f.eyes+pulse)*(1.-blink),0.,1.);
    f.gaze=std::clamp(f.gaze,-1.,1.);f.brow=std::clamp(f.brow,-1.,1.);f.smile=std::clamp(f.smile,-1.,1.);
    // Reduced motion retains static expressions, not animated speech.
    f.mouth=spoken&&!reduced?speech.envelope:0.;
    return f;
}
}
