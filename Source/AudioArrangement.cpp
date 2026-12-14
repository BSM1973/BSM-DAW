#include <set>
#include <algorithm>
#include <numeric>
#include "AudioEngine.h"
#include "AudioCrossfadeCurve.h"
#include "LibertyTonalStretch.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <cmath>
#include <stdexcept>

bool AudioEngine::validAudioClip(const AudioClipMetadata& c)
{
    if(c.id.isEmpty() || !std::isfinite(c.startSeconds) || c.startSeconds<0
       || !std::isfinite(c.lengthSeconds) || c.lengthSeconds<=0
       || !std::isfinite(c.startSeconds+c.lengthSeconds)
       || !std::isfinite(c.trimStartFraction) || !std::isfinite(c.trimEndFraction)
       || c.trimStartFraction<0 || c.trimEndFraction>1 || c.trimStartFraction>=c.trimEndFraction
       || !std::isfinite(c.clipGain) || c.clipGain<0 || c.clipGain>4
       || !std::isfinite(c.clipPan) || std::abs(c.clipPan)>1.f
       || (c.gainAutomation&&!validClipAutomation(*c.gainAutomation,false))
       || (c.panAutomation&&!validClipAutomation(*c.panAutomation,true))
       || !std::isfinite(c.pitchSemitones) || std::abs(c.pitchSemitones)>48
       || !std::isfinite(c.fadeInSeconds) || c.fadeInSeconds<0
       || !std::isfinite(c.fadeOutSeconds) || c.fadeOutSeconds<0
       || !LibertyAudioCrossfade::validCurve(c.fadeInCurve)
       || !LibertyAudioCrossfade::validCurve(c.fadeOutCurve)
       || !LibertyAudioCrossfade::validCurve(c.crossfadeCurve)
       || (c.crossfadeOutCurve!=-1&&!LibertyAudioCrossfade::validCurve(c.crossfadeOutCurve))
       || !std::isfinite(c.crossfadeCenter)||c.crossfadeCenter<0.0||c.crossfadeCenter>1.0
       || !std::isfinite(c.crossfadeDurationSeconds) || c.crossfadeDurationSeconds<0
       || c.crossfadeDurationSeconds>86400.0
       || !std::isfinite(c.offsetSeconds) || c.offsetSeconds<0
       || !std::isfinite(c.envelopeLengthSeconds) || c.envelopeLengthSeconds<0
       || !std::isfinite(c.formant) || c.warp.count<0 || c.warp.count>maxWarpMarkers
       || (c.sourceBuffer && (!std::isfinite(c.sourceSampleRate) || c.sourceSampleRate<=0
           || c.sourceBuffer->getNumChannels()<1 || c.sourceBuffer->getNumSamples()<1)))return false;
    for(int i=0;i<c.warp.count;++i)
        if(!std::isfinite(c.warp.source[(size_t)i]) || !std::isfinite(c.warp.target[(size_t)i])
           || c.warp.source[(size_t)i]<0 || c.warp.target[(size_t)i]<0
           || (i>0 && (c.warp.source[(size_t)i]<=c.warp.source[(size_t)i-1]
                    || c.warp.target[(size_t)i]<=c.warp.target[(size_t)i-1])))return false;
    return true;
}
std::unique_ptr<AudioEngine::AudioTrackState> AudioEngine::prepareUniqueAudioVoice(const AudioClipMetadata& c)
{
    auto v=std::make_unique<AudioTrackState>();
    v->buffer=std::const_pointer_cast<juce::AudioBuffer<float>>(c.sourceBuffer);
    v->bufferSampleRate.store(c.sourceSampleRate);v->startSeconds.store(c.startSeconds);v->lengthSeconds.store(c.lengthSeconds);
    v->clipId=c.id;v->fileName=c.sourceName;v->clipGain.store(c.clipGain);v->clipPan.store(c.clipPan);v->clipPitch.store(c.pitchSemitones);
    v->gainAutomation=c.gainAutomation;v->panAutomation=c.panAutomation;
    v->clipReverse.store(c.reverse);v->clipMuted.store(c.muted);v->clipOffset.store(c.offsetSeconds);
    v->clipTrimStart.store(c.trimStartFraction);v->clipTrimEnd.store(c.trimEndFraction);
    v->clipFadeIn.store(c.fadeInSeconds);v->clipFadeOut.store(c.fadeOutSeconds);
    v->clipFadeInCurve.store(c.fadeInCurve);v->clipFadeOutCurve.store(c.fadeOutCurve);
    v->autoCrossfadeInStart.store(c.autoCrossfadeInStart);
    v->autoCrossfadeInEnd.store(c.autoCrossfadeInEnd);
    v->autoCrossfadeOutStart.store(c.autoCrossfadeOutStart);
    v->autoCrossfadeOutEnd.store(c.autoCrossfadeOutEnd);
    v->autoCrossfadeCurve.store(c.autoCrossfadeCurve);
    v->crossfadeCurve.store(c.crossfadeCurve);
    v->crossfadeDurationSeconds.store(c.crossfadeDurationSeconds);
    v->crossfadeCenter.store(c.crossfadeCenter);
    v->crossfadeOutCurve.store(c.crossfadeOutCurve);
    v->crossfadeEnergy.store(c.crossfadeEnergy);
    v->autoCrossfadeInCurve.store(c.autoCrossfadeInCurve);
    v->autoCrossfadeOutCurve.store(c.autoCrossfadeOutCurve);
    v->autoCrossfadeInPeer.store(c.autoCrossfadeInPeer);
    v->autoCrossfadeOutPeer.store(c.autoCrossfadeOutPeer);
    v->autoCrossfadeOverlapStart.store(c.autoCrossfadeOverlapStart);
    v->autoCrossfadeOverlapEnd.store(c.autoCrossfadeOverlapEnd);
    v->clipEnvelopeLength.store(c.envelopeLengthSeconds);v->warpFormant.store(c.formant);
    auto warp=std::make_shared<WarpMarkerSnapshot>();
    warp->enabled=c.warp.enabled;warp->mode=c.warp.mode;warp->count=c.warp.count;
    warp->source=c.warp.source;warp->target=c.warp.target;v->warpMarkerSnapshot=warp;
    v->warpEnabled.store(warp->enabled);v->warpMode.store(warp->mode);v->warpMarkerCount.store(warp->count);
    for(int i=0;i<maxWarpMarkers;++i){v->warpSourceSeconds[(size_t)i].store(warp->source[(size_t)i]);v->warpTargetSeconds[(size_t)i].store(warp->target[(size_t)i]);}
    v->spectralCache=c.spectralCache;
    v->loaded.store(c.sourceBuffer!=nullptr && c.sourceBuffer->getNumSamples()>0);
    return v;
}
std::shared_ptr<AudioEngine::AudioTrackState> AudioEngine::prepareAudioVoice(const AudioClipMetadata& c)
{
    return prepareUniqueAudioVoice(c);
}

bool AudioEngine::duplicateAudioTracksNative(const std::vector<int>& sources,std::vector<int>& destinations)
{
    if(sources.empty())return false;
    int instrumentCount=0;
    {const juce::ScopedLock lock(stateLock);instrumentCount=(int)instrumentPlayback.size();}
    return duplicateTracksNative(getAudioTrackCount(),instrumentCount,sources,{},{},{},destinations);
}

bool AudioEngine::duplicateTracksNative(int before,int expectedInstrumentCount,
        const std::vector<int>& audioSources,const std::vector<int>& instrumentSources,
        const std::map<juce::String,juce::String>& audioClipIds,const std::map<int,int>& midiClipIds,
        std::vector<int>& destinations)
{
    // Stage both graphs before publication; no original track is moved until
    // every region, controller snapshot and destination allocation succeeds.
    if(isPlaying()||getMidiCaptureTrack()>=0||before!=getAudioTrackCount()||
       before<0||before>512||expectedInstrumentCount<0||expectedInstrumentCount>512||
       audioSources.size()>(size_t)(512-before)||
       instrumentSources.size()>(size_t)(512-expectedInstrumentCount))return false;
    try
    {
        std::set<int> unique;
        std::set<juce::String> mappedAudioIds;
        for(int lane:audioSources)
            if(lane<0||lane>=before||!unique.insert(lane).second)return false;
        std::vector<std::unique_ptr<AudioTrackState>> preparedAudio,replacementAudio;
        std::vector<int> nextDestinations;
        preparedAudio.reserve(audioSources.size());replacementAudio.reserve((size_t)before+audioSources.size());
        nextDestinations.reserve(audioSources.size());
        for(int lane:audioSources)
        {
            auto regions=getArrangementAudioClips(lane);
            std::set<juce::String> clipIds;
            for(auto& c:regions)
            {
                if(!validAudioClip(c)||!clipIds.insert(c.id).second||!c.sourceBuffer)return false;
                if(!audioClipIds.empty())
                {
                    const auto found=audioClipIds.find(c.id);
                    if(found==audioClipIds.end()||found->second.isEmpty()||found->second==c.id||
                       !mappedAudioIds.insert(found->second).second)return false;
                    c.id=found->second;
                }
                else c.id=juce::Uuid().toString();
                // Exact float PCM copy, no intermediate WAV or sample-rate conversion.
                c.sourceBuffer=std::make_shared<juce::AudioBuffer<float>>(*c.sourceBuffer);
                if(c.spectralCache)c.spectralCache=std::make_shared<juce::AudioBuffer<float>>(*c.spectralCache);
                if(c.gainAutomation)c.gainAutomation=std::make_shared<ClipAutomationCurve>(*c.gainAutomation);
                if(c.panAutomation)c.panAutomation=std::make_shared<ClipAutomationCurve>(*c.panAutomation);
            }
            // Preserve the primary/secondary distinction and the computed
            // crossfade geometry instead of re-sorting the original regions.
            const bool primary=hasAudioFile(lane);
            if(primary&&regions.empty())return false;
            auto track=primary?prepareUniqueAudioVoice(regions.front()):std::make_unique<AudioTrackState>();
            if(primary)regions.erase(regions.begin());
            auto voices=std::make_shared<std::vector<std::shared_ptr<AudioTrackState>>>();
            voices->reserve(regions.size());
            for(const auto& clip:regions)voices->push_back(prepareAudioVoice(clip));
            track->clipMetadata=regions;
            track->regionVoices=voices;
            double endSeconds=0.0;
            for(const auto& clip:regions)
                endSeconds=juce::jmax(endSeconds,clip.startSeconds+clip.lengthSeconds);
            track->playbackEndSeconds.store(endSeconds,std::memory_order_release);
            const auto& original=*tracks[(size_t)lane];
            track->gain.store(original.gain.load());track->pan.store(original.pan.load());
            track->muted.store(original.muted.load());track->solo.store(original.solo.load());
            track->mixerBusRoute.store(original.mixerBusRoute.load());
            track->inputGainDb.store(original.inputGainDb.load());track->highPassHz.store(original.highPassHz.load());
            track->compressorEnabled.store(original.compressorEnabled.load());track->gateEnabled.store(original.gateEnabled.load());
            track->eqEnabled.store(original.eqEnabled.load());track->compressorThresholdDb.store(original.compressorThresholdDb.load());
            track->compressorRatio.store(original.compressorRatio.load());track->gateThresholdDb.store(original.gateThresholdDb.load());
            track->eqLowDb.store(original.eqLowDb.load());track->eqMidDb.store(original.eqMidDb.load());track->eqHighDb.store(original.eqHighDb.load());
            track->channelAB=getChannelABState(lane);
            track->contentRevision.store(1);
            track->spectralGeneration.store(1);track->spectralReadyGeneration.store(track->spectralCache?1:0);
            nextDestinations.push_back(before+(int)preparedAudio.size());
            preparedAudio.push_back(std::move(track));
        }
        std::vector<std::unique_ptr<InstrumentPlaybackState>> preparedInstrument,replacementInstrument;
        std::vector<std::pair<int,std::shared_ptr<LibertyDrumSampler>>> preparedDrums;
        preparedDrums.reserve(instrumentSources.size());
        std::map<int,juce::String> nextMidiInputs;
        {
            const juce::ScopedLock midiLock(instrumentMidiInputLock);
            nextMidiInputs=instrumentMidiInputs;
            for(size_t n=0;n<instrumentSources.size();++n)
            {
                const auto it=instrumentMidiInputs.find(instrumentSources[n]);
                const int destination=expectedInstrumentCount+(int)n;
                nextMidiInputs.erase(destination);
                if(it!=instrumentMidiInputs.end())nextMidiInputs.emplace(destination,it->second);
            }
        }
        preparedInstrument.reserve(instrumentSources.size());replacementInstrument.reserve((size_t)expectedInstrumentCount+instrumentSources.size());
        {
            const juce::ScopedLock lock(stateLock);
            if((int)instrumentPlayback.size()!=expectedInstrumentCount)return false;
            std::set<int> unique;
            for(int lane:instrumentSources)
            {
                if(lane<0||lane>=expectedInstrumentCount||!unique.insert(lane).second)return false;
                const int destination=expectedInstrumentCount+(int)preparedInstrument.size();
                if(getDrumSamplerForTrack(destination))return false;
                if(auto drums=getDrumSamplerForTrack(lane))
                {
                    const double rate=getSampleRate();
                    auto copy=drums->cloneForTrack(rate>0.?rate:44100.);
                    if(!copy)return false;
                    preparedDrums.emplace_back(destination,std::move(copy));
                }
                const auto& original=*instrumentPlayback[(size_t)lane];
                auto next=std::make_unique<InstrumentPlaybackState>();
                auto copyNotes=[&](const std::shared_ptr<InstrumentNoteSnapshot>& snapshot,
                                   std::shared_ptr<InstrumentNoteSnapshot>& output)
                {
                    auto source=std::atomic_load(&snapshot);
                    if(!source)return true;
                    output=std::make_shared<InstrumentNoteSnapshot>(*source);
                    for(auto& note:output->notes)if(note.arrangementClipId>0)
                    {
                        auto it=midiClipIds.find(note.arrangementClipId);if(it==midiClipIds.end())return false;
                        note.arrangementClipId=it->second;
                    }
                    return true;
                };
                if(!copyNotes(original.noteSnapshot,next->noteSnapshot)||
                   !copyNotes(original.arrangementSnapshot,next->arrangementSnapshot))return false;
                if(auto cc=std::atomic_load(&original.controllerSnapshot))
                    next->controllerSnapshot=std::make_shared<std::vector<InstrumentControllerPlayback>>(*cc);
                next->clipStartSeconds.store(original.clipStartSeconds.load());
                next->clipLengthSeconds.store(original.clipLengthSeconds.load());
                next->repeatStepPattern.store(original.repeatStepPattern.load());
                next->tempoBpm.store(original.tempoBpm.load());
                next->gain.store(original.gain.load());next->pan.store(original.pan.load());
                next->muted.store(original.muted.load());next->solo.store(original.solo.load());
                next->mixerBusRoute.store(original.mixerBusRoute.load());
                preparedInstrument.push_back(std::move(next));
            }
        }
        if(!audioClipIds.empty()&&mappedAudioIds.size()!=audioClipIds.size())return false;
        if(isPlaying()||getMidiCaptureTrack()>=0)return false;
        const bool running=initialised.load();if(running)deviceManager.removeAudioCallback(this);
        bool committed=false;
        {
            const juce::ScopedLock lock(stateLock);
            const juce::ScopedLock spectralGuard(spectralTrackListLock);
            if((int)tracks.size()==before&&(int)instrumentPlayback.size()==expectedInstrumentCount&&
               !isPlaying()&&getMidiCaptureTrack()<0)
            {
                if(!preparedAudio.empty())
                {
                    for(auto& track:tracks)replacementAudio.push_back(std::move(track));
                    for(auto& track:preparedAudio)replacementAudio.push_back(std::move(track));
                    tracks.swap(replacementAudio);++spectralTrackListRevision;
                }
                if(!preparedInstrument.empty())
                {
                    for(auto& state:instrumentPlayback)replacementInstrument.push_back(std::move(state));
                    for(auto& state:preparedInstrument)replacementInstrument.push_back(std::move(state));
                    instrumentPlayback.swap(replacementInstrument);
                    {const juce::ScopedLock midiLock(instrumentMidiInputLock);instrumentMidiInputs.swap(nextMidiInputs);}
                    for(auto& entry:preparedDrums)
                        std::atomic_store(&additionalDrumSamplers[(size_t)entry.first],std::move(entry.second));
                }
                committed=true;
            }
        }
        if(running)deviceManager.addAudioCallback(this);
        if(!committed)return false;
        destinations.swap(nextDestinations);
        return true;
    }
    catch(...){return false;}
}

std::vector<AudioEngine::AudioClipMetadata> AudioEngine::getArrangementAudioClips(int index) const
{
    if(!isValidTrackIndex(index))return {};
    auto clips=getAudioClips(index);
    const auto& t=*tracks[(size_t)index];
    if(t.loaded.load()){
        AudioClipMetadata c;c.id=t.clipId;c.sourceName=t.fileName;
        c.sourceBuffer=std::atomic_load(&t.buffer);c.sourceSampleRate=t.bufferSampleRate.load();
        c.startSeconds=t.startSeconds.load();c.lengthSeconds=t.lengthSeconds.load();
        c.clipGain=t.clipGain.load();c.clipPan=t.clipPan.load();c.pitchSemitones=t.clipPitch.load();
        c.gainAutomation=std::atomic_load(&t.gainAutomation);c.panAutomation=std::atomic_load(&t.panAutomation);c.reverse=t.clipReverse.load();
        c.muted=t.clipMuted.load();c.offsetSeconds=t.clipOffset.load();c.envelopeLengthSeconds=t.clipEnvelopeLength.load();
        c.trimStartFraction=t.clipTrimStart.load();c.trimEndFraction=t.clipTrimEnd.load();
        c.fadeInSeconds=t.clipFadeIn.load();c.fadeOutSeconds=t.clipFadeOut.load();
        c.fadeInCurve=t.clipFadeInCurve.load();c.fadeOutCurve=t.clipFadeOutCurve.load();
        c.autoCrossfadeInStart=t.autoCrossfadeInStart.load();
        c.autoCrossfadeInEnd=t.autoCrossfadeInEnd.load();
        c.autoCrossfadeOutStart=t.autoCrossfadeOutStart.load();
        c.autoCrossfadeOutEnd=t.autoCrossfadeOutEnd.load();
        c.autoCrossfadeOverlapStart=t.autoCrossfadeOverlapStart.load();
        c.autoCrossfadeOverlapEnd=t.autoCrossfadeOverlapEnd.load();
        c.crossfadeDurationSeconds=t.crossfadeDurationSeconds.load();
        c.crossfadeCenter=t.crossfadeCenter.load();
        c.crossfadeOutCurve=t.crossfadeOutCurve.load();
        c.crossfadeEnergy=t.crossfadeEnergy.load();
        c.autoCrossfadeInCurve=t.autoCrossfadeInCurve.load();
        c.autoCrossfadeOutCurve=t.autoCrossfadeOutCurve.load();
        c.autoCrossfadeInPeer=t.autoCrossfadeInPeer.load();
        c.autoCrossfadeOutPeer=t.autoCrossfadeOutPeer.load();
        c.crossfadeCurve=t.crossfadeCurve.load();
        c.autoCrossfadeCurve=t.autoCrossfadeCurve.load();
        c.warp=getTrackWarpSnapshot(index);c.formant=t.warpFormant.load();c.spectralCache=std::atomic_load(&t.spectralCache);
        clips.insert(clips.begin(),std::move(c));
    }
    return clips;
}
bool AudioEngine::replaceArrangementAudioClips(int index,const std::vector<AudioClipMetadata>& clips)
{
    if(!isValidTrackIndex(index))return false;
    try {
        // Reject malformed positions before sorting: NaN would violate the
        // strict ordering requirements of std::stable_sort.
        std::set<juce::String> ids;
        for(const auto& c:clips)
            if(!validAudioClip(c)||!ids.insert(c.id).second)return false;
        auto extras=clips;
        // Calculate only simple adjacent two-clip overlaps. More complex
        // layering remains untouched rather than altering audio unexpectedly.
        for(auto& c:extras){
            c.autoCrossfadeInStart=c.autoCrossfadeInEnd=-1.0;
            c.autoCrossfadeOutStart=c.autoCrossfadeOutEnd=-1.0;
            c.autoCrossfadeOverlapStart=c.autoCrossfadeOverlapEnd=-1.0;
            c.autoCrossfadeCurve=0;
            c.autoCrossfadeInCurve=c.autoCrossfadeOutCurve=-1;
            c.autoCrossfadeInPeer=c.autoCrossfadeOutPeer=-1;
        }
        std::vector<size_t> chronological(extras.size());
        std::iota(chronological.begin(),chronological.end(),size_t{0});
        std::stable_sort(chronological.begin(),chronological.end(),[&](size_t a,size_t b){
            return extras[a].startSeconds<extras[b].startSeconds;
        });
        for(size_t i=1;i<chronological.size();++i){
            auto& earlier=extras[chronological[i-1]];
            auto& later=extras[chronological[i]];
            if(!earlier.sourceBuffer || !later.sourceBuffer || earlier.muted || later.muted)
                continue;
            const double earlierEnd=earlier.startSeconds+earlier.lengthSeconds;
            const double laterEnd=later.startSeconds+later.lengthSeconds;
            // Ignore equal-start layers, containment and non-overlapping clips.
            if(!(earlier.startSeconds<later.startSeconds && later.startSeconds<earlierEnd
                 && earlierEnd<=laterEnd))continue;
            const double start=later.startSeconds,end=earlierEnd;
            bool tripleOverlap=false;
            for(size_t third=0;third<extras.size();++third){
                if(third==chronological[i-1]||third==chronological[i])continue;
                const auto& other=extras[third];
                if(other.sourceBuffer && !other.muted && other.startSeconds<end
                   && other.startSeconds+other.lengthSeconds>start){tripleOverlap=true;break;}
            }
            if(tripleOverlap)continue;
            const double overlap=end-start;
            const double wanted=later.crossfadeDurationSeconds>0.0
                ? juce::jlimit(juce::jmin(0.01,overlap),overlap,later.crossfadeDurationSeconds)
                : overlap;
            // Keep the overlap centre fixed while changing only the fade length.
            const double fadeStart=start+later.crossfadeCenter*(overlap-wanted);
            const double fadeEnd=fadeStart+wanted;
            earlier.autoCrossfadeOverlapStart=later.autoCrossfadeOverlapStart=start;
            earlier.autoCrossfadeOverlapEnd=later.autoCrossfadeOverlapEnd=end;
            earlier.autoCrossfadeOutStart=fadeStart;earlier.autoCrossfadeOutEnd=fadeEnd;
            later.autoCrossfadeInStart=fadeStart;later.autoCrossfadeInEnd=fadeEnd;
            earlier.autoCrossfadeCurve=later.crossfadeCurve;
            later.autoCrossfadeCurve=later.crossfadeCurve;
            const int outgoing=later.crossfadeOutCurve<0?later.crossfadeCurve:later.crossfadeOutCurve;
            earlier.autoCrossfadeOutCurve=outgoing;
            later.autoCrossfadeInCurve=later.crossfadeCurve;
            earlier.autoCrossfadeOutPeer=later.crossfadeEnergy?later.crossfadeCurve:-1;
            later.autoCrossfadeInPeer=later.crossfadeEnergy?outgoing:-1;
        }
        std::shared_ptr<AudioTrackState> primary;
        for(auto it=extras.begin();it!=extras.end();++it)
            if(it->sourceBuffer && it->sourceBuffer->getNumSamples()>0){primary=prepareAudioVoice(*it);extras.erase(it);break;}
        if(!primary)primary=std::make_shared<AudioTrackState>();
        // All regions were validated before computing the crossfades.
        const bool running=initialised.load();
        if(running)deviceManager.removeAudioCallback(this);
        if(!replaceAudioClips(index,extras)){if(running)deviceManager.addAudioCallback(this);return false;}
        auto& t=*tracks[(size_t)index];t.loaded.store(false);
        std::atomic_store(&t.buffer,primary->buffer);t.bufferSampleRate.store(primary->bufferSampleRate.load());
        t.startSeconds.store(primary->startSeconds.load());t.lengthSeconds.store(primary->lengthSeconds.load());
        t.fileName.swapWith(primary->fileName);t.clipId.swapWith(primary->clipId);
        t.clipGain.store(primary->clipGain.load());t.clipPan.store(primary->clipPan.load());t.clipPitch.store(primary->clipPitch.load());
        std::atomic_store(&t.gainAutomation,primary->gainAutomation);std::atomic_store(&t.panAutomation,primary->panAutomation);
        t.clipReverse.store(primary->clipReverse.load());t.clipMuted.store(primary->clipMuted.load());
        t.clipOffset.store(primary->clipOffset.load());t.clipEnvelopeLength.store(primary->clipEnvelopeLength.load());
        t.clipTrimStart.store(primary->clipTrimStart.load());t.clipTrimEnd.store(primary->clipTrimEnd.load());
        t.clipFadeIn.store(primary->clipFadeIn.load());t.clipFadeOut.store(primary->clipFadeOut.load());
        t.clipFadeInCurve.store(primary->clipFadeInCurve.load());t.clipFadeOutCurve.store(primary->clipFadeOutCurve.load());
        t.autoCrossfadeInStart.store(primary->autoCrossfadeInStart.load());
        t.autoCrossfadeInEnd.store(primary->autoCrossfadeInEnd.load());
        t.autoCrossfadeOutStart.store(primary->autoCrossfadeOutStart.load());
        t.autoCrossfadeOutEnd.store(primary->autoCrossfadeOutEnd.load());
        t.autoCrossfadeOverlapStart.store(primary->autoCrossfadeOverlapStart.load());
        t.autoCrossfadeOverlapEnd.store(primary->autoCrossfadeOverlapEnd.load());
        t.crossfadeDurationSeconds.store(primary->crossfadeDurationSeconds.load());
        t.crossfadeCenter.store(primary->crossfadeCenter.load());
        t.crossfadeOutCurve.store(primary->crossfadeOutCurve.load());
        t.crossfadeEnergy.store(primary->crossfadeEnergy.load());
        t.autoCrossfadeInCurve.store(primary->autoCrossfadeInCurve.load());
        t.autoCrossfadeOutCurve.store(primary->autoCrossfadeOutCurve.load());
        t.autoCrossfadeInPeer.store(primary->autoCrossfadeInPeer.load());
        t.autoCrossfadeOutPeer.store(primary->autoCrossfadeOutPeer.load());
        t.crossfadeCurve.store(primary->crossfadeCurve.load());
        t.autoCrossfadeCurve.store(primary->autoCrossfadeCurve.load());
        t.warpEnabled.store(primary->warpEnabled.load());t.warpMode.store(primary->warpMode.load());
        t.warpFormant.store(primary->warpFormant.load());t.warpMarkerCount.store(primary->warpMarkerCount.load());
        for(int i=0;i<maxWarpMarkers;++i){t.warpSourceSeconds[(size_t)i].store(primary->warpSourceSeconds[(size_t)i].load());t.warpTargetSeconds[(size_t)i].store(primary->warpTargetSeconds[(size_t)i].load());}
        std::atomic_store(&t.warpMarkerSnapshot,primary->warpMarkerSnapshot);
        std::atomic_store(&t.spectralCache,primary->spectralCache);
        const auto generation=t.spectralGeneration.fetch_add(1)+1;t.spectralReadyGeneration.store(primary->spectralCache?generation:generation-1);t.spectralBlend=0;t.richeTransientPrimed=false;
        t.contentRevision.fetch_add(1);t.loaded.store(primary->loaded.load());
        if(running)deviceManager.addAudioCallback(this);
        return true;
    }catch(...){return false;}
}
bool AudioEngine::promoteAudioClip(int track,const juce::String& id)
{
    auto clips=getArrangementAudioClips(track);
    const auto it=std::find_if(clips.begin(),clips.end(),[&](const auto& c){return c.id==id;});
    if(it==clips.end()||!it->sourceBuffer)return false;
    if(it==clips.begin())return true;
    std::rotate(clips.begin(),it,it+1);
    return replaceArrangementAudioClips(track,clips);
}
bool AudioEngine::splitArrangementAudioClip(int track,const juce::String& id,double seconds)
{
    auto clips=getArrangementAudioClips(track);
    for(size_t i=0;i<clips.size();++i){
        auto& left=clips[i];if(left.id!=id)continue;
        const double cut=seconds-left.startSeconds;
        if(!std::isfinite(cut)||cut<=0||cut>=left.lengthSeconds)return false;
        auto right=left;right.id=juce::Uuid().toString();right.startSeconds=seconds;
        if(left.envelopeLengthSeconds<=0)left.envelopeLengthSeconds=left.offsetSeconds+left.lengthSeconds;
        right.envelopeLengthSeconds=left.envelopeLengthSeconds;
        const double phase=cut/left.lengthSeconds;
        if(!cropClipAutomation(left.gainAutomation,0.,phase)||!cropClipAutomation(left.panAutomation,0.,phase)||
           !cropClipAutomation(right.gainAutomation,phase,1.)||!cropClipAutomation(right.panAutomation,phase,1.))return false;
        right.offsetSeconds+=cut;right.lengthSeconds-=cut;left.lengthSeconds=cut;
        clips.insert(clips.begin()+(int)i+1,std::move(right));
        return replaceArrangementAudioClips(track,clips);
    }
    return false;
}
std::shared_ptr<juce::AudioBuffer<float>> AudioEngine::renderArrangementAudioClip(const AudioClipMetadata& clip)
{
    const double rate=clip.sourceSampleRate;
    if(!clip.sourceBuffer || rate<=0 || !std::isfinite(clip.lengthSeconds) || clip.lengthSeconds<=0
       || clip.lengthSeconds*rate>32000000)return {};
    try{
        auto c=clip;c.startSeconds=0;c.muted=false;
        // Render the clip without mixing in a neighbouring region's envelope.
        c.autoCrossfadeInStart=c.autoCrossfadeInEnd=-1;
        c.autoCrossfadeOutStart=c.autoCrossfadeOutEnd=-1;
        c.autoCrossfadeOverlapStart=c.autoCrossfadeOverlapEnd=-1;
        auto voice=prepareAudioVoice(c);
        auto output=std::make_shared<juce::AudioBuffer<float>>(2,(int)std::llround(c.lengthSeconds*rate));output->clear();
        for(int offset=0;offset<output->getNumSamples();offset+=256){
            float* channels[]={output->getWritePointer(0,offset),output->getWritePointer(1,offset)};
            mixAudioVoice(*voice,1,0,rate,offset,channels,2,juce::jmin(256,output->getNumSamples()-offset),nullptr);
        }
        return output;
    }catch(...){return {};}
}
std::shared_ptr<juce::AudioBuffer<float>> AudioEngine::renderMusesTimelineWindow(const std::vector<AudioClipMetadata>& clips,double start,double seconds,double rate,const std::atomic<bool>& cancel)
{
    if(isPlaying()||clips.empty()||clips.size()>32||!std::isfinite(start)||start<0||start>86400.||
       !std::isfinite(seconds)||seconds<=0||seconds>10.||!std::isfinite(rate)||rate<44100.||rate>192000.||cancel.load())return {};
    const auto first=std::int64_t(std::llround(start*rate));
    const auto frames=int(std::llround(seconds*rate));
    if(frames<1)return {};
    try{
        auto output=std::make_shared<juce::AudioBuffer<float>>(2,frames);output->clear();
        bool found=false;
        for(const auto& clip:clips){
            if(cancel.load())return {};
            if(!validAudioClip(clip)||clip.startSeconds>86410.||clip.lengthSeconds>86410.||clip.offsetSeconds>86410.)return {};
            if(clip.muted||clip.startSeconds>=start+seconds||clip.startSeconds+clip.lengthSeconds<=start)continue;
            if(!clip.sourceBuffer||clip.sourceSampleRate<44100.||clip.sourceSampleRate>192000.||clip.sourceBuffer->getNumChannels()>2)return {};
            // The live spectral cache may not correspond to this independent
            // voice's generation. Use the existing native time-domain path.
            auto copy=clip;copy.spectralCache.reset();
            auto voice=prepareAudioVoice(copy);if(!voice)return {};
            for(int offset=0;offset<frames;offset+=256){
                if(cancel.load())return {};
                float* channels[]={output->getWritePointer(0,offset),output->getWritePointer(1,offset)};
                mixAudioVoice(*voice,1.f,0.f,rate,first+offset,channels,2,std::min(256,frames-offset),nullptr);
            }
            found=true;
        }
        return found?output:std::shared_ptr<juce::AudioBuffer<float>>{};
    }catch(...){return {};}
}
bool AudioEngine::prepareStretchedArrangementClip(const AudioClipMetadata& clip,double seconds,AudioClipMetadata& result,double pitchShift,bool preserveFormants)
{
    if(!validAudioClip(clip)||!std::isfinite(seconds)||seconds<=0||!std::isfinite(pitchShift)||std::abs(pitchShift)>12)return false;
    if(pitchShift!=0.0&&!clip.sourceBuffer)return false;
    if(!clip.sourceBuffer){auto copy=clip;copy.lengthSeconds=seconds;if(!validAudioClip(copy))return false;result=std::move(copy);return true;}
    const double rate=clip.sourceSampleRate;
    if(!std::isfinite(seconds*rate)||seconds*rate>32000000||seconds*rate<0.5)return false;
    // Render neutral region, leaving independent clip controls editable.
    auto neutral=clip;neutral.clipGain=1.f;neutral.clipPan=0.f;neutral.gainAutomation.reset();neutral.panAutomation.reset();neutral.pitchSemitones=0.0;neutral.reverse=false;
    neutral.fadeInSeconds=neutral.fadeOutSeconds=0;neutral.spectralCache.reset();
    auto source=renderArrangementAudioClip(neutral);
    if(!source)return false;
    try{
        auto output=std::make_shared<juce::AudioBuffer<float>>(2,(int)std::llround(seconds*rate));
        if(output->getNumSamples()<1)return false;
        signalsmith::stretch::SignalsmithStretch<float> stretch;stretch.presetDefault(2,rate);
        stretch.setTransposeFactor(std::pow(2.0,pitchShift/12.0));
        if(preserveFormants){stretch.setFormantFactor(1.0f,true);stretch.setFormantBase(0.0f);}
        stretch.process(source->getArrayOfReadPointers(),source->getNumSamples(),output->getArrayOfWritePointers(),output->getNumSamples());
        auto copy=clip;
        copy.sourceBuffer=output;copy.sourcePath.clear();copy.lengthSeconds=seconds;copy.offsetSeconds=0;
        copy.envelopeLengthSeconds=0;copy.trimStartFraction=0;copy.trimEndFraction=1;copy.warp={};copy.spectralCache.reset();
        if(!validAudioClip(copy))return false;
        result=std::move(copy);return true;
    }catch(...){return false;}
}

bool AudioEngine::stretchArrangementAudioClip(int track,const juce::String& id,double seconds)
{
    auto clips=getArrangementAudioClips(track);
    for(auto& clip:clips)if(clip.id==id){
        AudioClipMetadata replacement;
        if(!prepareStretchedArrangementClip(clip,seconds,replacement))return false;
        clip=std::move(replacement);return replaceArrangementAudioClips(track,clips);
    }
    return false;
}

AudioEngine::ClipRhythmAnalysis AudioEngine::analyseArrangementClipRhythm(const AudioClipMetadata& clip)
{
    ClipRhythmAnalysis result;
    // Intended for rhythmic loops; limit work on the UI thread.
    if(!validAudioClip(clip)||!clip.sourceBuffer||clip.lengthSeconds<1.5||clip.lengthSeconds>60.0)return result;
    auto neutral=clip;neutral.clipGain=1.f;neutral.clipPan=0.f;neutral.gainAutomation.reset();neutral.panAutomation.reset();neutral.pitchSemitones=0;neutral.reverse=false;
    neutral.fadeInSeconds=neutral.fadeOutSeconds=0;neutral.spectralCache.reset();
    auto source=renderArrangementAudioClip(neutral);
    if(!source)return result;
    auto rendered=neutral;rendered.sourceBuffer=source;rendered.lengthSeconds=source->getNumSamples()/clip.sourceSampleRate;
    rendered.offsetSeconds=0;rendered.trimStartFraction=0;rendered.trimEndFraction=1;rendered.warp={};
    return analyseRawClipRhythm(rendered);
}

AudioEngine::ClipRhythmAnalysis AudioEngine::analyseRawClipRhythm(const AudioClipMetadata& clip)
{
    ClipRhythmAnalysis result;
    // Pure read-only source analysis: safe for a worker, no AudioEngine lifetime.
    if(!validAudioClip(clip)||!clip.sourceBuffer||clip.lengthSeconds<1.5||clip.lengthSeconds>60.0||
       clip.warp.enabled||clip.reverse||clip.pitchSemitones!=0||clip.offsetSeconds!=0||
       clip.trimStartFraction!=0||clip.trimEndFraction!=1||
       clip.sourceSampleRate<8000||clip.sourceSampleRate>384000||
       std::abs(clip.sourceBuffer->getNumSamples()/clip.sourceSampleRate-clip.lengthSeconds)>1.0/clip.sourceSampleRate)return result;
    const auto source=clip.sourceBuffer;
    const double rate=clip.sourceSampleRate;
    const int hop=juce::jmax(1,(int)std::llround(rate*.005));
    const int size=source->getNumSamples();
    std::vector<double> envelope;
    for(int start=0;start<size;start+=hop){
        double energy=0;const int end=juce::jmin(size,start+hop);
        for(int ch=0;ch<source->getNumChannels();++ch)
            for(int i=start;i<end;++i){const double x=source->getSample(ch,i);if(!std::isfinite(x))return {};energy+=x*x;}
        envelope.push_back(std::sqrt(energy/((end-start)*source->getNumChannels())));
    }
    if(envelope.size()<4)return result;
    const double peak=*std::max_element(envelope.begin(),envelope.end());
    if(peak<.0001)return result;
    double previous=0,last=-1;
    for(size_t i=0;i<envelope.size();++i){
        const double current=envelope[i],time=i*hop/rate;
        if(current>=peak*.10&&current-previous>=peak*.08&&(last<0||time-last>=.12)){
            result.transients.push_back(time);last=time;
        }
        previous=current;
    }
    if(result.transients.size()<4)return result;
    std::vector<double> intervals;
    for(size_t i=1;i<result.transients.size();++i)intervals.push_back(result.transients[i]-result.transients[i-1]);
    auto sorted=intervals;std::sort(sorted.begin(),sorted.end());
    const double median=sorted[sorted.size()/2];
    if(median<.30||median>1.0)return result;
    size_t matching=0;double sum=0;
    for(double interval:intervals)if(std::abs(interval-median)<=.035*median){++matching;sum+=interval;}
    result.confidence=double(matching)/intervals.size();
    if(result.confidence>=.80&&matching>=3)result.bpm=60.0/(sum/matching);
    return result;
}

bool AudioEngine::prepareQuantizedArrangementClip(const AudioClipMetadata& clip,double grid,double strength,AudioClipMetadata& result)
{
    if(!validAudioClip(clip)||!clip.sourceBuffer||!std::isfinite(grid)||grid<=0||
       !std::isfinite(strength)||strength<0||strength>1||
       clip.reverse||clip.offsetSeconds!=0||clip.trimStartFraction!=0||clip.trimEndFraction!=1||
       clip.pitchSemitones!=0||clip.warp.enabled)return false;
    const double sourceDuration=clip.sourceBuffer->getNumSamples()/clip.sourceSampleRate;
    if(std::abs(sourceDuration-clip.lengthSeconds)>1.0/clip.sourceSampleRate)return false;
    const auto analysis=analyseArrangementClipRhythm(clip);
    WarpSnapshot map;
    map.enabled=true;map.mode=1; // existing short-grain percussion mode
    map.count=1;map.source[0]=map.target[0]=0;
    constexpr double spacing=.01;
    for(double onset:analysis.transients){
        if(onset<spacing||onset>clip.lengthSeconds-spacing)continue;
        // Do not silently discard a long phrase's markers at the fixed cap.
        if(map.count>=maxWarpMarkers-1)return false;
        const double absolute=clip.startSeconds+onset;
        const double snapped=std::round(absolute/grid)*grid-clip.startSeconds;
        const double target=onset+(snapped-onset)*strength;
        const double sourceSpan=onset-map.source[(size_t)map.count-1];
        const double targetSpan=target-map.target[(size_t)map.count-1];
        if(!std::isfinite(target)||targetSpan<spacing||target>=clip.lengthSeconds-spacing||
           targetSpan/sourceSpan<.25||targetSpan/sourceSpan>4)return false;
        map.source[(size_t)map.count]=onset;map.target[(size_t)map.count]=target;++map.count;
    }
    if(map.count<2)return false;
    const double sourceSpan=clip.lengthSeconds-map.source[(size_t)map.count-1];
    const double targetSpan=clip.lengthSeconds-map.target[(size_t)map.count-1];
    if(targetSpan<spacing||targetSpan/sourceSpan<.25||targetSpan/sourceSpan>4)return false;
    map.source[(size_t)map.count]=map.target[(size_t)map.count]=clip.lengthSeconds;++map.count;
    auto copy=clip;copy.warp=map;copy.spectralCache.reset();
    if(!validAudioClip(copy))return false;
    result=std::move(copy);return true;
}

bool AudioEngine::canRenderRawStretch(const AudioClipMetadata& clip) noexcept
{
    return validAudioClip(clip)&&clip.sourceBuffer&&clip.sourceSampleRate>=8000&&clip.sourceSampleRate<=192000
        &&clip.sourceBuffer->getNumChannels()<=2&&!clip.warp.enabled&&!clip.reverse
        &&clip.offsetSeconds==0&&clip.trimStartFraction==0&&clip.trimEndFraction==1
        &&clip.pitchSemitones==0
        &&std::abs(clip.sourceBuffer->getNumSamples()/clip.sourceSampleRate-clip.lengthSeconds)<=1.0/clip.sourceSampleRate;
}
bool AudioEngine::prepareRawStretchedArrangementClip(const AudioClipMetadata& clip,double seconds,AudioClipMetadata& result)
{
    if(!canRenderRawStretch(clip)||!std::isfinite(seconds)||seconds<=0||
       seconds/clip.lengthSeconds<.25||seconds/clip.lengthSeconds>4)return false;
    const double count=seconds*clip.sourceSampleRate;
    if(!std::isfinite(count)||count<1||count>16000000)return false;
    try{
        const auto& input=*clip.sourceBuffer;
        const float* channels[]={input.getReadPointer(0),input.getReadPointer(input.getNumChannels()-1)};
        auto output=std::make_shared<juce::AudioBuffer<float>>(2,(int)std::llround(count));
        signalsmith::stretch::SignalsmithStretch<float> stretch;
        stretch.presetDefault(2,clip.sourceSampleRate);stretch.setTransposeFactor(1.0);
        stretch.process(channels,input.getNumSamples(),output->getArrayOfWritePointers(),output->getNumSamples());
        for(int ch=0;ch<2;++ch)for(int i=0;i<output->getNumSamples();++i)
            if(!std::isfinite(output->getSample(ch,i)))return false;
        auto copy=clip;copy.sourceBuffer=output;copy.sourcePath.clear();copy.lengthSeconds=seconds;
        copy.envelopeLengthSeconds=0;copy.warp={};copy.spectralCache.reset();
        if(!validAudioClip(copy))return false;
        result=std::move(copy);return true;
    }catch(...){return false;}
}

bool AudioEngine::prepareTonalArrangementClip(const AudioClipMetadata& clip,double seconds,AudioClipMetadata& result,
    const std::atomic<bool>* cancel,double* fundamental)
{
    if(!canRenderRawStretch(clip)||!std::isfinite(seconds)||seconds<=0||
       seconds/clip.lengthSeconds<.25||seconds/clip.lengthSeconds>4)return false;
    const double count=seconds*clip.sourceSampleRate;
    if(!std::isfinite(count)||count<1||count>16000000)return false;
    try{
        const auto& source=*clip.sourceBuffer;
        const auto detected=LibertyTonal::estimate(source.getReadPointer(0),source.getNumSamples(),clip.sourceSampleRate,cancel);
        if(detected.samples<=0)return false;
        if(source.getNumChannels()==2){
            const auto right=LibertyTonal::estimate(source.getReadPointer(1),source.getNumSamples(),clip.sourceSampleRate,cancel);
            if(right.samples<=0||std::abs(right.samples-detected.samples)>.015*detected.samples)return false;
        }
        const float* inputs[]={source.getReadPointer(0),source.getReadPointer(source.getNumChannels()-1)};
        auto output=std::make_shared<juce::AudioBuffer<float>>(2,(int)std::llround(count));
        if(!LibertyTonal::render(inputs,source.getNumSamples(),output->getArrayOfWritePointers(),
            output->getNumSamples(),2,detected.samples,cancel))return false;
        auto copy=clip;copy.sourceBuffer=output;copy.sourcePath.clear();copy.lengthSeconds=seconds;
        copy.envelopeLengthSeconds=0;copy.warp={};copy.spectralCache.reset();
        if(!validAudioClip(copy))return false;
        if(fundamental)*fundamental=clip.sourceSampleRate/detected.samples;
        result=std::move(copy);return true;
    }catch(...){return false;}
}

bool AudioEngine::prepareMelodicArrangementClip(const AudioClipMetadata& clip,double seconds,AudioClipMetadata& result,
    const std::atomic<bool>* cancel,double* vibratoHz,double* vibratoDepthCents)
{
    if(!canRenderRawStretch(clip)||clip.sourceBuffer->getNumChannels()!=1||clip.lengthSeconds>20||
       !std::isfinite(seconds)||seconds<=0||seconds/clip.lengthSeconds<.25||seconds/clip.lengthSeconds>4)return false;
    const double count=seconds*clip.sourceSampleRate;
    if(!std::isfinite(count)||count<1||count>16000000)return false;
    try{
        const auto& input=*clip.sourceBuffer;
        const auto contour=LibertyTonal::track(input.getReadPointer(0),input.getNumSamples(),clip.sourceSampleRate,cancel);
        if(contour.periods.empty())return false;
        auto output=std::make_shared<juce::AudioBuffer<float>>(2,(int)std::llround(count));
        if(!LibertyTonal::renderMelody(input.getReadPointer(0),input.getNumSamples(),output->getWritePointer(0),
            output->getNumSamples(),contour,cancel))return false;
        output->copyFrom(1,0,*output,0,0,output->getNumSamples());
        auto copy=clip;copy.sourceBuffer=output;copy.sourcePath.clear();copy.lengthSeconds=seconds;
        copy.envelopeLengthSeconds=0;copy.warp={};copy.spectralCache.reset();
        if(!validAudioClip(copy))return false;
        if(vibratoHz)*vibratoHz=contour.vibratoHz;
        if(vibratoDepthCents)*vibratoDepthCents=contour.vibratoDepthCents;
        result=std::move(copy);return true;
    }catch(...){return false;}
}
