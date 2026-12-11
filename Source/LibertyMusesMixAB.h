#pragma once
#include "LibertyMusesMixSnapshot.h"

namespace liberty::muses {
// Detached worker-side audition data. Never play or alter a live track here.
// The capture must have a known, externally declared latency, not an estimate.
struct MixABPreview {
    MixSnapshotKey key;
    std::size_t frames=0;
    double matchGainDb=0., commonAttenuationDb=0.;
    std::array<std::vector<float>,2> a,b;
};
inline std::optional<MixABPreview> prepareMixABPreview(
    const MixSnapshotKey& captured,const MixSnapshotKey& current,
    const PrePostSnapshot& pcm,std::size_t fft=4096) {
    const auto obs=analyzeMixTrackSnapshot(captured,current,pcm,fft);
    if(!obs||!mixObservationCurrent(*obs,current)||!obs->report.levelComparable)
        return std::nullopt;
    const auto& report=obs->report;
    // Avoid misleading comparisons for near-silent material or extreme gain
    // correction. Reject rather than silently clamp the requested match.
    if(report.pre.rmsDb<-80.||report.post.rmsDb<-80.||
       !std::isfinite(report.rmsMatchGainDb)||std::abs(report.rmsMatchGainDb)>24.)
        return std::nullopt;
    const double match=std::pow(10.,report.rmsMatchGainDb/20.);
    if(!std::isfinite(match)||match<=0.)return std::nullopt;
    double peak=0.;
    for(std::size_t ch=0;ch<2;++ch)
        for(std::size_t i=0;i<report.comparedFrames;++i){
            const double a=pcm.pre[ch][i];
            const double b=double(pcm.post[ch][i+report.alignmentSamples])*match;
            if(!std::isfinite(a)||!std::isfinite(b))return std::nullopt;
            peak=std::max(peak,std::max(std::abs(a),std::abs(b)));
        }
    if(peak<=0.||!std::isfinite(peak))return std::nullopt;
    // Equal attenuation preserves the RMS match while avoiding sample clipping
    // in the detached audition buffers. This is not a true-peak limiter.
    const double common=std::min(1.,.98/peak);
    MixABPreview out;
    out.key=captured;out.frames=report.comparedFrames;
    out.matchGainDb=report.rmsMatchGainDb;
    out.commonAttenuationDb=20.*std::log10(common);
    for(std::size_t ch=0;ch<2;++ch){
        out.a[ch].resize(out.frames);out.b[ch].resize(out.frames);
        for(std::size_t i=0;i<out.frames;++i){
            out.a[ch][i]=float(double(pcm.pre[ch][i])*common);
            out.b[ch][i]=float(double(pcm.post[ch][i+report.alignmentSamples])*match*common);
        }
    }
    return out;
}
// Call again before using detached buffers. No audio device routing here.
inline bool mixABPreviewCurrent(const MixABPreview& p,const MixSnapshotKey& current) noexcept {
    return sameMixSnapshot(p.key,current)&&p.key.kind==MixSourceKind::audioTrack&&
        p.key.channels==2&&p.key.frames==prePostFrames&&
        p.frames==p.key.frames-p.key.latencySamples&&p.frames>=1024&&
        std::isfinite(p.matchGainDb)&&std::abs(p.matchGainDb)<=24.&&
        std::isfinite(p.commonAttenuationDb)&&p.commonAttenuationDb<=0.&&
        p.a[0].size()==p.frames&&p.a[1].size()==p.frames&&
        p.b[0].size()==p.frames&&p.b[1].size()==p.frames;
}
}
