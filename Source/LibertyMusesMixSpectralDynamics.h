#pragma once
#include "LibertyMusesMixSnapshot.h"

namespace liberty::muses {
// Detached analysis only. These are sample peaks and short-window RMS
// statistics, not true peak, LUFS, LRA or a compressor diagnosis.
struct MixDynamicsFacts {
    std::size_t completeWindows=0, activeWindows=0, fullScaleSamples=0;
    double peakDb=-160., rmsDb=-160., crestDb=0.;
    double activeRmsSpreadDb=0.;
    bool spreadAvailable=false;
};
inline MixDynamicsFacts measureMixDynamics(const float* const* pcm,
    const AudioAwarenessFacts& f) {
    MixDynamicsFacts out;
    out.peakDb=f.peakDb;out.rmsDb=f.rmsDb;out.crestDb=f.crestDb;
    out.fullScaleSamples=f.clippedSamples;
    const auto window=std::size_t(f.rate*.01);
    double quietest=0.,loudest=0.;
    for(std::size_t start=0;start+window<=f.frames;start+=window){
        ++out.completeWindows;
        double energy=0.;
        for(std::size_t ch=0;ch<2;++ch)
            for(std::size_t i=start;i<start+window;++i){
                const double v=pcm[ch][i];energy+=v*v;
            }
        const double rms=std::sqrt(energy/double(window*2));
        if(rms<1.e-4)continue; // -80 dBFS: exclude near-silent windows.
        const double db=awarenessDb(rms);
        if(out.activeWindows==0)quietest=loudest=db;
        else {quietest=std::min(quietest,db);loudest=std::max(loudest,db);}
        ++out.activeWindows;
    }
    out.spreadAvailable=!f.silent&&out.activeWindows>=4;
    if(out.spreadAvailable)out.activeRmsSpreadDb=loudest-quietest;
    return out;
}
struct MixSpectralDynamics {
    MixObservation observation;
    MixDynamicsFacts pre,post;
    double binWidthHz=0., comparedSeconds=0.;
    std::array<bool,8> bandResolved{}, bandComparable{};
};
inline std::optional<MixSpectralDynamics> analyzeMixSpectralDynamics(
    const MixSnapshotKey& captured,const MixSnapshotKey& current,
    const PrePostSnapshot& pcm,std::size_t fft=4096) {
    const auto obs=analyzeMixTrackSnapshot(captured,current,pcm,fft);
    if(!obs||!mixObservationCurrent(*obs,current))return std::nullopt;
    MixSpectralDynamics out;out.observation=*obs;
    const auto& report=obs->report;
    const float* before[]={pcm.pre[0].data(),pcm.pre[1].data()};
    const float* after[]={pcm.post[0].data()+report.alignmentSamples,
                          pcm.post[1].data()+report.alignmentSamples};
    out.pre=measureMixDynamics(before,report.pre);
    out.post=measureMixDynamics(after,report.post);
    out.binWidthHz=captured.rate/double(fft);
    out.comparedSeconds=double(report.comparedFrames)/captured.rate;
    for(std::size_t k=0;k<8;++k){
        // Conservative resolution guard: at least three FFT bin widths
        // inside the available frequency interval, not a confidence score.
        const double width=std::min(audioBandEdges[k+1],captured.rate*.5)-audioBandEdges[k];
        out.bandResolved[k]=width>=3.*out.binWidthHz;
        out.bandComparable[k]=out.bandResolved[k]&&report.matchedBandAvailable[k];
    }
    return out;
}
inline bool mixSpectralDynamicsCurrent(const MixSpectralDynamics& x,
    const MixSnapshotKey& current) noexcept {
    return mixObservationCurrent(x.observation,current);
}
}
