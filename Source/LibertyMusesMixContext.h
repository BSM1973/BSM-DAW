#pragma once
#include "LibertyMusesMixSpectralDynamics.h"

namespace liberty::muses {
// Detached POST-FX measurements only. Spectral overlap is a review candidate,
// not proof of audible masking. Never infer a preferred mix balance.
struct MixStereoFacts {
    bool correlationAvailable=false, monoLevelAvailable=false;
    double correlation=0., monoDeltaDb=0.;
};
inline MixStereoFacts measureMixStereo(const PrePostSnapshot& pcm,
    std::size_t delay,std::size_t frames) noexcept {
    MixStereoFacts out;
    if(pcm.frames!=prePostFrames||delay>=pcm.frames||
       frames==0||frames>pcm.frames-delay)return out;
    double l2=0.,r2=0.,lr=0.,mono2=0.;
    for(std::size_t i=delay;i<delay+frames;++i){
        const double l=pcm.post[0][i],r=pcm.post[1][i];
        if(!std::isfinite(l)||!std::isfinite(r)||std::abs(l)>16.||std::abs(r)>16.)return {};
        l2+=l*l;r2+=r*r;lr+=l*r;
        const double m=.5*(l+r);mono2+=m*m;
    }
    const double mean=(l2+r2)/(2.*double(frames));
    if(mean>=1.e-8){
        out.monoLevelAvailable=true;
        out.monoDeltaDb=10.*std::log10(std::max(1.e-16,mono2/double(frames)/mean));
    }
    if(l2/double(frames)>=1.e-8&&r2/double(frames)>=1.e-8){
        out.correlationAvailable=true;
        out.correlation=std::clamp(lr/std::sqrt(l2*r2),-1.,1.);
    }
    return out;
}
struct MixContextReport {
    MixSnapshotKey a,b;
    MixStereoFacts stereoA,stereoB;
    double rmsBalanceDb=0., spectralOverlap=0.;
    bool balanceAvailable=false, overlapAvailable=false, reviewOverlap=false;
    int reviewBand=-1;
    std::array<double,8> sharedBandPower{};
    std::size_t activeA=0,activeB=0,jointActive=0;
};
inline std::optional<MixContextReport> analyzeMixContext(
    const MixSnapshotKey& a,const MixSnapshotKey& currentA,const PrePostSnapshot& pcmA,
    const MixSnapshotKey& b,const MixSnapshotKey& currentB,const PrePostSnapshot& pcmB,
    std::size_t fft=4096) {
    // Require distinct stable sources in the same project revision and the
    // same aligned interval. Do not compare unrelated or sequential captures.
    if(!sameMixSnapshot(a,currentA)||!sameMixSnapshot(b,currentB)||
       a.projectId!=b.projectId||a.revision!=b.revision||
       a.sourceId==b.sourceId||a.lane==b.lane||a.rate!=b.rate||
       a.firstFrame!=b.firstFrame||
       a.frames-a.latencySamples!=b.frames-b.latencySamples)return std::nullopt;
    const auto x=analyzeMixSpectralDynamics(a,currentA,pcmA,fft);
    const auto y=analyzeMixSpectralDynamics(b,currentB,pcmB,fft);
    if(!x||!y)return std::nullopt;
    MixContextReport out;out.a=a;out.b=b;
    const auto& af=x->observation.report.post;
    const auto& bf=y->observation.report.post;
    const auto frames=af.frames;
    out.stereoA=measureMixStereo(pcmA,a.latencySamples,frames);
    out.stereoB=measureMixStereo(pcmB,b.latencySamples,frames);
    if(af.silent||bf.silent||af.rmsDb<-60.||bf.rmsDb<-60.)return out;
    out.balanceAvailable=true;out.rmsBalanceDb=bf.rmsDb-af.rmsDb;
    const auto overlap=compareAudioAwareness(af,bf);
    if(!overlap.available)return out;
    out.overlapAvailable=true;
    const auto window=std::size_t(a.rate*.01);
    for(std::size_t start=0;start+window<=frames;start+=window){
        double ea=0.,eb=0.;
        for(std::size_t ch=0;ch<2;++ch)
            for(std::size_t i=start;i<start+window;++i){
                const double va=pcmA.post[ch][i+a.latencySamples];
                const double vb=pcmB.post[ch][i+b.latencySamples];
                ea+=va*va;eb+=vb*vb;
            }
        const bool activeA=ea/double(window*2)>=1.e-6;
        const bool activeB=eb/double(window*2)>=1.e-6;
        if(activeA)++out.activeA;
        if(activeB)++out.activeB;
        if(activeA&&activeB)++out.jointActive;
    }
    double strongest=0.;
    for(std::size_t k=0;k<8;++k){
        if(!x->bandResolved[k]||!y->bandResolved[k])continue;
        out.sharedBandPower[k]=overlap.shared[k];
        out.spectralOverlap+=overlap.shared[k];
        if(overlap.shared[k]>strongest){strongest=overlap.shared[k];out.reviewBand=int(k);}
    }
    out.spectralOverlap=std::clamp(out.spectralOverlap,0.,1.);
    // Conservative heuristic: resolved overlap + simultaneous broadband
    // activity + comparable overall levels. Not a psychoacoustic model.
    out.reviewOverlap=out.spectralOverlap>=.5&&strongest>=.2&&
        out.jointActive>=2&&2*out.jointActive>=std::min(out.activeA,out.activeB)&&
        std::abs(out.rmsBalanceDb)<=24.;
    return out;
}
inline bool mixContextCurrent(const MixContextReport& x,
    const MixSnapshotKey& a,const MixSnapshotKey& b) noexcept {
    return sameMixSnapshot(x.a,a)&&sameMixSnapshot(x.b,b);
}
}
