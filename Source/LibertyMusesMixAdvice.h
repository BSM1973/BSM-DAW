#pragma once
#include "LibertyMusesMixContext.h"

namespace liberty::muses {
// Explainable, detached recommendations. Values are audition suggestions,
// not device parameters or automatically executable edits.
enum class MixAdviceKind { fullScale, headroom, signalLost, dynamicsReview,
                           spectralReview, monoReview, overlapReview };
enum class MixAdviceEvidence { measured, heuristic };
struct MixAdviceFinding {
    MixAdviceKind kind=MixAdviceKind::headroom;
    MixAdviceEvidence evidence=MixAdviceEvidence::measured;
    double observed=0.;
    int band=-1;
    // Only a gain audition has a numerical range. No guessed EQ/compressor settings.
    bool gainRangeAvailable=false;
    double gainMinDb=0.,gainMaxDb=0.;
};
struct MixAdviceItem : MixAdviceFinding {
    MixSnapshotKey source;
    std::optional<MixSnapshotKey> other;
};
struct MixAdviceReport {
    MixSnapshotKey source;
    std::optional<MixSnapshotKey> other;
    std::vector<MixAdviceItem> items;
};
// Shared single-capture evidence. No project identity or executable intent.
inline std::vector<MixAdviceFinding> singleCaptureMixFindings(
    const PrePostReport& report,const MixDynamicsFacts& pre,const MixDynamicsFacts& post,
    const std::array<bool,8>& bandComparable,const MixStereoFacts& stereo) {
    std::vector<MixAdviceFinding> out;
    auto add=[&](MixAdviceKind kind,MixAdviceEvidence evidence,double observed,int band=-1){
        MixAdviceFinding item;item.kind=kind;item.evidence=evidence;item.observed=observed;item.band=band;
        out.push_back(item);
    };
    if(!report.pre.silent&&report.post.silent)
        add(MixAdviceKind::signalLost,MixAdviceEvidence::measured,report.post.peakDb);
    if(!report.post.silent){
        if(post.fullScaleSamples>0||post.peakDb>=-1.){
            add(post.fullScaleSamples>0?MixAdviceKind::fullScale:MixAdviceKind::headroom,
                MixAdviceEvidence::measured,post.peakDb);
            // Trial attenuation at the measured point, not a reconstruction of clipped PCM.
            // Avoid proposing extreme corrections or an absolute target for a mix.
            auto& item=out.back();
            item.gainMaxDb=std::min(-1.,-1.-post.peakDb);
            item.gainMinDb=std::max(-24.,item.gainMaxDb-3.);
            item.gainRangeAvailable=item.gainMinDb<=item.gainMaxDb;
        }
        if(report.levelComparable&&pre.spreadAvailable&&post.spreadAvailable&&
           std::abs(report.crestDeltaDb)>=2.)
            add(MixAdviceKind::dynamicsReview,MixAdviceEvidence::heuristic,report.crestDeltaDb);
        if(report.spectrumComparable){
            int band=-1;double largest=0.;
            for(std::size_t k=0;k<8;++k)
                if(bandComparable[k]&&std::abs(report.bandShareDeltaPoints[k])>largest){
                    largest=std::abs(report.bandShareDeltaPoints[k]);band=int(k);
                }
            if(band>=0&&largest>=10.)
                add(MixAdviceKind::spectralReview,MixAdviceEvidence::heuristic,
                    report.bandShareDeltaPoints[std::size_t(band)],band);
        }
        if(stereo.correlationAvailable&&stereo.monoLevelAvailable&&
           stereo.correlation<-.2&&stereo.monoDeltaDb<-6.)
            add(MixAdviceKind::monoReview,MixAdviceEvidence::measured,stereo.monoDeltaDb);
    }
    return out;
}
// Historical capture evidence cannot be promoted to a versioned intent.
struct CapturedMixAdvice {
    int lane=-1;
    std::int64_t firstFrame=0;
    PrePostReport report;
    std::vector<MixAdviceFinding> findings;
};
inline CapturedMixAdvice analyzeCapturedMixAdvice(const PrePostSnapshot& pcm,
    std::size_t fft=4096,std::size_t delay=0) {
    CapturedMixAdvice out;
    out.report=analyzePrePostSnapshot(pcm,fft,delay);
    if(!out.report.available)return out;
    out.lane=pcm.lane;out.firstFrame=pcm.firstFrame;
    const auto& report=out.report;
    const float* before[]={pcm.pre[0].data(),pcm.pre[1].data()};
    const float* after[]={pcm.post[0].data()+delay,pcm.post[1].data()+delay};
    const auto pre=measureMixDynamics(before,report.pre),post=measureMixDynamics(after,report.post);
    std::array<bool,8> comparable{};
    const double binWidth=pcm.rate/double(fft);
    for(std::size_t k=0;k<8;++k){
        const double width=std::min(audioBandEdges[k+1],pcm.rate*.5)-audioBandEdges[k];
        comparable[k]=width>=3.*binWidth&&report.matchedBandAvailable[k];
    }
    out.findings=singleCaptureMixFindings(report,pre,post,comparable,
        measureMixStereo(pcm,delay,report.comparedFrames));
    return out;
}
inline std::optional<MixAdviceReport> buildMixAdvice(
    const MixSnapshotKey& key,const MixSnapshotKey& current,const PrePostSnapshot& pcm,
    const MixSnapshotKey* other=nullptr,const MixSnapshotKey* currentOther=nullptr,
    const PrePostSnapshot* otherPcm=nullptr,std::size_t fft=4096) {
    if((other||currentOther||otherPcm)&&!(other&&currentOther&&otherPcm))return std::nullopt;
    const auto x=analyzeMixSpectralDynamics(key,current,pcm,fft);
    if(!x)return std::nullopt;
    std::optional<MixContextReport> context;
    if(other){
        context=analyzeMixContext(key,current,pcm,*other,*currentOther,*otherPcm,fft);
        if(!context)return std::nullopt;
    }
    MixAdviceReport out;out.source=key;
    if(other)out.other=*other;
    auto add=[&](MixAdviceKind kind,MixAdviceEvidence evidence,double observed,int band=-1){
        MixAdviceItem item;item.kind=kind;item.evidence=evidence;item.source=key;
        item.observed=observed;item.band=band;out.items.push_back(item);
    };
    const auto& report=x->observation.report;
    for(const auto& finding:singleCaptureMixFindings(report,x->pre,x->post,x->bandComparable,
        measureMixStereo(pcm,key.latencySamples,report.comparedFrames))){
        MixAdviceItem item;static_cast<MixAdviceFinding&>(item)=finding;item.source=key;
        out.items.push_back(item);
    }
    if(context&&context->reviewOverlap){
        add(MixAdviceKind::overlapReview,MixAdviceEvidence::heuristic,
            context->spectralOverlap,context->reviewBand);
        out.items.back().other=*other;
    }
    return out;
}
inline bool mixAdviceCurrent(const MixAdviceReport& x,const MixSnapshotKey& current,
                            const MixSnapshotKey* other=nullptr) noexcept {
    return sameMixSnapshot(x.source,current)&&
        (x.other?other&&sameMixSnapshot(*x.other,*other):other==nullptr);
}
}
