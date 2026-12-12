#pragma once
#include "LibertyMusesMixAdvice.h"

namespace liberty::muses {
// Detached POST-FX gain audition. Unlike a level-matched FX comparison,
// preserve the actual relative attenuation between A and B.
// No processor writes, routing, playback or project Undo transactions.
enum class MixTrialSelection { original, proposed };
struct MixGainIntent {
    MixSnapshotKey key;
    double relativeGainDb=0.;
};
class MixGainTrial final {
public:
    using StereoPCM=std::array<std::vector<float>,2>;
    static std::optional<MixGainTrial> prepare(
        const MixSnapshotKey& captured,const MixSnapshotKey& current,
        const PrePostSnapshot& pcm,double requestedDb,std::size_t fft=4096) {
        if(!std::isfinite(requestedDb)||requestedDb>=0.)return std::nullopt;
        const auto advice=buildMixAdvice(captured,current,pcm,nullptr,nullptr,nullptr,fft);
        if(!advice||!mixAdviceCurrent(*advice,current))return std::nullopt;
        bool permitted=false;
        for(const auto& item:advice->items)
            if((item.kind==MixAdviceKind::fullScale||item.kind==MixAdviceKind::headroom)&&
               item.evidence==MixAdviceEvidence::measured&&item.gainRangeAvailable&&
               requestedDb>=item.gainMinDb&&requestedDb<=item.gainMaxDb)
                permitted=true;
        if(!permitted)return std::nullopt;
        const std::size_t frames=captured.frames-captured.latencySamples;
        const double gain=std::pow(10.,requestedDb/20.);
        double peak=0.;
        for(std::size_t ch=0;ch<2;++ch)
            for(std::size_t i=0;i<frames;++i){
                const double v=pcm.post[ch][i+captured.latencySamples];
                if(!std::isfinite(v))return std::nullopt;
                peak=std::max(peak,std::abs(v));
            }
        if(peak<=0.||!std::isfinite(gain)||gain<=0.||gain>=1.)return std::nullopt;
        const double common=std::min(1.,.98/peak);
        MixGainTrial trial;
        trial.key=captured;trial.relativeDb=requestedDb;
        trial.monitorDb=20.*std::log10(common);
        for(std::size_t ch=0;ch<2;++ch){
            trial.original[ch].resize(frames);trial.proposed[ch].resize(frames);
            for(std::size_t i=0;i<frames;++i){
                const double v=double(pcm.post[ch][i+captured.latencySamples])*common;
                trial.original[ch][i]=float(v);
                trial.proposed[ch][i]=float(v*gain);
            }
        }
        return trial;
    }
    bool current(const MixSnapshotKey& now) const noexcept {
        return sameMixSnapshot(key,now);
    }
    const StereoPCM* samples(MixTrialSelection which,const MixSnapshotKey& now) const noexcept {
        if(!current(now))return nullptr;
        switch(which){
            case MixTrialSelection::original:return &original;
            case MixTrialSelection::proposed:return &proposed;
        }
        return nullptr;
    }
    double monitorAttenuationDb() const noexcept {return monitorDb;}
    // Explicit control-thread approval records only a detached intent.
    // The future live transaction must independently revalidate the key.
    bool approve(const MixSnapshotKey& now,bool explicitlyApproved) noexcept {
        if(!explicitlyApproved||!current(now)||approved)return false;
        approved=true;return true;
    }
    bool undoApproval(const MixSnapshotKey& now) noexcept {
        if(!current(now)||!approved)return false;
        approved=false;return true;
    }
    std::optional<MixGainIntent> approvedIntent(const MixSnapshotKey& now) const noexcept {
        if(!approved||!current(now))return std::nullopt;
        return MixGainIntent{key,relativeDb};
    }
private:
    MixGainTrial()=default;
    MixSnapshotKey key;
    double relativeDb=0.,monitorDb=0.;
    StereoPCM original,proposed;
    bool approved=false;
};
}
