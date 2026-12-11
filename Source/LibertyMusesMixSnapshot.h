#pragma once
#include "LibertyMusesAudioAwareness.h"
#include <cstdint>
#include <limits>
#include <optional>

namespace liberty::muses {
// Worker/control thread contract only. No live engine integration, network,
// automatic changes or new work in the audio callback.
enum class MixSourceKind : std::uint8_t { audioTrack, instrumentTrack, bus, master };
struct MixSnapshotKey {
    MixSourceKind kind=MixSourceKind::audioTrack;
    std::uint64_t projectId=0, sourceId=0, revision=0;
    int lane=-1;
    double rate=0.;
    std::uint8_t channels=0;
    std::int64_t firstFrame=0;
    std::size_t frames=0, latencySamples=0;
};
inline bool validMixSnapshotKey(const MixSnapshotKey& k) noexcept {
    if(k.projectId==0||k.sourceId==0||k.revision==0||
       !std::isfinite(k.rate)||k.rate<44100.||k.rate>192000.||
       (k.channels!=1&&k.channels!=2)||k.firstFrame<0||
       k.frames==0||k.frames>std::size_t(k.rate*10.)||
       k.latencySamples>=k.frames||
       k.firstFrame>std::numeric_limits<std::int64_t>::max()-std::int64_t(k.frames))
        return false;
    switch(k.kind){
        case MixSourceKind::audioTrack:
        case MixSourceKind::instrumentTrack:
        case MixSourceKind::bus: return k.lane>=0&&k.lane<512;
        case MixSourceKind::master: return k.lane==-1;
    }
    return false;
}
inline bool sameMixSnapshot(const MixSnapshotKey& a,const MixSnapshotKey& b) noexcept {
    return validMixSnapshotKey(a)&&validMixSnapshotKey(b)&&
        a.kind==b.kind&&a.projectId==b.projectId&&a.sourceId==b.sourceId&&
        a.revision==b.revision&&a.lane==b.lane&&a.rate==b.rate&&
        a.channels==b.channels&&a.firstFrame==b.firstFrame&&
        a.frames==b.frames&&a.latencySamples==b.latencySamples;
}
struct MixObservation {
    MixSnapshotKey key;
    PrePostReport report;
};
// Only adapt the currently supported stereo audio-track capture. The caller
// must supply stable identity and revision at capture time, not after analysis.
// Other source kinds are reserved until native capture support exists.
inline std::optional<MixObservation> analyzeMixTrackSnapshot(
    const MixSnapshotKey& captured,const MixSnapshotKey& current,
    const PrePostSnapshot& pcm,std::size_t fft=4096) {
    if(!sameMixSnapshot(captured,current)||captured.kind!=MixSourceKind::audioTrack||
       captured.channels!=2||captured.lane!=pcm.lane||captured.rate!=pcm.rate||
       captured.firstFrame!=pcm.firstFrame||captured.frames!=pcm.frames||
       pcm.frames!=prePostFrames||!validAwarenessFFT(fft)||
       captured.latencySamples>pcm.frames-fft)
        return std::nullopt;
    auto report=analyzePrePostSnapshot(pcm,fft,captured.latencySamples);
    if(!report.available)return std::nullopt;
    return MixObservation{captured,report};
}
// The consumer must recheck the full key before presenting an observation.
inline bool mixObservationCurrent(const MixObservation& o,const MixSnapshotKey& current) noexcept {
    return sameMixSnapshot(o.key,current)&&o.report.available&&
           validAudioAwareness(o.report.pre)&&validAudioAwareness(o.report.post)&&
           o.report.alignmentSamples==o.key.latencySamples&&
           o.report.comparedFrames==o.key.frames-o.key.latencySamples&&
           o.report.pre.rate==o.key.rate&&o.report.post.rate==o.key.rate&&
           o.report.pre.frames==o.report.comparedFrames&&
           o.report.post.frames==o.report.comparedFrames;
}
}
