#include <set>
#include "AudioEngine.h"
#include "LibertyPacedWait.h"
#include <type_traits>
#include "PolyphonicStepGridTransport.h"
#include "AudioCrossfadeCurve.h"
#include "LibertyRepitchFilter.h"
#include "MixConsoleMeter.h"

// PERFORM contributes audio to this engine-owned hardware callback. It never
// registers its own AudioIODeviceCallback.
void renderLibertyPerformAudio(AudioEngine*, float* const*, int, int);
void appendLibertyPerformMidi(AudioEngine*,int,juce::MidiBuffer&,int);
float getLibertyPerformInstrumentMacro(AudioEngine*) noexcept;
void processLibertyPerformFinalMix(AudioEngine*,float* const*,int,int);
void processLibertyRecordingInput(AudioEngine*, const float* const*, int, int);
#include "PluginHost.h"
#include "LibertySpectralWarp.h"
#include "OneKnobEffects.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <chrono>
#include <cstdio>
#include <array>
#if defined(__APPLE__)
#include <time.h>
#endif

AudioEngine::AudioEngine()
{
    for(auto& word:groupMacroCCWords)word.store(0,std::memory_order_relaxed);
    for(auto& word:groupMacroSignCCWords)word.store(0,std::memory_order_relaxed);
    (void)LibertyRepitch::filter(); // initialise coefficient table before any callback
    tracks.reserve(initialAudioTracks);
    for (int i = 0; i < initialAudioTracks; ++i)
        tracks.push_back(std::make_unique<AudioTrackState>());
    spectralWorker = std::thread([this] { runSpectralWorker(); });
}
AudioEngine::~AudioEngine()
{
    spectralWorkerStop.store(true, std::memory_order_release);
    if (spectralWorker.joinable()) spectralWorker.join();
    shutdown();
}

void AudioEngine::runSpectralWorker()
{
    // The audio callback never takes spectralTrackListLock. Snapshot source
    // ownership and scalar settings while protected; compute FFT after
    // releasing the lock so track editing cannot wait for an entire render.
    while (!spectralWorkerStop.load(std::memory_order_acquire))
    {
        std::size_t count = 0;
        {
            const juce::ScopedLock guard(spectralTrackListLock);
            count = tracks.size();
        }
        for (std::size_t index = 0; index < count
             && !spectralWorkerStop.load(std::memory_order_acquire); ++index)
        {
            std::shared_ptr<WarpMarkerSnapshot> markers;
            std::shared_ptr<juce::AudioBuffer<float>> source;
            std::uint64_t listRevision = 0;
            std::uint64_t generation = 0;
            double pitch = 0.0, formant = 0.0;
            {
                const juce::ScopedLock guard(spectralTrackListLock);
                if (index >= tracks.size()) continue;
                auto& track = *tracks[index];
                markers = std::atomic_load(&track.warpMarkerSnapshot);
                // Avoid touching PCM shared ownership on inactive/non-spectral tracks.
                if (!markers || !markers->enabled || markers->count != 2
                    || (markers->mode != 0 && markers->mode != 2))
                    continue;
                source = std::atomic_load(&track.buffer);
                if (!source || source->getNumSamples() < LibertySpectralWarp::fftSize)
                    continue;
                generation = track.spectralGeneration.load(std::memory_order_acquire);
                if (generation == track.spectralReadyGeneration.load(std::memory_order_acquire))
                    continue;
                listRevision = spectralTrackListRevision;
                pitch = track.clipPitch.load(std::memory_order_relaxed);
                formant = markers->mode == 2
                    ? track.warpFormant.load(std::memory_order_relaxed) : 0.0;
            }

            const double sourceDuration = markers->source[1] - markers->source[0];
            const double targetDuration = markers->target[1] - markers->target[0];
            if (sourceDuration <= 0.0 || targetDuration <= 0.0) continue;
            const double ratio = targetDuration / sourceDuration;
            if (ratio < 0.25 || ratio > 4.0) continue;
            try
            {
                spectralFftStarts.fetch_add(1, std::memory_order_release);
                auto result = std::make_shared<juce::AudioBuffer<float>>(
                    LibertySpectralWarp::render(*source, ratio, pitch, formant));
                const bool validRender=result->getNumSamples()>1&&result->getNumChannels()==source->getNumChannels();
                const juce::ScopedLock guard(spectralTrackListLock);
                // An add/remove invalidates every snapshot, even if a new
                // track happens to reuse the same memory address (ABA).
                if (listRevision != spectralTrackListRevision || index >= tracks.size())
                    continue;
                auto& track = *tracks[index];
                if (generation != track.spectralGeneration.load(std::memory_order_acquire))
                    continue;
                // Failed renders stay on the granular path. Mark this
                // generation handled to avoid an endless expensive retry.
                if(!validRender)result.reset();
                std::atomic_store(&track.spectralCache, std::move(result));
                track.spectralReadyGeneration.store(generation, std::memory_order_release);
            }
            catch (...) { /* Preserve granular playback as the fallback. */ }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
}

bool AudioEngine::initialise()
{
    // Playback must not open live hardware inputs by default. The stable Liberty
    // engine used 0 inputs / 2 outputs; opening eight inputs can create a
    // hardware monitoring feedback loop on interfaces such as the Studio 1824C.
    const auto error = deviceManager.initialiseWithDefaultDevices(0, 2);
    if (error.isNotEmpty()) { const juce::ScopedLock lock(stateLock); lastError = error; initialised.store(false); return false; }
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr) { const juce::ScopedLock lock(stateLock); lastError = "No audio output device is available."; initialised.store(false); return false; }
    liveMidiCollector.reset(device->getCurrentSampleRate());
    pianoPreviewCollector.reset(device->getCurrentSampleRate());
    const auto midiDevices = juce::MidiInput::getAvailableDevices();
    if (selectedMidiInput.isEmpty() && !midiDevices.isEmpty())
        selectedMidiInput = midiDevices.getFirst().identifier;
    for (const auto& midiDevice : midiDevices)
    {
        const bool selected = true; // All devices available for per-instrument routing.
        deviceManager.setMidiInputDeviceEnabled(midiDevice.identifier, selected);
        if (selected)
            deviceManager.addMidiInputDeviceCallback(midiDevice.identifier, this);
    }
    deviceManager.addAudioCallback(this);
    { const juce::ScopedLock lock(stateLock); deviceName = device->getName(); lastError.clear(); }
    // addAudioCallback calls audioDeviceAboutToStart before callbacks begin.
    // Avoid preparing processors again while audio is already running.
    initialised.store(true);
    return true;
}

bool AudioEngine::initialiseForPhysicalQualification(const juce::String& backend,const juce::String& output,double rate,int frames)
{
    if(isInitialised()||isAudioDeviceRunning()||isPlaying())return false;
    const auto fail=[&](const juce::String& error){
        deviceManager.closeAudioDevice();
        const juce::ScopedLock lock(stateLock);lastError=error;return false;
    };
    if(backend.isEmpty()||output.isEmpty()||!std::isfinite(rate)||rate<=0.||frames<=0)
        return fail("Invalid requested hardware configuration.");
    bool available=false;
    for(auto* type:deviceManager.getAvailableDeviceTypes()){
        if(type->getTypeName()!=backend)continue;
        type->scanForDevices();
        available=type->getDeviceNames(false).contains(output);
        break;
    }
    if(!available)return fail("Requested output device/backend not found.");
    // JUCE 8 DEVICESETUP explicitly selects the requested type, with no
    // automatic fallback. Zero input channels, and no MIDI device callbacks.
    juce::XmlElement setup("DEVICESETUP");
    setup.setAttribute("deviceType",backend);
    setup.setAttribute("audioOutputDeviceName",output);
    setup.setAttribute("audioInputDeviceName",juce::String{});
    setup.setAttribute("audioDeviceRate",rate);
    setup.setAttribute("audioDeviceBufferSize",frames);
    setup.setAttribute("audioDeviceInChans","0");
    setup.setAttribute("audioDeviceOutChans","11");
    const auto error=deviceManager.initialise(0,2,&setup,false);
    if(error.isNotEmpty())return fail(error);
    auto* device=deviceManager.getCurrentAudioDevice();
    if(!device||!device->isOpen()||device->getTypeName()!=backend||
       deviceManager.getAudioDeviceSetup().outputDeviceName!=output||
       std::abs(device->getCurrentSampleRate()-rate)>.01||
       device->getCurrentBufferSizeSamples()!=frames||
       device->getActiveOutputChannels().countNumberOfSetBits()!=2||
       device->getActiveInputChannels().countNumberOfSetBits()!=0)
        return fail("Driver did not accept the exact requested output-only configuration.");
    deviceManager.addAudioCallback(this);
    {const juce::ScopedLock lock(stateLock);deviceName=device->getName();lastError.clear();}
    initialised.store(true);
    return true;
}

void AudioEngine::beginMidiCapture(int instrumentTrack) noexcept
{
    const juce::ScopedLock lock(midiCaptureLock);
    capturedMidiEvents.clear();
    midiCaptureStartMs = juce::Time::getMillisecondCounterHiRes();
    midiCaptureTrack.store(instrumentTrack, std::memory_order_release);
}

std::vector<AudioEngine::CapturedMidiEvent> AudioEngine::endMidiCapture()
{
    const juce::ScopedLock lock(midiCaptureLock);
    midiCaptureTrack.store(-1, std::memory_order_release);
    return std::move(capturedMidiEvents);
}

std::uint64_t AudioEngine::advanceGroupMacroCCWord(std::uint64_t old,int value,int format) noexcept
{
    value=juce::jlimit(0,127,value);
    const int delta=value==0||value==64?0:value<64?value:format==1?64-value:value-128;
    const auto total=static_cast<std::uint32_t>(old>>7)+static_cast<std::uint32_t>(delta);
    const std::uint64_t serial=((old>>39)+1)&0x1ffffffULL;
    return (serial<<39)|(static_cast<std::uint64_t>(total)<<7)|static_cast<std::uint64_t>(value);
}
void AudioEngine::handleIncomingMidiMessage(juce::MidiInput* source, const juce::MidiMessage& message)
{
    // A single atomic word for real MIDI Learn (no allocation, GUI or
    // mutex in the external MIDI callback).
    if(message.isController() || message.isNoteOn())
    {
        const auto serial=performMidiLearnSerial.fetch_add(1,std::memory_order_relaxed)+1;
        const int kind=message.isController()?1:2;
        const int number=message.isController()?message.getControllerNumber():message.getNoteNumber();
        const int value=message.isController()?message.getControllerValue():
                        juce::jlimit(0,127,(int)std::lround(message.getVelocity()*127.f));
        const std::uint64_t packed=((std::uint64_t)serial<<32)|
            ((std::uint64_t)kind<<24)|
            ((std::uint64_t)message.getChannel()<<16)|
            ((std::uint64_t)number<<8)|(std::uint64_t)value;
        performMidiLearnEvent.store(packed,std::memory_order_release);
        if(kind==1){
            auto& word=groupMacroCCWords[(size_t)((message.getChannel()-1)*128+number)];
            auto old=word.load(std::memory_order_relaxed);
            while(!word.compare_exchange_weak(old,advanceGroupMacroCCWord(old,value),std::memory_order_release,std::memory_order_relaxed)){}
            auto& signWord=groupMacroSignCCWords[(size_t)((message.getChannel()-1)*128+number)];
            old=signWord.load(std::memory_order_relaxed);
            while(!signWord.compare_exchange_weak(old,advanceGroupMacroCCWord(old,value,1),std::memory_order_release,std::memory_order_relaxed)){}
            groupMacroLearnEvent.store(packed,std::memory_order_release);
        }
    }
    const juce::String sourceId = source != nullptr ? source->getIdentifier() : juce::String();
    const int monitored = monitoredInstrumentTrack.load(std::memory_order_acquire);
    const int capturing = midiCaptureTrack.load(std::memory_order_acquire);
    const int primaryDrumLane=drumSamplerTrack.load(std::memory_order_acquire);
    // Route learned triggers only to the selected monitored drum instance;
    // preserve the legacy primary fallback when monitoring another instrument.
    const int drumLane=hasNativeDrumSamplerForTrack(monitored)?monitored:primaryDrumLane;
    bool learnedDrumEvent=false;
    if(drumLane>=0&&(getInstrumentMidiInput(drumLane).isEmpty()
        ||getInstrumentMidiInput(drumLane)==sourceId))
        if(auto sampler=getDrumSamplerForTrack(drumLane))
            learnedDrumEvent=sampler->routeLearnedMidi(message);
    if (monitored >= 0 && (getInstrumentMidiInput(monitored).isEmpty() || getInstrumentMidiInput(monitored) == sourceId)
        && !(learnedDrumEvent&&monitored==drumLane))
        liveMidiCollector.addMessageToQueue(message);
    if (capturing >= 0 && (getInstrumentMidiInput(capturing).isEmpty() || getInstrumentMidiInput(capturing) == sourceId)
        && (message.isNoteOn() || message.isNoteOff()))
    {
        const juce::ScopedLock lock(midiCaptureLock);
        if (midiCaptureTrack.load(std::memory_order_relaxed) >= 0)
            capturedMidiEvents.push_back({message, juce::jmax(0.0, (juce::Time::getMillisecondCounterHiRes() - midiCaptureStartMs) / 1000.0)});
    }
}

void AudioEngine::setInstrumentMidiInput(int track, const juce::String& identifier)
{
    if (track < 0) return;
    const juce::ScopedLock lock(instrumentMidiInputLock);
    instrumentMidiInputs[track] = identifier;
}

juce::String AudioEngine::getInstrumentMidiInput(int track) const
{
    const juce::ScopedLock lock(instrumentMidiInputLock);
    const auto it = instrumentMidiInputs.find(track);
    return it == instrumentMidiInputs.end() ? juce::String() : it->second;
}

void AudioEngine::selectMidiInput(const juce::String& identifier)
{
    selectedMidiInput = identifier;
    // Legacy global choice remains available in settings, but devices stay
    // enabled so that individual instrument tracks can use different inputs.
    for (const auto& device : juce::MidiInput::getAvailableDevices())
    {
        deviceManager.removeMidiInputDeviceCallback(device.identifier, this);
        deviceManager.setMidiInputDeviceEnabled(device.identifier, true);
        deviceManager.addMidiInputDeviceCallback(device.identifier, this);
    }
    liveMidiCollector.reset(juce::jmax(1.0, sampleRate.load(std::memory_order_relaxed)));
    pianoPreviewCollector.reset(juce::jmax(1.0, sampleRate.load(std::memory_order_relaxed)));
}

void AudioEngine::shutdown()
{
    for (const auto& midiDevice : juce::MidiInput::getAvailableDevices())
        deviceManager.removeMidiInputDeviceCallback(midiDevice.identifier, this);
    monitoredInstrumentTrack.store(-1, std::memory_order_release);
    instrumentResumePending.store(false, std::memory_order_release);
    instrumentPanicPending.store(false, std::memory_order_release);
    playing.store(false);
    if (initialised.exchange(false)) deviceManager.removeAudioCallback(this);
    deviceManager.closeAudioDevice();
    sampleRate.store(0.0); bufferSize.store(0); outputChannels.store(0); transportSamples.store(0); projectExtraLengthSeconds.store(0.0);
    playbackClockBaseSeconds.store(0.0, std::memory_order_relaxed);
    playbackClockStartMilliseconds.store(0.0, std::memory_order_relaxed);
    midiPlaybackNoteCount.store(0, std::memory_order_release);
    midiClipStartSeconds.store(0.0, std::memory_order_relaxed);
    midiClipLengthSeconds.store(0.0, std::memory_order_relaxed);
    midiTrackMuted.store(false, std::memory_order_relaxed);
    midiTrackSolo.store(false, std::memory_order_relaxed);
    for (auto& trackPtr : tracks)
    {
        auto& track = *trackPtr;
        track.loaded.store(false, std::memory_order_release);
        track.lengthSeconds.store(0.0); track.bufferSampleRate.store(0.0); track.startSeconds.store(0.0);
        track.warpEnabled.store(false, std::memory_order_relaxed);
        track.warpMode.store(0, std::memory_order_relaxed);
        track.warpMarkerCount.store(0, std::memory_order_relaxed);
        std::atomic_store(&track.warpMarkerSnapshot, std::shared_ptr<WarpMarkerSnapshot>{});
        std::atomic_store(&track.buffer, std::shared_ptr<juce::AudioBuffer<float>>{}); track.fileName.clear();
    }
}

juce::String AudioEngine::getDeviceName() const { const juce::ScopedLock lock(stateLock); return deviceName; }
juce::String AudioEngine::getLastError() const { const juce::ScopedLock lock(stateLock); return lastError; }

std::int64_t AudioEngine::getProjectLengthSamples() const noexcept
{
    const auto rate = sampleRate.load();
    if (rate <= 0.0) return 0;
    std::int64_t length = 0;
    for (const auto& trackPtr : tracks)
    {
        const auto& track = *trackPtr;
        // Round the published maximum at the current device rate, without shared ownership in the callback.
        length=juce::jmax(length,(std::int64_t)std::llround(track.playbackEndSeconds.load(std::memory_order_acquire)*rate));
        if (!track.loaded.load(std::memory_order_acquire)) continue;
        // loaded is published after the primary PCM and timing metadata.
        // Length needs only the times, not another shared buffer reference.
        const auto start = static_cast<std::int64_t>(std::llround(track.startSeconds.load() * rate));
        const auto duration = static_cast<std::int64_t>(std::llround(track.lengthSeconds.load() * rate));
        length = juce::jmax(length, start + duration);
    }
    const auto extraLength = static_cast<std::int64_t>(std::llround(projectExtraLengthSeconds.load(std::memory_order_relaxed) * rate));
    length = juce::jmax(length, extraLength);
    // Give the message-thread loop handler time to seek before the audio
    // callback automatically stops at the last instrument clip.
    const auto loopEnd = loopTransportEndSeconds.load(std::memory_order_relaxed);
    if (loopEnd > 0.0)
        length = juce::jmax(length, static_cast<std::int64_t>(std::llround((loopEnd + 0.5) * rate)));
    return length;
}

void AudioEngine::setCurrentTimeSeconds(double seconds) noexcept
{
    const auto rate = sampleRate.load();
    if (rate <= 0.0) return;
    const auto requested = static_cast<std::int64_t>(std::llround(juce::jmax(0.0, seconds) * rate));
    const auto projectLength = getProjectLengthSamples();
    const auto clamped = projectLength > 0
        ? juce::jlimit<std::int64_t>(0, projectLength, requested)
        : juce::jmax<std::int64_t>(0, requested);
    transportSamples.store(clamped, std::memory_order_relaxed);
    instrumentPanicPending.store(true, std::memory_order_release);
    if (playing.load(std::memory_order_relaxed))
    {
        instrumentResumePending.store(true, std::memory_order_release);
        playbackClockBaseSeconds.store(static_cast<double>(clamped) / rate, std::memory_order_relaxed);
        playbackClockStartMilliseconds.store(juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
    }
}

double AudioEngine::getCurrentTimeSeconds() const noexcept
{
    const auto rate = sampleRate.load();
    if (rate <= 0.0) return 0.0;
    const auto transportSeconds = static_cast<double>(transportSamples.load(std::memory_order_relaxed)) / rate;
    if (!playing.load(std::memory_order_relaxed)) return transportSeconds;
    const auto elapsedSeconds = juce::jmax(0.0,
        (juce::Time::getMillisecondCounterHiRes() - playbackClockStartMilliseconds.load(std::memory_order_relaxed)) / 1000.0);
    const auto clockSeconds = playbackClockBaseSeconds.load(std::memory_order_relaxed) + elapsedSeconds;
    const auto projectLength = getProjectLengthSamples();
    if (projectLength > 0)
        return juce::jmin(static_cast<double>(projectLength) / rate, juce::jmax(transportSeconds, clockSeconds));
    return juce::jmax(transportSeconds, clockSeconds);
}

void AudioEngine::setMidiNotes(const std::vector<MidiEngine::NoteEvent>& notes,
                               double clipStartSeconds,
                               double clipLengthSeconds,
                               double tempoBpm) noexcept
{
    const auto rate = juce::jmax(1.0, tempoBpm);
    const auto start = juce::jmax(0.0, clipStartSeconds);
    const auto length = juce::jmax(0.0, clipLengthSeconds);
    const auto count = std::min(notes.size(), maxMidiPlaybackNotes);
    midiClipStartSeconds.store(start, std::memory_order_relaxed);
    midiClipLengthSeconds.store(length, std::memory_order_relaxed);
    midiTempoBpm.store(rate, std::memory_order_relaxed);
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& note = notes[i];
        const auto noteStart = MidiEngine::tickToSeconds(note.startTick, rate);
        const auto noteEnd = MidiEngine::tickToSeconds(note.startTick + note.lengthTicks, rate);
        const auto frequency = 440.0 * std::pow(2.0, (static_cast<int>(note.pitch) - 69) / 12.0);
        const auto amplitude = 0.045f * (static_cast<float>(note.velocity) / 127.0f);
        midiPlaybackNotes[i].startSeconds.store(noteStart, std::memory_order_relaxed);
        midiPlaybackNotes[i].endSeconds.store(noteEnd, std::memory_order_relaxed);
        midiPlaybackNotes[i].frequency.store(frequency, std::memory_order_relaxed);
        midiPlaybackNotes[i].amplitude.store(amplitude, std::memory_order_relaxed);
    }
    midiPlaybackNoteCount.store(count, std::memory_order_release);
}

void AudioEngine::setInstrumentTrackControllers(int instrumentTrack,
    const std::vector<MidiEngine::ControllerEvent>& events, double tempoBpm) noexcept
{
    if (instrumentTrack < 0) return;
    try
    {
        ensureInstrumentPlaybackTracks(instrumentTrack + 1);
        auto snapshot = std::make_shared<std::vector<InstrumentControllerPlayback>>();
        snapshot->reserve(juce::jmin((size_t)65536, events.size()));
        for (const auto& event : events)
        {
            if (snapshot->size() >= 65536) break;
            InstrumentControllerPlayback item;
            item.seconds = MidiEngine::tickToSeconds(event.tick, juce::jmax(1.0, tempoBpm));
            item.channel = juce::jlimit(1, 16, (int)event.channel);
            item.controller = event.controller;
            item.value = event.value;
            snapshot->push_back(item);
        }
        const juce::ScopedLock lock(stateLock);
        if (instrumentTrack < (int)instrumentPlayback.size())
            std::atomic_store(&instrumentPlayback[(size_t)instrumentTrack]->controllerSnapshot, std::move(snapshot));
    }
    catch (...) { return; }
}

void AudioEngine::setInstrumentTrackNotes(int instrumentTrack, const std::vector<MidiEngine::NoteEvent>& notes,
                                          double clipStartSeconds, double clipLengthSeconds, double tempoBpm,
                                          bool repeatStepPattern) noexcept
{
    if (instrumentTrack < 0) return;
    const auto rate = juce::jmax(1.0, tempoBpm);
    std::shared_ptr<InstrumentNoteSnapshot> snapshot;
    try
    {
        ensureInstrumentPlaybackTracks(instrumentTrack + 1);
        snapshot = std::make_shared<InstrumentNoteSnapshot>();
        snapshot->notes.reserve(notes.size());
        for (const auto& note : notes)
        {
            if (note.muted) continue;
            InstrumentPlaybackNote playbackNote;
            playbackNote.startSeconds = MidiEngine::tickToSeconds(note.startTick, rate);
            playbackNote.endSeconds = MidiEngine::tickToSeconds(note.startTick + note.lengthTicks, rate);
            playbackNote.frequency = 440.0 * std::pow(2.0, (static_cast<int>(note.pitch) - 69) / 12.0);
            playbackNote.amplitude = 0.045f * (static_cast<float>(note.velocity) / 127.0f);
            playbackNote.channel = juce::jlimit(1, 16, (int) note.channel);
            playbackNote.probability = juce::jlimit(0, 100, (int) note.probability);
            snapshot->notes.push_back(playbackNote);
        }
    }
    catch (...)
    {
        return;
    }

    const juce::ScopedLock lock(stateLock);
    if (instrumentTrack >= (int) instrumentPlayback.size()) return;
    auto& state = *instrumentPlayback[(size_t)instrumentTrack];
    state.clipStartSeconds.store(juce::jmax(0.0, clipStartSeconds));
    state.clipLengthSeconds.store(juce::jmax(0.0, clipLengthSeconds));
    state.repeatStepPattern.store(repeatStepPattern, std::memory_order_release);
    state.tempoBpm.store(rate);
    std::atomic_store(&state.noteSnapshot, std::move(snapshot));
    if (playing.load(std::memory_order_relaxed))
    {
        instrumentPanicPending.store(true, std::memory_order_release);
        instrumentResumePending.store(true, std::memory_order_release);
    }
}

void AudioEngine::setInstrumentArrangementClips(int instrumentTrack,
                                                const std::vector<InstrumentArrangementClip>& clips,
                                                double tempoBpm) noexcept
{
    if (instrumentTrack < 0) return;
    const double rate = juce::jmax(1.0, tempoBpm);
    std::shared_ptr<InstrumentNoteSnapshot> snapshot;
    try
    {
        ensureInstrumentPlaybackTracks(instrumentTrack + 1);
        snapshot = std::make_shared<InstrumentNoteSnapshot>();
        for (const auto& clip : clips)
        {
            if (!std::isfinite(clip.startSeconds) || !std::isfinite(clip.lengthSeconds)
                || clip.startSeconds < 0.0 || clip.lengthSeconds <= 0.0) continue;
            const double clipEnd = clip.startSeconds + clip.lengthSeconds;
            if (!std::isfinite(clipEnd)) continue;
            for (const auto& note : clip.notes)
            {
                if (note.muted) continue;
                if (note.startTick < 0 || note.lengthTicks <= 0
                    || note.startTick > std::numeric_limits<std::int64_t>::max() - note.lengthTicks)
                    continue;
                InstrumentPlaybackNote playbackNote;
                playbackNote.arrangementClipId=clip.arrangementClipId;
                playbackNote.startSeconds = clip.startSeconds + MidiEngine::tickToSeconds(note.startTick, rate);
                if (!std::isfinite(playbackNote.startSeconds) || playbackNote.startSeconds >= clipEnd) continue;
                playbackNote.endSeconds = juce::jmin(clipEnd,
                    clip.startSeconds + MidiEngine::tickToSeconds(note.startTick + note.lengthTicks, rate));
                if (!std::isfinite(playbackNote.endSeconds)
                    || playbackNote.endSeconds <= playbackNote.startSeconds) continue;
                playbackNote.frequency = 440.0 * std::pow(2.0, (static_cast<int>(note.pitch) - 69) / 12.0);
                playbackNote.amplitude = 0.045f * (static_cast<float>(note.velocity) / 127.0f);
                playbackNote.channel = juce::jlimit(1, 16, (int) note.channel);
                playbackNote.probability = juce::jlimit(0, 100, (int) note.probability);
                snapshot->notes.push_back(playbackNote);
            }
        }
    }
    catch (...) { return; }
    const juce::ScopedLock lock(stateLock);
    if (instrumentTrack >= (int) instrumentPlayback.size()) return;
    auto& state = *instrumentPlayback[(size_t) instrumentTrack];
    std::atomic_store(&state.arrangementSnapshot, std::move(snapshot));
    if (playing.load(std::memory_order_relaxed))
    {
        instrumentPanicPending.store(true, std::memory_order_release);
        instrumentResumePending.store(true, std::memory_order_release);
    }
}

void AudioEngine::setInstrumentTrackGain(int t,float v) noexcept { const juce::ScopedLock l(stateLock); if(t>=0&&t<(int)instrumentPlayback.size()) instrumentPlayback[(size_t)t]->gain.store(juce::jlimit(0.f,2.f,v)); }
float AudioEngine::getInstrumentTrackGain(int t) const noexcept { const juce::ScopedLock l(stateLock); return t>=0&&t<(int)instrumentPlayback.size()?instrumentPlayback[(size_t)t]->gain.load():1.f; }
void AudioEngine::setInstrumentTrackPan(int t,float v) noexcept { const juce::ScopedLock l(stateLock); if(t>=0&&t<(int)instrumentPlayback.size()) instrumentPlayback[(size_t)t]->pan.store(juce::jlimit(-1.f,1.f,v)); }
float AudioEngine::getInstrumentTrackPan(int t) const noexcept { const juce::ScopedLock l(stateLock); return t>=0&&t<(int)instrumentPlayback.size()?instrumentPlayback[(size_t)t]->pan.load():0.f; }
void AudioEngine::setInstrumentTrackMuted(int t,bool v) noexcept { const juce::ScopedLock l(stateLock); if(t>=0&&t<(int)instrumentPlayback.size()) { instrumentPlayback[(size_t)t]->muted.store(v); instrumentPanicPending.store(true,std::memory_order_release); instrumentResumePending.store(playing.load(std::memory_order_relaxed),std::memory_order_release); } }
bool AudioEngine::isInstrumentTrackMuted(int t) const noexcept { const juce::ScopedLock l(stateLock); return t>=0&&t<(int)instrumentPlayback.size()&&instrumentPlayback[(size_t)t]->muted.load(); }
void AudioEngine::setInstrumentTrackSolo(int t,bool v) noexcept { const juce::ScopedLock l(stateLock); if(t>=0&&t<(int)instrumentPlayback.size()) { instrumentPlayback[(size_t)t]->solo.store(v); instrumentPanicPending.store(true,std::memory_order_release); instrumentResumePending.store(playing.load(std::memory_order_relaxed),std::memory_order_release); } }
bool AudioEngine::isInstrumentTrackSolo(int t) const noexcept { const juce::ScopedLock l(stateLock); return t>=0&&t<(int)instrumentPlayback.size()&&instrumentPlayback[(size_t)t]->solo.load(); }

int AudioEngine::getAudioTrackCount() const noexcept
{
    const juce::ScopedLock lock(stateLock);
    return (int) tracks.size();
}

bool AudioEngine::duplicateInstrumentPlaybackNative(int expectedCount,const std::vector<int>& sources,
                                                   const std::map<int,int>& clipIds)
{
    std::vector<int> ignored;
    return duplicateTracksNative(getAudioTrackCount(),expectedCount,{},sources,{},clipIds,ignored);
}

bool AudioEngine::ensureInstrumentPlaybackTracks(int trackCount) noexcept
{
    const int safeCount = juce::jmax(1, trackCount);
    int currentCount = 0;
    {
        const juce::ScopedLock lock(stateLock);
        currentCount = (int) instrumentPlayback.size();
        if (currentCount >= safeCount)
            return true;
    }

    std::vector<std::unique_ptr<InstrumentPlaybackState>> additions;
    std::vector<std::unique_ptr<InstrumentPlaybackState>> replacement;
    try
    {
        additions.reserve((size_t) (safeCount - currentCount));
        replacement.reserve((size_t) safeCount);
        for (int i = currentCount; i < safeCount; ++i)
            additions.push_back(std::make_unique<InstrumentPlaybackState>());
    }
    catch (...)
    {
        return false;
    }

    const bool wasInitialised = initialised.load();
    const bool wasPlaying = playing.load();
    playing.store(false);
    if (wasInitialised)
        deviceManager.removeAudioCallback(this);

    {
        const juce::ScopedLock lock(stateLock);
        if ((int) instrumentPlayback.size() < safeCount)
        {
            for (auto& state : instrumentPlayback)
                replacement.push_back(std::move(state));
            for (auto& state : additions)
                replacement.push_back(std::move(state));
            instrumentPlayback.swap(replacement);
        }
    }

    if (wasPlaying)
    {
        instrumentPanicPending.store(true, std::memory_order_release);
        instrumentResumePending.store(true, std::memory_order_release);
    }
    if (wasInitialised)
        deviceManager.addAudioCallback(this);
    if (wasPlaying)
        setPlaying(true);
    return true;
}

bool AudioEngine::resetInstrumentPlayback(int trackCount) noexcept
{
    const int safeCount = juce::jmax(1, trackCount);
    int currentCount = 0;
    {
        const juce::ScopedLock lock(stateLock);
        currentCount = (int) instrumentPlayback.size();
    }

    std::vector<std::unique_ptr<InstrumentPlaybackState>> replacement;
    if (currentCount != safeCount)
    {
        try
        {
            replacement.reserve((size_t) safeCount);
            for (int i = 0; i < safeCount; ++i)
                replacement.push_back(std::make_unique<InstrumentPlaybackState>());
        }
        catch (...)
        {
            return false;
        }
    }

    const bool wasInitialised = initialised.load();
    const bool wasPlaying = playing.load();
    playing.store(false);
    if (wasInitialised)
        deviceManager.removeAudioCallback(this);

    bool published = false;
    {
        const juce::ScopedLock lock(stateLock);
        if (currentCount == safeCount && (int) instrumentPlayback.size() == safeCount)
        {
            for (auto& statePtr : instrumentPlayback)
            {
                auto& state = *statePtr;
                std::atomic_store(&state.noteSnapshot, std::shared_ptr<InstrumentNoteSnapshot>{});
                state.clipStartSeconds.store(0.0, std::memory_order_relaxed);
                state.clipLengthSeconds.store(0.0, std::memory_order_relaxed);
                state.tempoBpm.store(120.0, std::memory_order_relaxed);
                state.gain.store(1.0f, std::memory_order_relaxed);
                state.pan.store(0.0f, std::memory_order_relaxed);
                state.muted.store(false, std::memory_order_relaxed);
                state.solo.store(false, std::memory_order_relaxed);
            }
            published = true;
        }
        else if ((int) instrumentPlayback.size() == currentCount)
        {
            instrumentPlayback.swap(replacement);
            published = true;
        }
    }

    if(published)
    {
        for(auto& sampler:additionalDrumSamplers)
            std::atomic_store(&sampler,std::shared_ptr<LibertyDrumSampler>{});
        const juce::ScopedLock midiLock(instrumentMidiInputLock);
        instrumentMidiInputs.clear();
    }

    if (wasPlaying && published)
    {
        instrumentPanicPending.store(true, std::memory_order_release);
        instrumentResumePending.store(true, std::memory_order_release);
    }
    if (wasInitialised)
        deviceManager.addAudioCallback(this);
    if (wasPlaying && published)
        setPlaying(true);
    return published;
}

int AudioEngine::addAudioTrack()
{
    int currentCount = 0;
    {
        const juce::ScopedLock lock(stateLock);
        currentCount = (int) tracks.size();
    }

    std::unique_ptr<AudioTrackState> newTrack;
    std::vector<std::unique_ptr<AudioTrackState>> replacement;
    try
    {
        newTrack = std::make_unique<AudioTrackState>();
        replacement.reserve((size_t) currentCount + 1);
    }
    catch (...)
    {
        return -1;
    }

    const bool wasInitialised = initialised.load();
    const bool wasPlaying = playing.load();
    playing.store(false);
    if (wasInitialised)
        deviceManager.removeAudioCallback(this);

    int index = -1;
    {
        const juce::ScopedLock lock(stateLock);
        const auto spectralLockStart = std::chrono::steady_clock::now();
        const juce::ScopedLock spectralGuard(spectralTrackListLock);
        spectralAddLockAcquisitionNs.store(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - spectralLockStart).count(),
            std::memory_order_relaxed);
        for (auto& track : tracks)
            replacement.push_back(std::move(track));
        replacement.push_back(std::move(newTrack));
        tracks.swap(replacement);
        ++spectralTrackListRevision;
        index = (int) tracks.size() - 1;
    }

    if (wasPlaying)
    {
        instrumentPanicPending.store(true, std::memory_order_release);
        instrumentResumePending.store(true, std::memory_order_release);
    }
    if (wasInitialised)
        deviceManager.addAudioCallback(this);
    if (wasPlaying)
        setPlaying(true);
    return index;
}

bool AudioEngine::removeAudioTrack(int trackIndex)
{
    {
        const juce::ScopedLock lock(stateLock);
        if (trackIndex < 0 || trackIndex != (int) tracks.size() - 1)
            return false;
    }

    const bool wasInitialised = initialised.load();
    const bool wasPlaying = playing.load();
    playing.store(false);
    if (wasInitialised)
        deviceManager.removeAudioCallback(this);

    bool removed = false;
    {
        const juce::ScopedLock lock(stateLock);
        const auto spectralLockStart = std::chrono::steady_clock::now();
        const juce::ScopedLock spectralGuard(spectralTrackListLock);
        spectralRemoveLockAcquisitionNs.store(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - spectralLockStart).count(),
            std::memory_order_relaxed);
        if (trackIndex >= 0 && trackIndex < (int) tracks.size())
        {
            tracks.erase(tracks.begin() + trackIndex);
            ++spectralTrackListRevision;
            removed = true;
        }
    }

    if (wasPlaying)
    {
        instrumentPanicPending.store(true, std::memory_order_release);
        instrumentResumePending.store(true, std::memory_order_release);
    }
    if (wasInitialised)
        deviceManager.addAudioCallback(this);
    if (wasPlaying)
        setPlaying(true);
    return removed;
}

void AudioEngine::setTrackClipGain(int trackIndex, float gain) noexcept
{
    if (isValidTrackIndex(trackIndex) && std::isfinite(gain))
        tracks[(size_t)trackIndex]->clipGain.store(juce::jlimit(0.0f, 4.0f, gain));
}
float AudioEngine::getTrackClipGain(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->clipGain.load() : 1.0f;
}
void AudioEngine::setTrackClipPitch(int trackIndex, double semitones) noexcept
{
    if (isValidTrackIndex(trackIndex) && std::isfinite(semitones))
        tracks[(size_t)trackIndex]->clipPitch.store(juce::jlimit(-24.0, 24.0, semitones));
}
double AudioEngine::getTrackClipPitch(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->clipPitch.load() : 0.0;
}
void AudioEngine::setTrackClipReverse(int trackIndex, bool enabled) noexcept
{
    if (isValidTrackIndex(trackIndex)) tracks[(size_t)trackIndex]->clipReverse.store(enabled);
}
bool AudioEngine::isTrackClipReversed(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex) && tracks[(size_t)trackIndex]->clipReverse.load();
}
void AudioEngine::setChannelInputGainDb(int t,float db) noexcept { if(isValidTrackIndex(t)) tracks[(size_t)t]->inputGainDb.store(juce::jlimit(-24.f,24.f,db)); }
void AudioEngine::setChannelHighPassHz(int t,float hz) noexcept { if(isValidTrackIndex(t)) tracks[(size_t)t]->highPassHz.store(juce::jlimit(0.f,1000.f,hz)); }
void AudioEngine::setChannelCompressor(int t,bool on,float threshold,float ratio) noexcept { if(isValidTrackIndex(t)){auto& v=*tracks[(size_t)t];v.compressorThresholdDb.store(juce::jlimit(-60.f,0.f,threshold));v.compressorRatio.store(juce::jlimit(1.f,20.f,ratio));v.compressorEnabled.store(on);}}
void AudioEngine::setChannelGate(int t,bool on,float threshold) noexcept { if(isValidTrackIndex(t)){auto& v=*tracks[(size_t)t];v.gateThresholdDb.store(juce::jlimit(-90.f,0.f,threshold));v.gateEnabled.store(on);}}
float AudioEngine::getChannelEqBandDb(int t,int band) const noexcept { if(!isValidTrackIndex(t))return 0.f;const auto& v=*tracks[(size_t)t];return band==0?v.eqLowDb.load():band==1?v.eqMidDb.load():band==2?v.eqHighDb.load():0.f;}
void AudioEngine::setChannelEq(int t,bool on,float low,float mid,float high) noexcept { if(isValidTrackIndex(t)){auto& v=*tracks[(size_t)t];v.eqLowDb.store(juce::jlimit(-18.f,18.f,low));v.eqMidDb.store(juce::jlimit(-18.f,18.f,mid));v.eqHighDb.store(juce::jlimit(-18.f,18.f,high));v.eqEnabled.store(on);}}
AudioEngine::ChannelProcessingSettings AudioEngine::getChannelProcessingSettings(int t) const noexcept {ChannelProcessingSettings settings;if(!isValidTrackIndex(t))return settings;const auto&v=*tracks[(size_t)t];settings.inputGainDb=v.inputGainDb.load();settings.highPassHz=v.highPassHz.load();settings.compressorEnabled=v.compressorEnabled.load();settings.gateEnabled=v.gateEnabled.load();settings.eqEnabled=v.eqEnabled.load();settings.compressorThresholdDb=v.compressorThresholdDb.load();settings.compressorRatio=v.compressorRatio.load();settings.gateThresholdDb=v.gateThresholdDb.load();settings.eqLowDb=v.eqLowDb.load();settings.eqMidDb=v.eqMidDb.load();settings.eqHighDb=v.eqHighDb.load();return settings;}
void AudioEngine::setChannelProcessingSettings(int t,const ChannelProcessingSettings& settings) noexcept {if(!isValidTrackIndex(t))return;setChannelInputGainDb(t,settings.inputGainDb);setChannelHighPassHz(t,settings.highPassHz);setChannelCompressor(t,settings.compressorEnabled,settings.compressorThresholdDb,settings.compressorRatio);setChannelGate(t,settings.gateEnabled,settings.gateThresholdDb);setChannelEq(t,settings.eqEnabled,settings.eqLowDb,settings.eqMidDb,settings.eqHighDb);}
AudioEngine::ChannelABState AudioEngine::getChannelABState(int t) const noexcept
{
    const juce::ScopedLock lock(stateLock);
    ChannelABState result;
    if (!isValidTrackIndex(t)) return result;
    result=tracks[(size_t)t]->channelAB;
    const auto live=getChannelProcessingSettings(t);
    if (!result.saved) result.variants.fill(live);
    else result.variants[(size_t)juce::jlimit(0,1,result.active)]=live;
    return result;
}
void AudioEngine::setChannelABState(int t,const ChannelABState& value) noexcept
{
    const juce::ScopedLock lock(stateLock);
    if (!isValidTrackIndex(t)) return;
    auto safe=value;
    safe.active=juce::jlimit(0,1,safe.active);
    for(auto& v:safe.variants)
    {
        const auto finite=[](float x,float fallback,float lo,float hi) noexcept
            {return std::isfinite(x)?juce::jlimit(lo,hi,x):fallback;};
        v.inputGainDb=finite(v.inputGainDb,0.f,-24.f,24.f);
        v.highPassHz=finite(v.highPassHz,0.f,0.f,500.f);
        v.compressorThresholdDb=finite(v.compressorThresholdDb,-18.f,-48.f,0.f);
        v.compressorRatio=finite(v.compressorRatio,4.f,1.f,12.f);
        v.gateThresholdDb=finite(v.gateThresholdDb,-55.f,-80.f,-20.f);
        v.eqLowDb=finite(v.eqLowDb,0.f,-18.f,18.f);
        v.eqMidDb=finite(v.eqMidDb,0.f,-18.f,18.f);
        v.eqHighDb=finite(v.eqHighDb,0.f,-18.f,18.f);
    }
    safe.saved=true;
    tracks[(size_t)t]->channelAB=safe;
}
void AudioEngine::clearChannelABState(int t) noexcept
{
    const juce::ScopedLock lock(stateLock);
    if(!isValidTrackIndex(t))return;
    tracks[(size_t)t]->channelAB=ChannelABState{};
}
void AudioEngine::setTrackGain(int trackIndex, float gain) noexcept { if (isValidTrackIndex(trackIndex)) tracks[(size_t)trackIndex]->gain.store(juce::jlimit(0.0f, 2.0f, gain)); }
bool AudioEngine::hasMusesInsert(int lane) const
{
    if(!isValidTrackIndex(lane))return true;
    for(int slot=0;slot<LibertyPluginHost::effectSlotsPerTrack;++slot)
        if(LibertyPluginHost::instance().hasEffectForTrackSlot(lane,slot)||
           LibertyOneKnobManager::instance().hasEffect(lane*8+slot))return true;
    return false;
}

bool AudioEngine::attenuateMusesFader(int lane,float expected,double db,float* applied)
{
    if(isPlaying()||isStepPreviewPlaying()||isInputMonitoringEnabled()||musesMonitor().active()||
       !std::isfinite(expected)||expected<=0||expected>2||!std::isfinite(db)||db> -1.||db< -24.||
       hasMusesInsert(lane))return false;
    const auto target=float(expected*std::pow(10.,db/20.));
    if(target<=0||target>=expected)return false;
    if(!tracks[size_t(lane)]->gain.compare_exchange_strong(expected,target))return false;
    if(applied)*applied=target;
    return true;
}

float AudioEngine::getTrackGain(int trackIndex) const noexcept { return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->gain.load() : 0.0f; }
std::array<float,2> AudioEngine::consumeTrackStereoMeterPeaks(int trackIndex) noexcept
{
    if(!isValidTrackIndex(trackIndex))return {{0.f,0.f}};
    auto& track=*tracks[(size_t)trackIndex];
    return {{LibertyMixConsoleMeter::consume(track.meterPeak),
             LibertyMixConsoleMeter::consume(track.meterPeakRight)}};
}
std::array<float,2> AudioEngine::consumeInstrumentStereoMeterPeaks(int instrumentTrack) noexcept
{
    const juce::ScopedLock lock(stateLock);
    if(instrumentTrack<0||instrumentTrack>=(int)instrumentPlayback.size())
        return {{0.f,0.f}};
    auto& track=*instrumentPlayback[(size_t)instrumentTrack];
    return {{LibertyMixConsoleMeter::consume(track.meterPeak),
             LibertyMixConsoleMeter::consume(track.meterPeakRight)}};
}
std::array<float,2> AudioEngine::consumeMasterStereoMeterPeaks() noexcept
{
    return {{LibertyMixConsoleMeter::consume(masterMeterPeak),
             LibertyMixConsoleMeter::consume(masterMeterPeakRight)}};
}
std::array<float,2> AudioEngine::consumeTrackStereoMeterRms(int trackIndex) noexcept
{
    if(!isValidTrackIndex(trackIndex))return {{0.f,0.f}};
    auto& track=*tracks[(size_t)trackIndex];
    return {{LibertyMixConsoleMeter::consumeRms(track.meterRmsLeft),
             LibertyMixConsoleMeter::consumeRms(track.meterRmsRight)}};
}
std::array<float,2> AudioEngine::consumeInstrumentStereoMeterRms(int instrumentTrack) noexcept
{
    const juce::ScopedLock lock(stateLock);
    if(instrumentTrack<0||instrumentTrack>=(int)instrumentPlayback.size())
        return {{0.f,0.f}};
    auto& track=*instrumentPlayback[(size_t)instrumentTrack];
    return {{LibertyMixConsoleMeter::consumeRms(track.meterRmsLeft),
             LibertyMixConsoleMeter::consumeRms(track.meterRmsRight)}};
}
std::array<float,2> AudioEngine::consumeMasterStereoMeterRms() noexcept
{
    return {{LibertyMixConsoleMeter::consumeRms(masterMeterRmsLeft),
             LibertyMixConsoleMeter::consumeRms(masterMeterRmsRight)}};
}

LibertyMixConsoleMeter::StereoCorrelationReading AudioEngine::consumeTrackStereoCorrelation(int index) noexcept
{
    if(!isValidTrackIndex(index))return {};
    return LibertyMixConsoleMeter::consumeStereoCorrelation(tracks[(size_t)index]->meterCorrelation);
}
LibertyMixConsoleMeter::StereoCorrelationReading AudioEngine::consumeInstrumentStereoCorrelation(int index) noexcept
{
    const juce::ScopedLock lock(stateLock);
    if(index<0||index>=(int)instrumentPlayback.size())return {};
    return LibertyMixConsoleMeter::consumeStereoCorrelation(instrumentPlayback[(size_t)index]->meterCorrelation);
}
LibertyMixConsoleMeter::StereoCorrelationReading AudioEngine::consumeMasterStereoCorrelation() noexcept
{
    return LibertyMixConsoleMeter::consumeStereoCorrelation(masterMeterCorrelation);
}

int AudioEngine::addMixerBus() noexcept
{
    const int count=getMixerBusCount();
    if(count>=maxMixerBuses)return -1;
    auto& b=mixerBuses[(size_t)count];
    b.gain.store(1.f);b.pan.store(0.f);b.muted.store(false);b.solo.store(false);
    b.peakLeft.store(0.f);b.peakRight.store(0.f);b.rmsLeft.store(0);b.rmsRight.store(0);
    LibertyMixConsoleMeter::consumeStereoCorrelation(b.correlation);
    mixerBusCount.store(count+1,std::memory_order_release);
    return count;
}
void AudioEngine::resetMixerBuses() noexcept
{
    mixerBusCount.store(0,std::memory_order_release);
    for(auto& t:tracks)if(t)t->mixerBusRoute.store(-1);
    const juce::ScopedLock lock(stateLock);
    for(auto& t:instrumentPlayback)if(t)t->mixerBusRoute.store(-1);
    for(auto& b:mixerBuses)
    {
        b.gain.store(1.f);b.pan.store(0.f);b.muted.store(false);b.solo.store(false);
        b.peakLeft.store(0.f);b.peakRight.store(0.f);b.rmsLeft.store(0);b.rmsRight.store(0);
        LibertyMixConsoleMeter::consumeStereoCorrelation(b.correlation);
    }
}
void AudioEngine::setTrackMixerBus(int i,int bus) noexcept
{
    if(isValidTrackIndex(i))tracks[(size_t)i]->mixerBusRoute.store(
        LibertyMixerBusRouting::destination(bus,getMixerBusCount()));
}
int AudioEngine::getTrackMixerBus(int i) const noexcept
{
    return isValidTrackIndex(i)?LibertyMixerBusRouting::destination(
        tracks[(size_t)i]->mixerBusRoute.load(),getMixerBusCount()):-1;
}
void AudioEngine::setInstrumentMixerBus(int i,int bus) noexcept
{
    const juce::ScopedLock lock(stateLock);
    if(i>=0&&i<(int)instrumentPlayback.size())instrumentPlayback[(size_t)i]->mixerBusRoute.store(
        LibertyMixerBusRouting::destination(bus,getMixerBusCount()));
}
int AudioEngine::getInstrumentMixerBus(int i) const noexcept
{
    const juce::ScopedLock lock(stateLock);
    return i>=0&&i<(int)instrumentPlayback.size()?LibertyMixerBusRouting::destination(
        instrumentPlayback[(size_t)i]->mixerBusRoute.load(),getMixerBusCount()):-1;
}
void AudioEngine::setMixerBusGain(int i,float x) noexcept
{
    if(i>=0&&i<getMixerBusCount())mixerBuses[(size_t)i].gain.store(std::clamp(x,0.f,2.f));
}
float AudioEngine::getMixerBusGain(int i) const noexcept
{
    return i>=0&&i<getMixerBusCount()?mixerBuses[(size_t)i].gain.load():1.f;
}
void AudioEngine::setMixerBusPan(int i,float x) noexcept
{
    if(i>=0&&i<getMixerBusCount())mixerBuses[(size_t)i].pan.store(std::clamp(x,-1.f,1.f));
}
float AudioEngine::getMixerBusPan(int i) const noexcept
{
    return i>=0&&i<getMixerBusCount()?mixerBuses[(size_t)i].pan.load():0.f;
}
void AudioEngine::setMixerBusMuted(int i,bool v) noexcept
{
    if(i>=0&&i<getMixerBusCount())mixerBuses[(size_t)i].muted.store(v);
}
bool AudioEngine::isMixerBusMuted(int i) const noexcept
{
    return i>=0&&i<getMixerBusCount()&&mixerBuses[(size_t)i].muted.load();
}
void AudioEngine::setMixerBusSolo(int i,bool v) noexcept
{
    if(i>=0&&i<getMixerBusCount())mixerBuses[(size_t)i].solo.store(v);
}
bool AudioEngine::isMixerBusSolo(int i) const noexcept
{
    return i>=0&&i<getMixerBusCount()&&mixerBuses[(size_t)i].solo.load();
}
std::array<float,2> AudioEngine::consumeMixerBusPeaks(int i) noexcept
{
    if(i<0||i>=getMixerBusCount())return {{0.f,0.f}};
    auto& b=mixerBuses[(size_t)i];
    return {{LibertyMixConsoleMeter::consume(b.peakLeft),
             LibertyMixConsoleMeter::consume(b.peakRight)}};
}
std::array<float,2> AudioEngine::consumeMixerBusRms(int i) noexcept
{
    if(i<0||i>=getMixerBusCount())return {{0.f,0.f}};
    auto& b=mixerBuses[(size_t)i];
    return {{LibertyMixConsoleMeter::consumeRms(b.rmsLeft),
             LibertyMixConsoleMeter::consumeRms(b.rmsRight)}};
}
LibertyMixConsoleMeter::StereoCorrelationReading
AudioEngine::consumeMixerBusCorrelation(int i) noexcept
{
    return i>=0&&i<getMixerBusCount()
        ?LibertyMixConsoleMeter::consumeStereoCorrelation(mixerBuses[(size_t)i].correlation)
        :LibertyMixConsoleMeter::StereoCorrelationReading{};
}

// Previous mono methods still return the strongest of the two channels.
float AudioEngine::consumeTrackMeterPeak(int trackIndex) noexcept
{
    const auto p=consumeTrackStereoMeterPeaks(trackIndex);
    return std::max(p[0],p[1]);
}
float AudioEngine::consumeInstrumentMeterPeak(int instrumentTrack) noexcept
{
    const auto p=consumeInstrumentStereoMeterPeaks(instrumentTrack);
    return std::max(p[0],p[1]);
}
float AudioEngine::consumeMasterMeterPeak() noexcept
{
    const auto p=consumeMasterStereoMeterPeaks();
    return std::max(p[0],p[1]);
}
void AudioEngine::setTrackPan(int trackIndex, float pan) noexcept { if (isValidTrackIndex(trackIndex)) tracks[(size_t)trackIndex]->pan.store(juce::jlimit(-1.0f, 1.0f, pan)); }
float AudioEngine::getTrackPan(int trackIndex) const noexcept { return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->pan.load() : 0.0f; }
void AudioEngine::setTrackMuted(int trackIndex, bool muted) noexcept { if (isValidTrackIndex(trackIndex)) tracks[(size_t)trackIndex]->muted.store(muted); }
bool AudioEngine::isTrackMuted(int trackIndex) const noexcept { return isValidTrackIndex(trackIndex) && tracks[(size_t)trackIndex]->muted.load(); }
void AudioEngine::setTrackSolo(int trackIndex, bool solo) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return;
    tracks[(size_t)trackIndex]->solo.store(solo);
    instrumentPanicPending.store(true, std::memory_order_release);
    instrumentResumePending.store(playing.load(std::memory_order_relaxed), std::memory_order_release);
}
bool AudioEngine::isTrackSolo(int trackIndex) const noexcept { return isValidTrackIndex(trackIndex) && tracks[(size_t)trackIndex]->solo.load(); }
bool AudioEngine::isAnyTrackSolo() const noexcept
{
    for (const auto& track : tracks)
        if (track && track->solo.load(std::memory_order_relaxed)) return true;
    for (const auto& state : instrumentPlayback)
        if (state && state->solo.load(std::memory_order_relaxed)) return true;
    return false;
}

double AudioEngine::getTrackStartSeconds(int trackIndex) const noexcept { return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->startSeconds.load() : 0.0; }
void AudioEngine::setTrackStartSeconds(int trackIndex, double seconds) noexcept { if (isValidTrackIndex(trackIndex)) tracks[(size_t)trackIndex]->startSeconds.store(juce::jmax(0.0, seconds)); }

void AudioEngine::setTrackWarpEnabled(int trackIndex, bool enabled) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return;
    tracks[(size_t)trackIndex]->spectralGeneration.fetch_add(1, std::memory_order_release);
    std::atomic_store(&tracks[(size_t)trackIndex]->spectralCache, std::shared_ptr<juce::AudioBuffer<float>>{});
    auto& track = *tracks[(size_t)trackIndex];
    const auto current = std::atomic_load(&track.warpMarkerSnapshot);
    std::shared_ptr<WarpMarkerSnapshot> snapshot;
    if (current != nullptr)
    {
        try { snapshot = std::make_shared<WarpMarkerSnapshot>(*current); }
        catch (...) { return; }
        snapshot->enabled = enabled;
    }
    track.warpEnabled.store(enabled, std::memory_order_relaxed);
    if (snapshot != nullptr)
        std::atomic_store(&track.warpMarkerSnapshot, std::move(snapshot));
}

bool AudioEngine::isTrackWarpEnabled(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex) && tracks[(size_t)trackIndex]->warpEnabled.load(std::memory_order_relaxed);
}

void AudioEngine::setTrackWarpMode(int trackIndex, int mode) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return;
    tracks[(size_t)trackIndex]->spectralGeneration.fetch_add(1, std::memory_order_release);
    std::atomic_store(&tracks[(size_t)trackIndex]->spectralCache, std::shared_ptr<juce::AudioBuffer<float>>{});
    auto& track = *tracks[(size_t)trackIndex];
    const int clampedMode = juce::jlimit(0, 6, mode);
    const auto current = std::atomic_load(&track.warpMarkerSnapshot);
    std::shared_ptr<WarpMarkerSnapshot> snapshot;
    if (current != nullptr)
    {
        try { snapshot = std::make_shared<WarpMarkerSnapshot>(*current); }
        catch (...) { return; }
        snapshot->mode = clampedMode;
    }
    track.warpMode.store(clampedMode, std::memory_order_relaxed);
    if (snapshot != nullptr)
        std::atomic_store(&track.warpMarkerSnapshot, std::move(snapshot));
}

juce::AudioBuffer<float> AudioEngine::renderSpectralWarpOffline(
    const juce::AudioBuffer<float>& input, double durationRatio,
    double pitchSemitones, double formantSemitones)
{
    return LibertySpectralWarp::render(input, durationRatio, pitchSemitones, formantSemitones);
}

void AudioEngine::setTrackWarpFormant(int trackIndex, double semitones) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return;
    tracks[(size_t)trackIndex]->spectralGeneration.fetch_add(1, std::memory_order_release);
    std::atomic_store(&tracks[(size_t)trackIndex]->spectralCache, std::shared_ptr<juce::AudioBuffer<float>>{});
    tracks[(size_t)trackIndex]->warpFormant.store(
        juce::jlimit(-12.0, 12.0, semitones), std::memory_order_relaxed);
}

double AudioEngine::getTrackWarpFormant(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex)
        ? tracks[(size_t)trackIndex]->warpFormant.load(std::memory_order_relaxed)
        : 0.0;
}

int AudioEngine::getTrackWarpMode(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->warpMode.load(std::memory_order_relaxed) : 0;
}

void AudioEngine::resetTrackWarpMarkers(int trackIndex) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return;
    tracks[(size_t)trackIndex]->spectralGeneration.fetch_add(1, std::memory_order_release);
    std::atomic_store(&tracks[(size_t)trackIndex]->spectralCache, std::shared_ptr<juce::AudioBuffer<float>>{});
    auto& track = *tracks[(size_t)trackIndex];
    const double targetLength = juce::jmax(0.0, track.lengthSeconds.load(std::memory_order_relaxed));
    const auto buffer = std::atomic_load(&track.buffer);
    double sourceLength = targetLength;
    if (buffer != nullptr && targetLength > 0.0)
    {
        const double retainedRate = getAudioBufferSampleRate(trackIndex);
        if (retainedRate > 0.0)
            sourceLength = static_cast<double>(buffer->getNumSamples()) / retainedRate;
    }
    if (sourceLength <= 0.0 || targetLength <= 0.0)
    {
        track.warpMarkerCount.store(0, std::memory_order_release);
        std::atomic_store(&track.warpMarkerSnapshot, std::shared_ptr<WarpMarkerSnapshot>{});
        return;
    }
    std::shared_ptr<WarpMarkerSnapshot> snapshot;
    try { snapshot = std::make_shared<WarpMarkerSnapshot>(); }
    catch (...) { return; }
    snapshot->enabled = track.warpEnabled.load(std::memory_order_relaxed);
    snapshot->mode = track.warpMode.load(std::memory_order_relaxed);
    snapshot->count = 2;
    snapshot->source[0] = 0.0; snapshot->target[0] = 0.0;
    snapshot->source[1] = sourceLength; snapshot->target[1] = targetLength;
    track.warpSourceSeconds[0].store(0.0, std::memory_order_relaxed);
    track.warpTargetSeconds[0].store(0.0, std::memory_order_relaxed);
    track.warpSourceSeconds[1].store(sourceLength, std::memory_order_relaxed);
    track.warpTargetSeconds[1].store(targetLength, std::memory_order_relaxed);
    track.warpMarkerCount.store(2, std::memory_order_release);
    std::atomic_store(&track.warpMarkerSnapshot, std::move(snapshot));
}

bool AudioEngine::restoreTrackWarpState(int trackIndex, bool enabled, int mode,
                                            const std::vector<std::pair<double, double>>& markers) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return false;
    auto& track = *tracks[(size_t)trackIndex];
    const auto buffer = std::atomic_load(&track.buffer);
    const double rate = track.bufferSampleRate.load(std::memory_order_relaxed);
    const double sourceLength = buffer != nullptr && rate > 0.0
        ? static_cast<double>(buffer->getNumSamples()) / rate : 0.0;
    const double targetLength = juce::jmax(0.0, track.lengthSeconds.load(std::memory_order_relaxed));
    if (sourceLength <= 0.0 || targetLength <= 0.0) return false;

    std::shared_ptr<WarpMarkerSnapshot> snapshot;
    try { snapshot = std::make_shared<WarpMarkerSnapshot>(); }
    catch (...) { return false; }

    snapshot->enabled = enabled;
    snapshot->mode = juce::jlimit(0, 6, mode);
    snapshot->count = 2;
    snapshot->source[0] = 0.0;
    snapshot->target[0] = 0.0;
    snapshot->source[1] = sourceLength;
    snapshot->target[1] = targetLength;

    for (const auto& marker : markers)
    {
        if (snapshot->count >= maxWarpMarkers) break;
        const double sourceSeconds = marker.first;
        const double targetSeconds = marker.second;
        const int endIndex = snapshot->count - 1;
        if (!std::isfinite(sourceSeconds) || !std::isfinite(targetSeconds)
            || sourceSeconds <= snapshot->source[(size_t)(endIndex - 1)]
            || targetSeconds <= snapshot->target[(size_t)(endIndex - 1)]
            || sourceSeconds >= sourceLength || targetSeconds >= targetLength)
            continue;
        snapshot->source[(size_t)snapshot->count] = snapshot->source[(size_t)endIndex];
        snapshot->target[(size_t)snapshot->count] = snapshot->target[(size_t)endIndex];
        snapshot->source[(size_t)endIndex] = sourceSeconds;
        snapshot->target[(size_t)endIndex] = targetSeconds;
        ++snapshot->count;
    }

    for (int i = 0; i < snapshot->count; ++i)
    {
        track.warpSourceSeconds[(size_t)i].store(snapshot->source[(size_t)i], std::memory_order_relaxed);
        track.warpTargetSeconds[(size_t)i].store(snapshot->target[(size_t)i], std::memory_order_relaxed);
    }
    // Synchronise with the worker's snapshot/commit phases: a previously
    // rendered FFT must never be published against restored warp markers.
    {
        const juce::ScopedLock guard(spectralTrackListLock);
        track.spectralGeneration.fetch_add(1, std::memory_order_release);
        std::atomic_store(&track.spectralCache, std::shared_ptr<juce::AudioBuffer<float>>{});
        track.warpMarkerCount.store(snapshot->count, std::memory_order_release);
        track.warpMode.store(snapshot->mode, std::memory_order_relaxed);
        track.warpEnabled.store(enabled, std::memory_order_relaxed);
        std::atomic_store(&track.warpMarkerSnapshot, std::move(snapshot));
    }
    return true;
}

bool AudioEngine::addTrackWarpMarker(int trackIndex, double sourceSeconds, double targetSeconds) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return false;
    auto& track = *tracks[(size_t)trackIndex];
    int count = track.warpMarkerCount.load(std::memory_order_acquire);
    if (count < 2) { resetTrackWarpMarkers(trackIndex); count = track.warpMarkerCount.load(std::memory_order_acquire); }
    if (count < 2 || count >= maxWarpMarkers) return false;

    const auto buffer = std::atomic_load(&track.buffer);
    const double retainedRate = track.bufferSampleRate.load(std::memory_order_relaxed);
    const double sourceLength = buffer != nullptr && retainedRate > 0.0
        ? static_cast<double>(buffer->getNumSamples()) / retainedRate
        : 0.0;
    if (!std::isfinite(sourceLength) || sourceLength <= 0.002) return false;
    sourceSeconds = juce::jlimit(0.001, sourceLength - 0.001, sourceSeconds);
    int insertAt = 1;
    while (insertAt < count && track.warpSourceSeconds[(size_t)insertAt].load(std::memory_order_relaxed) < sourceSeconds) ++insertAt;
    if (insertAt <= 0 || insertAt >= count) return false;

    const double prevSource = track.warpSourceSeconds[(size_t)(insertAt - 1)].load(std::memory_order_relaxed);
    const double nextSource = track.warpSourceSeconds[(size_t)insertAt].load(std::memory_order_relaxed);
    if (sourceSeconds - prevSource < 0.001 || nextSource - sourceSeconds < 0.001) return false;
    const double prevTarget = track.warpTargetSeconds[(size_t)(insertAt - 1)].load(std::memory_order_relaxed);
    const double nextTarget = track.warpTargetSeconds[(size_t)insertAt].load(std::memory_order_relaxed);
    targetSeconds = juce::jlimit(prevTarget + 0.001, nextTarget - 0.001, targetSeconds);

    std::shared_ptr<WarpMarkerSnapshot> snapshot;
    try { snapshot = std::make_shared<WarpMarkerSnapshot>(); }
    catch (...) { return false; }
    snapshot->enabled = true;
    snapshot->mode = track.warpMode.load(std::memory_order_relaxed);
    snapshot->count = count + 1;
    for (int i = 0, src = 0; i < snapshot->count; ++i)
    {
        if (i == insertAt)
        {
            snapshot->source[(size_t)i] = sourceSeconds;
            snapshot->target[(size_t)i] = targetSeconds;
        }
        else
        {
            snapshot->source[(size_t)i] = track.warpSourceSeconds[(size_t)src].load(std::memory_order_relaxed);
            snapshot->target[(size_t)i] = track.warpTargetSeconds[(size_t)src].load(std::memory_order_relaxed);
            ++src;
        }
    }
    for (int i = 0; i < snapshot->count; ++i)
    {
        track.warpSourceSeconds[(size_t)i].store(snapshot->source[(size_t)i], std::memory_order_relaxed);
        track.warpTargetSeconds[(size_t)i].store(snapshot->target[(size_t)i], std::memory_order_relaxed);
    }
    std::atomic_store(&track.warpMarkerSnapshot, snapshot);
    track.warpMarkerCount.store(snapshot->count, std::memory_order_release);
    track.warpEnabled.store(true, std::memory_order_release);
    return true;
}

bool AudioEngine::moveTrackWarpMarker(int trackIndex, int markerIndex, double targetSeconds) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return false;
    auto& track = *tracks[(size_t)trackIndex];
    const int count = track.warpMarkerCount.load(std::memory_order_acquire);
    if (markerIndex <= 0 || markerIndex >= count - 1) return false;
    const double prev = track.warpTargetSeconds[(size_t)(markerIndex - 1)].load(std::memory_order_relaxed);
    const double next = track.warpTargetSeconds[(size_t)(markerIndex + 1)].load(std::memory_order_relaxed);
    if (next - prev <= 0.002) return false;
    const double clamped = juce::jlimit(prev + 0.001, next - 0.001, targetSeconds);

    std::shared_ptr<WarpMarkerSnapshot> snapshot;
    try { snapshot = std::make_shared<WarpMarkerSnapshot>(); }
    catch (...) { return false; }
    snapshot->enabled = true;
    snapshot->mode = track.warpMode.load(std::memory_order_relaxed);
    snapshot->count = count;
    for (int i = 0; i < count; ++i)
    {
        snapshot->source[(size_t)i] = track.warpSourceSeconds[(size_t)i].load(std::memory_order_relaxed);
        snapshot->target[(size_t)i] = i == markerIndex ? clamped
            : track.warpTargetSeconds[(size_t)i].load(std::memory_order_relaxed);
    }
    track.warpTargetSeconds[(size_t)markerIndex].store(clamped, std::memory_order_relaxed);
    std::atomic_store(&track.warpMarkerSnapshot, std::move(snapshot));
    track.warpEnabled.store(true, std::memory_order_release);
    return true;
}

bool AudioEngine::removeTrackWarpMarker(int trackIndex, int markerIndex) noexcept
{
    if (!isValidTrackIndex(trackIndex)) return false;
    auto& track = *tracks[(size_t)trackIndex];
    const int count = track.warpMarkerCount.load(std::memory_order_acquire);
    if (markerIndex <= 0 || markerIndex >= count - 1) return false;

    std::shared_ptr<WarpMarkerSnapshot> snapshot;
    try { snapshot = std::make_shared<WarpMarkerSnapshot>(); }
    catch (...) { return false; }
    snapshot->enabled = true;
    snapshot->mode = track.warpMode.load(std::memory_order_relaxed);
    snapshot->count = count - 1;
    for (int i = 0, src = 0; i < snapshot->count; ++i, ++src)
    {
        if (src == markerIndex) ++src;
        snapshot->source[(size_t)i] = track.warpSourceSeconds[(size_t)src].load(std::memory_order_relaxed);
        snapshot->target[(size_t)i] = track.warpTargetSeconds[(size_t)src].load(std::memory_order_relaxed);
    }
    for (int i = 0; i < snapshot->count; ++i)
    {
        track.warpSourceSeconds[(size_t)i].store(snapshot->source[(size_t)i], std::memory_order_relaxed);
        track.warpTargetSeconds[(size_t)i].store(snapshot->target[(size_t)i], std::memory_order_relaxed);
    }
    std::atomic_store(&track.warpMarkerSnapshot, snapshot);
    track.warpMarkerCount.store(snapshot->count, std::memory_order_release);
    return true;
}

AudioEngine::WarpSnapshot AudioEngine::getTrackWarpSnapshot(int trackIndex) const noexcept
{
    WarpSnapshot result;
    if (!isValidTrackIndex(trackIndex)) return result;
    const auto snapshot = std::atomic_load(&tracks[(size_t)trackIndex]->warpMarkerSnapshot);
    if (snapshot == nullptr) return result;
    result.enabled = snapshot->enabled;
    result.mode = juce::jlimit(0, 6, snapshot->mode);
    result.count = juce::jlimit(0, maxWarpMarkers, snapshot->count);
    for (int i = 0; i < result.count; ++i)
    {
        result.source[(size_t)i] = snapshot->source[(size_t)i];
        result.target[(size_t)i] = snapshot->target[(size_t)i];
    }
    return result;
}

int AudioEngine::getTrackWarpMarkerCount(int trackIndex) const noexcept
{
    if (!isValidTrackIndex(trackIndex)) return 0;
    const auto snapshot = std::atomic_load(&tracks[(size_t)trackIndex]->warpMarkerSnapshot);
    return snapshot != nullptr ? snapshot->count : 0;
}

double AudioEngine::getTrackWarpMarkerSourceSeconds(int trackIndex, int markerIndex) const noexcept
{
    if (!isValidTrackIndex(trackIndex)) return 0.0;
    const auto snapshot = std::atomic_load(&tracks[(size_t)trackIndex]->warpMarkerSnapshot);
    return snapshot != nullptr && markerIndex >= 0 && markerIndex < snapshot->count ? snapshot->source[(size_t)markerIndex] : 0.0;
}

double AudioEngine::getTrackWarpMarkerTargetSeconds(int trackIndex, int markerIndex) const noexcept
{
    if (!isValidTrackIndex(trackIndex)) return 0.0;
    const auto snapshot = std::atomic_load(&tracks[(size_t)trackIndex]->warpMarkerSnapshot);
    return snapshot != nullptr && markerIndex >= 0 && markerIndex < snapshot->count ? snapshot->target[(size_t)markerIndex] : 0.0;
}

AudioEngine::AudioBufferSnapshot AudioEngine::getAudioTrackSnapshot(int trackIndex) const noexcept
{
    AudioBufferSnapshot snapshot;
    if (!isValidTrackIndex(trackIndex)) return snapshot;

    const auto& track = *tracks[(size_t)trackIndex];
    snapshot.loaded = track.loaded.load(std::memory_order_acquire);
    if (!snapshot.loaded) return snapshot;

    snapshot.buffer = std::atomic_load(&track.buffer);
    snapshot.numSamples = snapshot.buffer != nullptr ? snapshot.buffer->getNumSamples() : 0;
    snapshot.lengthSeconds = track.lengthSeconds.load(std::memory_order_relaxed);
    snapshot.sampleRate = track.bufferSampleRate.load(std::memory_order_relaxed);
    if (!track.loaded.load(std::memory_order_acquire))
    {
        snapshot.loaded = false;
        snapshot.valid = false;
        snapshot.buffer.reset();
        snapshot.numSamples = 0;
        snapshot.lengthSeconds = 0.0;
        snapshot.sampleRate = 0.0;
        return snapshot;
    }
    snapshot.valid = snapshot.buffer != nullptr
        && snapshot.numSamples > 0
        && std::isfinite(snapshot.lengthSeconds) && snapshot.lengthSeconds > 0.0
        && std::isfinite(snapshot.sampleRate) && snapshot.sampleRate > 0.0;
    return snapshot;
}

bool AudioEngine::loadAudioFileIntoTrack(int trackIndex, const juce::File& file, juce::String& error)
{
    error.clear();
    if (!isValidTrackIndex(trackIndex)) { error = "Invalid audio track."; return false; }
    if (!file.existsAsFile()) { error = "The selected audio file does not exist."; return false; }
    juce::AudioFormatManager formatManager; formatManager.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
    if (reader == nullptr) { error = "BSM DAW could not read this audio format. Use WAV, AIFF or AIF."; return false; }
    // Preserve the established device-rate import path. Offline project loading
    // retains the native rate rather than failing without an audio device.
    const auto deviceRate=sampleRate.load();
    const auto outputRate = deviceRate>0?deviceRate:reader->sampleRate;
    if (!std::isfinite(outputRate) || outputRate <= 0.0) { error = juce::String::fromUTF8("Fréquence du média audio invalide."); return false; }
    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > std::numeric_limits<int>::max()) { error = "The selected audio file is too large to load into memory."; return false; }
    const auto inputSamples = static_cast<int>(reader->lengthInSamples);
    const auto inputChannels = juce::jmax(1, juce::jmin(2, static_cast<int>(reader->numChannels)));
    std::shared_ptr<juce::AudioBuffer<float>> decodedBuffer;
    try
    {
        decodedBuffer = std::make_shared<juce::AudioBuffer<float>>(inputChannels, inputSamples);
        decodedBuffer->clear();
    }
    catch (...)
    {
        error = "Not enough memory to decode the selected audio file.";
        return false;
    }
    if (!reader->read(decodedBuffer.get(), 0, inputSamples, 0, true, true)) { error = "Failed to decode the selected audio file."; return false; }
    const auto sourceRate = reader->sampleRate;
    const auto ratio = sourceRate / outputRate;
    if (ratio <= 0.0) { error = "The selected audio file has an invalid sample rate."; return false; }
    const auto outputSamples64 = static_cast<std::int64_t>(std::floor(static_cast<double>(inputSamples) / ratio));
    if (outputSamples64 <= 0 || outputSamples64 > std::numeric_limits<int>::max()) { error = "The resampled audio file is too large to load into memory."; return false; }
    const auto outputSamples = static_cast<int>(outputSamples64);
    std::shared_ptr<juce::AudioBuffer<float>> newBuffer;
    try
    {
        newBuffer = std::make_shared<juce::AudioBuffer<float>>(inputChannels, outputSamples);
        newBuffer->clear();
        if (std::abs(sourceRate - outputRate) > 0.01)
            for (int channel = 0; channel < inputChannels; ++channel) { juce::LagrangeInterpolator interpolator; interpolator.process(ratio, decodedBuffer->getReadPointer(channel), newBuffer->getWritePointer(channel), outputSamples); }
        else newBuffer->makeCopyOf(*decodedBuffer);
    }
    catch (...)
    {
        error = "Not enough memory to prepare the selected audio file.";
        return false;
    }

    std::shared_ptr<WarpMarkerSnapshot> newWarpSnapshot;
    try
    {
        newWarpSnapshot = std::make_shared<WarpMarkerSnapshot>();
    }
    catch (...)
    {
        error = "Not enough memory to prepare the audio warp state.";
        return false;
    }
    juce::String newFileName;
    try { newFileName = file.getFileName(); }
    catch (...) { error = "Not enough memory to prepare the audio file name."; return false; }
    const double newLengthSeconds = static_cast<double>(outputSamples) / outputRate;
    newWarpSnapshot->enabled = false;
    newWarpSnapshot->mode = 0;
    newWarpSnapshot->count = 2;
    newWarpSnapshot->source[0] = 0.0;
    newWarpSnapshot->target[0] = 0.0;
    newWarpSnapshot->source[1] = newLengthSeconds;
    newWarpSnapshot->target[1] = newLengthSeconds;

    const bool wasInitialised = initialised.load();
    instrumentResumePending.store(false, std::memory_order_release);
    instrumentPanicPending.store(true, std::memory_order_release);
    playing.store(false); resetTransport();
    if (wasInitialised) deviceManager.removeAudioCallback(this);
    auto& track = *tracks[(size_t)trackIndex];
    track.loaded.store(false, std::memory_order_release);
    track.spectralGeneration.fetch_add(1, std::memory_order_release);
    std::atomic_store(&track.spectralCache, std::shared_ptr<juce::AudioBuffer<float>>{});
    std::atomic_store(&track.buffer, std::move(newBuffer));
    track.contentRevision.fetch_add(1, std::memory_order_relaxed);
    track.clipId = juce::Uuid().toString();
    track.clipGain.store(1);track.clipPan.store(0);track.publishAutomation({},{});track.clipPitch.store(0);track.clipReverse.store(false);track.clipMuted.store(false);
    track.clipOffset.store(0);track.clipEnvelopeLength.store(0);track.clipFadeIn.store(0);track.clipFadeOut.store(0);
    track.autoCrossfadeInStart.store(-1);track.autoCrossfadeInEnd.store(-1);
    track.autoCrossfadeOutStart.store(-1);track.autoCrossfadeOutEnd.store(-1);
    track.crossfadeCurve.store(0);track.autoCrossfadeCurve.store(0);
    track.crossfadeDurationSeconds.store(0);
    track.crossfadeCenter.store(.5);track.crossfadeOutCurve.store(-1);track.crossfadeEnergy.store(false);
    track.autoCrossfadeInCurve.store(-1);track.autoCrossfadeOutCurve.store(-1);
    track.autoCrossfadeInPeer.store(-1);track.autoCrossfadeOutPeer.store(-1);
    track.autoCrossfadeOverlapStart.store(-1);track.autoCrossfadeOverlapEnd.store(-1);
    track.clipTrimStart.store(0);track.clipTrimEnd.store(1);track.warpFormant.store(0);
    track.clipMetadata.clear();std::atomic_store(&track.regionVoices,std::shared_ptr<const AudioTrackState::Regions>{});
    track.playbackEndSeconds.store(0.0,std::memory_order_release);
    track.fileName = std::move(newFileName); track.lengthSeconds.store(newLengthSeconds); track.bufferSampleRate.store(outputRate); track.startSeconds.store(0.0);
    track.warpSourceSeconds[0].store(0.0, std::memory_order_relaxed);
    track.warpTargetSeconds[0].store(0.0, std::memory_order_relaxed);
    track.warpSourceSeconds[1].store(newLengthSeconds, std::memory_order_relaxed);
    track.warpTargetSeconds[1].store(newLengthSeconds, std::memory_order_relaxed);
    track.spectralGeneration.fetch_add(1, std::memory_order_release);
    std::atomic_store(&track.spectralCache, std::shared_ptr<juce::AudioBuffer<float>>{});
    track.warpMarkerCount.store(2, std::memory_order_release);
    track.warpEnabled.store(false, std::memory_order_relaxed);
    track.warpMode.store(0, std::memory_order_relaxed);
    std::atomic_store(&track.warpMarkerSnapshot, std::move(newWarpSnapshot));
    track.loaded.store(true, std::memory_order_release);
    { const juce::ScopedLock lock(stateLock); lastError.clear(); }
    if (wasInitialised) deviceManager.addAudioCallback(this);
    return true;
}

void AudioEngine::clearAudioTrack(int trackIndex)
{
    if (!isValidTrackIndex(trackIndex)) return;
    const bool wasInitialised = initialised.load();
    instrumentResumePending.store(false, std::memory_order_release);
    instrumentPanicPending.store(true, std::memory_order_release);
    playing.store(false); resetTransport();
    if (wasInitialised) deviceManager.removeAudioCallback(this);
    auto& track = *tracks[(size_t)trackIndex];
    track.loaded.store(false, std::memory_order_release);
    std::atomic_store(&track.buffer, std::shared_ptr<juce::AudioBuffer<float>>{}); track.contentRevision.fetch_add(1, std::memory_order_relaxed); track.lengthSeconds.store(0.0); track.bufferSampleRate.store(0.0); track.startSeconds.store(0.0); track.fileName.clear(); track.clipId.clear(); track.clipMetadata.clear();std::atomic_store(&track.regionVoices,std::shared_ptr<const AudioTrackState::Regions>{});
    // Clear the published arrangement end as well as editable clip metadata.
    track.playbackEndSeconds.store(0.0,std::memory_order_release);
    track.warpEnabled.store(false, std::memory_order_relaxed);
    track.warpMode.store(0, std::memory_order_relaxed);
    track.warpMarkerCount.store(0, std::memory_order_release);
    std::atomic_store(&track.warpMarkerSnapshot, std::shared_ptr<WarpMarkerSnapshot>{});
    if (wasInitialised) deviceManager.addAudioCallback(this);
}

bool AudioEngine::splitAudioTrack(int trackIndex, double splitProjectSeconds, int targetTrackIndex, juce::String& error)
{
    error.clear();
    if (!isValidTrackIndex(trackIndex) || !hasAudioFile(trackIndex)) { error = "Select a loaded audio clip first."; return false; }
    const auto rate = getAudioBufferSampleRate(trackIndex);
    if (rate <= 0.0) { error = "The loaded audio clip has no valid sample rate."; return false; }
    auto& source = *tracks[(size_t)trackIndex];
    const auto startSeconds = source.startSeconds.load();
    const auto lengthSeconds = source.lengthSeconds.load();
    const auto splitOffsetSeconds = splitProjectSeconds - startSeconds;
    if (splitOffsetSeconds <= 0.01 || splitOffsetSeconds >= lengthSeconds - 0.01) { error = "Place the playhead inside the audio clip to split it."; return false; }
    if (!isValidTrackIndex(targetTrackIndex) || targetTrackIndex == trackIndex
        || tracks[(size_t)targetTrackIndex]->loaded.load(std::memory_order_acquire))
    {
        error = "Select an empty audio track for the second clip segment.";
        return false;
    }
    const auto sourceWarp = getTrackWarpSnapshot(trackIndex);
    double splitSourceSeconds = splitOffsetSeconds;
    if (sourceWarp.enabled && sourceWarp.count >= 2)
    {
        int segment = 0;
        while (segment < sourceWarp.count - 2 && splitOffsetSeconds > sourceWarp.target[(size_t)(segment + 1)])
            ++segment;
        const double ta = sourceWarp.target[(size_t)segment];
        const double tb = sourceWarp.target[(size_t)(segment + 1)];
        const double sa = sourceWarp.source[(size_t)segment];
        const double sb = sourceWarp.source[(size_t)(segment + 1)];
        const double span = juce::jmax(0.000001, tb - ta);
        const double alpha = juce::jlimit(0.0, 1.0, (splitOffsetSeconds - ta) / span);
        splitSourceSeconds = sa + (sb - sa) * alpha;
    }
    const auto splitSample = static_cast<int>(std::llround(splitSourceSeconds * rate));
    const double actualSplitSourceSeconds = static_cast<double>(splitSample) / rate;
    const auto sourceBuffer = std::atomic_load(&source.buffer);
    if (sourceBuffer == nullptr) { error = "The loaded audio clip buffer is unavailable."; return false; }
    const auto sourceSamples = sourceBuffer->getNumSamples();
    if (splitSample <= 0 || splitSample >= sourceSamples) { error = "The split position is outside the audio clip."; return false; }
    const auto rightSamples = sourceSamples - splitSample;
    const auto channels = sourceBuffer->getNumChannels();
    std::shared_ptr<juce::AudioBuffer<float>> leftBuffer;
    std::shared_ptr<juce::AudioBuffer<float>> rightBuffer;
    try
    {
        leftBuffer = std::make_shared<juce::AudioBuffer<float>>(channels, splitSample);
        rightBuffer = std::make_shared<juce::AudioBuffer<float>>(channels, rightSamples);
        leftBuffer->clear();
        rightBuffer->clear();
        for (int channel = 0; channel < channels; ++channel)
        {
            leftBuffer->copyFrom(channel, 0, *sourceBuffer, channel, 0, splitSample);
            rightBuffer->copyFrom(channel, 0, *sourceBuffer, channel, splitSample, rightSamples);
        }
    }
    catch (...)
    {
        error = "Not enough memory to split the audio clip.";
        return false;
    }
    const double leftTargetLength = sourceWarp.enabled ? splitOffsetSeconds : static_cast<double>(splitSample) / rate;
    const double rightTargetLength = sourceWarp.enabled ? juce::jmax(0.0, lengthSeconds - splitOffsetSeconds) : static_cast<double>(rightSamples) / rate;
    std::shared_ptr<WarpMarkerSnapshot> leftWarpSnapshot;
    std::shared_ptr<WarpMarkerSnapshot> rightWarpSnapshot;
    try
    {
        leftWarpSnapshot = std::make_shared<WarpMarkerSnapshot>();
        rightWarpSnapshot = std::make_shared<WarpMarkerSnapshot>();
    }
    catch (...)
    {
        error = "Not enough memory to prepare the split warp state.";
        return false;
    }

    leftWarpSnapshot->enabled = sourceWarp.enabled;
    leftWarpSnapshot->mode = sourceWarp.mode;
    leftWarpSnapshot->count = 2;
    leftWarpSnapshot->source[0] = 0.0;
    leftWarpSnapshot->target[0] = 0.0;
    leftWarpSnapshot->source[1] = actualSplitSourceSeconds;
    leftWarpSnapshot->target[1] = leftTargetLength;

    rightWarpSnapshot->enabled = sourceWarp.enabled;
    rightWarpSnapshot->mode = sourceWarp.mode;
    rightWarpSnapshot->count = 2;
    rightWarpSnapshot->source[0] = 0.0;
    rightWarpSnapshot->target[0] = 0.0;
    rightWarpSnapshot->source[1] = static_cast<double>(rightSamples) / rate;
    rightWarpSnapshot->target[1] = rightTargetLength;

    if (sourceWarp.count >= 2)
    {
        for (int markerIndex = 1; markerIndex < sourceWarp.count - 1; ++markerIndex)
        {
            const double markerSource = sourceWarp.source[(size_t)markerIndex];
            const double markerTarget = sourceWarp.target[(size_t)markerIndex];
            if (markerTarget < splitOffsetSeconds - 0.001 && markerSource < actualSplitSourceSeconds - 0.001)
            {
                const int index = leftWarpSnapshot->count - 1;
                if (leftWarpSnapshot->count < maxWarpMarkers)
                {
                    leftWarpSnapshot->source[(size_t)leftWarpSnapshot->count] = leftWarpSnapshot->source[(size_t)index];
                    leftWarpSnapshot->target[(size_t)leftWarpSnapshot->count] = leftWarpSnapshot->target[(size_t)index];
                    leftWarpSnapshot->source[(size_t)index] = markerSource;
                    leftWarpSnapshot->target[(size_t)index] = markerTarget;
                    ++leftWarpSnapshot->count;
                }
            }
            else if (markerTarget > splitOffsetSeconds + 0.001 && markerSource > actualSplitSourceSeconds + 0.001)
            {
                const int index = rightWarpSnapshot->count - 1;
                if (rightWarpSnapshot->count < maxWarpMarkers)
                {
                    rightWarpSnapshot->source[(size_t)rightWarpSnapshot->count] = rightWarpSnapshot->source[(size_t)index];
                    rightWarpSnapshot->target[(size_t)rightWarpSnapshot->count] = rightWarpSnapshot->target[(size_t)index];
                    rightWarpSnapshot->source[(size_t)index] = markerSource - actualSplitSourceSeconds;
                    rightWarpSnapshot->target[(size_t)index] = markerTarget - splitOffsetSeconds;
                    ++rightWarpSnapshot->count;
                }
            }
        }
    }

    juce::String rightFileName;
    try { rightFileName = source.fileName + " - Split"; }
    catch (...) { error = "Not enough memory to prepare the split clip name."; return false; }

    const bool wasInitialised = initialised.load();
    const auto savedPlaying = playing.load();
    if (wasInitialised) deviceManager.removeAudioCallback(this);
    playing.store(false);
    source.loaded.store(false, std::memory_order_release);
    std::atomic_store(&source.buffer, std::move(leftBuffer));
    source.contentRevision.fetch_add(1, std::memory_order_relaxed);

    source.lengthSeconds.store(leftTargetLength);
    source.bufferSampleRate.store(rate);
    source.loaded.store(true, std::memory_order_release);
    auto& right = *tracks[(size_t)targetTrackIndex];
    right.loaded.store(false, std::memory_order_release);
    std::atomic_store(&right.buffer, std::move(rightBuffer));
    right.contentRevision.fetch_add(1, std::memory_order_relaxed);
    right.fileName = std::move(rightFileName);
    right.lengthSeconds.store(rightTargetLength);
    right.bufferSampleRate.store(rate);
    right.startSeconds.store(startSeconds + splitOffsetSeconds);
    right.gain.store(source.gain.load());
    right.pan.store(source.pan.load());
    right.muted.store(source.muted.load());
    right.solo.store(source.solo.load());
    right.warpEnabled.store(false, std::memory_order_relaxed);
    right.warpMode.store(sourceWarp.mode, std::memory_order_relaxed);
    right.loaded.store(true, std::memory_order_release);
    for (int i = 0; i < leftWarpSnapshot->count; ++i)
    {
        source.warpSourceSeconds[(size_t)i].store(leftWarpSnapshot->source[(size_t)i], std::memory_order_relaxed);
        source.warpTargetSeconds[(size_t)i].store(leftWarpSnapshot->target[(size_t)i], std::memory_order_relaxed);
    }
    source.warpMarkerCount.store(leftWarpSnapshot->count, std::memory_order_release);
    source.warpMode.store(sourceWarp.mode, std::memory_order_relaxed);
    source.warpEnabled.store(sourceWarp.enabled, std::memory_order_relaxed);
    std::atomic_store(&source.warpMarkerSnapshot, std::move(leftWarpSnapshot));

    for (int i = 0; i < rightWarpSnapshot->count; ++i)
    {
        right.warpSourceSeconds[(size_t)i].store(rightWarpSnapshot->source[(size_t)i], std::memory_order_relaxed);
        right.warpTargetSeconds[(size_t)i].store(rightWarpSnapshot->target[(size_t)i], std::memory_order_relaxed);
    }
    right.warpMarkerCount.store(rightWarpSnapshot->count, std::memory_order_release);
    right.warpMode.store(sourceWarp.mode, std::memory_order_relaxed);
    right.warpEnabled.store(sourceWarp.enabled, std::memory_order_relaxed);
    std::atomic_store(&right.warpMarkerSnapshot, std::move(rightWarpSnapshot));
    if (savedPlaying)
    {
        instrumentPanicPending.store(true, std::memory_order_release);
        instrumentResumePending.store(true, std::memory_order_release);
    }
    if (wasInitialised) deviceManager.addAudioCallback(this);
    if (savedPlaying) setPlaying(true);
    return true;
}

bool AudioEngine::hasAudioFile(int trackIndex) const noexcept { return isValidTrackIndex(trackIndex) && tracks[(size_t)trackIndex]->loaded.load(std::memory_order_acquire); }
juce::String AudioEngine::getAudioFileName(int trackIndex) const { return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->fileName : juce::String{}; }
std::vector<AudioEngine::AudioClipMetadata> AudioEngine::getAudioClips(int trackIndex) const
{
    if (!isValidTrackIndex(trackIndex))
        return {};
    const juce::ScopedLock lock(stateLock);
    return tracks[(size_t)trackIndex]->clipMetadata;
}

bool AudioEngine::addAudioClipMetadata(int trackIndex,const AudioClipMetadata& clip)
{
    auto clips=getAudioClips(trackIndex);clips.push_back(clip);return replaceAudioClips(trackIndex,clips);
}

bool AudioEngine::validClipAutomation(const ClipAutomationCurve& curve,bool pan) noexcept
{
    if(curve.points.size()<2||curve.points.size()>maxClipAutomationPoints)return false;
    if(curve.points.front().time!=0.||curve.points.back().time!=1.)return false;
    double previous=-1.;
    for(const auto& p:curve.points){
        if(!std::isfinite(p.time)||p.time<0.||p.time>1.||p.time<=previous||
           !std::isfinite(p.value)||p.value<(pan?-1.f:0.f)||p.value>(pan?1.f:4.f)||
           p.shape<0||p.shape>5||!std::isfinite(p.domainStart)||!std::isfinite(p.domainEnd)||
           p.domainStart<0.||p.domainEnd>1.||p.domainEnd<=p.domainStart||
           !std::isfinite(p.handle1)||!std::isfinite(p.handle2)||p.handle1<0.||p.handle2>1.||p.handle1>p.handle2)return false;
        previous=p.time;
    }
    return true;
}
namespace {
double clipAutomationShape(const AudioEngine::ClipAutomationPoint& a,double x) noexcept {
    switch(a.shape){
        case 1:return x*x;
        case 2:return x*x*(3.-2.*x);
        case 3:return std::expm1(4.*x)/std::expm1(4.);
        case 4:return std::log1p(std::expm1(4.)*x)/4.;
        case 5:{const double u=1.-x;return 3.*u*u*x*a.handle1+3.*u*x*x*a.handle2+x*x*x;}
        default:return x;
    }
}
}
float AudioEngine::evaluateClipAutomation(const ClipAutomationCurve& curve,double time) noexcept
{
    const auto& points=curve.points;
    if(points.empty())return 0.f;
    if(time<=points.front().time)return points.front().value;
    if(time>=points.back().time)return points.back().value;
    const auto right=std::upper_bound(points.begin(),points.end(),time,
        [](double t,const ClipAutomationPoint& point){return t<point.time;});
    if(right==points.begin()||right==points.end())return points.back().value;
    const auto& b=*right;const auto& a=*(right-1);
    double x=(time-a.time)/(b.time-a.time);
    if(a.domainStart==0.&&a.domainEnd==1.)x=clipAutomationShape(a,x);
    else{
        const double lo=clipAutomationShape(a,a.domainStart),hi=clipAutomationShape(a,a.domainEnd);
        if(hi-lo>1.e-15)x=juce::jlimit(0.,1.,(clipAutomationShape(a,a.domainStart+(a.domainEnd-a.domainStart)*x)-lo)/(hi-lo));
    }
    return a.value+(b.value-a.value)*(float)x;
}
void AudioEngine::normalizeBezierSegment(ClipAutomationPoint& p) noexcept
{
    if(p.shape!=5||(p.domainStart==0.&&p.domainEnd==1.))return;
    const double lo=p.domainStart,hi=p.domainEnd,width=hi-lo;
    const double y0=clipAutomationShape(p,lo),y1=clipAutomationShape(p,hi),span=y1-y0;
    auto derivative=[&](double t){const double u=1.-t;
        return 3.*(u*u*p.handle1+2.*u*t*(p.handle2-p.handle1)+t*t*(1.-p.handle2));};
    if(span>1.e-15){
        const double a=juce::jlimit(0.,1.,width*derivative(lo)/(3.*span));
        const double b=juce::jlimit(a,1.,1.-width*derivative(hi)/(3.*span));
        p.handle1=a;p.handle2=b;
    }else{p.handle1=1./3.;p.handle2=2./3.;}
    p.domainStart=0.;p.domainEnd=1.;
}
bool AudioEngine::cropClipAutomation(ClipAutomationPtr& curve,double from,double to)
{
    if(!curve)return true;
    if(!std::isfinite(from)||!std::isfinite(to)||to<=from)return false;
    if(from==0.&&to==1.)return true;
    try{
        auto next=std::make_shared<ClipAutomationCurve>();next->relative=curve->relative;
        std::vector<double> cuts{from};
        for(const auto& p:curve->points)if(p.time>from&&p.time<to)cuts.push_back(p.time);
        cuts.push_back(to);
        if(cuts.size()>maxClipAutomationPoints)return false;
        for(size_t i=0;i<cuts.size();++i){
            const double x=cuts[i];
            ClipAutomationPoint p{(x-from)/(to-from),evaluateClipAutomation(*curve,x),0};
            if(i+1<cuts.size()&&x>=0.&&x<1.&&cuts[i+1]<=1.){
                const auto right=std::upper_bound(curve->points.begin(),curve->points.end(),x,
                    [](double t,const ClipAutomationPoint& point){return t<point.time;});
                if(right!=curve->points.begin()&&right!=curve->points.end()){
                    const auto& src=*(right-1);const double width=right->time-src.time;
                    const double a=(x-src.time)/width,b=(cuts[i+1]-src.time)/width;
                    p.shape=src.shape;p.handle1=src.handle1;p.handle2=src.handle2;
                    p.domainStart=juce::jlimit(0.,1.,src.domainStart+(src.domainEnd-src.domainStart)*a);
                    p.domainEnd=juce::jlimit(0.,1.,src.domainStart+(src.domainEnd-src.domainStart)*b);
                    if(p.domainEnd<=p.domainStart){p.shape=0;p.domainStart=0.;p.domainEnd=1.;}
                }
            }
            if(i==0)p.time=0.;else if(i+1==cuts.size())p.time=1.;
            if(!next->points.empty()&&p.time<=next->points.back().time)return false;
            next->points.push_back(p);
        }
        curve=next;return true;
    }catch(...){return false;}
}
void AudioEngine::writeAudioClipProperties(juce::XmlElement& element,const AudioClipMetadata& clip)
{
    element.setAttribute("id",clip.id);
    element.setAttribute("sourceName",clip.sourceName);
    element.setAttribute("sourcePath",clip.sourcePath);
    element.setAttribute("startSeconds",clip.startSeconds);
    element.setAttribute("lengthSeconds",clip.lengthSeconds);
    element.setAttribute("trimStart",clip.trimStartFraction);
    element.setAttribute("trimEnd",clip.trimEndFraction);
    element.setAttribute("clipGain",(double)clip.clipGain);
    element.setAttribute("clipPan",(double)clip.clipPan);
    auto writeAutomation=[&](const char* tag,const ClipAutomationPtr& curve){
        if(!curve)return;
        auto* xml=element.createNewChildElement(tag);xml->setAttribute("relative",curve->relative);
        for(const auto& point:curve->points){
            auto* p=xml->createNewChildElement("Point");
            p->setAttribute("time",point.time);p->setAttribute("value",(double)point.value);p->setAttribute("shape",point.shape);
            if(point.domainStart!=0.||point.domainEnd!=1.){p->setAttribute("domainStart",point.domainStart);p->setAttribute("domainEnd",point.domainEnd);}
            if(point.shape==5){p->setAttribute("handle1",point.handle1);p->setAttribute("handle2",point.handle2);}
        }
    };
    writeAutomation("GainAutomation",clip.gainAutomation);writeAutomation("PanAutomation",clip.panAutomation);
    element.setAttribute("pitchSemitones",clip.pitchSemitones);
    element.setAttribute("reverse",clip.reverse);
    element.setAttribute("muted",clip.muted);
    element.setAttribute("fadeInSeconds",clip.fadeInSeconds);
    element.setAttribute("fadeOutSeconds",clip.fadeOutSeconds);
    element.setAttribute("fadeInCurve",clip.fadeInCurve);
    element.setAttribute("fadeOutCurve",clip.fadeOutCurve);
    element.setAttribute("crossfadeCurve",clip.crossfadeCurve);
    element.setAttribute("crossfadeDurationSeconds",clip.crossfadeDurationSeconds);
    element.setAttribute("crossfadeCenter",clip.crossfadeCenter);
    element.setAttribute("crossfadeOutCurve",clip.crossfadeOutCurve);
    element.setAttribute("crossfadeEnergy",clip.crossfadeEnergy);
    element.setAttribute("offsetSeconds",clip.offsetSeconds);
    element.setAttribute("envelopeLengthSeconds",clip.envelopeLengthSeconds);
    element.setAttribute("formant",clip.formant);
    auto* warp=element.createNewChildElement("Warp");
    warp->setAttribute("enabled",clip.warp.enabled);warp->setAttribute("mode",clip.warp.mode);
    for(int i=0;i<clip.warp.count;++i){auto* m=warp->createNewChildElement("Marker");m->setAttribute("source",clip.warp.source[(size_t)i]);m->setAttribute("target",clip.warp.target[(size_t)i]);}

}
AudioEngine::AudioClipMetadata AudioEngine::readAudioClipProperties(const juce::XmlElement& element)
{
    AudioClipMetadata clip;
    clip.id=element.getStringAttribute("id");
    clip.sourceName=element.getStringAttribute("sourceName");
    clip.sourcePath=element.getStringAttribute("sourcePath");
    clip.startSeconds=element.getDoubleAttribute("startSeconds",0.0);
    clip.lengthSeconds=element.getDoubleAttribute("lengthSeconds",0.0);
    clip.trimStartFraction=element.getDoubleAttribute("trimStart",0.0);
    clip.trimEndFraction=element.getDoubleAttribute("trimEnd",1.0);
    clip.clipGain=(float)element.getDoubleAttribute("clipGain",1.0);
    clip.clipPan=(float)element.getDoubleAttribute("clipPan",0.0);
    auto readAutomation=[&](const char* tag,bool pan)->ClipAutomationPtr{
        auto* xml=element.getChildByName(tag);if(!xml)return {};
        auto curve=std::make_shared<ClipAutomationCurve>();curve->relative=xml->getBoolAttribute("relative",true);
        for(auto* p=xml->getFirstChildElement();p;p=p->getNextElement()){
            if(!p->hasTagName("Point")||!p->hasAttribute("time")||!p->hasAttribute("value")||
               !p->hasAttribute("shape")||curve->points.size()>=maxClipAutomationPoints)return {};
            curve->points.push_back({p->getDoubleAttribute("time",-1.),
                (float)p->getDoubleAttribute("value",5.),p->getIntAttribute("shape",-1),
                p->getDoubleAttribute("domainStart",0.),p->getDoubleAttribute("domainEnd",1.),
                p->getDoubleAttribute("handle1",1./3.),p->getDoubleAttribute("handle2",2./3.)});
        }
        return validClipAutomation(*curve,pan)?ClipAutomationPtr(curve):ClipAutomationPtr{};
    };
    clip.gainAutomation=readAutomation("GainAutomation",false);
    clip.panAutomation=readAutomation("PanAutomation",true);
    clip.pitchSemitones=element.getDoubleAttribute("pitchSemitones",0.0);
    clip.reverse=element.getBoolAttribute("reverse",false);
    clip.muted=element.getBoolAttribute("muted",false);
    clip.fadeInSeconds=element.getDoubleAttribute("fadeInSeconds",0.0);
    clip.fadeOutSeconds=element.getDoubleAttribute("fadeOutSeconds",0.0);
    clip.fadeInCurve=juce::jlimit(0,LibertyAudioCrossfade::maxCurve,element.getIntAttribute("fadeInCurve",0));
    clip.fadeOutCurve=juce::jlimit(0,LibertyAudioCrossfade::maxCurve,element.getIntAttribute("fadeOutCurve",0));
    clip.crossfadeCurve=element.getIntAttribute("crossfadeCurve",0);
    clip.crossfadeDurationSeconds=element.getDoubleAttribute("crossfadeDurationSeconds",0.0);
    clip.crossfadeCenter=element.getDoubleAttribute("crossfadeCenter",.5);
    clip.crossfadeOutCurve=element.getIntAttribute("crossfadeOutCurve",-1);
    clip.crossfadeEnergy=element.getBoolAttribute("crossfadeEnergy",false);
    clip.offsetSeconds=element.getDoubleAttribute("offsetSeconds",0);
    clip.envelopeLengthSeconds=element.getDoubleAttribute("envelopeLengthSeconds",0);
    clip.formant=element.getDoubleAttribute("formant",0);
    if(auto* warp=element.getChildByName("Warp")){
        clip.warp.enabled=warp->getBoolAttribute("enabled",false);clip.warp.mode=warp->getIntAttribute("mode",0);
        for(auto* m:warp->getChildIterator()){if(clip.warp.count>=maxWarpMarkers)break;
            const auto i=(size_t)clip.warp.count++;clip.warp.source[i]=m->getDoubleAttribute("source");clip.warp.target[i]=m->getDoubleAttribute("target");}
    }

    return clip;
}

std::shared_ptr<const AudioEngine::AudioTrackState::Regions>
AudioEngine::prepareExtraVoices(const std::vector<AudioClipMetadata>& clips)
{
    auto voices=std::make_shared<AudioTrackState::Regions>(clips.size());
    for(const auto& clip:clips)
        voices->add(clip.startSeconds,clip.lengthSeconds,prepareAudioVoice(clip));
    voices->seal();
    return voices;
}

bool AudioEngine::replaceAudioClips(int trackIndex, const std::vector<AudioClipMetadata>& clips)
{
    if(!isValidTrackIndex(trackIndex))return false;
    try {
        std::set<juce::String> ids;
        for(const auto& c:clips)
            if(!validAudioClip(c) || !ids.insert(c.id).second)return false;
        auto prepared=clips;
        auto voiceSnapshot=prepareExtraVoices(prepared);
        const double endSeconds=voiceSnapshot->endSeconds();
        const juce::ScopedLock lock(stateLock);
        tracks[(size_t)trackIndex]->clipMetadata.swap(prepared);
        std::atomic_store(&tracks[(size_t)trackIndex]->regionVoices,std::move(voiceSnapshot));
        tracks[(size_t)trackIndex]->playbackEndSeconds.store(endSeconds,std::memory_order_release);
        return true;
    }catch(...){return false;}
}

bool AudioEngine::loadAudioClipSource(int trackIndex, const juce::String& clipId,
                                      const juce::File& sourceFile, juce::String& error)
{
    error.clear();
    if (!isValidTrackIndex(trackIndex) || clipId.isEmpty())
    {
        error = "Invalid audio clip.";
        return false;
    }
    if (!sourceFile.existsAsFile())
    {
        error = "Audio clip source file not found.";
        return false;
    }
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(sourceFile));
    if (!reader || reader->lengthInSamples <= 0
        || reader->lengthInSamples > std::numeric_limits<int>::max()
        || reader->sampleRate <= 0.0)
    {
        error = "Unsupported or invalid audio clip source.";
        return false;
    }
    std::shared_ptr<juce::AudioBuffer<float>> decoded;
    try
    {
        decoded = std::make_shared<juce::AudioBuffer<float>>(
            juce::jlimit(1, 2, (int) reader->numChannels),
            (int) reader->lengthInSamples);
    }
    catch (...)
    {
        error = "Not enough memory for audio clip source.";
        return false;
    }
    if (!reader->read(decoded.get(), 0, decoded->getNumSamples(), 0, true, true))
    {
        error = "Unable to decode audio clip source.";
        return false;
    }
    auto clips=getAudioClips(trackIndex);
    for(auto& clip:clips){
        if(clip.id!=clipId)continue;
        clip.sourceBuffer=decoded;clip.sourceSampleRate=reader->sampleRate;
        if(clip.sourceName.isEmpty())clip.sourceName=sourceFile.getFileName();
        clip.sourcePath=sourceFile.getFullPathName();
        return replaceAudioClips(trackIndex,clips);
    }
    error = "Audio clip no longer exists.";
    return false;
}

void AudioEngine::clearAudioClipMetadata(int trackIndex)
{
    if (!isValidTrackIndex(trackIndex))
        return;
    const juce::ScopedLock lock(stateLock);
    tracks[(size_t)trackIndex]->clipMetadata.clear();std::atomic_store(&tracks[(size_t)trackIndex]->regionVoices,std::shared_ptr<const AudioTrackState::Regions>{});
    tracks[(size_t)trackIndex]->playbackEndSeconds.store(0.0,std::memory_order_release);
}

juce::String AudioEngine::getAudioClipId(int trackIndex) const
{
    return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->clipId : juce::String{};
}
void AudioEngine::setAudioClipId(int trackIndex, const juce::String& id)
{
    if (isValidTrackIndex(trackIndex))
        tracks[(size_t)trackIndex]->clipId = id;
}
void AudioEngine::setAudioFileName(int trackIndex, const juce::String& name) { if (isValidTrackIndex(trackIndex)) tracks[(size_t)trackIndex]->fileName = name; }
double AudioEngine::getAudioFileLengthSeconds(int trackIndex) const noexcept { return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->lengthSeconds.load() : 0.0; }
void AudioEngine::setAudioFileLengthSeconds(int trackIndex, double seconds) noexcept
{
    if (!isValidTrackIndex(trackIndex) || !std::isfinite(seconds) || seconds <= 0.0) return;
    tracks[(size_t)trackIndex]->lengthSeconds.store(seconds, std::memory_order_relaxed);
}
std::shared_ptr<const juce::AudioBuffer<float>> AudioEngine::getAudioBufferSnapshot(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex) ? std::atomic_load(&tracks[(size_t)trackIndex]->buffer) : nullptr;
}
double AudioEngine::getAudioBufferSampleRate(int trackIndex) const noexcept
{
    return getAudioTrackSnapshot(trackIndex).getSampleRate();
}

std::uint64_t AudioEngine::getAudioContentRevision(int trackIndex) const noexcept
{
    return isValidTrackIndex(trackIndex) ? tracks[(size_t)trackIndex]->contentRevision.load(std::memory_order_relaxed) : 0;
}

bool AudioEngine::isSpectralCacheReadyForTesting(int trackIndex)
{
    const juce::ScopedLock guard(spectralTrackListLock);
    if (trackIndex < 0 || trackIndex >= static_cast<int>(tracks.size()))
        return false;
    const auto& track = *tracks[static_cast<std::size_t>(trackIndex)];
    const auto generation = track.spectralGeneration.load(std::memory_order_acquire);
    return generation != 0
        && generation == track.spectralReadyGeneration.load(std::memory_order_acquire)
        && std::atomic_load(&track.spectralCache) != nullptr;
}

void AudioEngine::CallbackScratch::prepare(int frames)
{
    const auto reserve=[frames](juce::AudioBuffer<float>& b)
    {
        b.setSize(2,frames,false,false,true);
        b.clear();
    };
    for(auto& b:buses)reserve(b);
    reserve(drum);reserve(instrument);reserve(panic);reserve(track);
    // MIDI capacity in bytes. Dense MIDI/SysEx may still grow the storage.
    for(auto* m:{&live,&piano,&notes,&panicNotes})
    {
        m->ensureSize(65536);
        m->clear();
    }
}

void AudioEngine::prepareCallbackScratch(int frames)
{
    const int capacity=juce::jmax(1024,frames,preparedScratchFrames.load(std::memory_order_relaxed));
    callbackScratch.prepare(capacity);
    preparedScratchFrames.store(capacity,std::memory_order_relaxed);
}

bool AudioEngine::buildRealtimePlanForTesting(LibertyRealtime::Plan& plan) const
{
    if(initialised.load(std::memory_order_acquire)||playing.load())return false;
    return collectPdcPlan(plan);
}

bool AudioEngine::collectPdcPlan(LibertyRealtime::Plan& plan) const
{
    const auto count=tracks.size()+instrumentPlayback.size();
    if(count>LibertyRealtime::maxLanes)return false;
    std::array<LibertyRealtime::Lane,LibertyRealtime::maxLanes> lanes{};
    auto& host=LibertyPluginHost::instance();
    const int buses=getMixerBusCount();
    for(size_t i=0;i<tracks.size();++i)
        lanes[i]={LibertyMixerBusRouting::destination(getTrackMixerBus((int)i),buses),host.getDeclaredLaneLatency((int)i,false)};
    for(size_t i=0;i<instrumentPlayback.size();++i)
        lanes[tracks.size()+i]={LibertyMixerBusRouting::destination(getInstrumentMixerBus((int)i),buses),host.getDeclaredLaneLatency((int)i,true)};
    return plan.build(lanes.data(),(int)count,buses);
}

bool AudioEngine::configureOfflinePdcForTesting(bool enabled,bool bypass,const std::vector<int>& simulatedAudioLatencies)
{
    if(initialised.load(std::memory_order_acquire)||isAudioDeviceRunning()||playing.load())return false;
    if(!simulatedAudioLatencies.empty()&&simulatedAudioLatencies.size()!=tracks.size())return false;
    for(int latency:simulatedAudioLatencies)if(latency<0)return false;
    dynamicPdcRequested=false;
    offlinePdcSimulated=simulatedAudioLatencies;
    offlinePdcRequested=enabled;offlinePdcBypass=bypass;
    offlinePdcActive=false;offlinePdcLatency=0;offlinePdcBlocks=0;
    return true;
}

bool AudioEngine::configureDynamicOfflinePdcForTesting(int capacity,int transitionFrames)
{
    if(initialised.load(std::memory_order_acquire)||isAudioDeviceRunning()||playing.load()||
       capacity<0||capacity>768000||transitionFrames<1||transitionFrames>8192)return false;
    if(!configureOfflinePdcForTesting(true))return false;
    dynamicPdcRequested=true;dynamicPdcCapacity=capacity;dynamicPdcTransition=transitionFrames;
    return true;
}

bool AudioEngine::prepareOfflinePdc(double rate,int channels)
{
    offlinePdcActive=false;offlinePdcLatency=0;offlinePdcBlocks=0;
    if(!offlinePdcRequested||offlinePdcBypass)return true;
    if(channels!=2||!std::isfinite(rate)||rate<=0.0||rate>384000.0)return false;
    LibertyRealtime::Plan plan;
    if(!offlinePdcSimulated.empty()){
        if(offlinePdcSimulated.size()!=tracks.size()||tracks.size()+instrumentPlayback.size()>LibertyRealtime::maxLanes)return false;
        std::array<LibertyRealtime::Lane,LibertyRealtime::maxLanes> lanes{};
        const int buses=getMixerBusCount();
        for(size_t i=0;i<tracks.size();++i)lanes[i]={getTrackMixerBus((int)i),offlinePdcSimulated[i]};
        auto& host=LibertyPluginHost::instance();
        for(size_t i=0;i<instrumentPlayback.size();++i)
            lanes[tracks.size()+i]={getInstrumentMixerBus((int)i),host.getDeclaredLaneLatency((int)i,true)};
        if(!plan.build(lanes.data(),(int)(tracks.size()+instrumentPlayback.size()),buses))return false;
    }else if(!buildRealtimePlanForTesting(plan))return false;
    dynamicPdcUpdates=0;pdcGeneration=pdcAppliedGeneration=0;pdcPlanRejected=false;pdcMailbox.reset();
    if(dynamicPdcRequested){
        if(!dynamicPdc.prepare(plan,(int)(tracks.size()+instrumentPlayback.size()),getMixerBusCount(),
                               dynamicPdcCapacity,dynamicPdcTransition))return false;
        offlinePdcLatency=plan.latency;offlinePdcActive=true;return true;
    }
    if(plan.latency==0)return true;
    if(!offlinePdc.prepare(plan,(int)(tracks.size()+instrumentPlayback.size()),getMixerBusCount(),(int)(2.0*rate)))return false;
    offlinePdcLatency=plan.latency;offlinePdcActive=true;
    return true;
}

void AudioEngine::consumeOfflinePdcPlan() noexcept
{
    if(!offlinePdcActive||!dynamicPdcRequested)return;
    LibertyPdc::PlanMessage message;
    // Bounded queue: process at most three messages per audio block.
    for(int i=0;i<3&&pdcMailbox.consume(message);++i){
        bool changed=false;
        if(message.generation<=pdcAppliedGeneration||
           message.lanes!=(int)(tracks.size()+instrumentPlayback.size())||
           message.buses!=getMixerBusCount()||
           !dynamicPdc.update(message.plan,message.lanes,message.buses,message.discontinuity,changed)){
            pdcPlanRejected=true;offlinePdcActive=false;return;
        }
        pdcAppliedGeneration=message.generation;
        offlinePdcLatency=message.plan.latency;
        if(changed)++dynamicPdcUpdates;
    }
}

void AudioEngine::prepareHardwarePdc(double rate,int channels)
{
    hardwarePdcPrepared=hardwarePdcBlock=false;hardwarePdcExpectedPosition=-1;
    hardwarePdcPublished.store(false,std::memory_order_release);
    hardwarePdcReportedLatency.store(0,std::memory_order_relaxed);
    if(!hardwarePdcRequested.load(std::memory_order_acquire)||channels!=2||
       !std::isfinite(rate)||rate<=0.0||rate>384000.0)return;
    if(!collectPdcPlan(hardwarePlan))return;
    hardwarePdcAudioCount=(int)tracks.size();
    hardwarePdcInstrumentCount=(int)instrumentPlayback.size();
    hardwarePdcBusCount=getMixerBusCount();
    const int count=hardwarePdcAudioCount+hardwarePdcInstrumentCount;
    // Reserve up to 250 ms, bounded by the 64 MiB bank budget.
    const int memoryCap=static_cast<int>((64ull*1024*1024)/(2*sizeof(float)*(count+LibertyRealtime::maxBuses)))-1;
    hardwarePdcCapacity=juce::jmin(memoryCap,juce::jmax(hardwarePlan.latency,(int)(rate*0.25)));
    if(!hardwarePdc.prepare(hardwarePlan,count,hardwarePdcBusCount,hardwarePdcCapacity,128))return;
    hardwarePdcWasEnabled=hardwarePdcWasRunning=false;
    hardwarePdcRevisions.store(0);hardwarePdcFallbacks.store(0);
    hardwarePdcPrepared=true;
}

void AudioEngine::beginHardwarePdcBlock(int channels) noexcept
{
    hardwarePdcBlock=false;
    if(!hardwarePdcPrepared)return;
    // Bounded snapshot, no waiting and no allocation. Host contention
    // bypasses PDC for this block rather than applying stale compensation.
    const int n=(int)tracks.size(),m=(int)instrumentPlayback.size(),b=getMixerBusCount();
    bool compatible=n==hardwarePdcAudioCount&&m==hardwarePdcInstrumentCount;
    const auto position=transportSamples.load(std::memory_order_relaxed);
    const bool monitoring=inputMonitoringEnabled.load(std::memory_order_acquire)||
        midiCaptureTrack.load(std::memory_order_acquire)>=0||
        monitoredInstrumentTrack.load(std::memory_order_acquire)>=0;
    const bool running=channels==2&&playing.load(std::memory_order_relaxed);
    if(compatible&&running){
        std::array<int,LibertyRealtime::maxLanes> latency{};
        std::array<LibertyRealtime::Lane,LibertyRealtime::maxLanes> lanes{};
        compatible=LibertyPluginHost::instance().tryGetLaneLatencies(n,m,latency.data());
        if(compatible){
            for(int i=0;i<n;++i)lanes[i]={LibertyMixerBusRouting::destination(tracks[(size_t)i]->mixerBusRoute.load(),b),latency[i]};
            for(int i=0;i<m;++i)lanes[n+i]={LibertyMixerBusRouting::destination(instrumentPlayback[(size_t)i]->mixerBusRoute.load(),b),latency[n+i]};
            LibertyRealtime::Plan next;
            bool changed=false;
            compatible=next.build(lanes.data(),n+m,b)&&hardwarePdc.update(next,n+m,b,
                !hardwarePdcWasRunning||position!=hardwarePdcExpectedPosition,changed);
            if(compatible){
                hardwarePlan=next;hardwarePdcBusCount=b;
                if(changed)hardwarePdcRevisions.fetch_add(1,std::memory_order_relaxed);
            }
        }
        if(!compatible)hardwarePdcFallbacks.fetch_add(1,std::memory_order_relaxed);
    }
    // Monitoring requests crossfade to dry, keeping the ring warm.
    // Incompatible plans still require immediate fallback, never stale routing.
    const bool enabled=compatible&&running&&!monitoring;
    const bool process=compatible&&running;
    if(!process&&hardwarePdcWasRunning)hardwarePdc.resetHistory();
    if(process)hardwarePdc.setBypass(!enabled);
    hardwarePdcWasRunning=process;
    hardwarePdcWasEnabled=enabled;
    hardwarePdcBlock=process;
    hardwarePdcPublished.store(enabled,std::memory_order_release);
    hardwarePdcReportedLatency.store(enabled?hardwarePlan.latency:0,std::memory_order_relaxed);
}

void AudioEngine::compensateOfflineLane(int index,juce::AudioBuffer<float>& b,int frames) noexcept
{
    if(hardwarePdcBlock&&b.getNumChannels()>0){
        hardwarePdc.lane(index,b.getWritePointer(0),b.getNumChannels()>1?b.getWritePointer(1):nullptr,frames);
    }
    if(offlinePdcActive&&b.getNumChannels()>0){
        auto* l=b.getWritePointer(0);auto* r=b.getNumChannels()>1?b.getWritePointer(1):nullptr;
        if(dynamicPdcRequested)dynamicPdc.lane(index,l,r,frames);
        else offlinePdc.lane(index,l,r,frames);
    }
}

bool AudioEngine::configureOfflineMulticoreForTesting(unsigned workers,bool adaptive)
{
    if(initialised.load(std::memory_order_acquire)||isAudioDeviceRunning()||playing.load())return false;
    offlinePool.reset();offlineTrackBuffers.clear();
    requestedOfflineWorkers=juce::jmin(8u,workers);
    selectedOfflineWorkers=0;offlineAdaptive=adaptive;
    parallelBlocks=parallelWorkerJobs=parallelFallbacks=adaptiveSerialBlocks=0;
    offlineCooldown={};
    return true;
}

void AudioEngine::renderOfflineTrack(void* ctx,int index) noexcept
{
    juce::ScopedNoDenormals noDenormals;
    auto& batch=*static_cast<OfflineTrackBatch*>(ctx);
    auto& engine=*batch.engine;
    auto& buffer=engine.offlineTrackBuffers[(size_t)index];
    buffer.clear();
    if(!engine.offlineAudible[(size_t)index])return;
    auto& track=*engine.tracks[(size_t)index];
    const auto gain=track.gain.load(),pan=track.pan.load();
    auto* data=buffer.getArrayOfWritePointers();
    engine.mixAudioVoice(track,gain,pan,batch.rate,batch.position,data,batch.channels,batch.frames,batch.group);
    if(const auto voices=track.extraVoices())
        voices->visit(batch.rate,batch.position,batch.frames,[&](AudioTrackState& voice){
            engine.mixAudioVoice(voice,gain,pan,batch.rate,batch.position,data,batch.channels,batch.frames,batch.group);
        });
}

bool AudioEngine::renderOfflineForTesting(juce::AudioBuffer<float>& destination,
                                          double renderSampleRate, int blockSamples,
                                          bool allowSpectralCache,void (*beforeBlock)(AudioEngine&,int,void*),void* hookContext,int pacedSeconds,LibertyCpu::DeadlineBreakdown* timing)
{
    // Dedicated headless test instances only: do not call concurrently with
    // the hardware callback or while the audio device is running.
    if (initialised.load(std::memory_order_acquire) || renderSampleRate <= 0.0
        || blockSamples <= 0 || destination.getNumChannels() < 1)
        return false;
    if(pacedSeconds<0||pacedSeconds>3600||(pacedSeconds>0&&(destination.getNumSamples()<blockSamples||renderSampleRate* pacedSeconds>2147483647.-blockSamples)))return false;
    if(!prepareOfflinePdc(renderSampleRate,destination.getNumChannels()))return false;
    // The spectral worker may publish a cache between two offline renders.
    // Suppress the cache only for explicit sample-parity tests; live playback
    // and normal offline renders continue to use spectral crossfading.
    skipSpectralCacheForOfflineTest.store(!allowSpectralCache, std::memory_order_release);
    sampleRate.store(renderSampleRate, std::memory_order_relaxed);
    // A headless engine never calls initialise(); prepare both MIDI collectors
    // before driving the real callback, just as the hardware path does.
    liveMidiCollector.reset(renderSampleRate);
    pianoPreviewCollector.reset(renderSampleRate);
    prepareCallbackScratch(blockSamples);
    // Headless QA can opt into the exact experimental hardware PDC path.
    // Never run two compensation banks on the same signal.
    if(hardwarePdcRequested.load(std::memory_order_acquire)){
        if(offlinePdcRequested)return false;
        prepareHardwarePdc(renderSampleRate,destination.getNumChannels());
        if(!hardwarePdcPrepared)return false;
    }
    const bool eligible=!allowSpectralCache&&tracks.size()>=16
        &&tracks.size()<=maxParallelTracks&&destination.getNumChannels()==2;
    const unsigned wanted=!eligible?0u:offlineAdaptive?
        LibertyMulticore::recommendedWorkers(std::thread::hardware_concurrency(),(int)tracks.size(),blockSamples,requestedOfflineWorkers):
        requestedOfflineWorkers;
    offlineCooldown={};
    if(wanted!=selectedOfflineWorkers)
    {
        offlinePool.reset();offlineTrackBuffers.clear();selectedOfflineWorkers=0;
        if(wanted>0)
            try {
                offlinePool=std::make_unique<LibertyMulticore::OfflinePool>(wanted);
                offlineTrackBuffers.resize(maxParallelTracks);
                selectedOfflineWorkers=wanted;
            }catch(...){offlinePool.reset();offlineTrackBuffers.clear();}
    }
    offlineParallelActive=offlinePool!=nullptr;
    if(requestedOfflineWorkers&&!offlineParallelActive)++parallelFallbacks;
    if(offlineParallelActive)
        for(size_t i=0;i<tracks.size();++i)
            offlineTrackBuffers[i].setSize(2,blockSamples,false,false,true);
    bufferSize.store(blockSamples, std::memory_order_relaxed);
    outputChannels.store(destination.getNumChannels(), std::memory_order_relaxed);
    transportSamples.store(0, std::memory_order_relaxed);
    playing.store(true, std::memory_order_relaxed);
    juce::AudioIODeviceCallbackContext context {};
    std::int64_t expectedPosition=0;
    bool dynamicOk=true;
    const int totalFrames=pacedSeconds>0?(int)std::llround(renderSampleRate*pacedSeconds):destination.getNumSamples();
    // Headless QA only: keep a bounded record of missed deadlines and print it
    // after rendering. Thread CPU time helps separate scheduling stalls from DSP work.
    using Phases=LibertyCpu::GroupPhases;
    Phases phases;
    const bool traceGroup=pacedSeconds>0&&juce::SystemStats::getEnvironmentVariable("LIBERTY_GROUP_SOAK","")=="1";
    juce::ScopedValueSetter<Phases*> phaseScope(offlinePhaseProbe,traceGroup?&phases:nullptr);
    Phases::Times wallTotals{},cpuTotals{};
    std::uint64_t traced=0,cpuTraced=0;
    struct DeadlineSample { int frame=0; double wall=0.,budget=0.,cpu=-1.; Phases::Sample parts{}; };
    std::array<DeadlineSample,64> deadlineSamples{};
    LibertyCpu::PacedSchedule schedule;
    LibertyCpu::PacedWait pacer(pacedSeconds>0);
    std::uint64_t cpuOver=0,cpuUnavailable=0;
#if defined(LIBERTY_MUSES_HOSTED_QA)
    LibertyCpu::HostedBlock hostedBlock;
    hostedTiming={};
    const bool traceHosted=pacedSeconds>0&&cpuProfiling.load(std::memory_order_relaxed);
    juce::ScopedValueSetter<LibertyCpu::HostedBlock*> probe(hostedProbe,traceHosted?&hostedBlock:nullptr);
#endif
    const auto soakStart=LibertyCpu::Clock::now();
    LibertyCpu::PacedRelease releaseTime{soakStart,false};
    double callbackSeconds=0.,maxCallbackSeconds=0.;std::uint64_t overruns=0;
    for (int offset = 0; offset < totalFrames; offset += blockSamples)
    {
        if(beforeBlock)beforeBlock(*this,offset,hookContext);
        // Experimental control/coordinator polling: outside the real audio callback.
        if(dynamicPdcRequested&&offlinePdcActive){
            LibertyPdc::PlanMessage message;
            const auto actual=transportSamples.load(std::memory_order_relaxed);
            message.lanes=(int)(tracks.size()+instrumentPlayback.size());
            message.buses=getMixerBusCount();
            message.discontinuity=actual!=expectedPosition;
            message.generation=++pdcGeneration;
            if(!collectPdcPlan(message.plan)||!pdcMailbox.publish(message)){
                dynamicOk=false;break;
            }
        }
        const int count = juce::jmin(blockSamples, totalFrames - offset);
        float* channels[2] = { nullptr, nullptr };
        const int n = juce::jmin(2, destination.getNumChannels());
        for (int ch = 0; ch < n; ++ch)
            channels[ch] = destination.getWritePointer(ch, pacedSeconds>0?0:offset);
        const bool configured=offlinePool!=nullptr;
        offlineParallelActive=configured&&(!offlineAdaptive||offlineCooldown.admit());
        const bool usedParallel=offlineParallelActive;
        if(offlineAdaptive&&requestedOfflineWorkers&&!usedParallel)++adaptiveSerialBlocks;
        const auto started=usedParallel&&offlineAdaptive?LibertyCpu::Clock::now():LibertyCpu::Clock::time_point{};
        const auto before=transportSamples.load(std::memory_order_relaxed);
        bool readMeter=timing!=nullptr;
#if defined(LIBERTY_MUSES_HOSTED_QA)
        hostedBlock={};
        readMeter=readMeter||traceHosted;
#endif
        const auto prior=readMeter?getCpuPerformance():LibertyCpu::Snapshot{};
        const bool timeThread=timing||pacedSeconds>0;
        if(traceGroup)phases.seen=0;
        const auto threadStart=timeThread?LibertyCpu::DeadlineBreakdown::threadNs():-1;
        const auto callbackStart=std::chrono::steady_clock::now();
        audioDeviceIOCallbackWithContext(nullptr, 0, channels, n, count, context);
        const auto callbackEnd=std::chrono::steady_clock::now();
        const auto threadEnd=timeThread?LibertyCpu::DeadlineBreakdown::threadNs():-1;
        if(timing)timing->observe(offset,prior,getCpuPerformance(),threadStart,threadEnd,
                                  LibertyCpu::budgetFor(renderSampleRate,count));
        expectedPosition=before+count;
        if(usedParallel&&offlineAdaptive){
            const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(LibertyCpu::Clock::now()-started).count();
            offlineCooldown.observe(static_cast<std::uint64_t>(elapsed),LibertyCpu::budgetFor(renderSampleRate,count));
        }
        if(pacedSeconds>0){
            const double elapsed=std::chrono::duration<double>(callbackEnd-callbackStart).count();
            callbackSeconds+=elapsed;maxCallbackSeconds=std::max(maxCallbackSeconds,elapsed);
            const auto deadline=soakStart+std::chrono::duration_cast<LibertyCpu::Clock::duration>(
                std::chrono::duration<double>((offset+count)/renderSampleRate));
            const bool overBudget=elapsed>count/renderSampleRate;
            schedule.observe(offset,callbackStart,callbackEnd,deadline,overBudget,releaseTime);
#if defined(LIBERTY_MUSES_HOSTED_QA)
            if(traceHosted)
                hostedTiming.observe(offset,hostedBlock,prior,getCpuPerformance(),
                    static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(callbackEnd-callbackStart).count()),
                    LibertyCpu::budgetFor(renderSampleRate,count),overBudget);
#endif
            Phases::Sample parts;
            if(traceGroup){
                phases.at[Phases::master]=callbackEnd;
                phases.thread[Phases::master]=threadEnd;
                phases.seen|=std::size_t(1)<<Phases::master;
                parts=phases.finish(callbackStart,threadStart);
                if(!parts.valid)dynamicOk=false;
                else{
                    ++traced;
                    if(parts.cpuValid)++cpuTraced;
                    for(std::size_t k=0;k<Phases::count;++k){
                        wallTotals[k]+=parts.wall[k];
                        if(parts.cpuValid)cpuTotals[k]+=parts.cpu[k];
                    }
                }
            }
            if(overBudget){
                ++overruns;
                const double cpu=threadStart>=0&&threadEnd>=threadStart?double(threadEnd-threadStart)*1.e-9:-1.;
                if(cpu<0.)++cpuUnavailable;
                else if(cpu>count/renderSampleRate)++cpuOver;
                if(overruns<=deadlineSamples.size())
                    deadlineSamples[size_t(overruns-1)]={offset,elapsed,count/renderSampleRate,cpu,parts};
            }
            if(transportSamples.load(std::memory_order_relaxed)!=expectedPosition||(!playing.load()&&offset+count<totalFrames)){dynamicOk=false;break;}
            for(int ch=0;ch<n;++ch)for(int i=0;i<count;++i)if(!std::isfinite(channels[ch][i]))dynamicOk=false;
            if(!dynamicOk)break;
            if(offset==0||((offset+count)/int(renderSampleRate*60)!=offset/int(renderSampleRate*60)))
                std::fprintf(stderr,"group_soak_progress,%.3f,%.3f,%llu\n",(offset+count)/renderSampleRate,callbackSeconds,(unsigned long long)overruns);
            releaseTime=pacer.until(deadline);
        }
        if(pdcPlanRejected){dynamicOk=false;break;}
    }
    if(pacedSeconds>0){
        const double soakElapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-soakStart).count();
        auto printPhases=[](int frame,const char* clock,const Phases::Times& times){
            std::fprintf(stderr,"group_phase_us,frame=%d,clock=%s,setup=%.3f,audio=%.3f,instruments=%.3f,buses=%.3f,master=%.3f\n",
                frame,clock,times[0]*.001,times[1]*.001,times[2]*.001,times[3]*.001,times[4]*.001);
        };
        if(traceGroup){
            std::fprintf(stderr,"group_phase_coverage,blocks=%llu,cpu_blocks=%llu,miss_details=%llu\n",
                (unsigned long long)traced,(unsigned long long)cpuTraced,
                (unsigned long long)std::min<std::uint64_t>(overruns,deadlineSamples.size()));
            printPhases(-1,"wall_total",wallTotals);
            if(cpuTraced)printPhases(-1,"cpu_total",cpuTotals);
        }
        for(size_t i=0;i<deadlineSamples.size()&&i<overruns;++i){
            const auto& d=deadlineSamples[i];
            if(d.parts.valid){
                printPhases(d.frame,"wall",d.parts.wall);
                if(d.parts.cpuValid)printPhases(d.frame,"cpu",d.parts.cpu);
            }
            std::fprintf(stderr,"group_soak_deadline,frame=%d,seconds=%.6f,elapsed_ms=%.6f,budget_ms=%.6f,thread_cpu_ms=%.6f\n",d.frame,d.frame/renderSampleRate,d.wall*1000.,d.budget*1000.,d.cpu<0.?-1.:d.cpu*1000.);
        }
        std::fprintf(stderr,"group_soak_budget,wall_misses=%llu,cpu_over=%llu,cpu_within=%llu,cpu_unknown=%llu,timing=%s\n",
            (unsigned long long)overruns,(unsigned long long)cpuOver,
            (unsigned long long)(overruns-cpuOver-cpuUnavailable),(unsigned long long)cpuUnavailable,
            !dynamicOk?"INVALID":(overruns||schedule.lateFinishes)?"OPEN":"NO_MISSES_OBSERVED");
        std::fprintf(stderr,"group_soak_pacing,method=%s,waits=%llu,skipped_waits=%llu,fallbacks=%llu,late_after_wait=%llu,late_backlog=%llu,late_during_setup=%llu\n",
            pacer.method(),(unsigned long long)pacer.waits,(unsigned long long)pacer.skipped,(unsigned long long)pacer.fallbacks,
            (unsigned long long)schedule.lateAfterWait,(unsigned long long)schedule.lateBacklog,
            (unsigned long long)schedule.lateDuringSetup);
        std::fprintf(stderr,"group_soak_schedule,blocks=%llu,late_finishes=%llu,late_at_entry=%llu,also_over_budget=%llu,longest_run=%llu,worst_delay_ms=%.6f,worst_frame=%d\n",
            (unsigned long long)schedule.blocks,(unsigned long long)schedule.lateFinishes,
            (unsigned long long)schedule.lateAtEntry,(unsigned long long)schedule.alsoOverBudget,
            (unsigned long long)schedule.longestRun,std::chrono::duration<double,std::milli>(schedule.worstDelay).count(),
            schedule.worstFrame);
        // Preserve the existing result schema and count every deadline miss.
        std::fprintf(stderr,"group_soak_result,%d,%.3f,%.6f,%.6f,%llu,%d\n",pacedSeconds,soakElapsed,callbackSeconds,maxCallbackSeconds,(unsigned long long)overruns,(int)dynamicOk);
    }
    playing.store(false, std::memory_order_relaxed);
    offlineParallelActive=false;offlinePdcActive=false;
    hardwarePdcPrepared=hardwarePdcBlock=false;
    hardwarePdcPublished.store(false,std::memory_order_release);
    hardwarePdcReportedLatency.store(0,std::memory_order_relaxed);
    skipSpectralCacheForOfflineTest.store(false, std::memory_order_release);
    return dynamicOk;
}

void AudioEngine::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    if (device == nullptr) return;
    prePostAnalysis.restartPending();
    offlinePdcActive=false; // No unvalidated PDC in hardware playback.
    const double newRate = device->getCurrentSampleRate();
    const double oldRate = sampleRate.exchange(newRate);
    if (oldRate > 0.0 && newRate > 0.0 && std::abs(oldRate - newRate) > 0.01)
    {
        const auto oldPosition = transportSamples.load(std::memory_order_relaxed);
        const double positionSeconds = static_cast<double>(oldPosition) / oldRate;
        transportSamples.store(static_cast<std::int64_t>(std::llround(positionSeconds * newRate)),
                               std::memory_order_relaxed);
        playbackClockBaseSeconds.store(positionSeconds, std::memory_order_relaxed);
        playbackClockStartMilliseconds.store(juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
    }
    const int frames=device->getCurrentBufferSizeSamples();
    prepareCallbackScratch(frames);
    // Device restarts must re-prepare independent native drum voices as well.
    for(auto& slot:additionalDrumSamplers)if(auto sampler=std::atomic_load(&slot))sampler->prepare(newRate);
    liveMidiCollector.reset(newRate);
    pianoPreviewCollector.reset(newRate);
    bufferSize.store(frames);
    outputChannels.store(device->getActiveOutputChannels().countNumberOfSetBits());
    inputLatencySamples.store(juce::jmax(0,device->getInputLatencyInSamples()));
    outputLatencySamples.store(juce::jmax(0,device->getOutputLatencyInSamples()));
    LibertyPluginHost::instance().initialise(newRate,frames);
    LibertyOneKnobManager::instance().prepare(newRate,frames);
    prepareHardwarePdc(newRate,outputChannels.load());
    deviceStarts.fetch_add(1,std::memory_order_relaxed);
    deviceRunning.store(true,std::memory_order_release);
}

void AudioEngine::InstrumentAuditionTransition::process(juce::AudioBuffer<float>& buffer,int frames,double rate,std::int64_t position,std::uint64_t revision) noexcept
{
    if(frames<=0||rate<=0.||buffer.getNumChannels()==0)return;
    const int channels=std::min(2,buffer.getNumChannels());
    if(nextSample!=position){remaining=total=0;generation=revision;}
    else if(generation!=revision){
        generation=revision;total=remaining=std::max(1,(int)std::ceil(rate*.005));
        for(int ch=0;ch<channels;++ch){const float first=buffer.getSample(ch,0);correction[(size_t)ch]=std::isfinite(first)&&std::isfinite(last[(size_t)ch])?last[(size_t)ch]-first:0.f;}
    }
    if(remaining>0){
        const int count=std::min(frames,remaining);
        for(int ch=0;ch<channels;++ch){auto* data=buffer.getWritePointer(ch);const float offset=correction[(size_t)ch];
            for(int i=0;i<count;++i)data[i]+=offset*(float)(remaining-i)/(float)total;}
        remaining-=count;
    }
    for(int ch=0;ch<channels;++ch)last[(size_t)ch]=buffer.getSample(ch,frames-1);
    nextSample=position+frames;
}
void AudioEngine::setGroupAudition(std::shared_ptr<const GroupAuditionMask> mask) noexcept
{
    std::atomic_store(&groupAudition,std::move(mask));
    if(playing.load(std::memory_order_relaxed)){
        groupAuditionGeneration.fetch_add(1,std::memory_order_release);
        instrumentPanicPending.store(true,std::memory_order_release);
        instrumentResumePending.store(true,std::memory_order_release);
    }
}
bool AudioEngine::mixAudioVoice(AudioTrackState& track,float laneGain,float lanePan,double rate,
    std::int64_t position,float* const* outputChannelData,int numOutputChannels,int numSamples,const GroupBlock* group)
{
    if(rate<=0)return false;
    // Conservative write proof: false guarantees the lane's cleared PCM was
    // untouched. True includes sources that might ultimately render zeros.
    bool mayHaveWritten=false;
    const bool applyAudition=group!=nullptr;
    do {
        if (!track.loaded.load(std::memory_order_acquire) || track.clipMuted.load()) continue;
        const auto startSample = static_cast<std::int64_t>(std::llround(track.startSeconds.load() * rate));
        const auto clipEnd = startSample + static_cast<std::int64_t>(std::llround(track.lengthSeconds.load() * rate));
        const auto blockEnd = position + numSamples;
        // Reject non-overlapping regions before loading shared PCM and warp snapshots.
        if (blockEnd <= startSample || position >= clipEnd) continue;
        const auto audioBuffer = std::atomic_load(&track.buffer);
        if (audioBuffer == nullptr || audioBuffer->getNumSamples()==0) continue;
        const auto warpSnapshot = std::atomic_load(&track.warpMarkerSnapshot);
        const bool warpActive = warpSnapshot != nullptr && warpSnapshot->enabled;
        const int rawMarkerCount = warpSnapshot != nullptr ? warpSnapshot->count : 0;
        const auto mixStart = juce::jmax(position, startSample);
        const auto mixEnd = juce::jmin(blockEnd, clipEnd);
        const auto samplesToMix = static_cast<int>(juce::jmax<std::int64_t>(0, mixEnd - mixStart));
        if (samplesToMix <= 0) continue;
        const auto* mask=group?group->audition.get():nullptr;
        const float auditionTarget=mask&&!mask->audioIds.count(track.clipId)?0.f:1.f;
        // Only continuous playback needs a transition; seeks and new clips
        // start at the intended level. State is owned by this voice's renderer.
        if(applyAudition){
            if(track.groupAuditionNextSample!=mixStart)track.groupAuditionLevel=auditionTarget;
            track.groupAuditionNextSample=mixEnd;
            if(auditionTarget==0.f&&track.groupAuditionLevel==0.f)continue;
        }
        mayHaveWritten=true;
        const bool auditionRamp=applyAudition&&track.groupAuditionLevel!=auditionTarget;
        const float auditionStep=auditionRamp?(float)(1./juce::jmax(1.,std::ceil(rate*.005))):0.f;
        const auto outputOffset = static_cast<int>(mixStart - position);
        const auto sourceOffset = mixStart - startSample;
        const double offsetSeconds=track.clipOffset.load();
        const double timelineStart=track.startSeconds.load();
        const double crossInStart=track.autoCrossfadeInStart.load();
        const double crossInEnd=track.autoCrossfadeInEnd.load();
        const double crossOutStart=track.autoCrossfadeOutStart.load();
        const double crossOutEnd=track.autoCrossfadeOutEnd.load();
        const int crossCurve=track.autoCrossfadeCurve.load();
        const int inCurve=track.autoCrossfadeInCurve.load(),outCurve=track.autoCrossfadeOutCurve.load();
        const int inPeer=track.autoCrossfadeInPeer.load(),outPeer=track.autoCrossfadeOutPeer.load();
        const double fi=track.clipFadeIn.load(),fo=track.clipFadeOut.load();
        const int fadeInCurve=track.clipFadeInCurve.load();
        const int fadeOutCurve=track.clipFadeOutCurve.load();
        const double envelopeLength=track.clipEnvelopeLength.load();
        const double duration=envelopeLength>0?envelopeLength:track.lengthSeconds.load();
        auto envelopeAt=[&](double t){
            double e=1.0;
            if(fi>0)e=juce::jmin(e,LibertyAudioCrossfade::manualFadeLevel(fadeInCurve,t/fi,true));
            if(fo>0)e=juce::jmin(e,LibertyAudioCrossfade::manualFadeLevel(fadeOutCurve,(t-(duration-fo))/fo,false));
            // Apply a second, transient envelope only where two regions overlap.
            // The explicit per-clip fade controls remain independently editable.
            const double timelineSeconds=timelineStart+t-offsetSeconds;
            if(crossInEnd>crossInStart)
                e*=LibertyAudioCrossfade::studioLevel(inCurve<0?crossCurve:inCurve,inPeer,
                    (timelineSeconds-crossInStart)/(crossInEnd-crossInStart),true);
            if(crossOutEnd>crossOutStart)
                e*=LibertyAudioCrossfade::studioLevel(outCurve<0?crossCurve:outCurve,outPeer,
                    (timelineSeconds-crossOutStart)/(crossOutEnd-crossOutStart),false);
            return (float)juce::jlimit(0.0,1.0,e);
        };
        const float staticGain=track.clipGain.load();
        const auto gain = laneGain * staticGain; const auto pan = lanePan;
        const double pitch = track.clipPitch.load();
        const double clipPitchRatio = pitch == 0.0 ? 1.0 : std::pow(2.0, pitch / 12.0);
        const bool clipReversed = track.clipReverse.load();
        // Independent cascaded balance: a centred clip is exactly unity.
        // Preserve existing track pan law and stereo channel separation.
        const float clipPan=track.clipPan.load(std::memory_order_relaxed);
        const auto leftGain = gain * (pan > 0.0f ? 1.0f - pan : 1.0f) * (clipPan>0.f?1.f-clipPan:1.f);
        const auto rightGain = gain * (pan < 0.0f ? 1.0f + pan : 1.0f) * (clipPan<0.f?1.f+clipPan:1.f);
        const auto* preview=group?group->macros.get():nullptr;
        const auto found=preview?preview->find(track.clipId):GroupMacroPreview::const_iterator{};
        const bool previewActive=preview&&found!=preview->end();
        const float targetGain=previewActive&&found->second.gain?found->second.gainValue:staticGain;
        const float targetPan=previewActive&&found->second.pan?found->second.panValue:clipPan;
        const bool smooth=applyAudition&&(previewActive||track.macroSmoothing);
        if(smooth){
            if(!track.macroSmoothing||track.macroNextSample!=mixStart){
                track.macroSmoothedGain=previewActive?staticGain:targetGain;
                track.macroSmoothedPan=previewActive?clipPan:targetPan;
            }
            track.macroSmoothing=true;track.macroNextSample=mixEnd;
        }
        const float smoothing=smooth?(float)(1.-std::exp(-1./juce::jmax(1.,rate*.005))):0.f;
        const auto automation=track.automationMask.load(std::memory_order_acquire);
        const auto gainCurve=(automation&1u)?std::atomic_load(&track.gainAutomation):ClipAutomationPtr{};
        const auto panCurve=(automation&2u)?std::atomic_load(&track.panAutomation):ClipAutomationPtr{};
        const double clipSamples=(double)juce::jmax<std::int64_t>(1,clipEnd-startSample);
        auto automatedGains=[&](int sample){
            float audition=1.f;
            if(auditionRamp){
                auto& level=track.groupAuditionLevel;
                if(level<auditionTarget)level=std::min(auditionTarget,level+auditionStep);
                else level=std::max(auditionTarget,level-auditionStep);
                if(std::abs(level-auditionTarget)<1.e-6f)level=auditionTarget;
                audition=level;
            }
            if(!gainCurve&&!panCurve&&!smooth)return std::pair<float,float>{leftGain*audition,rightGain*audition};
            const double phase=juce::jlimit(0.,1.,(sourceOffset+sample)/clipSamples);
            float g=staticGain,p=clipPan;
            if(smooth){
                track.macroSmoothedGain+=(targetGain-track.macroSmoothedGain)*smoothing;
                track.macroSmoothedPan+=(targetPan-track.macroSmoothedPan)*smoothing;
                g=track.macroSmoothedGain;p=track.macroSmoothedPan;
                if(!previewActive&&std::abs(g-targetGain)<1.e-5f&&std::abs(p-targetPan)<1.e-5f){
                    track.macroSmoothedGain=targetGain;track.macroSmoothedPan=targetPan;track.macroSmoothing=false;
                    g=targetGain;p=targetPan;
                }
            }
            if(gainCurve){
                const float v=evaluateClipAutomation(*gainCurve,phase);
                g=juce::jlimit(0.f,4.f,gainCurve->relative?g*v:v);
            }
            if(panCurve){
                const float v=evaluateClipAutomation(*panCurve,phase);
                p=juce::jlimit(-1.f,1.f,panCurve->relative?p+v:v);
            }
            const float overall=laneGain*g*audition;
            return std::pair<float,float>{overall*(pan>0.f?1.f-pan:1.f)*(p>0.f?1.f-p:1.f),
                                         overall*(pan<0.f?1.f+pan:1.f)*(p<0.f?1.f+p:1.f)};
        };
        const auto sourceChannels = audioBuffer->getNumChannels();

        if (!warpActive || rawMarkerCount < 2)
        {
            const double sourceRate = track.bufferSampleRate.load(std::memory_order_relaxed);
            if (sourceRate <= 0.0) continue;
            const int lastSample = juce::jmax(0, audioBuffer->getNumSamples() - 1);
            const double sourceStep = sourceRate / rate * clipPitchRatio;
            if(sourceChannels<1)continue;
            // Keep trim consistent for this block, and reuse immutable PCM pointers.
            const double trimStart=track.clipTrimStart.load()*audioBuffer->getNumSamples();
            const double trimEnd=track.clipTrimEnd.load()*audioBuffer->getNumSamples();
            const float* leftSource=audioBuffer->getReadPointer(0);
            const float* rightSource=audioBuffer->getReadPointer(sourceChannels==1?0:1);
            float* leftOut=numOutputChannels>0?outputChannelData[0]:nullptr;
            float* rightOut=numOutputChannels>1?outputChannelData[1]:nullptr;
            // Exact integer source positions need neither a round trip through
            // seconds nor interpolation. Add (never overwrite) overlapping voices.
            const bool fixedLevel=!auditionRamp&&!smooth&&!gainCurve&&!panCurve&&
                fi<=0.&&fo<=0.&&crossInEnd<=crossInStart&&crossOutEnd<=crossOutStart;
            if(fixedLevel&&!warpActive&&!clipReversed&&pitch==0.&&sourceRate==rate&&
               offsetSeconds==0.&&trimStart==0.&&trimEnd==audioBuffer->getNumSamples())
            {
                // A region may extend beyond its PCM. Bound before narrowing.
                if(sourceOffset<audioBuffer->getNumSamples()){
                    const int start=static_cast<int>(sourceOffset);
                    const int count=std::min(samplesToMix,audioBuffer->getNumSamples()-start);
                    const auto mixChannel=[&](float* out,const float* source,float level){
                        if(!out)return;
                        if(level==1.f)
                            juce::FloatVectorOperations::add(out+outputOffset,source+start,count);
                        else
                            juce::FloatVectorOperations::addWithMultiply(out+outputOffset,source+start,level,count);
                    };
                    mixChannel(leftOut,leftSource,leftGain);
                    mixChannel(rightOut,rightSource,rightGain);
                }
                continue;
            }
            const auto renderLinear = [&](auto levelTag)
            {
                constexpr bool fixed = decltype(levelTag)::value;
                for (int s = 0; s < samplesToMix; ++s)
                {
                    const double localSeconds=(double)(sourceOffset+s)/rate+offsetSeconds;
                    const auto automated=fixed ? std::pair<float,float>{leftGain,rightGain} : automatedGains(s);
                    const double forwardPosition = localSeconds*rate*sourceStep;
                    if(forwardPosition>=trimEnd-trimStart)continue;
                    const double sourcePosition = juce::jlimit(0.0, static_cast<double>(lastSample),
                        clipReversed ? trimEnd-1.0-forwardPosition : trimStart+forwardPosition);
                    const int i1 = static_cast<int>(std::floor(sourcePosition));
                    const int i2 = juce::jmin(lastSample, i1 + 1);
                    const float frac = static_cast<float>(sourcePosition - static_cast<double>(i1));
                    const auto readLinear = [&](const float* data)
                    {
                        return data[i1] + (data[i2] - data[i1]) * frac;
                    };
                    const float envelope=fixed ? 1.f : envelopeAt(localSeconds);
                    if(leftOut)leftOut[outputOffset+s]+=readLinear(leftSource)*automated.first*envelope;
                    if(rightOut)rightOut[outputOffset+s]+=readLinear(rightSource)*automated.second*envelope;
                }
            };
            if(fixedLevel)
                renderLinear(std::true_type{});
            else
                renderLinear(std::false_type{});

            continue;
        }

        // Reject malformed or empty sources before any channel pointer access.
        if (audioBuffer->getNumSamples() < 2 || sourceChannels < 1
            || track.bufferSampleRate.load(std::memory_order_relaxed) <= 0.0)
            continue;
        const auto spectral = std::atomic_load(&track.spectralCache);
        const bool spectralReady = !skipSpectralCacheForOfflineTest.load(std::memory_order_acquire)
            && spectral != nullptr
            && track.spectralReadyGeneration.load(std::memory_order_acquire)
                == track.spectralGeneration.load(std::memory_order_acquire)
            && (warpSnapshot->mode == 0 || warpSnapshot->mode == 2)
            && rawMarkerCount == 2 && spectral->getNumSamples() > 1;
        const float spectralStep = (float)(1.0 / juce::jmax(1.0, rate * 0.015));
        const int markerCount = juce::jlimit(2, maxWarpMarkers, rawMarkerCount);
        std::array<double, maxWarpMarkers> sourceMarkers {};
        std::array<double, maxWarpMarkers> targetMarkers {};
        for (int marker = 0; marker < markerCount; ++marker)
        {
            sourceMarkers[(size_t)marker] = warpSnapshot->source[(size_t)marker];
            targetMarkers[(size_t)marker] = warpSnapshot->target[(size_t)marker];
        }

        const int mode = juce::jlimit(0, 6, warpSnapshot->mode);
        const int lastSample = juce::jmax(0, audioBuffer->getNumSamples() - 1);
        // All Warp reads are mono or stereo. PCM is held by the snapshot
        // above, so channel pointers remain valid for this voice block.
        const float* const warpLeft = audioBuffer->getReadPointer(0);
        const float* const warpRight = sourceChannels == 1 ? warpLeft : audioBuffer->getReadPointer(1);

        auto readWarpedSample = [&](int channel, double samplePosition) -> float
        {
            const float* data = channel == 0 ? warpLeft : warpRight;
            samplePosition = juce::jlimit(0.0, (double)lastSample, samplePosition);
            if (mode == 0)
                return data[juce::jlimit(0, lastSample, (int)std::llround(samplePosition))];

            const int i1 = juce::jlimit(0, lastSample, (int)std::floor(samplePosition));
            const int i2 = juce::jmin(lastSample, i1 + 1);
            const float frac = (float)(samplePosition - (double)i1);
            const float linear = data[i1] + (data[i2] - data[i1]) * frac;

            if (mode == 2)
            {
                const int ip = juce::jmax(0, i1 - 1);
                const int in = juce::jmin(lastSample, i2 + 1);
                return 0.25f * data[ip] + 0.5f * linear + 0.25f * data[in];
            }
            if (mode == 4 || mode == 6)
            {
                const int i0 = juce::jmax(0, i1 - 1);
                const int i3 = juce::jmin(lastSample, i2 + 1);
                const float p0 = data[i0], p1 = data[i1], p2 = data[i2], p3 = data[i3];
                const float f2 = frac * frac, f3 = f2 * frac;
                return 0.5f * ((2.0f * p1) + (-p0 + p2) * frac
                    + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * f2
                    + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * f3);
            }
            return linear;
        };

        // Persist the envelope between contiguous audio callbacks, but
        // discard stale values after seeking, looping or replacing audio.
        const auto currentRevision = track.contentRevision.load(std::memory_order_relaxed);
        if (track.richeNextSample != mixStart || track.richeContentRevision != currentRevision)
            track.richeTransientPrimed = false;
        track.richeContentRevision = currentRevision;
        const float transientAttackStep = (float) (1.0 - std::exp(-1.0 / (rate * 0.0015)));
        const float transientReleaseStep = (float) (1.0 - std::exp(-1.0 / (rate * 0.025)));
        // Mode-dependent window geometry is constant for this callback.
        const double grainSeconds = mode == 1 ? 0.024   // Drums: short attacks
            : mode == 2 ? 0.045                         // Vocal: medium grains
            : mode == 3 ? 0.085                         // Granulaire: long grains
            : mode == 4 ? 0.050                         // Pitch
            : mode == 5 ? 0.180                         // Texture: broad smearing
            : 0.075;                                    // Ultra Best: balanced
        const double grainLength = juce::jmax(64.0, grainSeconds * rate);
        const double hop = grainLength * 0.5;
        const float transientProtection = mode == 1 ? 1.0f
            : mode == 2 ? 0.55f : mode == 5 ? 0.05f : 0.35f;
        const bool hasWarpLeft = numOutputChannels > 0 && outputChannelData[0] != nullptr;
        const bool hasWarpRight = numOutputChannels > 1 && outputChannelData[1] != nullptr;
        int currentSegment = 0;
        for (int s = 0; s < samplesToMix; ++s)
        {
            const double targetSeconds = (double)(mixStart - startSample + s) / rate + offsetSeconds;
            const auto automated=automatedGains(s);
            track.spectralBlend = juce::jlimit(0.0f, 1.0f,
                track.spectralBlend + (spectralReady ? spectralStep : -spectralStep));

            while (currentSegment < markerCount - 2 && targetSeconds > targetMarkers[(size_t)(currentSegment + 1)])
                ++currentSegment;

            const double ta = targetMarkers[(size_t)currentSegment];
            const double tb = targetMarkers[(size_t)(currentSegment + 1)];
            const double sa = sourceMarkers[(size_t)currentSegment];
            const double sb = sourceMarkers[(size_t)(currentSegment + 1)];
            const double span = juce::jmax(0.000001, tb - ta);
            const double alpha = juce::jlimit(0.0, 1.0, (targetSeconds - ta) / span);
            const double sourceSeconds = sa + (sb - sa) * alpha;

            const double sourceRate = track.bufferSampleRate.load(std::memory_order_relaxed);
            const double sourceSamplePosition = (clipReversed
                ? juce::jmax(0.0, (double)lastSample / sourceRate - sourceSeconds)
                : sourceSeconds) * sourceRate;
            // REPITCH follows the source/target map directly: speed and pitch
            // change together, with cubic interpolation and no grain/FFT work.
            if(mode==6){
                const float envelope=envelopeAt(targetSeconds);
                const double speed=(sb-sa)/span*sourceRate/rate;
                // Keep cubic interpolation for slowing down; filter before
                // decimation when the source advances by more than one sample.
                auto repitch=[&](int ch){
                    return speed>1.0?LibertyRepitch::filter().read(ch==0?warpLeft:warpRight,
                        audioBuffer->getNumSamples(),sourceSamplePosition,speed):readWarpedSample(ch,sourceSamplePosition);
                };
                if (sourceChannels == 1 && hasWarpLeft && hasWarpRight)
                {
                    const float sample = repitch(0);
                    outputChannelData[0][outputOffset+s] += sample*automated.first*envelope;
                    outputChannelData[1][outputOffset+s] += sample*automated.second*envelope;
                }
                else
                {
                    if (hasWarpLeft)
                        outputChannelData[0][outputOffset+s] += repitch(0)*automated.first*envelope;
                    if (hasWarpRight)
                        outputChannelData[1][outputOffset+s] += repitch(sourceChannels==1?0:1)*automated.second*envelope;
                }
                continue;
            }
            // Riche: two 50%-overlapped Hann-windowed grains. Each grain
            // advances at native source rate; grain centres follow the Warp
            // mapping. No allocation or locking is performed in this loop.
            const double localRatio = (sb - sa) / span * sourceRate / rate;
            // Keep extreme ratios on the established interpolation path.
            // The short-grain algorithm is intended for moderate stretches;
            // beyond this range it may repeat or skip attacks excessively.
            const bool granular = mode != 6 && !clipReversed && sourceRate > 0.0
                && std::isfinite(localRatio)
                && localRatio >= 0.20 && localRatio <= 4.5
                && (std::abs(localRatio - 1.0) > 0.005 || std::abs(clipPitchRatio - 1.0) > 0.005);
            // Smoothly blend into the direct interpolation near the
            // supported ratio limits, avoiding an abrupt timbre switch.
            const float ratioBlend = granular
                ? (float) juce::jlimit(0.0, 1.0,
                    juce::jmin(juce::jmin((localRatio - 0.20) / 0.10,
                                         (4.5 - localRatio) / 1.0),
                               (juce::jmax(std::abs(localRatio - 1.0), std::abs(clipPitchRatio - 1.0)) - 0.005) / 0.075))
                : 0.0f;
            // Use a smoothstep curve so the blend reaches its limits
            // with zero slope instead of introducing a sharp corner.
            const float smoothRatioBlend = ratioBlend * ratioBlend
                * (3.0f - 2.0f * ratioBlend);
            // Mode-dependent overlap-add windows. This is a low-latency
            // time-domain foundation, not yet a spectral/formant engine.
            double grainPositions[2] = {};
            float grainWeights[2] = {};
            double grainWeightSum = 0.0;
            if (granular)
            {
                const double targetSample = (double) (mixStart - startSample + s);
                const double grainIndex = std::floor(targetSample / hop);
                for (int overlap = 0; overlap < 2; ++overlap)
                {
                    const double origin = (grainIndex - overlap) * hop;
                    const double phase = (targetSample - origin) / grainLength;
                    if (phase < 0.0 || phase >= 1.0)
                        continue;
                    const double centreSeconds = (origin + 0.5 * grainLength) / rate;
                    int grainSegment = 0;
                    while (grainSegment < markerCount - 2
                           && centreSeconds > targetMarkers[(size_t) (grainSegment + 1)])
                        ++grainSegment;
                    const double grainTa = targetMarkers[(size_t) grainSegment];
                    const double grainTb = targetMarkers[(size_t) (grainSegment + 1)];
                    const double grainSa = sourceMarkers[(size_t) grainSegment];
                    const double grainSb = sourceMarkers[(size_t) (grainSegment + 1)];
                    const double grainAlpha = juce::jlimit(0.0, 1.0,
                        (centreSeconds - grainTa) / juce::jmax(0.000001, grainTb - grainTa));
                    const double mappedSeconds = grainSa + (grainSb - grainSa) * grainAlpha;
                    const double grainPosition = mappedSeconds * sourceRate
                        + (phase - 0.5) * grainLength * sourceRate / rate * clipPitchRatio;
                    if (grainPosition < 0.0 || grainPosition > (double) lastSample)
                        continue;
                    // Fast, smooth raised-cosine approximation avoids a
                    // transcendental cosine in the real-time sample loop.
                    // The polynomial is zero at the grain edges and one
                    // at its centre, with zero slope at both boundaries.
                    const double x = 2.0 * juce::jmin(phase, 1.0 - phase);
                    const double smooth = x * x * (3.0 - 2.0 * x);
                    const float weight = (float) smooth;
                    grainPositions[overlap] = grainPosition;
                    grainWeights[overlap] = weight;
                    grainWeightSum += weight;
                }
            }
            float transientBlend = 0.0f;
            if (granular)
            {
                const int attackIndex = juce::jlimit(0, lastSample,
                    (int) std::floor(sourceSamplePosition));
                double recentEnergy = 0.0;
                double previousEnergy = 0.0;
                const int windowSamples = juce::jmax(8,
                    (int) std::llround(sourceRate * 0.002));
                const int channelsToScan = juce::jmin(2, sourceChannels);
                for (int channel = 0; channel < channelsToScan; ++channel)
                {
                    const float* attackData = channel == 0 ? warpLeft : warpRight;
                    for (int k = 0; k < 8; ++k)
                    {
                        const int recentIndex = juce::jlimit(0, lastSample,
                            attackIndex - k * windowSamples / 8);
                        const int previousIndex = juce::jlimit(0, lastSample,
                            attackIndex - windowSamples - k * windowSamples / 8);
                        recentEnergy += std::abs(attackData[recentIndex]);
                        previousEnergy += std::abs(attackData[previousIndex]);
                    }
                }
                const double divisor = (double) (8 * juce::jmax(1, channelsToScan));
                const float energyRise = (float) ((recentEnergy - previousEnergy) / divisor);
                const float localLevel = (float) (previousEnergy / divisor);
                const float threshold = juce::jmax(0.012f, localLevel * 0.55f);
                // Require both an absolute rise and a meaningful relative
                // increase, avoiding false transients on sustained material.
                const float relativeRise = energyRise
                    / juce::jmax(0.02f, localLevel);
                const float absoluteAttack = juce::jlimit(0.0f, 1.0f,
                    (energyRise - threshold) / juce::jmax(0.02f, threshold));
                const float relativeAttack = juce::jlimit(0.0f, 1.0f,
                    (relativeRise - 0.35f) / 0.65f);
                const float attackBlend = absoluteAttack * relativeAttack;
                // Ease the transient crossfade at both endpoints to
                // reduce zipper-like changes in the direct/granular mix.
                transientBlend = attackBlend * attackBlend
                    * (3.0f - 2.0f * attackBlend);
            }
            if (granular)
            {
                if (!track.richeTransientPrimed)
                {
                    track.richeTransientEnvelope = transientBlend;
                    track.richeTransientPrimed = true;
                }
                else
                {
                    const float step = transientBlend > track.richeTransientEnvelope
                        ? transientAttackStep : transientReleaseStep;
                    track.richeTransientEnvelope += step * (transientBlend - track.richeTransientEnvelope);
                }
                transientBlend = juce::jlimit(0.0f, 1.0f, track.richeTransientEnvelope);
            }
            else
            {
                // A new granular region starts with its own envelope.
                track.richeTransientPrimed = false;
            }
            // Share the edge and transient crossfade coefficients between
            // channels, without changing either channel's PCM arithmetic.
            float edgeCoverage = 0.0f, gainGrain = 0.0f, gainDirect = 1.0f;
            if (granular)
            {
                edgeCoverage = (float) juce::jlimit(0.0, 1.0, grainWeightSum / 0.5);
                const float directBlend = 1.0f - smoothRatioBlend
                    * (1.0f - transientBlend * transientProtection);
                const float blend = juce::jlimit(0.0f, 1.0f, directBlend);
                gainGrain = std::sqrt(1.0f - blend);
                gainDirect = std::sqrt(blend);
            }
            auto readGrain = [&](int channel) -> float
            {
                if (!granular)
                    return readWarpedSample(channel, sourceSamplePosition);
                float weighted = 0.0f;
                for (int overlap = 0; overlap < 2; ++overlap)
                    if (grainWeights[overlap] > 0.0f)
                        weighted += grainWeights[overlap]
                            * readWarpedSample(channel, grainPositions[overlap]);
                const double weightSum = grainWeightSum;
                // At source boundaries one grain can fall outside the
                // buffer. Use the direct sample instead of producing a
                // sudden silent gap when no valid grain remains.
                const float directSample = readWarpedSample(channel, sourceSamplePosition);
                const float stretched = weightSum > 0.000001
                    ? weighted / (float) weightSum
                    : directSample;
                // If only part of the overlap survives at a file edge,
                // blend toward the direct sample instead of fully
                // normalising a nearly silent, isolated grain.
                const float edgeSafeSample = stretched * edgeCoverage
                    + directSample * (1.0f - edgeCoverage);
                // Preserve the equal-power direct/grain crossfade.
                return edgeSafeSample * gainGrain
                    + directSample * gainDirect;
            };
            auto readMixed = [&](int channel) -> float
            {
                const float fallback = readGrain(channel);
                if (!spectralReady || track.spectralBlend <= 0.0f)
                    return fallback;
                const double cachePosition = targetSeconds * sourceRate;
                const int index = juce::jlimit(0, spectral->getNumSamples() - 2,
                    (int)std::floor(cachePosition));
                const float fraction = (float)juce::jlimit(0.0, 1.0, cachePosition - index);
                const float* cached = spectral->getReadPointer(
                    juce::jlimit(0, spectral->getNumChannels() - 1, channel));
                const float processed = cached[index] + (cached[index + 1] - cached[index]) * fraction;
                return fallback * (1.0f - track.spectralBlend)
                    + processed * track.spectralBlend;
            };
            const float envelope = envelopeAt(targetSeconds);
            if (sourceChannels == 1 && hasWarpLeft && hasWarpRight)
            {
                // A mono source uses the same rendered sample for each
                // output; keep the two independent gain and pan values.
                const float sample = readMixed(0);
                outputChannelData[0][outputOffset + s] += sample * automated.first * envelope;
                outputChannelData[1][outputOffset + s] += sample * automated.second * envelope;
            }
            else
            {
                if (hasWarpLeft)
                    outputChannelData[0][outputOffset + s] += readMixed(0) * automated.first * envelope;
                if (hasWarpRight)
                    outputChannelData[1][outputOffset + s] += readMixed(sourceChannels == 1 ? 0 : 1) * automated.second * envelope;
            }
        }
        track.richeNextSample = mixEnd;


    }while(false);
    return mayHaveWritten;
}

void AudioEngine::audioDeviceIOCallbackWithContext(const float* const* inputChannelData, int numInputChannels, float* const* outputChannelData, int numOutputChannels, int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    const auto cpuBudget=LibertyCpu::budgetFor(sampleRate.load(std::memory_order_relaxed),numSamples);
    const bool measureCpu=cpuProfiling.load(std::memory_order_relaxed);
    const bool measureTracks=measureCpu&&cpuTrackProfiling.load(std::memory_order_relaxed);
    LibertyCpu::Scope callbackCpu(measureCpu?&cpuTotal:nullptr,cpuBudget);
    if(captureMonitor->active()&&(isPlaying()||isStepPreviewPlaying()||isInputMonitoringEnabled()||!isAudioDeviceRunning()))
        captureMonitor->cancel();
    consumeOfflinePdcPlan();
    beginHardwarePdcBlock(numOutputChannels);
    if(hardwarePdcBlock)hardwarePdcExpectedPosition=transportSamples.load(std::memory_order_relaxed)+numSamples;
    if(numSamples>preparedScratchFrames.load(std::memory_order_relaxed))
        oversizedCallbacks.fetch_add(1,std::memory_order_relaxed);
    // Prevent subnormal DSP tails from consuming disproportionate CPU time.
    juce::ScopedNoDenormals noDenormals;
    #if defined(LIBERTY_NATIVE_PREVIEW)
    LibertyPluginHost::instance().setNativeTempo(metronomeBpm.load(std::memory_order_relaxed));
    #endif
    processLibertyRecordingInput(this, inputChannelData, numInputChannels, numSamples);
    for (int channel = 0; channel < numOutputChannels; ++channel) if (outputChannelData[channel] != nullptr) juce::FloatVectorOperations::clear(outputChannelData[channel], numSamples);
    // All sample peaks and RMS are measured post-FX; RMS uses actual sample
    // energy (not a derived estimate from the instantaneous peak).
    const auto meterBus=[](std::atomic<float>& left,
                           std::atomic<float>& right,
                           std::atomic<std::uint64_t>& rmsLeft,
                           std::atomic<std::uint64_t>& rmsRight,
                           LibertyMixConsoleMeter::StereoCorrelationAccumulator& correlation,
                           const juce::AudioBuffer<float>& bus)
    {
        const int samples=bus.getNumSamples();
        if(samples<=0||bus.getNumChannels()<=0)return;
        if(bus.getNumChannels()>1&&LibertyMixConsoleMeter::tryPublishStereo(
               rmsLeft,rmsRight,correlation,bus.getReadPointer(0),bus.getReadPointer(1),samples,&left,&right))return;
        LibertyMixConsoleMeter::publish(left,bus.getMagnitude(0,0,samples));
        LibertyMixConsoleMeter::publishRms(rmsLeft,bus.getRMSLevel(0,0,samples),samples);
        if(bus.getNumChannels()>1)
        {
            LibertyMixConsoleMeter::publish(right,bus.getMagnitude(1,0,samples));
            LibertyMixConsoleMeter::publishRms(rmsRight,bus.getRMSLevel(1,0,samples),samples);
            LibertyMixConsoleMeter::publishStereoCorrelationSamples(
                correlation,bus.getReadPointer(0),bus.getReadPointer(1),samples);
        }
    };

    // Persistent audio-thread scratch, cleared for each device block.
    const int activeBuses=std::clamp(mixerBusCount.load(std::memory_order_acquire),0,maxMixerBuses);
    const int busChannels=juce::jmin(2,numOutputChannels);
    auto& busBuffers=callbackScratch.buses;
    if(busChannels>0&&numSamples>0)
        for(int i=0;i<activeBuses;++i)
        {
            auto& b=busBuffers[(size_t)i];
            b.setSize(busChannels,numSamples,false,false,true);
            b.clear();
        }
    const auto routeToBus=[&](int desired,const juce::AudioBuffer<float>& source)
    {
        const int target=LibertyMixerBusRouting::destination(desired,activeBuses);
        if(target<0||busChannels<=0||numSamples<=0||source.getNumChannels()==0)
            return false;
        const int count=juce::jmin(numSamples,source.getNumSamples());
        auto& destination=busBuffers[(size_t)target];
        for(int channel=0;channel<busChannels;++channel)
            destination.addFrom(channel,0,source,
                juce::jmin(channel,source.getNumChannels()-1),0,count);
        return true;
    };
    bool anyBusSolo=false;
    for(int i=0;i<activeBuses;++i)
        anyBusSolo=anyBusSolo||mixerBuses[(size_t)i].solo.load(std::memory_order_relaxed);
    const auto flushBuses=[&]()
    {
        if(busChannels<=0||numSamples<=0)return;
        for(int i=0;i<activeBuses;++i)
        {
            auto& state=mixerBuses[(size_t)i];
            if(!LibertyMixerBusRouting::busAudible(
                state.muted.load(),state.solo.load(),anyBusSolo))continue;
            auto& bus=busBuffers[(size_t)i];
            const float gain=state.gain.load(),pan=state.pan.load();
            bus.applyGain(0,0,numSamples,LibertyMixerBusRouting::leftGain(gain,pan));
            if(busChannels>1)
                bus.applyGain(1,0,numSamples,LibertyMixerBusRouting::rightGain(gain,pan));
            meterBus(state.peakLeft,state.peakRight,state.rmsLeft,state.rmsRight,
                     state.correlation,bus);
            if(hardwarePdcBlock)hardwarePdc.bus(i,bus.getWritePointer(0),busChannels>1?bus.getWritePointer(1):nullptr,numSamples);
            if(offlinePdcActive&&playing.load(std::memory_order_relaxed)){
                auto* l=bus.getWritePointer(0);auto* r=busChannels>1?bus.getWritePointer(1):nullptr;
                if(dynamicPdcRequested)dynamicPdc.bus(i,l,r,numSamples);
                else offlinePdc.bus(i,l,r,numSamples);
            }
            for(int channel=0;channel<busChannels;++channel)
                if(outputChannelData[channel]!=nullptr)
                    juce::FloatVectorOperations::add(outputChannelData[channel],
                        bus.getReadPointer(channel),numSamples);
        }
    };
    // Audition/monitoring also sends audio while the transport is stopped.
    const auto meterIdleOutput=[&]()
    {
        if(numSamples<=0)return;
        // Meter both preview channels in the same pass as RMS and phase.
        // Keep the original range checks for mono, missing outputs and outliers.
        if(numOutputChannels>=2&&LibertyMixConsoleMeter::tryPublishStereo(
               masterMeterRmsLeft,masterMeterRmsRight,masterMeterCorrelation,
               outputChannelData[0],outputChannelData[1],numSamples,
               &masterMeterPeak,&masterMeterPeakRight))return;
        for(int channel=0;channel<juce::jmin(2,numOutputChannels);++channel)
            if(outputChannelData[channel]!=nullptr)
            {
                const auto range=juce::FloatVectorOperations::findMinAndMax(
                    outputChannelData[channel],numSamples);
                const float samplePeak=juce::jmax(std::abs(range.getStart()),
                                                   std::abs(range.getEnd()));
                LibertyMixConsoleMeter::publish(
                    channel==0?masterMeterPeak:masterMeterPeakRight,samplePeak);
            }
        LibertyMixConsoleMeter::publishMasterLevels(masterMeterRmsLeft,masterMeterRmsRight,masterMeterCorrelation,
            numOutputChannels>0?outputChannelData[0]:nullptr,
            numOutputChannels>1?outputChannelData[1]:nullptr,numSamples);
    };
    // Shared processing manager: idle audition and arrangement use precisely
    // the same effect processor instance and channel states.
    auto& oneKnob = LibertyOneKnobManager::instance();
    renderLibertyPerformAudio(this, outputChannelData, numOutputChannels, numSamples);
    // Standalone fallback only for an unassigned sampler. Once assigned to
    // an instrument lane, its preview and pad auditions MUST be rendered
    // exactly once by that lane's normal instrument strip below. Otherwise,
    // at stopped transport the sampler advances twice per callback and
    // bypasses the track's gain, panorama, FX, one-knob and bus routing.
    if (auto sampler = std::atomic_load(&drumSampler))
    {
        // The standalone pattern preview is audible only when ARRANGE is stopped.
        // This prevents doubling the notes once its pattern has been inserted.
        sampler->allowPatternPreview(!playing.load(std::memory_order_relaxed)
            && stepPreviewTrack.load(std::memory_order_acquire)<0);
        if (drumSamplerTrack.load(std::memory_order_acquire) < 0)
        {
        sampler->processAuditions();
        if (numOutputChannels > 0 && numSamples > 0)
        {
            // Retain scratch capacity across callbacks; always clear before rendering.
            auto& drumBus=callbackScratch.drum;
            drumBus.setSize(juce::jmin(2, numOutputChannels), numSamples, false, false, true);
            drumBus.clear();
            sampler->render(drumBus, 0, numSamples);
            for (int ch = 0; ch < drumBus.getNumChannels(); ++ch)
                if (outputChannelData[ch] != nullptr)
                    juce::FloatVectorOperations::add(outputChannelData[ch],
                        drumBus.getReadPointer(ch), numSamples);
        }
        }
    }

    if (inputMonitoringEnabled.load(std::memory_order_acquire) && inputChannelData != nullptr && numInputChannels > 0)
    {
        const int left = juce::jlimit(0, numInputChannels - 1, monitorInputLeft.load(std::memory_order_relaxed));
        const int right = juce::jlimit(0, numInputChannels - 1, monitorInputRight.load(std::memory_order_relaxed));
        const float* leftIn = inputChannelData[left];
        const float* rightIn = inputChannelData[right];
        if (numOutputChannels > 0 && outputChannelData[0] != nullptr && leftIn != nullptr)
            juce::FloatVectorOperations::add(outputChannelData[0], leftIn, numSamples);
        if (numOutputChannels > 1 && outputChannelData[1] != nullptr)
        {
            const float* source = rightIn != nullptr ? rightIn : leftIn;
            if (source != nullptr) juce::FloatVectorOperations::add(outputChannelData[1], source, numSamples);
        }
    }

    if (!playing.load() && stepPreviewTrack.load(std::memory_order_acquire) >= 0)
    {
        // Audition only the selected instrument, leaving arrangement time untouched.
        const auto previewTrack = stepPreviewTrack.load(std::memory_order_acquire);
        const auto rate = sampleRate.load(std::memory_order_relaxed);
        auto& host = LibertyPluginHost::instance();
        const bool panic = instrumentPanicPending.exchange(false, std::memory_order_acq_rel);
        if (rate > 0.0 && previewTrack >= 0 && previewTrack < (int) instrumentPlayback.size())
        {
            auto& state = *instrumentPlayback[(size_t) previewTrack];
            const auto snapshot = std::atomic_load(&state.noteSnapshot);
            const double cycle = state.clipLengthSeconds.load(std::memory_order_relaxed);
            const auto position = stepPreviewSamples.load(std::memory_order_relaxed);
            auto& midi=callbackScratch.notes;
            midi.clear();
            if (panic)
                for (int channel = 1; channel <= 16; ++channel)
                {
                    midi.addEvent(juce::MidiMessage::allNotesOff(channel), 0);
                    midi.addEvent(juce::MidiMessage::allSoundOff(channel), 0);
                }
            const auto nativeDrums = getDrumSamplerForTrack(previewTrack);
            if (snapshot != nullptr && cycle > 0.0 &&
                (host.hasInstrumentForTrackRealtime(previewTrack) || nativeDrums != nullptr))
            {
                const double blockStart = (double) position / rate;
                const double blockEnd = (double) (position + numSamples) / rate;
                for (const auto& note : snapshot->notes)
                {
                    const int channel = juce::jlimit(1, 16, note.channel);
                    const int pitch = juce::jlimit(0, 127, (int) std::llround(69.0 + 12.0 * std::log2(juce::jmax(0.0001, note.frequency / 440.0))));
                    const float velocity = juce::jlimit(0.0f, 1.0f, note.amplitude / 0.045f);
                    const auto firstCycle = (std::int64_t) std::floor(blockStart / cycle);
                    const auto lastCycle = (std::int64_t) std::floor(blockEnd / cycle);
                    for (auto iteration = firstCycle; iteration <= lastCycle; ++iteration)
                    {
                        const double offset = (double) iteration * cycle;
                        const double start = offset + note.startSeconds;
                        const double end = offset + note.endSeconds;
                        // Each loop iteration receives a new stable draw. Both note
                        // events use the same decision, including across audio blocks.
                        std::uint64_t draw = static_cast<std::uint64_t>(iteration)
                            ^ (static_cast<std::uint64_t>(std::llround(note.startSeconds * 1000000.0)) << 1)
                            ^ (static_cast<std::uint64_t>(pitch) << 24)
                            ^ (static_cast<std::uint64_t>(channel) << 40);
                        draw ^= draw >> 30;
                        draw *= UINT64_C(0xbf58476d1ce4e5b9);
                        draw ^= draw >> 27;
                        draw *= UINT64_C(0x94d049bb133111eb);
                        draw ^= draw >> 31;
                        if (note.probability <= 0 || (note.probability < 100
                            && draw % 100 >= static_cast<std::uint64_t>(note.probability))) continue;
                        if (start >= blockStart && start < blockEnd)
                            midi.addEvent(juce::MidiMessage::noteOn(channel, pitch, velocity),
                                          juce::jlimit(0, numSamples - 1, (int) std::llround((start - blockStart) * rate)));
                        if (end >= blockStart && end < blockEnd)
                            midi.addEvent(juce::MidiMessage::noteOff(channel, pitch),
                                          juce::jlimit(0, numSamples - 1, (int) std::llround((end - blockStart) * rate)));
                    }
                }
                auto& bus=callbackScratch.instrument;
                bool rendered = false;
                if (nativeDrums != nullptr)
                {
                    bus.setSize(2, numSamples, false, true, true);
                    bus.clear();
                    if (panic) nativeDrums->reset();
                    nativeDrums->processAuditions();
                    nativeDrums->renderMidi(bus, midi);
                    const float gain = state.gain.load(std::memory_order_relaxed);
                    const float pan = state.pan.load(std::memory_order_relaxed);
                    bus.applyGain(0, 0, numSamples, gain * juce::jmin(1.0f, 1.0f - pan));
                    bus.applyGain(1, 0, numSamples, gain * juce::jmin(1.0f, 1.0f + pan));
                    rendered = true;
                }
                else
                    rendered = host.renderInstrumentForTrack(previewTrack, bus, numSamples, midi,
                        state.gain.load(std::memory_order_relaxed),
                        state.pan.load(std::memory_order_relaxed));
                if (rendered)
                {
                    // Keep the same effects chain as arrangement instruments.
                    LibertyInsertPresence::visit(host.realtimeInsertMask(previewTrack,true),
                        0u,
                        [&](int slot){host.processInstrumentEffectSlot(previewTrack, slot, bus);},
                        [](int){});
                    meterBus(state.meterPeak,state.meterPeakRight,
                             state.meterRmsLeft,state.meterRmsRight,state.meterCorrelation,bus);
                    if(!routeToBus(state.mixerBusRoute.load(),bus)&&!anyBusSolo)
                        for (int ch = 0; ch < juce::jmin(2, numOutputChannels); ++ch)
                            if(outputChannelData[ch]!=nullptr&&ch<bus.getNumChannels())
                                juce::FloatVectorOperations::add(outputChannelData[ch],
                                    bus.getReadPointer(ch),numSamples);
                }
            }
            stepPreviewSamples.fetch_add(numSamples, std::memory_order_relaxed);
        }
        flushBuses();
        processLibertyPerformFinalMix(this,outputChannelData,numOutputChannels,numSamples);
        masterAnalysis.capture(outputChannelData,numOutputChannels,numSamples);
        meterIdleOutput();
        return;
    }

    auto& liveMidi=callbackScratch.live;
    liveMidi.clear();
    liveMidiCollector.removeNextBlockOfMessages(liveMidi, numSamples);
    auto& pianoPreviewMidi=callbackScratch.piano;
    pianoPreviewMidi.clear();
    pianoPreviewCollector.removeNextBlockOfMessages(pianoPreviewMidi, numSamples);
    const int pianoPreviewLane = pianoPreviewTrack.load(std::memory_order_acquire);
    const int liveTrack = monitoredInstrumentTrack.load(std::memory_order_acquire);
    if (!playing.load())
    {
        instrumentResumePending.store(false, std::memory_order_release);
        if (instrumentPanicPending.exchange(false, std::memory_order_acq_rel))
        {
            auto& pluginHost = LibertyPluginHost::instance();
            for (int instrumentTrack = 0; instrumentTrack < (int) instrumentPlayback.size(); ++instrumentTrack)
            {
                if (!pluginHost.hasInstrumentForTrackRealtime(instrumentTrack)) continue;
                auto& panicMidi=callbackScratch.panicNotes;
                panicMidi.clear();
                for (int channel = 1; channel <= 16; ++channel)
                {
                    panicMidi.addEvent(juce::MidiMessage::allNotesOff(channel), 0);
                    panicMidi.addEvent(juce::MidiMessage::allSoundOff(channel), 0);
                }
                auto& panicBuffer=callbackScratch.panic;
                pluginHost.renderInstrumentForTrack(instrumentTrack, panicBuffer, numSamples, panicMidi, 0.0f, 0.0f);
            }
        }
        // Process loaded instruments even when ARRANGEMENT is stopped.
        // PERFORMANCE sends sample-positioned MIDI events to this same bus.
        auto& host = LibertyPluginHost::instance();
        for(int instrumentTrack=0;instrumentTrack<(int)instrumentPlayback.size();++instrumentTrack)
        {
            LibertyCpu::Scope trackCpu(measureTracks&&instrumentTrack<cpuProfileTrackCapacity?&cpuInstrument[(size_t)instrumentTrack]:nullptr,cpuBudget);
            auto& state=*instrumentPlayback[(size_t)instrumentTrack];
            const auto nativeDrums=getDrumSamplerForTrack(instrumentTrack);
            if(nativeDrums)nativeDrums->allowPatternPreview(stepPreviewTrack.load(std::memory_order_acquire)<0);
            if(state.muted.load(std::memory_order_relaxed)
                || (!host.hasInstrumentForTrackRealtime(instrumentTrack) && nativeDrums==nullptr))
                continue;
            auto& midi=callbackScratch.notes;
            midi.clear();
            if(instrumentTrack==liveTrack)midi.addEvents(liveMidi,0,numSamples,0);
            if(instrumentTrack==pianoPreviewLane)midi.addEvents(pianoPreviewMidi,0,numSamples,0);
            appendLibertyPerformMidi(this,instrumentTrack,midi,numSamples);
            auto& bus=callbackScratch.instrument;
            bool rendered=false;
            if(nativeDrums!=nullptr)
            {
                bus.setSize(2,numSamples,false,false,true);
                bus.clear();
                nativeDrums->renderMidi(bus,midi);
                const float gain=state.gain.load(std::memory_order_relaxed);
                const float pan=state.pan.load(std::memory_order_relaxed);
                bus.applyGain(0,0,numSamples,gain*juce::jmin(1.0f,1.0f-pan));
                bus.applyGain(1,0,numSamples,gain*juce::jmin(1.0f,1.0f+pan));
                rendered=true;
            }
            else
                rendered=host.renderInstrumentForTrack(instrumentTrack,bus,numSamples,midi,
                    state.gain.load(std::memory_order_relaxed),
                    state.pan.load(std::memory_order_relaxed));
            if(rendered)
            {
                LibertyInsertPresence::visit(host.realtimeInsertMask(instrumentTrack,true),
                    oneKnob.realtimeInsertMask(instrumentTrack,true),
                    [&](int slot){host.processInstrumentEffectSlot(instrumentTrack,slot,bus);},
                    [&](int slot){oneKnob.process(100000 + instrumentTrack * 8 + slot,bus);});
                bus.applyGain(getLibertyPerformInstrumentMacro(this));
                meterBus(state.meterPeak,state.meterPeakRight,
                         state.meterRmsLeft,state.meterRmsRight,state.meterCorrelation,bus);
                if(!routeToBus(state.mixerBusRoute.load(),bus)&&!anyBusSolo)
                    for(int channel=0;channel<juce::jmin(2,numOutputChannels);++channel)
                        if(outputChannelData[channel]!=nullptr && channel<bus.getNumChannels())
                            juce::FloatVectorOperations::add(outputChannelData[channel],
                                bus.getReadPointer(channel),numSamples);
            }
        }
        flushBuses();
        processLibertyPerformFinalMix(this,outputChannelData,numOutputChannels,numSamples);
        // Apply the same master-level stage in idle audition and ARRANGE.
        // Without it changing master volume changes only the inserted clip.
        const float auditionMaster=masterGain.load(std::memory_order_relaxed);
        const float safeAuditionMaster=std::isfinite(auditionMaster)
            ?juce::jlimit(0.f,4.f,auditionMaster):0.f;
        if(safeAuditionMaster!=1.f)
            for(int ch=0;ch<numOutputChannels;++ch)
                if(outputChannelData[ch])
                    juce::FloatVectorOperations::multiply(
                        outputChannelData[ch],safeAuditionMaster,numSamples);
        if(captureMonitor->active()&&isAudioDeviceRunning()&&!isPlaying()&&!isInputMonitoringEnabled()&&!isStepPreviewPlaying()&&
           captureMonitor->render(outputChannelData,numOutputChannels,numSamples,getSampleRate(),safeAuditionMaster))
            callbackCpu.mark(cpuPreview);
        masterAnalysis.capture(outputChannelData,numOutputChannels,numSamples);
        meterIdleOutput();
        return;
    }

    if(offlinePhaseProbe)offlinePhaseProbe->mark(LibertyCpu::GroupPhases::setup);
    const auto position = transportSamples.load();
    const auto projectLength = getProjectLengthSamples();
    const bool hasBoundedAudioProject = projectLength > 0;
    const bool anyPlaybackSolo = isAnyTrackSolo();
    const auto rate = sampleRate.load();
    auto& pluginHost = LibertyPluginHost::instance();
    const auto auditionRevision=groupAuditionGeneration.load(std::memory_order_acquire);
    // Every active voice in this callback sees the same immutable snapshots.
    const GroupBlock groupBlock{getGroupAudition(),std::atomic_load(&groupMacroPreview)};
    const auto& audition=groupBlock.audition;
    const float release=std::exp(-1.f/(.080f*(float)rate));
    const bool panicInstruments = instrumentPanicPending.exchange(false, std::memory_order_acq_rel);
    const bool resumeInstruments = instrumentResumePending.exchange(false, std::memory_order_acq_rel);

    // The offline pool only renders independent clip voices. All inserts,
    // channel dynamics, routing, bus summation and Master stay ordered.
    const bool parallel=offlineParallelActive && offlinePool!=nullptr;
    if(parallel)
    {
        for(size_t i=0;i<tracks.size();++i)
            offlineAudible[i]=!tracks[i]->muted.load()&&(!anyPlaybackSolo||tracks[i]->solo.load());
        OfflineTrackBatch batch{this,rate,position,numSamples,2,&groupBlock};
        parallelWorkerJobs+=static_cast<std::uint64_t>(offlinePool->run((int)tracks.size(),&AudioEngine::renderOfflineTrack,&batch,numSamples<=128?4:2));
        ++parallelBlocks;
    }
    for(int trackIndex=0;trackIndex<(int)tracks.size();++trackIndex){
        LibertyCpu::Scope trackCpu(measureTracks&&trackIndex<cpuProfileTrackCapacity?&cpuAudio[(size_t)trackIndex]:nullptr,cpuBudget);
        auto& track=*tracks[(size_t)trackIndex];
        if(track.muted.load() || (anyPlaybackSolo&&!track.solo.load()))continue;
        const int insertChannels = juce::jlimit(1, 2, numOutputChannels);
        // Render into a dedicated lane before inserts. Subtracting the previous
        // mix from a rounded sum loses quiet samples and costs extra buffer passes.
        auto& trackBus=callbackScratch.track;
        trackBus.setSize(insertChannels,numSamples,false,false,true);
        trackBus.clear();
        float* laneOutput[2]{};
        for(int ch=0;ch<insertChannels&&ch<numOutputChannels;++ch)
            if(outputChannelData[ch])laneOutput[ch]=trackBus.getWritePointer(ch);
        // The separate offline worker path deliberately retains its existing
        // sample-derived metering. The live/serial path can prove empty lanes.
        bool mayHaveWritten=parallel;
        if(parallel)
        {
            const auto& rendered=offlineTrackBuffers[(size_t)trackIndex];
            for(int ch=0;ch<insertChannels;++ch)
                if(laneOutput[ch])juce::FloatVectorOperations::copy(laneOutput[ch],rendered.getReadPointer(ch),numSamples);
        }
        else
        {
            const float laneGain=track.gain.load(),lanePan=track.pan.load();
            mayHaveWritten=mixAudioVoice(track,laneGain,lanePan,rate,position,laneOutput,insertChannels,numSamples,&groupBlock);
            if(const auto voices=track.extraVoices())
                voices->visit(rate,position,numSamples,[&](AudioTrackState& voice){
                    // Call every intersecting voice even after another writes.
                    if(mixAudioVoice(voice,laneGain,lanePan,rate,position,laneOutput,insertChannels,numSamples,&groupBlock))
                        mayHaveWritten=true;
                });
        }
        {
            const auto musesCapture=prePostAnalysis.begin(trackIndex,rate,position,trackBus.getArrayOfReadPointers(),insertChannels,numSamples);
            if(musesCapture)callbackCpu.mark(cpuCapture);
            // Built-in channel strip: input -> high-pass -> three-band EQ -> gate -> compressor -> inserts.
            const float inputDb=track.inputGainDb.load();
            const float input=inputDb==0.f?1.f:juce::Decibels::decibelsToGain(inputDb);
            const bool eqOn=track.eqEnabled.load(), gateOn=track.gateEnabled.load(), compOn=track.compressorEnabled.load();
            const float hp=track.highPassHz.load();
            const float low=eqOn?juce::Decibels::decibelsToGain(track.eqLowDb.load()):1.f;
            const float mid=eqOn?juce::Decibels::decibelsToGain(track.eqMidDb.load()):1.f;
            const float high=eqOn?juce::Decibels::decibelsToGain(track.eqHighDb.load()):1.f;
            const float threshold=track.compressorThresholdDb.load(), ratio=track.compressorRatio.load();
            const float gateThreshold=track.gateThresholdDb.load();
            const float hpAlpha=hp>0.f?std::exp(-6.2831853f*hp/(float)rate):0.f;
            const float lowAlpha=eqOn?std::exp(-6.2831853f*250.f/(float)rate):0.f;
            const float highAlpha=eqOn?std::exp(-6.2831853f*4000.f/(float)rate):0.f;
            // Neutral strip: do not rewrite unity PCM. Keep the same per-sample
            // envelope update so subsequent gate/compressor activation is unchanged.
            const bool neutralStrip=input==1.f&&hp<=0.f&&!eqOn&&!gateOn&&!compOn;
            // Snapshot insert occupancy once for this lane. Only a neutral
            // strip with no inserts may combine the detector and post-FX meters.
            const auto hostedMask=pluginHost.realtimeInsertMask(trackIndex,false);
            const auto knobMask=oneKnob.realtimeInsertMask(trackIndex,false);
            const bool stereoNeutral=neutralStrip&&insertChannels==2&&!(hostedMask|knobMask);
            // No renderer reached PCM: avoid scanning the cleared buffer,
            // including device blocks larger than the zeroBlock probe limit.
            // Preserve the exact per-sample release, meter denominators, and
            // all downstream capture, insert, compensation and bus processing.
            bool metered=false;
            if(stereoNeutral&&!mayHaveWritten&&numSamples>0&&
                std::isfinite(track.channelDynamicsEnvelope)&&track.channelDynamicsEnvelope>=0.f&&
                release>=0.f&&release<=1.f){
                auto& envelope=track.channelDynamicsEnvelope;
                if(envelope!=0.f)
                    for(int n=0;n<numSamples;++n)envelope=std::max(0.f,envelope*release);
                LibertyMixConsoleMeter::publishKnownSilentStereo(track.meterRmsLeft,
                    track.meterRmsRight,track.meterCorrelation,numSamples);
                metered=true;
            }
            if(!metered&&stereoNeutral)metered=LibertyMixConsoleMeter::tryPublishStereo<true>(
                    track.meterRmsLeft,track.meterRmsRight,track.meterCorrelation,
                    trackBus.getReadPointer(0),trackBus.getReadPointer(1),numSamples,
                    &track.meterPeak,&track.meterPeakRight,&track.channelDynamicsEnvelope,release);
            bool silent=false;
            if(!metered&&neutralStrip){
                const float* left=trackBus.getReadPointer(0);
                const float* right=insertChannels>1?trackBus.getReadPointer(1):nullptr;
                // A zero detector stays at zero. Never skip release of a prior
                // envelope, insert processing, analysis taps or bus routing.
                silent=track.channelDynamicsEnvelope==0.f&&
                    LibertyMixConsoleMeter::zeroBlock(left,numSamples)&&
                    (!right||LibertyMixConsoleMeter::zeroBlock(right,numSamples));
                if(!silent)for(int n=0;n<numSamples;++n){
                    float peak=juce::jmax(0.f,std::abs(left[n]));
                    if(right)peak=juce::jmax(peak,std::abs(right[n]));
                    track.channelDynamicsEnvelope=juce::jmax(peak,track.channelDynamicsEnvelope*release);
                }
            }else if(!metered)for(int n=0;n<numSamples;++n){
                float peak=0.f;
                for(int ch=0;ch<insertChannels;++ch){
                    float v=trackBus.getSample(ch,n)*input;
                    if(hp>0.f){const float prev=track.channelHighPassState[ch];track.channelHighPassState[ch]=v*(1.f-hpAlpha)+prev*hpAlpha;v-=track.channelHighPassState[ch];}
                    if(eqOn){const float lo=track.channelLowState[ch]=lowAlpha*track.channelLowState[ch]+(1.f-lowAlpha)*v;
                        const float hiBase=track.channelHighState[ch]=highAlpha*track.channelHighState[ch]+(1.f-highAlpha)*v;
                        v=lo*low+(hiBase-lo)*mid+(v-hiBase)*high;}
                    trackBus.setSample(ch,n,v);peak=juce::jmax(peak,std::abs(v));
                }
                track.channelDynamicsEnvelope=juce::jmax(peak,track.channelDynamicsEnvelope*release);
                // Preserve envelope history while avoiding logarithms and unity writes
                // when both dynamics processors are disabled.
                if(gateOn||compOn){
                    const float levelDb=juce::Decibels::gainToDecibels(juce::jmax(1.e-9f,track.channelDynamicsEnvelope));
                    float gain=1.f;
                    if(gateOn&&levelDb<gateThreshold)gain=0.f;
                    if(compOn&&levelDb>threshold)gain*=juce::Decibels::decibelsToGain((threshold+(levelDb-threshold)/ratio)-levelDb);
                    for(int ch=0;ch<insertChannels;++ch)trackBus.setSample(ch,n,trackBus.getSample(ch,n)*gain);
                }
            }
            bool insertsComplete=true;
            LibertyInsertPresence::visit(hostedMask,knobMask,
                [&](int slot){
#if defined(LIBERTY_MUSES_HOSTED_QA)
                    const auto begin=hostedProbe?LibertyCpu::Clock::now():LibertyCpu::Clock::time_point{};
#endif
                    const bool ok=pluginHost.processAudioEffectSlot(trackIndex,slot,trackBus);
#if defined(LIBERTY_MUSES_HOSTED_QA)
                    if(hostedProbe)hostedProbe->add(LibertyCpu::Clock::now()-begin,ok);
#endif
                    if(!ok)insertsComplete=false;
                },
                [&](int slot){if(!oneKnob.processInsertSlot(trackIndex,slot,trackBus))insertsComplete=false;});
            if(insertsComplete)
                prePostAnalysis.end(musesCapture,trackBus.getArrayOfReadPointers(),insertChannels,numSamples,
                                    neutralStrip&&!(hostedMask|knobMask));
            else
                prePostAnalysis.discardBlock(musesCapture);
            // Post channel processing and post-inserts; shared with the real
            // mixer output before the summing bus. No DSP parameter changes.
            if(!metered){
                // An insert may produce a tail on zero input.
                if(silent&&insertChannels==2&&!(hostedMask|knobMask))
                    LibertyMixConsoleMeter::publishKnownSilentStereo(track.meterRmsLeft,
                        track.meterRmsRight,track.meterCorrelation,numSamples);
                else
                    meterBus(track.meterPeak,track.meterPeakRight,
                             track.meterRmsLeft,track.meterRmsRight,track.meterCorrelation,trackBus);
            }
            compensateOfflineLane(trackIndex,trackBus,numSamples);
            if(!routeToBus(track.mixerBusRoute.load(),trackBus)&&!anyBusSolo)
                for (int ch = 0; ch < insertChannels; ++ch)
                    if (outputChannelData[ch] != nullptr)
                        juce::FloatVectorOperations::add(outputChannelData[ch],
                            trackBus.getReadPointer(ch), numSamples);
        }
    }

    if(offlinePhaseProbe)offlinePhaseProbe->mark(LibertyCpu::GroupPhases::audio);
    const bool midiLaneMuted = midiTrackMuted.load(std::memory_order_relaxed);
    const bool midiLaneSolo = midiTrackSolo.load(std::memory_order_relaxed);
    if (rate > 0.0)
    {
        for (int instrumentTrack=0; instrumentTrack<(int)instrumentPlayback.size(); ++instrumentTrack)
        {
            LibertyCpu::Scope trackCpu(measureTracks&&instrumentTrack<cpuProfileTrackCapacity?&cpuInstrument[(size_t)instrumentTrack]:nullptr,cpuBudget);
            auto& state=*instrumentPlayback[(size_t)instrumentTrack];
            const bool trackMuted = midiLaneMuted || state.muted.load(std::memory_order_relaxed);
            const bool trackSolo = midiLaneSolo || state.solo.load(std::memory_order_relaxed);
            const auto nativeDrums = getDrumSamplerForTrack(instrumentTrack);
            if(nativeDrums)nativeDrums->allowPatternPreview(false);
            const bool hasInstrument = nativeDrums != nullptr || pluginHost.hasInstrumentForTrackRealtime(instrumentTrack);
            if (panicInstruments && nativeDrums != nullptr)
                nativeDrums->reset();
            if (panicInstruments && nativeDrums == nullptr && hasInstrument)
            {
                auto& panicMidi=callbackScratch.panicNotes;
                panicMidi.clear();
                for (int channel = 1; channel <= 16; ++channel)
                {
                    panicMidi.addEvent(juce::MidiMessage::allNotesOff(channel), 0);
                    panicMidi.addEvent(juce::MidiMessage::allSoundOff(channel), 0);
                }
                auto& panicBuffer=callbackScratch.panic;
                pluginHost.renderInstrumentForTrack(instrumentTrack, panicBuffer, numSamples, panicMidi, 0.0f, 0.0f);
            }
            if (!hasInstrument || trackMuted || (anyPlaybackSolo && !trackSolo)) continue;
            // Arrangement notes already contain absolute timeline positions.
            // The independent Step Sequencer preview uses its own note snapshot
            // and duration, never a fabricated one-second arrangement length.
            const auto arrangementNotes = std::atomic_load(&state.arrangementSnapshot);
            // Skip the second snapshot when audition or arrangement already selected the source.
            const auto noteSnapshot = (audition || (arrangementNotes && !arrangementNotes->notes.empty()))
                ? arrangementNotes : std::atomic_load(&state.noteSnapshot);
            const bool usingArrangementNotes = noteSnapshot == arrangementNotes;
            const auto clipStart = usingArrangementNotes ? 0.0 : state.clipStartSeconds.load(std::memory_order_relaxed);
            // Native drum voices are one-shots: keep rendering their tails and
            // queued pad auditions even in blocks with no scheduled MIDI notes.
            // Process even without arrangement notes: plugin GUI keyboards and release tails need audio callbacks.

            auto& midi=callbackScratch.notes;
            midi.clear();
            if (instrumentTrack == liveTrack)
                midi.addEvents(liveMidi, 0, numSamples, 0);
            if (instrumentTrack == pianoPreviewLane)
                midi.addEvents(pianoPreviewMidi, 0, numSamples, 0);
            const double blockStart=static_cast<double>(position)/rate;
            const double blockEnd=static_cast<double>(position+numSamples)/rate;
            const bool repeatPreview = !usingArrangementNotes
                && state.repeatStepPattern.load(std::memory_order_acquire);
            const auto previewCycle = state.clipLengthSeconds.load(std::memory_order_relaxed);
            if (noteSnapshot != nullptr)
            for (const auto& note : noteSnapshot->notes)
            {
                if(audition&&!audition->instrumentIds.count(note.arrangementClipId))continue;
                const auto frequency=note.frequency;
                const auto amplitude=note.amplitude;
                const int channel=juce::jlimit(1,16,note.channel);
                const int pitch=juce::jlimit(0,127,(int)std::llround(69.0+12.0*std::log2(juce::jmax(0.0001,frequency/440.0))));
                const float velocity=juce::jlimit(0.0f,1.0f,amplitude/0.045f);
                const auto emitScheduledNote = [&](double absoluteStart, double absoluteEnd)
                {
                // Deterministic per-note draw: identical for Note On and Note Off,
                // independent of callback buffer size and audio-thread allocations.
                const auto startKey = static_cast<std::uint64_t>(std::llround(absoluteStart * 1000000.0));
                std::uint64_t randomKey = startKey ^ (static_cast<std::uint64_t>(pitch) << 24)
                    ^ (static_cast<std::uint64_t>(channel) << 40);
                randomKey ^= randomKey >> 30;
                randomKey *= UINT64_C(0xbf58476d1ce4e5b9);
                randomKey ^= randomKey >> 27;
                randomKey *= UINT64_C(0x94d049bb133111eb);
                randomKey ^= randomKey >> 31;
                if (note.probability <= 0 || (note.probability < 100
                    && (randomKey % 100) >= static_cast<std::uint64_t>(note.probability))) return;
                const bool noteStartsInBlock = absoluteStart >= blockStart && absoluteStart < blockEnd;
                const bool noteSpansResume = resumeInstruments && absoluteStart < blockStart && absoluteEnd > blockStart;
                if (noteSpansResume)
                    midi.addEvent(juce::MidiMessage::noteOn(channel, pitch, velocity), 0);
                else if (noteStartsInBlock)
                    midi.addEvent(juce::MidiMessage::noteOn(channel,pitch,velocity),juce::jlimit(0,numSamples-1,(int)std::llround((absoluteStart-blockStart)*rate)));
                if(absoluteEnd>=blockStart&&absoluteEnd<blockEnd)midi.addEvent(juce::MidiMessage::noteOff(channel,pitch),juce::jlimit(0,numSamples-1,(int)std::llround((absoluteEnd-blockStart)*rate)));
                };
                if (repeatPreview && previewCycle > 0.0)
                    LibertyStepTransport::eachLoopOccurrence(blockStart, blockEnd,
                        clipStart, previewCycle, note.startSeconds, note.endSeconds,
                        emitScheduledNote);
                else
                    emitScheduledNote(clipStart + note.startSeconds, clipStart + note.endSeconds);
            }
            // Controllers share the instrument MIDI buffer with note events.
            // Snapshots are prepared outside the audio callback; no allocations on the audio thread.
            if (!audition) if (const auto controllers = std::atomic_load(&state.controllerSnapshot))
                for (const auto& event : *controllers)
                {
                    const double absoluteSeconds = clipStart + event.seconds;
                    if (absoluteSeconds < blockStart || absoluteSeconds >= blockEnd) continue;
                    juce::MidiMessage message;
                    if (event.controller == 128)
                        message = juce::MidiMessage::pitchWheel(event.channel, event.value);
                    else if (event.controller == 129)
                        message = juce::MidiMessage::channelPressureChange(event.channel, event.value);
                    else
                        message = juce::MidiMessage::controllerEvent(event.channel, event.controller, event.value);
                    midi.addEvent(message, juce::jlimit(0, numSamples - 1,
                        (int)std::llround((absoluteSeconds - blockStart) * rate)));
                }
            auto& instrumentBus=callbackScratch.instrument;
            bool instrumentRendered = false;
            if (nativeDrums != nullptr)
            {
                instrumentBus.setSize(2, numSamples, false, true, true);
                instrumentBus.clear();
                nativeDrums->processAuditions();
                nativeDrums->renderMidi(instrumentBus, midi);
                const float gain = state.gain.load(std::memory_order_relaxed);
                const float pan = state.pan.load(std::memory_order_relaxed);
                instrumentBus.applyGain(0, 0, numSamples, gain * juce::jmin(1.0f, 1.0f - pan));
                instrumentBus.applyGain(1, 0, numSamples, gain * juce::jmin(1.0f, 1.0f + pan));
                instrumentRendered = true;
            }
            else
                instrumentRendered = pluginHost.renderInstrumentForTrack(instrumentTrack, instrumentBus, numSamples, midi,
                                                    state.gain.load(std::memory_order_relaxed),
                                                    state.pan.load(std::memory_order_relaxed));
            if (instrumentRendered)
            {
                LibertyInsertPresence::visit(pluginHost.realtimeInsertMask(instrumentTrack,true),
                    oneKnob.realtimeInsertMask(instrumentTrack,true),
                    [&](int slot){pluginHost.processInstrumentEffectSlot(instrumentTrack, slot, instrumentBus);},
                    [&](int slot){oneKnob.process(100000 + instrumentTrack * 8 + slot, instrumentBus);});
                // Instrument strips must show audio after instruments and FX.
                instrumentBus.applyGain(getLibertyPerformInstrumentMacro(this));
                state.auditionTransition.process(instrumentBus,numSamples,rate,position,auditionRevision);
                meterBus(state.meterPeak,state.meterPeakRight,
                         state.meterRmsLeft,state.meterRmsRight,state.meterCorrelation,instrumentBus);
                compensateOfflineLane((int)tracks.size()+instrumentTrack,instrumentBus,numSamples);
                const int channels = juce::jmin(2, numOutputChannels);
                if(!routeToBus(state.mixerBusRoute.load(),instrumentBus)&&!anyBusSolo)
                    for (int channel = 0; channel < channels; ++channel)
                        if(outputChannelData[channel]!=nullptr&&channel<instrumentBus.getNumChannels())
                            juce::FloatVectorOperations::add(outputChannelData[channel],
                                instrumentBus.getReadPointer(channel),numSamples);
            }
        }
    }

    if(offlinePhaseProbe)offlinePhaseProbe->mark(LibertyCpu::GroupPhases::instruments);
    flushBuses();
    if(offlinePdcActive)++offlinePdcBlocks;
    if (metronomeEnabled.load(std::memory_order_relaxed) && rate > 0.0)
    {
        const double bpm = juce::jmax(1.0, metronomeBpm.load(std::memory_order_relaxed));
        const int numerator = juce::jmax(1, metronomeNumerator.load(std::memory_order_relaxed));
        const int denominator = juce::jmax(1, metronomeDenominator.load(std::memory_order_relaxed));
        const double secondsPerBeat = 60.0 / bpm * (4.0 / static_cast<double>(denominator));
        const auto beatSamples = juce::jmax<std::int64_t>(1, static_cast<std::int64_t>(std::llround(secondsPerBeat * rate)));
        const auto clickSamples = juce::jmax<std::int64_t>(1, static_cast<std::int64_t>(std::llround(0.035 * rate)));
        constexpr double twoPi = 6.28318530717958647692;
        for (int sample = 0; sample < numSamples; ++sample)
        {
            const std::int64_t projectSample = position + sample;
            const std::int64_t beatIndex = projectSample / beatSamples;
            const std::int64_t offset = projectSample % beatSamples;
            if (offset >= clickSamples) continue;
            const bool accent = (beatIndex % numerator) == 0;
            const double t = static_cast<double>(offset) / rate;
            const double frequency = accent ? 1760.0 : 1200.0;
            const double decay = std::exp(-t * 95.0);
            const float value = static_cast<float>(std::sin(twoPi * frequency * t) * decay * (accent ? 0.34 : 0.22));
            if (numOutputChannels > 0 && outputChannelData[0] != nullptr) outputChannelData[0][sample] += value;
            if (numOutputChannels > 1 && outputChannelData[1] != nullptr) outputChannelData[1][sample] += value;
        }
    }

    if(offlinePhaseProbe)offlinePhaseProbe->mark(LibertyCpu::GroupPhases::buses);
    const auto master = masterGain.load();
    const float safeMaster=std::isfinite(master)?juce::jlimit(0.f,4.f,master):0.f;
    bool unsafeOutput = !std::isfinite(master) || std::abs(master) > 4.0f;
    const bool stereo=numOutputChannels==2&&numSamples>0&&
        outputChannelData[0]&&outputChannelData[1];
    if(stereo){
        if(!unsafeOutput){
            if(safeMaster!=1.f)
                for(int channel=0;channel<2;++channel)
                    juce::FloatVectorOperations::multiply(outputChannelData[channel],safeMaster,numSamples);
            // Validate every sample against the existing master safety limit
            // and publish all meters together only if the entire block is safe.
            unsafeOutput=!LibertyMixConsoleMeter::tryPublishStereo<false,8>(
                masterMeterRmsLeft,masterMeterRmsRight,masterMeterCorrelation,
                outputChannelData[0],outputChannelData[1],numSamples,
                &masterMeterPeak,&masterMeterPeakRight);
        }
    }else{
        // Preserve the established mono, incomplete and multichannel path.
        float peak=0.f,leftPeak=0.f,rightPeak=0.f;
        for(int channel=0;channel<numOutputChannels;++channel){
            if(outputChannelData[channel]==nullptr)continue;
            if(safeMaster!=1.f)
                juce::FloatVectorOperations::multiply(outputChannelData[channel],safeMaster,numSamples);
            const auto magnitude=juce::FloatVectorOperations::findMinAndMax(outputChannelData[channel],numSamples);
            if(!std::isfinite(magnitude.getStart())||!std::isfinite(magnitude.getEnd()))unsafeOutput=true;
            const float channelPeak=juce::jmax(std::abs(magnitude.getStart()),std::abs(magnitude.getEnd()));
            peak=juce::jmax(peak,channelPeak);
            if(channel==0)leftPeak=channelPeak;
            if(channel==1)rightPeak=channelPeak;
        }
        unsafeOutput=unsafeOutput||peak>8.f;
        if(!unsafeOutput){
            LibertyMixConsoleMeter::publish(masterMeterPeak,leftPeak);
            LibertyMixConsoleMeter::publish(masterMeterPeakRight,rightPeak);
            LibertyMixConsoleMeter::publishMasterLevels(masterMeterRmsLeft,masterMeterRmsRight,masterMeterCorrelation,
                numOutputChannels>0?outputChannelData[0]:nullptr,
                numOutputChannels>1?outputChannelData[1]:nullptr,numSamples);
        }
    }
    // Last-resort realtime protection: stop transport and mute an unsafe block.
    if(unsafeOutput)
    {
        for (int channel = 0; channel < numOutputChannels; ++channel)
            if (outputChannelData[channel] != nullptr) juce::FloatVectorOperations::clear(outputChannelData[channel], numSamples);
        instrumentResumePending.store(false, std::memory_order_release);
        instrumentPanicPending.store(true, std::memory_order_release);
        playing.store(false, std::memory_order_relaxed);
        return;
    }
    processLibertyPerformFinalMix(this,outputChannelData,numOutputChannels,numSamples);
        masterAnalysis.capture(outputChannelData,numOutputChannels,numSamples);
    if (!hasBoundedAudioProject)
    {
        transportSamples.fetch_add(numSamples);
        return;
    }
    const auto advance = juce::jmin<std::int64_t>(numSamples, juce::jmax<std::int64_t>(0, projectLength - position));
    if (advance > 0) transportSamples.fetch_add(advance);
    if (position + advance >= projectLength)
    {
        instrumentResumePending.store(false, std::memory_order_release);
        instrumentPanicPending.store(true, std::memory_order_release);
        playing.store(false, std::memory_order_release);
    }
}

void AudioEngine::audioDeviceStopped()
{
    captureMonitor->cancel();
    hardwarePdcPrepared=hardwarePdcBlock=false;hardwarePdcExpectedPosition=-1;
    hardwarePdcPublished.store(false,std::memory_order_release);
    hardwarePdcReportedLatency.store(0,std::memory_order_relaxed);
    if(deviceRunning.exchange(false,std::memory_order_acq_rel)) deviceStops.fetch_add(1,std::memory_order_relaxed);
    inputLatencySamples.store(0,std::memory_order_relaxed);
    outputLatencySamples.store(0,std::memory_order_relaxed);
    instrumentResumePending.store(false, std::memory_order_release);
    instrumentPanicPending.store(true, std::memory_order_release);
    playing.store(false, std::memory_order_release);
}
