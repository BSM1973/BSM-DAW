#pragma once
#include "LibertyMusesMixContext.h"

namespace liberty::muses {
// Explainable, detached recommendations. Values are audition suggestions,
// not device parameters or automatically executable edits.
enum class MixAdviceKind { fullScale, headroom, signalLost, dynamicsReview,
                           spectralReview, monoReview, overlapReview };
enum class MixAdviceEvidence { measured, heuristic };
struct MixAdviceItem {
    MixAdviceKind kind=MixAdviceKind::headroom;
    MixAdviceEvidence evidence=MixAdviceEvidence::measured;
    MixSnapshotKey source;
    std::optional<MixSnapshotKey> other;
    double observed=0.;
    int band=-1;
    // Only a gain audition has a numerical range. No guessed EQ/compressor settings.
    bool gainRangeAvailable=false;
    double gainMinDb=0.,gainMaxDb=0.;
};
struct MixAdviceReport {
    MixSnapshotKey source;
    std::optional<MixSnapshotKey> other;
    std::vector<MixAdviceItem> items;
};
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
    if(!report.pre.silent&&report.post.silent)
        add(MixAdviceKind::signalLost,MixAdviceEvidence::measured,report.post.peakDb);
    if(!report.post.silent){
        if(x->post.fullScaleSamples>0||x->post.peakDb>=-1.){
            add(x->post.fullScaleSamples>0?MixAdviceKind::fullScale:MixAdviceKind::headroom,
                MixAdviceEvidence::measured,x->post.peakDb);
            // Trial attenuation at the measured point, not a reconstruction of clipped PCM.
            // Avoid proposing extreme corrections or an absolute target for a mix.
            auto& item=out.items.back();
            item.gainMaxDb=std::min(-1.,-1.-x->post.peakDb);
            item.gainMinDb=std::max(-24.,item.gainMaxDb-3.);
            item.gainRangeAvailable=item.gainMinDb<=item.gainMaxDb;
        }
        if(report.levelComparable&&x->pre.spreadAvailable&&x->post.spreadAvailable&&
           std::abs(report.crestDeltaDb)>=2.)
            add(MixAdviceKind::dynamicsReview,MixAdviceEvidence::heuristic,report.crestDeltaDb);
        if(report.spectrumComparable){
            int band=-1;double largest=0.;
            for(std::size_t k=0;k<8;++k)
                if(x->bandComparable[k]&&std::abs(report.bandShareDeltaPoints[k])>largest){
                    largest=std::abs(report.bandShareDeltaPoints[k]);band=int(k);
                }
            if(band>=0&&largest>=10.)
                add(MixAdviceKind::spectralReview,MixAdviceEvidence::heuristic,
                    report.bandShareDeltaPoints[std::size_t(band)],band);
        }
        const auto stereo=measureMixStereo(pcm,key.latencySamples,report.comparedFrames);
        if(stereo.correlationAvailable&&stereo.monoLevelAvailable&&
           stereo.correlation<-.2&&stereo.monoDeltaDb<-6.)
            add(MixAdviceKind::monoReview,MixAdviceEvidence::measured,stereo.monoDeltaDb);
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
