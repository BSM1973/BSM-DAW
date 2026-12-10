#include "MainComponent.h"
#include "PluginHost.h"
#include "OneKnobEffects.h"
#include "ChannelProjectState.h"
#include "LibertyTrackFolderDuplication.h"

int getLibertyTrackColourId(int track);
void setLibertyTrackColourId(int track, int colourId);
void resetLibertyTrackColours();
juce::String getLibertyTrackName(int track);
void setLibertyTrackName(int track, const juce::String& name);
void resetLibertyTrackNames();
void closeFloatingDrumSamplerWindow();
void saveLibertyMultiMidiClips(MainComponent&, juce::XmlElement&);
juce::String getLibertyMultiMidiStateSignature(const MainComponent&);
void loadLibertyMultiMidiClips(MainComponent&, const juce::XmlElement&);
void saveLibertyPerformSession(MainComponent*,juce::XmlElement&,const juce::File&);
void loadLibertyPerformSession(MainComponent*,const juce::XmlElement&,const juce::File&);
void clearLibertyPerformSession(MainComponent*);
std::uint64_t getLibertyPerformSessionRevision(const MainComponent*);
void resetLibertyMultiMidiProject(MainComponent&);
void refreshLibertyMixConsole(MainComponent*);
void prepareLibertyAudioRecordingForProjectReset(MainComponent*);
bool isLibertyAudioRecordingActive(MainComponent*);
bool isLibertyPerformVisible(MainComponent*);
void clearLibertyAudioClipResizeSource(AudioEngine&, int);
void publishLibertyNativeTrackMetadata(std::vector<int>&,std::vector<juce::String>&) noexcept;
bool libertyNativeFolderSourcesHaveGroups(const MainComponent&,const std::vector<int>&);
bool libertyNativeDuplicationPerformConflict(const MainComponent&);
bool prepareLibertyNativeMidiFolder(MainComponent&,const LibertyTrackFolders::DuplicationPlan&,
                                    std::map<int,int>&,const std::map<juce::String,juce::String>&,std::function<void()>&);

namespace
{
constexpr int menuNew = 1;
constexpr int menuOpen = 2;
constexpr int menuSave = 3;
constexpr int menuSaveAs = 4;

juce::File getRecentProjectsListFile()
{
    auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Liberty");
    folder.createDirectory();
    return folder.getChildFile("recent-projects.txt");
}

juce::StringArray readRecentLibertyProjects()
{
    juce::StringArray paths;
    const auto file = getRecentProjectsListFile();
    if (!file.existsAsFile()) return paths;
    for (const auto& line : juce::StringArray::fromLines(file.loadFileAsString()))
    {
        const auto path = line.trim();
        if (path.isNotEmpty() && juce::File(path).existsAsFile()
            && juce::File(path).hasFileExtension("bsmproj") && !paths.contains(path))
            paths.add(path);
        if (paths.size() >= 10) break;
    }
    return paths;
}

void rememberRecentLibertyProject(const juce::File& file)
{
    if (!file.existsAsFile() || !file.hasFileExtension("bsmproj")) return;
    auto paths = readRecentLibertyProjects();
    paths.removeString(file.getFullPathName());
    paths.insert(0, file.getFullPathName());
    while (paths.size() > 10) paths.remove(paths.size() - 1);
    getRecentProjectsListFile().replaceWithText(paths.joinIntoString("\n"));
}

bool prepareTrackProjectMedia(const juce::File& projectFile,
                              int trackIndex,
                              const juce::AudioBuffer<float>* buffer,
                              double sampleRate,
                              juce::File& exportedFile,
                              juce::File& tempFile,
                              const juce::String& mediaStem = {})
{
    if (buffer == nullptr || buffer->getNumSamples() <= 0 || buffer->getNumChannels() <= 0 || sampleRate <= 0.0)
        return false;

    auto mediaFolder = projectFile.getSiblingFile(projectFile.getFileNameWithoutExtension() + "_Media");
    if (!mediaFolder.createDirectory().wasOk() && !mediaFolder.isDirectory())
        return false;

    exportedFile = mediaFolder.getChildFile((mediaStem.isNotEmpty() ? mediaStem : "Audio_" + juce::String(trackIndex + 1) + "_" + juce::Uuid().toString()) + ".wav");
    tempFile = exportedFile.getSiblingFile(
        exportedFile.getFileName() + ".saving-" + juce::Uuid().toString());

    auto output = tempFile.createOutputStream();
    if (output == nullptr)
        return false;

    juce::WavAudioFormat wav;
    auto writer = std::unique_ptr<juce::AudioFormatWriter>(
        wav.createWriterFor(output.release(), sampleRate, (unsigned int)buffer->getNumChannels(), 24, {}, 0));
    if (writer == nullptr)
    {
        tempFile.deleteFile();
        return false;
    }

    if (!writer->writeFromAudioSampleBuffer(*buffer, 0, buffer->getNumSamples()))
    {
        writer.reset();
        tempFile.deleteFile();
        return false;
    }
    writer.reset();

    return true;
}

struct PreparedProjectMedia
{
    int trackIndex = -1;
    juce::File finalFile;
    juce::File tempFile;
    juce::File backupFile;
    bool hadOriginal = false;
    bool committed = false;
};
}

juce::String MainComponent::getProjectStateSignature() const
{
    const auto appendStateHash = [](juce::String& target, const juce::MemoryBlock& state)
    {
        std::uint64_t hash = 14695981039346656037ull;
        const auto* bytes = static_cast<const std::uint8_t*>(state.getData());
        for (std::size_t i = 0; i < state.getSize(); ++i)
        {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
        target << ";stateHash=" << juce::String::toHexString((juce::int64) hash);
    };
    juce::String signature;
    signature << "tempo=" << juce::String(tempoBpm, 6)
              << ";meter=" << timeSignatureNumerator << "/" << timeSignatureDenominator
              << ";master=" << juce::String(audioEngine.getMasterGain(), 6)
              << ";audioTracks=" << getAudioTrackCount()
              << ";midiTracks=" << getMidiTrackCount()
              << ";instrumentTracks=" << getInstrumentTrackCount()
              << ";midiClipStart=" << juce::String(midiClipStartSeconds, 6)
              << ";midiClipLength=" << juce::String(midiClipLengthSeconds, 6)
              << ";performSession=" << juce::String((juce::int64)getLibertyPerformSessionRevision(this))
              << ";midiColour=" << getLibertyTrackColourId(getAudioTrackCount())
              << ";midiName=" << getLibertyTrackName(getAudioTrackCount())
              << ";midiMute=" << (audioEngine.isMidiTrackMuted() ? 1 : 0)
              << ";midiSolo=" << (audioEngine.isMidiTrackSolo() ? 1 : 0)
              << ";instrumentMute=" << (audioEngine.isInstrumentTrackMuted() ? 1 : 0)
              << ";instrumentSolo=" << (audioEngine.isInstrumentTrackSolo() ? 1 : 0);

    for (int i = 0; i < getAudioTrackCount(); ++i)
    {
        const bool audioLoaded = audioEngine.hasAudioFile(i);
        const bool expectsAudioMedia = audioLoaded || trackSourceFiles[(size_t)i].getFullPathName().isNotEmpty();
        const auto savedFileName = audioLoaded ? audioEngine.getAudioFileName(i) : pendingAudioFileNames[(size_t)i];
        const auto savedLengthSeconds = audioLoaded ? audioEngine.getAudioFileLengthSeconds(i) : pendingAudioLengths[(size_t)i];
        const auto savedStartSeconds = audioLoaded ? audioEngine.getTrackStartSeconds(i) : pendingAudioStartSeconds[(size_t)i];

        const auto channel = audioEngine.getChannelProcessingSettings(i);
        signature << ";channel=" << juce::String(channel.inputGainDb, 3) << "," << juce::String(channel.highPassHz, 3)
                  << "," << (channel.compressorEnabled ? 1 : 0) << "," << juce::String(channel.compressorThresholdDb, 3)
                  << "," << juce::String(channel.compressorRatio, 3) << "," << (channel.gateEnabled ? 1 : 0)
                  << "," << juce::String(channel.gateThresholdDb, 3) << "," << (channel.eqEnabled ? 1 : 0)
                  << "," << juce::String(channel.eqLowDb, 3) << "," << juce::String(channel.eqMidDb, 3)
                  << "," << juce::String(channel.eqHighDb, 3);
        const auto ab=audioEngine.getChannelABState(i);
        signature << ";channelAB=" << ab.active << "," << (ab.saved?1:0);
        for(const auto& v:ab.variants)
            signature << "," << juce::String(v.inputGainDb,3)
                << "," << juce::String(v.highPassHz,3)
                << "," << (v.compressorEnabled?1:0)
                << "," << juce::String(v.compressorThresholdDb,3)
                << "," << juce::String(v.compressorRatio,3)
                << "," << (v.gateEnabled?1:0)
                << "," << juce::String(v.gateThresholdDb,3)
                << "," << (v.eqEnabled?1:0)
                << "," << juce::String(v.eqLowDb,3)
                << "," << juce::String(v.eqMidDb,3)
                << "," << juce::String(v.eqHighDb,3);
        signature << "|track=" << i
                  << ";loaded=" << (expectsAudioMedia ? 1 : 0)
                  << ";source=" << trackSourceFiles[(size_t)i].getFullPathName()
                  << ";name=" << savedFileName
                  << ";trackName=" << getLibertyTrackName(i)
                  << ";length=" << juce::String(savedLengthSeconds, 6)
                  << ";contentRevision=" << juce::String((juce::int64)audioEngine.getAudioContentRevision(i))
                  << ";start=" << juce::String(savedStartSeconds, 6)
                  << ";gain=" << juce::String(audioEngine.getTrackGain(i), 6)
                  << ";pan=" << juce::String(audioEngine.getTrackPan(i), 6)
                  << ";mute=" << (audioEngine.isTrackMuted(i) ? 1 : 0)
                  << ";solo=" << (audioEngine.isTrackSolo(i) ? 1 : 0)
                  << ";colour=" << getLibertyTrackColourId(i);
        const auto& pendingWarp = pendingAudioWarpStates[(size_t)i];
        const auto warpSnapshot = audioLoaded ? audioEngine.getTrackWarpSnapshot(i) : AudioEngine::WarpSnapshot {};
        const bool signatureWarpEnabled = audioLoaded ? warpSnapshot.enabled : pendingWarp.enabled;
        const int signatureWarpMode = audioLoaded ? warpSnapshot.mode : pendingWarp.mode;
        signature << ";warpEnabled=" << (signatureWarpEnabled ? 1 : 0)
                  << ";warpMode=" << signatureWarpMode;
        const int warpMarkerCount = audioLoaded ? warpSnapshot.count : (int) pendingWarp.markers.size();
        signature << ";warpMarkers=" << warpMarkerCount;
        for (int markerIndex = 0; markerIndex < warpMarkerCount; ++markerIndex)
        {
            const double sourceSeconds = audioLoaded ? warpSnapshot.source[(size_t)markerIndex] : pendingWarp.markers[(size_t)markerIndex].first;
            const double targetSeconds = audioLoaded ? warpSnapshot.target[(size_t)markerIndex] : pendingWarp.markers[(size_t)markerIndex].second;
            signature << ":" << juce::String(sourceSeconds, 6) << "," << juce::String(targetSeconds, 6);
        }
    }

    for (int i = 0; i < getMidiTrackCount(); ++i)
    {
        const int logical = getAudioTrackCount() + i;
        signature << "|midiTrack=" << i
                  << ";name=" << getLibertyTrackName(logical)
                  << ";colour=" << getLibertyTrackColourId(logical);
    }

    for (int i = 0; i < getInstrumentTrackCount(); ++i)
    {
        const int logical = getAudioTrackCount() + getMidiTrackCount() + i;
        signature << "|instrument=" << i
                  << ";name=" << getLibertyTrackName(logical)
                  << ";colour=" << getLibertyTrackColourId(logical)
                  << ";gain=" << juce::String(audioEngine.getInstrumentTrackGain(i), 6)
                  << ";pan=" << juce::String(audioEngine.getInstrumentTrackPan(i), 6)
                  << ";mute=" << (audioEngine.isInstrumentTrackMuted(i) ? 1 : 0)
                  << ";solo=" << (audioEngine.isInstrumentTrackSolo(i) ? 1 : 0);
    }

    {
        auto& host = LibertyPluginHost::instance();
        auto& one = LibertyOneKnobManager::instance();
        for (int lane = 0; lane < getAudioTrackCount(); ++lane)
            for (int slot = 0; slot < LibertyPluginHost::effectSlotsPerTrack; ++slot)
            {
                juce::PluginDescription d;
                signature << "|afx=" << lane << ',' << slot << ',';
                if (host.getEffectDescriptionForTrackSlot(lane, slot, d))
                {
                    signature << d.fileOrIdentifier;
                    juce::MemoryBlock state;
                    if (host.getEffectStateForTrackSlot(lane, slot, state)) appendStateHash(signature, state);
                }
                const int key = lane * 8 + slot;
                if (one.hasEffect(key)) signature << ";ok=" << (int)one.getEffect(key) << ',' << juce::String(one.getAmount(key), 6);
            }
        for (int lane = 0; lane < getInstrumentTrackCount(); ++lane)
        {
            juce::PluginDescription instrument;
            signature << "|instPlugin=" << lane << ',';
            if (host.getInstrumentDescriptionForTrack(lane, instrument))
            {
                signature << instrument.fileOrIdentifier;
                juce::MemoryBlock state;
                if (host.getInstrumentStateForTrack(lane, state)) appendStateHash(signature, state);
            }
            for (int slot = 0; slot < LibertyPluginHost::effectSlotsPerTrack; ++slot)
            {
                juce::PluginDescription d;
                signature << "|ifx=" << lane << ',' << slot << ',';
                if (host.getEffectDescriptionForInstrumentTrackSlot(lane, slot, d))
                {
                    signature << d.fileOrIdentifier;
                    juce::MemoryBlock state;
                    if (host.getEffectStateForInstrumentTrackSlot(lane, slot, state)) appendStateHash(signature, state);
                }
                const int key = 100000 + lane * 8 + slot;
                if (one.hasEffect(key)) signature << ";ok=" << (int)one.getEffect(key) << ',' << juce::String(one.getAmount(key), 6);
            }
        }
    }

    for(int track=0;track<getAudioTrackCount();++track){
        signature << "|clipPrimary=" << audioEngine.getTrackClipGain(track) << ","
                  << audioEngine.getTrackClipPitch(track) << "," << (int)audioEngine.isTrackClipReversed(track);
        for(const auto& clip:audioEngine.getArrangementAudioClips(track)){
            juce::XmlElement state("Clip");AudioEngine::writeAudioClipProperties(state,clip);
            signature << state.toString();
        }
    }
    signature << "|midi=";
    for (const auto& note : midiEngine.getNotesCopy())
        signature << note.startTick << ',' << note.lengthTicks << ',' << (int)note.pitch << ',' << (int)note.velocity << ',' << (int)note.channel << ',' << (int)note.probability << ';';

    // Step Sequencer Patterns and their timeline clips are part of the project.
    // Include their serialized state so editing, moving, creating or renaming a
    // Pattern correctly triggers the unsaved-changes confirmation.
    juce::XmlElement stepSequencerState("Signature");
    saveStepSequencers(stepSequencerState);
    signature << "|stepSequencersHash="
              << juce::String::toHexString((juce::int64) stepSequencerState.toString().hashCode64());


    // Moving a console strip or changing a bus route must mark the project dirty.
    signature << "|arrangeOrder=";
    for(int row=0;row<getTotalArrangeTrackCount();++row)
        signature << getLogicalTrackAtDisplayRow(row) << ",";
    juce::XmlElement folderSignature("Signature");
    trackFolders.write(folderSignature);
    signature << "|trackFolders=" << juce::String::toHexString((juce::int64)folderSignature.toString().hashCode64());
    signature << "|mixerOrder=" << mixerStripOrder.joinIntoString(",");
    signature << "|mixerBusCount=" << audioEngine.getMixerBusCount();
    signature << "|masterLabel=" << mixerMasterName
              << ",masterColour=" << mixerMasterColourId;
    for(int bus=0;bus<audioEngine.getMixerBusCount();++bus)
        signature << "|bus" << bus << "="
                  << mixerBusNames[(size_t)bus] << ","
                  << mixerBusColourIds[(size_t)bus] << ","
                  << audioEngine.getMixerBusGain(bus) << ","
                  << audioEngine.getMixerBusPan(bus) << ","
                  << (int)audioEngine.isMixerBusMuted(bus) << ","
                  << (int)audioEngine.isMixerBusSolo(bus);
    for(int i=0;i<getAudioTrackCount();++i)
        signature << "|Aroute" << i << "=" << audioEngine.getTrackMixerBus(i);
    for(int i=0;i<getInstrumentTrackCount();++i)
    {
        signature << "|Iroute" << i << "=" << audioEngine.getInstrumentMixerBus(i)
                  << "|Iinput" << i << "=" << audioEngine.getInstrumentMidiInput(i);
        if(auto sampler=audioEngine.getDrumSamplerForTrack(i))
            signature << "|Drum" << i << "=" << sampler->createKitXml()->toString().hashCode64();
    }
    if(audioEngine.getDrumSamplerTrack()<0)
        if(auto sampler=audioEngine.getDrumSampler())
            signature << "|DrumUnassigned=" << sampler->createKitXml()->toString().hashCode64();
    signature << "|arrangement=" << getLibertyMultiMidiStateSignature(*this);
    return signature;
}

void MainComponent::initializeProjectTracking()
{
    savedProjectStateSignature = getProjectStateSignature();
}

void MainComponent::markProjectClean()
{
    savedProjectStateSignature = getProjectStateSignature();
}

bool MainComponent::hasUnsavedChanges() const
{
    return getProjectStateSignature() != savedProjectStateSignature;
}

void MainComponent::confirmBeforeProjectAction(std::function<void()> action)
{
    if (!hasUnsavedChanges())
    {
        action();
        return;
    }

    pendingProjectAction = std::move(action);

    juce::AlertWindow::showYesNoCancelBox(
        juce::MessageBoxIconType::WarningIcon,
        "Liberty - Unsaved Changes",
        "The current project has unsaved changes.",
        "SAVE",
        "DON'T SAVE",
        "CANCEL",
        this,
        juce::ModalCallbackFunction::create([this](int result)
        {
            if (result == 0)
            {
                pendingProjectAction = {};
                return;
            }

            if (result == 2)
            {
                auto next = std::move(pendingProjectAction);
                pendingProjectAction = {};
                if (next)
                    next();
                return;
            }

            if (currentProjectFile.existsAsFile())
            {
                if (saveProjectToFile(currentProjectFile))
                {
                    auto next = std::move(pendingProjectAction);
                    pendingProjectAction = {};
                    if (next)
                        next();
                }
            }
            else
            {
                saveProjectAs();
            }
        }));
}

void MainComponent::requestClose(std::function<void(bool)> completion)
{
    if (!hasUnsavedChanges())
    {
        completion(true);
        return;
    }

    juce::AlertWindow::showYesNoCancelBox(
        juce::MessageBoxIconType::WarningIcon,
        "Liberty - Unsaved Changes",
        "The current project has unsaved changes.",
        "SAVE",
        "DON'T SAVE",
        "CANCEL",
        this,
        juce::ModalCallbackFunction::create([this, completion = std::move(completion)](int result) mutable
        {
            if (result == 0)
                return;

            if (result == 2)
            {
                completion(true);
                return;
            }

            if (currentProjectFile.existsAsFile())
            {
                if (saveProjectToFile(currentProjectFile))
                    completion(true);
            }
            else
            {
                pendingProjectAction = [completion = std::move(completion)]() mutable
                {
                    completion(true);
                };
                saveProjectAs();
            }
        }));
}

void MainComponent::showProjectMenu()
{
    juce::PopupMenu menu;
    menu.addItem(menuNew, "New Project");
    menu.addItem(menuOpen, "Open Project...");
    menu.addSeparator();
    menu.addItem(menuSave, "Save Project");
    menu.addItem(menuSaveAs, "Save Project As...");

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(projectButton.get()),
                       [this](int result)
                       {
                           switch (result)
                           {
                               case menuNew: newProject(); break;
                               case menuOpen: openProject(); break;
                               case menuSave: saveProject(); break;
                               case menuSaveAs: saveProjectAs(); break;
                               default: break;
                           }
                       });
}

bool MainComponent::resetProjectState()
{
    if(!folderLiveReload)folderLiveHistory.clear();
    closeFloatingDrumSamplerWindow();drumSamplerDockSelected=false;
    if (!audioEngine.resetInstrumentPlayback(1))
        return false;
    ++musesDestinationRevision;

    audioEngine.setDrumSamplerTrack(-1);
    auto defaultDrums=std::make_shared<LibertyDrumSampler>();
    defaultDrums->prepare(audioEngine.getSampleRate()>0.?audioEngine.getSampleRate():44100.);
    defaultDrums->loadFactoryKit(0);defaultDrums->loadStarterPattern();
    audioEngine.setDrumSampler(std::move(defaultDrums));
    clearLibertyPerformSession(this);
    prepareLibertyAudioRecordingForProjectReset(this);
    resetLibertyMultiMidiProject(*this);
    audioEngine.setPlaying(false);
    audioEngine.resetTransport();
    audioEngine.setProjectExtraLengthSeconds(0.0);
    isPlaying = false;
    playheadSeconds = 0.0;
    tempoBpm = 120.0;
    timeSignatureNumerator = 4;
    timeSignatureDenominator = 4;
    selectedTrack = 0;
    midiClipStartSeconds = 0.0;
    midiClipLengthSeconds = 2.0;
    midiClipLengthUserDefined = false;
    audioEngine.setMasterGain(1.0f);
    audioEngine.resetMixerBuses();
    mixerBusNames.fill({});
    mixerBusColourIds.fill(0);
    mixerMasterName="MASTER";
    mixerMasterColourId=0;
    audioEngine.setMidiTrackMuted(false);
    audioEngine.setMidiTrackSolo(false);
    audioEngine.setInstrumentTrackMuted(false);
    audioEngine.setInstrumentTrackSolo(false);
    LibertyPluginHost::instance().clearProjectPlugins();
    LibertyOneKnobManager::instance().clearAllEffects();
    midiEngine.clear();
    resetLibertyTrackColours();
    resetLibertyTrackNames();
    selectedExtraAudioClipTrack = -1;
    selectedExtraAudioClipId.clear();
    // Do not leak audio dock marker positions into a new project.
    importAudioDockClipBounds(juce::ValueTree("AudioDockClipBounds"));

    for (int i = 0; i < audioEngine.getAudioTrackCount(); ++i)
        clearLibertyAudioClipResizeSource(audioEngine, i);

    while (audioEngine.getAudioTrackCount() > AudioEngine::initialAudioTracks)
        audioEngine.removeAudioTrack(audioEngine.getAudioTrackCount() - 1);
    dynamicMidiTrackCount = 1;
    dynamicInstrumentTrackCount = 1;
    // A new project cannot keep a Step audition or notes from the old one.
    stopPolyGridPreview();
    polyGridEditors.clear();
    polyGesture = {};
    polyGridSelectedLane = -1;
    polyGridSelectedEvent = 0;
    midiStepSequencers.clear();
    midiStepSequencers.resize(1);
    instrumentStepSequencers.clear();
    instrumentStepSequencers.resize(1);
    stepSequencerPage = 0;
    stepSequencerSelectedStep = 0;
    trackScrollRows = 0;
    arrangeTrackOrder.clear();
    trackFolders.clear();
    selectedTrackFolder.clear();draggingTrackFolder.clear();dropTrackFolder.clear();
    mixerStripOrder.clear();
    waveformMin.resize((size_t)AudioEngine::initialAudioTracks);
    waveformMax.resize((size_t)AudioEngine::initialAudioTracks);
    trackSourceFiles.resize((size_t)AudioEngine::initialAudioTracks);
    pendingAudioFileNames.resize((size_t)AudioEngine::initialAudioTracks);
    pendingAudioLengths.resize((size_t)AudioEngine::initialAudioTracks);
    pendingAudioStartSeconds.resize((size_t)AudioEngine::initialAudioTracks);
    pendingAudioWarpStates.resize((size_t)AudioEngine::initialAudioTracks);

    for (int i = 0; i < AudioEngine::initialAudioTracks; ++i)
    {
        audioEngine.clearAudioTrack(i);
        // New projects must not inherit INPUT, GATE, COMP or EQ from the previous session.
        audioEngine.setChannelProcessingSettings(i, AudioEngine::ChannelProcessingSettings{});
        audioEngine.clearChannelABState(i);
        audioEngine.setTrackGain(i, 1.0f);
        audioEngine.setTrackPan(i, 0.0f);
        audioEngine.setTrackMuted(i, false);
        audioEngine.setTrackSolo(i, false);
        trackSourceFiles[(size_t)i] = juce::File{};
        pendingAudioFileNames[(size_t)i].clear();
        pendingAudioLengths[(size_t)i] = 0.0;
        pendingAudioStartSeconds[(size_t)i] = 0.0;
        pendingAudioWarpStates[(size_t)i] = {};
        waveformMin[(size_t)i].clear();
        waveformMax[(size_t)i].clear();
    }

    tempoControls.refresh();
    refreshLibertyMixConsole(this);
    repaint();
    return true;
}

bool MainComponent::configureStartupTracks(int audioCount, int instrumentCount)
{
    // Called once from the welcome screen, before the user edits the project.
    audioCount = juce::jlimit(0, 8, audioCount);
    instrumentCount = juce::jlimit(0, 8, instrumentCount);
    audioEngine.setPlaying(false);
    audioEngine.resetMixerBuses();
    mixerBusNames.fill({});
    mixerBusColourIds.fill(0);
    mixerMasterName="MASTER";
    mixerMasterColourId=0;
    if (!audioEngine.resetInstrumentPlayback(instrumentCount)) return false;
    while (audioEngine.getAudioTrackCount() > audioCount)
        if (!audioEngine.removeAudioTrack(audioEngine.getAudioTrackCount() - 1)) return false;
    while (audioEngine.getAudioTrackCount() < audioCount)
        if (addAudioTrack() < 0) return false;
    dynamicMidiTrackCount = 0;
    additionalMidiEngines.clear();
    additionalMidiClipStartSeconds.clear();
    additionalMidiClipLengthSeconds.clear();
    additionalMidiClipLengthUserDefined.clear();
    midiStepSequencers.clear();
    midiEngine.clear();
    dynamicInstrumentTrackCount = instrumentCount;
    instrumentStepSequencers.clear();
    instrumentStepSequencers.resize((size_t) instrumentCount);
    trackScrollRows = 0;
    arrangeTrackOrder.clear();
    trackFolders.clear();
    selectedTrackFolder.clear();draggingTrackFolder.clear();dropTrackFolder.clear();
    mixerStripOrder.clear();
    selectedTrack = audioCount > 0 ? 0 : (instrumentCount > 0 ? audioCount : -1);
    dockStepSequencerMode = false;
    currentProjectFile = juce::File{};
    refreshLibertyMixConsole(this);
    refreshLibertyTrackHeaderMixLayout(this);
    tempoControls.refresh();
    markProjectClean();
    repaint();
    return true;
}

void MainComponent::newProject()
{
    confirmBeforeProjectAction([this]
    {
        if (!resetProjectState())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                   "Liberty - New Project",
                                                   "Liberty could not reset the instrument engine because memory is unavailable.",
                                                   "OK");
            return;
        }
        currentProjectFile = juce::File{};
        markProjectClean();
    });
}

void MainComponent::openRecentProject(const juce::File& file, std::function<void()> onOpened)
{
    if (!file.existsAsFile() || !file.hasFileExtension("bsmproj"))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
            "Liberty", juce::String::fromUTF8("Ce projet récent est introuvable."), "OK");
        return;
    }
    confirmBeforeProjectAction([this, file, onOpened = std::move(onOpened)]
    {
        if (loadProjectFromFile(file) && onOpened) onOpened();
    });
}

void MainComponent::openProject()
{
    projectFileChooser = std::make_unique<juce::FileChooser>(
        "Open Liberty Project", juce::File{}, "*.bsmproj");

    projectFileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& chooser)
        {
            const auto file = chooser.getResult();
            if (!file.existsAsFile()) return;

            confirmBeforeProjectAction([this, file]
            {
                loadProjectFromFile(file);
            });
        });
}

void MainComponent::saveProject()
{
    if (currentProjectFile.existsAsFile())
    {
        saveProjectToFile(currentProjectFile);
        return;
    }

    saveProjectAs();
}

void MainComponent::saveProjectAs()
{
    projectFileChooser = std::make_unique<juce::FileChooser>(
        "Save Liberty Project", currentProjectFile, "*.bsmproj");

    projectFileChooser->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& chooser)
        {
            auto file = chooser.getResult();
            if (file == juce::File{})
            {
                pendingProjectAction = {};
                return;
            }
            if (file.getFileExtension().isEmpty())
                file = file.withFileExtension("bsmproj");
            if (saveProjectToFile(file))
            {
                currentProjectFile = file;
                markProjectClean();

                auto next = std::move(pendingProjectAction);
                pendingProjectAction = {};
                if (next)
                    next();
            }
        });
}

void MainComponent::exportDuplicatedTrackFolder(const juce::String& id)
{
    if(!trackFolders.find(id)||trackFolders.isLocked(id))return;
    if(isAudioPlaying()||isLibertyAudioRecordingActive(this))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
            juce::String::fromUTF8("Arrêtez la lecture et l'enregistrement avant la duplication."));
        return;
    }
    const auto originalSignature=getProjectStateSignature();
    juce::Component::SafePointer<MainComponent> safe(this);
    projectFileChooser=std::make_unique<juce::FileChooser>(
        juce::String::fromUTF8("Choisir le dossier de destination"),currentProjectFile.getParentDirectory());
    projectFileChooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectDirectories,
        [safe,id,originalSignature](const juce::FileChooser& chooser)
        {
            if(!safe)return;
            const auto parent=chooser.getResult();if(!parent.isDirectory())return;
            if(safe->isAudioPlaying()||isLibertyAudioRecordingActive(safe.getComponent())||
               safe->getProjectStateSignature()!=originalSignature)
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
                    juce::String::fromUTF8("Le projet a changé. Relancez la duplication."));
                return;
            }
            const auto directory=parent.getChildFile("Liberty-Duplication-"+juce::Uuid().toString());
            if(directory.exists()||!directory.createDirectory().wasOk())return;
            const auto checkpoint=directory.getChildFile("Original.bsmproj");
            const auto result=directory.getChildFile("Duplication.bsmproj");
            bool ok=false;
            try
            {
                if(safe->saveProjectToFile(checkpoint,true))
                    if(auto xml=juce::parseXML(checkpoint))
                        ok=LibertyTrackFolders::publishStagedProject(*xml,id,result);
            }
            catch(...){ok=false;}
            if(!ok)
            {
                // This directory was created for this transaction only.
                directory.deleteRecursively();
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
                    juce::String::fromUTF8("Duplication non réalisée. Vérifiez les médias, les groupes et les limites de pistes. Le projet actif est conservé."));
                return;
            }
            rememberRecentLibertyProject(result);
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon,"Liberty",
                juce::String::fromUTF8("Projet dupliqué enregistré. Ouvrez Duplication.bsmproj pour vérifier le résultat. Le projet actif reste ouvert.\n\n")+result.getFullPathName());
        });
}

bool MainComponent::canDuplicateTrackFolderNative(const juce::String& id) const
{
    if(folderLiveReload||isAudioPlaying()||audioEngine.getMidiCaptureTrack()>=0||
       isLibertyAudioRecordingActive(const_cast<MainComponent*>(this))||
       isLibertyPerformVisible(const_cast<MainComponent*>(this))||
       libertyNativeDuplicationPerformConflict(*this)||floatingStepSequencerTrack>=0)return false;
    // Cheap menu eligibility. The complete plan and group validation happen
    // once on invocation, rather than allocating UUIDs during menu painting.
    const auto members=trackFolders.membersRecursive(id);
    return !trackFolders.isLocked(id)&&!members.empty()&&
        std::all_of(members.begin(),members.end(),[&](const auto& key){return key.kind==0&&key.valid(getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());});
}

void MainComponent::duplicateTrackFolderNative(const juce::String& id)
{
    auto warn=[](const juce::String& reason)
    {juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",reason);};
    if(!canDuplicateTrackFolderNative(id))return;
    LibertyTrackFolders::DuplicationPlan plan;
    std::vector<int> sources;
    const int a=getAudioTrackCount(),m=getMidiTrackCount(),i=getInstrumentTrackCount();
    auto& host=LibertyPluginHost::instance();auto& one=LibertyOneKnobManager::instance();
    struct InsertCopy {int destination,slot;juce::PluginDescription description;juce::MemoryBlock state;};
    std::vector<InsertCopy> inserts;
    std::vector<std::pair<int,int>> stagedPlugins,stagedOneKnob;
    bool committed=false;
    auto rollback=[&]()
    {
        for(auto slot:stagedPlugins)host.unloadEffectForTrackSlot(slot.first,slot.second);
        for(auto slot:stagedOneKnob)one.clearEffect(slot.first*8+slot.second);
    };
    try
    {
        if(!trackFolders.planDuplication(id,a,m,i,plan)||!LibertyTrackFolders::Model::nativeAudioSources(plan,sources))
        {warn(juce::String::fromUTF8("Dossier non compatible avec la duplication audio native."));return;}
        if(libertyNativeFolderSourcesHaveGroups(*this,sources))
        {warn(juce::String::fromUTF8("Ce dossier contient des groupes de clips. Utilisez l'export du projet pour préserver leurs liens."));return;}
        auto folders=trackFolders;
        if(!folders.applyStagedDuplication(plan))return;
        const int newA=plan.after[0],total=newA+m+i,delta=newA-a;
        std::vector<int> colours((size_t)total),heights((size_t)total,0),order;
        std::vector<juce::String> names((size_t)total);
        std::map<int,juce::String> customNames;
        auto remap=[&](int logical){return logical<0||logical<a?logical:logical+delta;};
        auto copyMeta=[&](int from,int to)
        {
            colours[(size_t)to]=getLibertyTrackColourId(from);
            names[(size_t)to]=getLibertyTrackName(from);
            if((size_t)from<individualTrackHeights.size())heights[(size_t)to]=individualTrackHeights[(size_t)from];
            if(auto it=customTrackNames.find(from);it!=customTrackNames.end())customNames[to]=it->second;
        };
        order.reserve((size_t)total);
        for(int logical=0;logical<a+m+i;++logical)copyMeta(logical,remap(logical));
        for(int row=0;row<a+m+i;++row)order.push_back(remap(getLogicalTrackAtDisplayRow(row)));
        for(size_t n=0;n<sources.size();++n){copyMeta(sources[n],a+(int)n);order.push_back(a+(int)n);}
        auto mins=waveformMin,maxs=waveformMax;auto files=trackSourceFiles;
        auto pendingNames=pendingAudioFileNames;auto lengths=pendingAudioLengths,starts=pendingAudioStartSeconds;
        auto warps=pendingAudioWarpStates;
        mins.resize((size_t)newA);maxs.resize((size_t)newA);files.resize((size_t)newA);
        pendingNames.resize((size_t)newA);lengths.resize((size_t)newA);starts.resize((size_t)newA);warps.resize((size_t)newA);
        for(size_t n=0;n<sources.size();++n)
        {
            const auto src=(size_t)sources[n],dst=(size_t)a+n;
            if(!audioEngine.hasAudioFile((int)src)&&files[src]!=juce::File{})
            {warn(juce::String::fromUTF8("Un média audio est manquant. Rechargez-le avant de dupliquer."));return;}
            mins[dst]=mins[src];maxs[dst]=maxs[src];files[dst]=files[src];
            pendingNames[dst]=pendingNames[src];lengths[dst]=lengths[src];starts[dst]=starts[src];warps[dst]=warps[src];
            for(int slot=0;slot<LibertyPluginHost::effectSlotsPerTrack;++slot)
            {
                // Refuse stale destination slots, rather than overwrite them.
                if(host.hasEffectForTrackSlot((int)dst,slot)||one.hasEffect((int)dst*8+slot))
                {warn(juce::String::fromUTF8("Un emplacement d'effet de destination est déjà occupé."));return;}
                juce::PluginDescription description;
                if(host.getEffectDescriptionForTrackSlot((int)src,slot,description))
                {
                    InsertCopy entry{(int)dst,slot,description,{}};
                    if(!host.getEffectStateForTrackSlot((int)src,slot,entry.state)||entry.state.getSize()==0||
                       entry.state.getSize()>64u*1024u*1024u)
                    {warn(juce::String::fromUTF8("Impossible de capturer l'état d'un effet. Aucune piste créée."));return;}
                    inserts.push_back(std::move(entry));
                }
            }
        }
        // Instantiate only append-only destinations; no source processor is
        // unloaded or reset. Verification precedes publication of audio lanes.
        stagedPlugins.reserve(inserts.size());stagedOneKnob.reserve(sources.size()*8);
        for(const auto& entry:inserts)
        {
            stagedPlugins.emplace_back(entry.destination,entry.slot);
            juce::String error;juce::MemoryBlock actual;
            if(!host.loadEffectForTrackSlot(entry.destination,entry.slot,entry.description,error,&entry.state)||
               !host.getEffectStateForTrackSlot(entry.destination,entry.slot,actual)||actual!=entry.state)
            {rollback();warn(juce::String::fromUTF8("Échec de la duplication ou de la vérification d'un effet : ")+entry.description.name);return;}
        }
        for(size_t n=0;n<sources.size();++n)for(int slot=0;slot<8;++slot)
        {
            const int src=sources[n]*8+slot,dst=(a+(int)n)*8+slot;
            if(one.hasEffect(src))
            {
                stagedOneKnob.emplace_back(a+(int)n,slot);
                one.setEffect(dst,one.getEffect(src));one.setAmount(dst,one.getAmount(src));
                if(!one.hasEffect(dst)||one.getEffect(dst)!=one.getEffect(src)||one.getAmount(dst)!=one.getAmount(src))
                {rollback();warn(juce::String::fromUTF8("Échec de la duplication d'un effet natif."));return;}
            }
        }
        std::vector<int> destinations;
        if(!audioEngine.duplicateAudioTracksNative(sources,destinations))
        {rollback();warn(juce::String::fromUTF8("Duplication audio annulée. Les pistes originales sont conservées."));return;}
        committed=true;
        // All containers have been allocated before the engine append.
        waveformMin.swap(mins);waveformMax.swap(maxs);trackSourceFiles.swap(files);
        pendingAudioFileNames.swap(pendingNames);pendingAudioLengths.swap(lengths);
        pendingAudioStartSeconds.swap(starts);pendingAudioWarpStates.swap(warps);
        individualTrackHeights.swap(heights);customTrackNames.swap(customNames);arrangeTrackOrder.swap(order);
        publishLibertyNativeTrackMetadata(colours,names);
        trackFolders=std::move(folders);folderLiveHistory.clear();
        selectedTrackFolder=plan.copy;selectedTrack=a;selectedExtraAudioClipTrack=-1;selectedExtraAudioClipId.clear();
        refreshLibertyMixConsole(this);refreshTrackFolderLayout();resized();
    }
    catch(...)
    {
        if(!committed){rollback();warn(juce::String::fromUTF8("Duplication annulée avant publication."));}
        else warn(juce::String::fromUTF8("Pistes créées. Vérifiez l'affichage et enregistrez le projet sous un nouveau nom."));
    }
}

bool MainComponent::canDuplicateMidiFolderNative(const juce::String& id) const
{
    if(folderLiveReload||isAudioPlaying()||audioEngine.getMidiCaptureTrack()>=0||
       isLibertyAudioRecordingActive(const_cast<MainComponent*>(this))||
       isLibertyPerformVisible(const_cast<MainComponent*>(this))||
       libertyNativeDuplicationPerformConflict(*this)||floatingStepSequencerTrack>=0)return false;
    const auto members=trackFolders.membersRecursive(id);
    return !trackFolders.isLocked(id)&&!members.empty()&&std::all_of(members.begin(),members.end(),[&](const auto& key){
        return key.valid(getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());});
}

void MainComponent::duplicateMidiFolderNative(const juce::String& id)
{
    if(!canDuplicateMidiFolderNative(id))return;
    auto warn=[](const juce::String& reason)
    {juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",reason);};
    auto& host=LibertyPluginHost::instance();auto& one=LibertyOneKnobManager::instance();
    struct Insert {int lane,slot;juce::PluginDescription description;juce::MemoryBlock state;bool audio=false;};
    std::vector<Insert> inserts;
    std::vector<std::pair<int,int>> created,createdAudio,createdOne;
    bool committed=false;
    // Private, immutable recovery pair for native drum duplication.
    // Keep recovery files after publication even if the second export fails.
    struct RecoveryPair
    {
        juce::File directory,before,after;
        bool published=false;
        ~RecoveryPair(){if(!published&&directory.isDirectory())directory.deleteRecursively();}
    } recovery;
    juce::String beforeSignature;
    auto rollback=[&]()
    {
        for(auto x:created)if(x.second<0)host.unloadInstrumentForTrack(x.first);else host.unloadEffectForInstrumentTrackSlot(x.first,x.second);
        for(auto x:createdAudio)host.unloadEffectForTrackSlot(x.first,x.second);
        for(auto x:createdOne)one.clearEffect(x.first);
    };
    try
    {
        const int a=getAudioTrackCount(),m=getMidiTrackCount(),i=getInstrumentTrackCount();
        LibertyTrackFolders::DuplicationPlan p;
        if(!trackFolders.planDuplication(id,a,m,i,p))return;
        const int newA=p.after[0],newM=p.after[1],newI=p.after[2],total=newA+newM+newI;
        std::vector<int> audioSources((size_t)(newA-a),-1),midiSources((size_t)(newM-m),-1),instrumentSources((size_t)(newI-i),-1);
        for(const auto& entry:p.tracks)
        {
            if(entry.first.first==0)audioSources.at((size_t)(entry.second.lane-a))=entry.first.second;
            else if(entry.first.first==1)midiSources.at((size_t)(entry.second.lane-m))=entry.first.second;
            else if(entry.first.first==2)instrumentSources.at((size_t)(entry.second.lane-i))=entry.first.second;
            else return;
        }
        std::map<juce::String,juce::String> audioIds;
        auto mins=waveformMin,maxs=waveformMax;auto files=trackSourceFiles;
        auto pendingNames=pendingAudioFileNames;auto pendingLengths=pendingAudioLengths,pendingStarts=pendingAudioStartSeconds;
        auto warps=pendingAudioWarpStates;
        mins.resize((size_t)newA);maxs.resize((size_t)newA);files.resize((size_t)newA);
        pendingNames.resize((size_t)newA);pendingLengths.resize((size_t)newA);pendingStarts.resize((size_t)newA);warps.resize((size_t)newA);
        for(size_t n=0;n<audioSources.size();++n)
        {
            const int src=audioSources[n],dst=a+(int)n;
            if(src<0||src>=a)return;
            if(!audioEngine.hasAudioFile(src)&&files[(size_t)src]!=juce::File{})
            {warn(juce::String::fromUTF8("Média audio manquant."));return;}
            mins[(size_t)dst]=mins[(size_t)src];maxs[(size_t)dst]=maxs[(size_t)src];files[(size_t)dst]=files[(size_t)src];
            pendingNames[(size_t)dst]=pendingNames[(size_t)src];pendingLengths[(size_t)dst]=pendingLengths[(size_t)src];
            pendingStarts[(size_t)dst]=pendingStarts[(size_t)src];warps[(size_t)dst]=warps[(size_t)src];
            for(const auto& clip:audioEngine.getArrangementAudioClips(src))
                if(clip.id.isEmpty()||!clip.sourceBuffer||!audioIds.emplace(clip.id,juce::Uuid().toString()).second)return;
            for(int slot=0;slot<LibertyPluginHost::effectSlotsPerTrack;++slot)
            {
                if(host.hasEffectForTrackSlot(dst,slot)||one.hasEffect(dst*8+slot))return;
                juce::PluginDescription d;
                if(host.getEffectDescriptionForTrackSlot(src,slot,d))
                {
                    Insert item{dst,slot,d,{},true};
                    if(!host.getEffectStateForTrackSlot(src,slot,item.state)||item.state.getSize()==0||
                       item.state.getSize()>64u*1024u*1024u)return;
                    inserts.push_back(std::move(item));
                }
            }
        }
        std::map<int,int> clipIds;std::function<void()> publishClips;
        if(!prepareLibertyNativeMidiFolder(*this,p,clipIds,audioIds,publishClips))
        {warn(juce::String::fromUTF8("Duplication annulée : groupe traversant le dossier, édition en cours ou contrôleurs MIDI actifs non attribués à un clip."));return;}
        auto folders=trackFolders;if(!folders.applyStagedDuplication(p))return;
        auto midiBanks=midiStepSequencers;auto instrumentBanks=instrumentStepSequencers;
        midiBanks.resize((size_t)newM);instrumentBanks.resize((size_t)newI);
        std::vector<std::unique_ptr<MidiEngine>> engines;
        std::vector<double> starts,lengths;std::vector<bool> defined;
        engines.reserve(midiSources.size());starts.reserve(midiSources.size());lengths.reserve(midiSources.size());defined.reserve(midiSources.size());
        for(size_t n=0;n<midiSources.size();++n)
        {
            const int lane=midiSources[n];if(lane<0||lane>=(int)midiStepSequencers.size())return;
            midiBanks[(size_t)m+n]=midiStepSequencers[(size_t)lane];
            auto copy=std::make_unique<MidiEngine>();
            // Lane zero is the shared Piano Roll editor, not persistent per-lane storage.
            if(lane>0)
            {
                const auto* source=getMidiEngine(lane);if(!source||!copy->replaceNotes(source->getNotesCopy()))return;
                for(const auto& cc:source->getControllerEventsCopy())
                    if(!copy->setControllerEvent(cc.tick,cc.controller,cc.value,cc.channel))return;
                copy->clearUndoHistory();
            }
            engines.push_back(std::move(copy));starts.push_back(lane>0?getMidiClipStartSeconds(lane):0.);
            lengths.push_back(lane>0?getMidiClipLengthSeconds(lane):2.);
            defined.push_back(lane>0&&(size_t)(lane-1)<additionalMidiClipLengthUserDefined.size()&&additionalMidiClipLengthUserDefined[(size_t)(lane-1)]);
        }
        for(size_t n=0;n<instrumentSources.size();++n)
        {
            const int src=instrumentSources[n],dst=i+(int)n;
            if(src<0||src>=(int)instrumentStepSequencers.size())return;
            instrumentBanks[(size_t)dst]=instrumentStepSequencers[(size_t)src];
            for(auto& clip:instrumentBanks[(size_t)dst].timelineClips)clip.namingId=juce::Uuid().toString();
            if(host.hasInstrumentForTrack(dst))return;
            juce::PluginDescription d;
            if(host.getInstrumentDescriptionForTrack(src,d))
            {
                Insert item{dst,-1,d,{}};
                if(!host.getInstrumentStateForTrack(src,item.state)||item.state.getSize()==0||item.state.getSize()>64u*1024u*1024u)return;
                inserts.push_back(std::move(item));
            }
            for(int slot=0;slot<LibertyPluginHost::effectSlotsPerTrack;++slot)
            {
                if(host.hasEffectForInstrumentTrackSlot(dst,slot)||one.hasEffect(100000+dst*8+slot))return;
                if(host.getEffectDescriptionForInstrumentTrackSlot(src,slot,d))
                {
                    Insert item{dst,slot,d,{}};
                    if(!host.getEffectStateForInstrumentTrackSlot(src,slot,item.state)||item.state.getSize()==0||item.state.getSize()>64u*1024u*1024u)return;
                    inserts.push_back(std::move(item));
                }
            }
        }
        std::vector<int> colours((size_t)total),heights((size_t)total),order;
        std::vector<juce::String> names((size_t)total);std::map<int,juce::String> customNames;
        auto remap=[&](int logical){return logical<a?logical:logical<a+m?logical+newA-a:logical+newA-a+newM-m;};
        auto metadata=[&](int src,int dst)
        {
            colours[(size_t)dst]=getLibertyTrackColourId(src);names[(size_t)dst]=getLibertyTrackName(src);
            if((size_t)src<individualTrackHeights.size())heights[(size_t)dst]=individualTrackHeights[(size_t)src];
            if(auto it=customTrackNames.find(src);it!=customTrackNames.end())customNames[dst]=it->second;
        };
        order.reserve((size_t)total);
        for(int logical=0;logical<a+m+i;++logical)metadata(logical,remap(logical));
        for(int row=0;row<a+m+i;++row)order.push_back(remap(getLogicalTrackAtDisplayRow(row)));
        for(size_t n=0;n<audioSources.size();++n){metadata(audioSources[n],a+(int)n);order.push_back(a+(int)n);}
        for(size_t n=0;n<midiSources.size();++n){metadata(a+midiSources[n],newA+m+(int)n);order.push_back(newA+m+(int)n);}
        for(size_t n=0;n<instrumentSources.size();++n){metadata(a+m+instrumentSources[n],newA+newM+i+(int)n);order.push_back(newA+newM+i+(int)n);}
        if(additionalMidiEngines.size()<(size_t)(m-1)||additionalMidiClipStartSeconds.size()<(size_t)(m-1)||
           additionalMidiClipLengthSeconds.size()<(size_t)(m-1)||additionalMidiClipLengthUserDefined.size()<(size_t)(m-1))return;
        additionalMidiEngines.reserve((size_t)(newM-1));additionalMidiClipStartSeconds.reserve((size_t)(newM-1));
        additionalMidiClipLengthSeconds.reserve((size_t)(newM-1));additionalMidiClipLengthUserDefined.reserve((size_t)(newM-1));
        created.reserve(inserts.size());createdAudio.reserve(inserts.size());createdOne.reserve((audioSources.size()+instrumentSources.size())*8);
        if(audioEngine.getDrumSampler())
        {
            recovery.directory=juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                .getChildFile("Liberty").getChildFile("DuplicationRecovery").getChildFile(juce::Uuid().toString());
            if(recovery.directory.exists()||!recovery.directory.createDirectory().wasOk())
            {warn(juce::String::fromUTF8("Impossible de créer le point de restauration."));return;}
            recovery.before=recovery.directory.getChildFile("Original.bsmproj");
            recovery.after=recovery.directory.getChildFile("Duplication.bsmproj");
            beforeSignature=getProjectStateSignature();
            if(!saveProjectToFile(recovery.before,true)||getProjectStateSignature()!=beforeSignature)
            {warn(juce::String::fromUTF8("Duplication annulée : point de restauration initial non vérifié."));return;}
        }
        for(const auto& insert:inserts)
        {
            (insert.audio?createdAudio:created).emplace_back(insert.lane,insert.slot);juce::String error;juce::MemoryBlock actual;
            const bool loaded=insert.audio?host.loadEffectForTrackSlot(insert.lane,insert.slot,insert.description,error,&insert.state):
                insert.slot<0?host.loadInstrumentForTrack(insert.lane,insert.description,error,&insert.state):
                host.loadEffectForInstrumentTrackSlot(insert.lane,insert.slot,insert.description,error,&insert.state);
            const bool read=loaded&&(insert.audio?host.getEffectStateForTrackSlot(insert.lane,insert.slot,actual):
                insert.slot<0?host.getInstrumentStateForTrack(insert.lane,actual):host.getEffectStateForInstrumentTrackSlot(insert.lane,insert.slot,actual));
            if(!read||actual!=insert.state)
            {rollback();warn(juce::String::fromUTF8("Échec de la copie du plug-in : ")+insert.description.name);return;}
        }
        for(size_t n=0;n<audioSources.size();++n)for(int slot=0;slot<8;++slot)
        {
            const int src=audioSources[n]*8+slot,dst=(a+(int)n)*8+slot;
            if(one.hasEffect(src))
            {
                createdOne.emplace_back(dst,0);one.setEffect(dst,one.getEffect(src));one.setAmount(dst,one.getAmount(src));
                if(!one.hasEffect(dst)||one.getEffect(dst)!=one.getEffect(src)||one.getAmount(dst)!=one.getAmount(src)){rollback();return;}
            }
        }
        for(size_t n=0;n<instrumentSources.size();++n)for(int slot=0;slot<8;++slot)
        {
            const int src=100000+instrumentSources[n]*8+slot,dst=100000+(i+(int)n)*8+slot;
            if(one.hasEffect(src))
            {
                createdOne.emplace_back(dst,0);one.setEffect(dst,one.getEffect(src));one.setAmount(dst,one.getAmount(src));
                if(!one.hasEffect(dst)||one.getEffect(dst)!=one.getEffect(src)||one.getAmount(dst)!=one.getAmount(src)){rollback();return;}
            }
        }
        // Capture the original before any native graph publication. Destination
        // plugin slots must not be present during snapshot serialization:
        // the checkpoint is therefore prepared earlier, before staging inserts.
        std::vector<int> destinations;
        if(!audioEngine.duplicateTracksNative(a,i,audioSources,instrumentSources,audioIds,clipIds,destinations))
        {rollback();warn(juce::String::fromUTF8("Duplication audio / instruments annulée avant publication."));return;}
        committed=true;recovery.published=true;
        additionalMidiEngines.resize((size_t)(m-1));additionalMidiClipStartSeconds.resize((size_t)(m-1));
        additionalMidiClipLengthSeconds.resize((size_t)(m-1));additionalMidiClipLengthUserDefined.resize((size_t)(m-1));
        for(size_t n=0;n<engines.size();++n)
        {
            additionalMidiEngines.push_back(std::move(engines[n]));additionalMidiClipStartSeconds.push_back(starts[n]);
            additionalMidiClipLengthSeconds.push_back(lengths[n]);additionalMidiClipLengthUserDefined.push_back(defined[n]);
        }
        waveformMin.swap(mins);waveformMax.swap(maxs);trackSourceFiles.swap(files);
        pendingAudioFileNames.swap(pendingNames);pendingAudioLengths.swap(pendingLengths);
        pendingAudioStartSeconds.swap(pendingStarts);pendingAudioWarpStates.swap(warps);
        midiStepSequencers.swap(midiBanks);instrumentStepSequencers.swap(instrumentBanks);
        dynamicMidiTrackCount=newM;dynamicInstrumentTrackCount=newI;++musesDestinationRevision;
        individualTrackHeights.swap(heights);customTrackNames.swap(customNames);arrangeTrackOrder.swap(order);
        publishLibertyNativeTrackMetadata(colours,names);publishClips();
        trackFolders=std::move(folders);folderLiveHistory.clear();
        selectTrackFolder(p.copy);selectedExtraAudioClipTrack=-1;selectedExtraAudioClipId.clear();
        refreshTrackFolderLayout();resized();refreshLibertyMixConsole(this);
        if(recovery.before.existsAsFile())
        {
            // Do not expose Undo/Redo until the strict drum restore path is
            // qualified. Both checkpoints remain available for recovery.
            if(!saveProjectToFile(recovery.after,true))
                warn(juce::String::fromUTF8("Duplication effectuée. Point de restauration final incomplet. Sauvegarde initiale : ")+recovery.before.getFullPathName());
            else
                juce::Logger::writeToLog("Liberty native drum recovery pair: "+recovery.directory.getFullPathName());
        }
    }
    catch(...)
    {
        if(!committed){rollback();warn(juce::String::fromUTF8("Duplication du dossier annulée avant publication."));}
        else warn(juce::String::fromUTF8("Pistes créées. Vérifiez l'affichage avant d'enregistrer."));
    }
}

bool MainComponent::canStartFolderLiveReload() const
{
    // A saved original is required for the initial, deliberately restricted
    // reload path. Do not touch active audio media or capture.
    if(folderLiveReload||isAudioPlaying()||audioEngine.getMidiCaptureTrack()>=0||
       isLibertyAudioRecordingActive(const_cast<MainComponent*>(this))||
       isLibertyPerformVisible(const_cast<MainComponent*>(this))||
       audioEngine.getDrumSampler()||getAudioTrackCount()<AudioEngine::initialAudioTracks||
       getMidiTrackCount()<1||getInstrumentTrackCount()<1)return false;
    for(int lane=0;lane<getAudioTrackCount();++lane)
        if(audioEngine.hasAudioFile(lane)||!audioEngine.getArrangementAudioClips(lane).empty()||
           ((size_t)lane<trackSourceFiles.size()&&trackSourceFiles[(size_t)lane].getFullPathName().isNotEmpty()))return false;
    return true;
}

bool MainComponent::applyFolderLiveCheckpoint(const juce::File& target,const juce::File& fallback,
        const juce::File& project,const juce::String& savedSignature)
{
    if(!target.existsAsFile()||!fallback.existsAsFile())return false;
    juce::ScopedValueSetter<bool> reloading(folderLiveReload,true);
    bool ok=false;
    try {ok=loadProjectFromFile(target,true);}catch(...){ok=false;}
    if(ok)
    {
        currentProjectFile=project;savedProjectStateSignature=savedSignature;
        refreshTrackFolderLayout();return true;
    }
    bool recovered=false;
    try {recovered=loadProjectFromFile(fallback,true);}catch(...){recovered=false;}
    if(recovered){currentProjectFile=project;savedProjectStateSignature=savedSignature;}
    else
    {
        // Never let a partially restored session overwrite the real project.
        currentProjectFile=juce::File{};savedProjectStateSignature.clear();
    }
    juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
        (recovered?juce::String::fromUTF8("Duplication annulée. Le point de restauration a été rechargé."):
        juce::String::fromUTF8("Restauration incomplète. Le projet sur disque n'a pas été modifié. Ouvrez la sauvegarde de récupération :"))+
        "\n"+fallback.getFullPathName());
    return false;
}

void MainComponent::duplicateTrackFolderLive(const juce::String& id)
{
    if(!canStartFolderLiveReload()||!currentProjectFile.existsAsFile()||(hasUnsavedChanges()&&!folderLiveHistory.candidate(false,currentProjectFile,getProjectStateSignature())))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
            juce::String::fromUTF8("Enregistrez le projet et arrêtez la lecture avant la duplication. Les médias audio et le Drum Sampler ne sont pas encore pris en charge par ce mode."));
        return;
    }
    if(!trackFolders.find(id)||trackFolders.isLocked(id))return;
    const auto project=currentProjectFile;
    const auto saved=savedProjectStateSignature;
    const auto beforeSignature=getProjectStateSignature();
    const auto directory=juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Liberty").getChildFile("DuplicationRecovery").getChildFile(juce::Uuid().toString());
    if(directory.exists()||!directory.createDirectory().wasOk())return;
    const auto before=directory.getChildFile("Original.bsmproj"),after=directory.getChildFile("Duplication.bsmproj");
    bool prepared=false;
    try
    {
        if(saveProjectToFile(before,true))
            if(auto xml=juce::parseXML(before))
                if(LibertyTrackFolders::supportsLiveCheckpoint(*xml)&&
                   LibertyTrackFolders::publishStagedProject(*xml,id,after))
                    if(auto staged=juce::parseXML(after))prepared=LibertyTrackFolders::supportsLiveCheckpoint(*staged);
    }
    catch(...){prepared=false;}
    if(!prepared)
    {
        directory.deleteRecursively();
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
            juce::String::fromUTF8("Duplication non préparée : état de plug-in, groupe, média ou limite non compatible. Le projet actif est conservé."));
        return;
    }
    if(!applyFolderLiveCheckpoint(after,before,project,saved)){folderLiveHistory.clear();return;}
    try
    {
        if(!folderLiveHistory.append({before,after,project,beforeSignature,getProjectStateSignature()}))
            folderLiveHistory.clear();
    }
    catch(...){folderLiveHistory.clear();}
}

bool MainComponent::canRestoreTrackFolderDuplication(bool redo) const
{
    return canStartFolderLiveReload()&&
        folderLiveHistory.candidate(redo,currentProjectFile,getProjectStateSignature())!=nullptr;
}

void MainComponent::restoreTrackFolderDuplication(bool redo)
{
    if(!canRestoreTrackFolderDuplication(redo))return;
    const auto previous=getProjectStateSignature();
    const auto* entry=folderLiveHistory.candidate(redo,currentProjectFile,previous);
    if(!entry)return;
    const auto history=*entry;
    const auto saved=savedProjectStateSignature;
    const auto target=redo?history.after:history.before;
    const auto fallback=redo?history.before:history.after;
    if(!applyFolderLiveCheckpoint(target,fallback,history.project,saved))
    {folderLiveHistory.clear();return;}
    if(!folderLiveHistory.acknowledge(redo,history.project,previous,getProjectStateSignature()))
    {
        // A successful parser return alone is not proof of an exact restore.
        applyFolderLiveCheckpoint(fallback,target,history.project,saved);
        folderLiveHistory.clear();
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
            juce::String::fromUTF8("Historique annulé : état restauré différent du point de contrôle."));
    }
}

bool MainComponent::saveProjectToFile(const juce::File& file,bool snapshotOnly)
{
    if (file == juce::File{}) return false;

    std::vector<PreparedProjectMedia> preparedMedia;

    juce::XmlElement project("LibertyProject");
    project.setAttribute("version", 18);
    project.setAttribute("audioTrackCount", getAudioTrackCount());
    project.setAttribute("midiTrackCount", getMidiTrackCount());
    project.setAttribute("instrumentTrackCount", getInstrumentTrackCount());

    // Stable, backward-compatible bus routing embedded in the .bsmproj.
    auto* busRouting=project.createNewChildElement("MixerRouting");
    busRouting->setAttribute("busCount",audioEngine.getMixerBusCount());
    busRouting->setAttribute("masterName",mixerMasterName);
    busRouting->setAttribute("masterColourId",mixerMasterColourId);
    for(int bus=0;bus<audioEngine.getMixerBusCount();++bus)
    {
        auto* item=busRouting->createNewChildElement("Bus");
        item->setAttribute("index",bus);
        item->setAttribute("name",mixerBusNames[(size_t)bus]);
        item->setAttribute("colourId",mixerBusColourIds[(size_t)bus]);
        item->setAttribute("gain",(double)audioEngine.getMixerBusGain(bus));
        item->setAttribute("pan",(double)audioEngine.getMixerBusPan(bus));
        item->setAttribute("muted",audioEngine.isMixerBusMuted(bus));
        item->setAttribute("solo",audioEngine.isMixerBusSolo(bus));
    }
    for(int i=0;i<getAudioTrackCount();++i)
    {
        auto* item=busRouting->createNewChildElement("Source");
        item->setAttribute("kind","audio");
        item->setAttribute("index",i);
        item->setAttribute("bus",audioEngine.getTrackMixerBus(i));
    }
    for(int i=0;i<getInstrumentTrackCount();++i)
    {
        auto* item=busRouting->createNewChildElement("Source");
        item->setAttribute("kind","instrument");
        item->setAttribute("index",i);
        item->setAttribute("bus",audioEngine.getInstrumentMixerBus(i));
    }
    reconcileArrangeTrackOrder();
    auto* arrangeOrderXml=project.createNewChildElement("ArrangementTrackOrder");
    for(const int logical:arrangeTrackOrder)
        arrangeOrderXml->createNewChildElement("Track")->setAttribute("logical",logical);
    trackFolders.write(project);
    auto* mixerOrderXml=project.createNewChildElement("MixerStripOrder");
    for(const auto& key:mixerStripOrder)
    {
        auto* entry=mixerOrderXml->createNewChildElement("Strip");
        entry->setAttribute("key",key);
    }

    project.setAttribute("tempo", tempoBpm);
    project.setAttribute("timeSignatureNumerator", timeSignatureNumerator);
    project.setAttribute("timeSignatureDenominator", timeSignatureDenominator);
    project.setAttribute("selectedTrack", selectedTrack);
    project.setAttribute("playheadSeconds", playheadSeconds);
    project.setAttribute("masterGain", (double)audioEngine.getMasterGain());
    project.setAttribute("midiClipStartSeconds", midiClipStartSeconds);
    project.setAttribute("midiClipLengthSeconds", midiClipLengthSeconds);
    project.setAttribute("midiColourId", getLibertyTrackColourId(getAudioTrackCount()));
    project.setAttribute("instrumentColourId", getLibertyTrackColourId(getAudioTrackCount() + getMidiTrackCount()));
    project.setAttribute("midiTrackName", getLibertyTrackName(getAudioTrackCount()));
    project.setAttribute("instrumentTrackName", getLibertyTrackName(getAudioTrackCount() + getMidiTrackCount()));
    project.setAttribute("midiMuted", audioEngine.isMidiTrackMuted());
    project.setAttribute("midiSolo", audioEngine.isMidiTrackSolo());
    project.setAttribute("instrumentMuted", audioEngine.isInstrumentTrackMuted());
    project.setAttribute("instrumentSolo", audioEngine.isInstrumentTrackSolo());

    // Each save gets immutable, distinct kit assets; a failed save cannot
    // overwrite the kits referenced by the previous project file.
    if(auto primary=audioEngine.getDrumSampler())
    {
        const auto directory=file.getSiblingFile(file.getFileNameWithoutExtension()+"_Drums_"+juce::Uuid().toString());
        if(!directory.createDirectory().wasOk())return false;
        auto exportKit=[&](const std::shared_ptr<LibertyDrumSampler>& sampler,int lane,bool main)
        {
            const auto kitFile=directory.getChildFile(main?"Primary.xml":"Track_"+juce::String(lane+1)+".xml");
            if(!sampler->exportPortableKit(kitFile))return false;
            // A transaction checkpoint must reproduce the decoded kit, not
            // merely contain an XML manifest. Verify before publishing it.
            if(snapshotOnly)
            {
                LibertyDrumSampler verified;
                verified.prepare(audioEngine.getSampleRate()>0.?audioEngine.getSampleRate():44100.);
                if(!verified.importPortableKit(kitFile)||!sampler->hasEquivalentPortableState(verified))
                    return false;
            }
            auto* drum=project.createNewChildElement("DrumSampler");
            drum->setAttribute("kitFile",kitFile.getRelativePathFrom(file.getParentDirectory()));
            drum->setAttribute("instrumentTrack",lane);drum->setAttribute("primary",main);
            return true;
        };
        bool exported=exportKit(primary,audioEngine.getDrumSamplerTrack(),true);
        for(int lane=0;exported&&lane<getInstrumentTrackCount();++lane)
        {
            if(lane==audioEngine.getDrumSamplerTrack())continue;
            if(auto sampler=audioEngine.getDrumSamplerForTrack(lane))exported=exportKit(sampler,lane,false);
        }
        if(!exported)
        {
            directory.deleteRecursively();
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
                juce::String::fromUTF8("Impossible de sauvegarder tous les kits Drum Sampler. Le projet précédent est conservé."));
            return false;
        }
    }

    // Persist the currently loaded audio content's dock markers in the project.
    // Content revision counters are runtime-only and must not be persisted as IDs.
    auto* audioMarkers = project.createNewChildElement("AudioDockMarkers");
    const auto markerState = exportAudioDockClipBounds();
    for (int trackIndex = 0; trackIndex < getAudioTrackCount(); ++trackIndex)
    {
        if (!audioEngine.hasAudioFile(trackIndex))
            continue;
        const auto revision = juce::String(audioEngine.getAudioContentRevision(trackIndex));
        for (const auto& marker : markerState)
        {
            if ((int) marker.getProperty("track", -1) != trackIndex
                || marker.getProperty("revision").toString() != revision)
                continue;
            auto* entry = audioMarkers->createNewChildElement("Marker");
            entry->setAttribute("track", trackIndex);
            entry->setAttribute("start", (double) marker.getProperty("start"));
            entry->setAttribute("end", (double) marker.getProperty("end"));
            break;
        }
    }

    auto* midi = project.createNewChildElement("MIDI");
    midi->setAttribute("ticksPerQuarterNote", (int)MidiEngine::ticksPerQuarterNote);
    midi->setAttribute("track", 0);
    for (const auto& note : midiEngine.getNotesCopy())
    {
        auto* noteElement = midi->createNewChildElement("Note");
        noteElement->setAttribute("startTick", (double)note.startTick);
        noteElement->setAttribute("lengthTicks", (double)note.lengthTicks);
        noteElement->setAttribute("pitch", (int)note.pitch);
        noteElement->setAttribute("velocity", (int)note.velocity);
        noteElement->setAttribute("channel", (int)note.channel);
        noteElement->setAttribute("probability", (int)note.probability);
    }

    for (const auto& event : midiEngine.getControllerEventsCopy())
    {
        auto* element = midi->createNewChildElement("Controller");
        element->setAttribute("tick", (double)event.tick);
        element->setAttribute("controller", event.controller);
        element->setAttribute("value", event.value);
        element->setAttribute("channel", (int)event.channel);
    }

    for (int i = 0; i < getAudioTrackCount(); ++i)
    {
        auto* track = project.createNewChildElement("Track");
        track->setAttribute("index", i);
        if (audioEngine.hasAudioFile(i))
        {
            auto clipId = audioEngine.getAudioClipId(i);
            if (clipId.isEmpty())
            {
                if(snapshotOnly)return false; // do not create IDs in the live project
                clipId = juce::Uuid().toString();
                audioEngine.setAudioClipId(i, clipId);
            }
            track->setAttribute("clipId", clipId);
        }
        if(audioEngine.hasAudioFile(i)){
            const auto regions=audioEngine.getArrangementAudioClips(i);
            if(!regions.empty())AudioEngine::writeAudioClipProperties(*track->createNewChildElement("PrimaryClipProperties"),regions.front());
        }
        // Each independent region has portable media and complete properties.
        auto* clipsElement = track->createNewChildElement("AudioClips");
        for (const auto& clip : audioEngine.getAudioClips(i))
        {
            auto* element = clipsElement->createNewChildElement("Clip");
            AudioEngine::writeAudioClipProperties(*element,clip);
            juce::File clipMedia, clipTemp;
            if(clip.sourceBuffer != nullptr){
                if(!prepareTrackProjectMedia(file,i,clip.sourceBuffer.get(),clip.sourceSampleRate,
                    clipMedia,clipTemp,"Clip_"+juce::Uuid().toString())){
                    for(auto& media:preparedMedia)media.tempFile.deleteFile();
                    juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                        "Liberty",juce::String::fromUTF8("Impossible de sauvegarder le média du clip audio. Le projet précédent est conservé."));
                    return false;
                }
                preparedMedia.push_back({-1,clipMedia,clipTemp,{},false,false});
            }else if(clip.sourcePath.isNotEmpty()){
                for(auto& media:preparedMedia)media.tempFile.deleteFile();
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                    "Liberty",juce::String::fromUTF8("Un média de clip audio est indisponible. Rechargez-le avant de sauvegarder."));
                return false;
            }
            element->setAttribute("sourcePath",clipMedia==juce::File{}?juce::String{}:clipMedia.getRelativePathFrom(file.getParentDirectory()));

        }
        const auto audioSnapshot = audioEngine.getAudioTrackSnapshot(i);
        juce::File sourceFile = trackSourceFiles[(size_t)i];
        const bool expectsAudioMedia = audioSnapshot.loaded || sourceFile.getFullPathName().isNotEmpty();
        track->setAttribute("loaded", expectsAudioMedia);
        track->setAttribute("colourId", getLibertyTrackColourId(i));
        track->setAttribute("trackName", getLibertyTrackName(i));

        if (audioSnapshot.loaded && !audioSnapshot.valid)
        {
            for (auto& media : preparedMedia) media.tempFile.deleteFile();
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                   "Liberty - Project Save",
                                                   "Audio " + juce::String(i + 1)
                                                       + " is marked as loaded but its audio state is incomplete. The project was not saved.",
                                                   "OK");
            return false;
        }

        if (audioSnapshot.loaded)
        {
            juce::File exportedFile, preparedFile;
            const double mediaSampleRate = audioSnapshot.getSampleRate();
            if (!prepareTrackProjectMedia(file, i, audioSnapshot.buffer.get(), mediaSampleRate, exportedFile, preparedFile))
            {
                for (auto& media : preparedMedia) media.tempFile.deleteFile();
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                       "Liberty - Project Save",
                                                       "Could not safely export Audio " + juce::String(i + 1)
                                                           + " to the project media folder. The project was not saved.",
                                                       "OK");
                return false;
            }
            preparedMedia.push_back({ i, exportedFile, preparedFile, {}, false, false });
            sourceFile = exportedFile;
        }

        track->setAttribute("sourceFile", sourceFile==juce::File{}?juce::String{}:sourceFile.getRelativePathFrom(file.getParentDirectory()));
        const auto savedFileName = audioSnapshot.loaded ? audioEngine.getAudioFileName(i) : pendingAudioFileNames[(size_t)i];
        const auto savedLengthSeconds = audioSnapshot.loaded ? audioSnapshot.lengthSeconds : pendingAudioLengths[(size_t)i];
        const auto savedStartSeconds = audioSnapshot.loaded ? audioEngine.getTrackStartSeconds(i) : pendingAudioStartSeconds[(size_t)i];
        track->setAttribute("fileName", savedFileName);
        track->setAttribute("startSeconds", savedStartSeconds);
        track->setAttribute("lengthSeconds", savedLengthSeconds);
        LibertyChannelProjectState::write(*track, audioEngine.getChannelProcessingSettings(i));
        LibertyChannelProjectState::writeVariants(*track,audioEngine.getChannelABState(i));
        track->setAttribute("gain", (double)audioEngine.getTrackGain(i));
        track->setAttribute("pan", (double)audioEngine.getTrackPan(i));
        track->setAttribute("muted", audioEngine.isTrackMuted(i));
        track->setAttribute("solo", audioEngine.isTrackSolo(i));
        track->setAttribute("clipGain",audioEngine.getTrackClipGain(i));
        track->setAttribute("clipPitch",audioEngine.getTrackClipPitch(i));
        track->setAttribute("clipReverse",audioEngine.isTrackClipReversed(i));
        const auto& pendingWarp = pendingAudioWarpStates[(size_t)i];
        const auto warpSnapshot = audioSnapshot.loaded ? audioEngine.getTrackWarpSnapshot(i) : AudioEngine::WarpSnapshot {};
        track->setAttribute("warpEnabled", audioSnapshot.loaded ? warpSnapshot.enabled : pendingWarp.enabled);
        track->setAttribute("warpMode", audioSnapshot.loaded ? warpSnapshot.mode : pendingWarp.mode);
        const int warpMarkerCount = audioSnapshot.loaded ? warpSnapshot.count : (int) pendingWarp.markers.size();
        if (warpMarkerCount > 0)
        {
            auto* warpMarkers = track->createNewChildElement("WarpMarkers");
            for (int markerIndex = 0; markerIndex < warpMarkerCount; ++markerIndex)
            {
                auto* marker = warpMarkers->createNewChildElement("Marker");
                const double sourceSeconds = audioSnapshot.loaded ? warpSnapshot.source[(size_t)markerIndex] : pendingWarp.markers[(size_t)markerIndex].first;
                const double targetSeconds = audioSnapshot.loaded ? warpSnapshot.target[(size_t)markerIndex] : pendingWarp.markers[(size_t)markerIndex].second;
                marker->setAttribute("sourceSeconds", sourceSeconds);
                marker->setAttribute("targetSeconds", targetSeconds);
            }
        }
    }

    {
        auto* trackMetadata = project.createNewChildElement("DynamicTrackMetadata");
        for (int i = 0; i < getMidiTrackCount(); ++i)
        {
            const int logical = getAudioTrackCount() + i;
            auto* track = trackMetadata->createNewChildElement("Track");
            track->setAttribute("kind", "midi");
            track->setAttribute("index", i);
            track->setAttribute("name", getLibertyTrackName(logical));
            track->setAttribute("colourId", getLibertyTrackColourId(logical));
        }
        for (int i = 0; i < getInstrumentTrackCount(); ++i)
        {
            const int logical = getAudioTrackCount() + getMidiTrackCount() + i;
            auto* track = trackMetadata->createNewChildElement("Track");
            track->setAttribute("kind", "instrument");
            track->setAttribute("index", i);
            track->setAttribute("name", getLibertyTrackName(logical));
            track->setAttribute("colourId", getLibertyTrackColourId(logical));
        }
    }

    {
        auto* instrumentMixer = project.createNewChildElement("InstrumentMixer");
        for (int i = 0; i < getInstrumentTrackCount(); ++i)
        {
            auto* track = instrumentMixer->createNewChildElement("Track");
            track->setAttribute("index", i);
            track->setAttribute("gain", (double) audioEngine.getInstrumentTrackGain(i));
            track->setAttribute("pan", (double) audioEngine.getInstrumentTrackPan(i));
            track->setAttribute("muted", audioEngine.isInstrumentTrackMuted(i));
            track->setAttribute("solo", audioEngine.isInstrumentTrackSolo(i));
            track->setAttribute("midiInput",audioEngine.getInstrumentMidiInput(i));
        }
    }

    {
        auto* inserts = project.createNewChildElement("DynamicInserts");
        auto& host = LibertyPluginHost::instance();
        auto& one = LibertyOneKnobManager::instance();
        for(int i=0;i<getAudioTrackCount();++i){
            for(int slot=0;slot<LibertyPluginHost::effectSlotsPerTrack;++slot){
                juce::PluginDescription d;
                if(host.getEffectDescriptionForTrackSlot(i,slot,d)){auto*e=inserts->createNewChildElement("Plugin");e->setAttribute("kind","audioFX");e->setAttribute("lane",i);e->setAttribute("slot",slot);e->setAttribute("identifier",d.fileOrIdentifier);juce::MemoryBlock state;if(host.getEffectStateForTrackSlot(i,slot,state)&&state.getSize()>0)e->setAttribute("state",state.toBase64Encoding());}
                const int key=i*8+slot;if(one.hasEffect(key)){auto*e=inserts->createNewChildElement("OneKnob");e->setAttribute("kind","audio");e->setAttribute("lane",i);e->setAttribute("slot",slot);e->setAttribute("type",(int)one.getEffect(key));e->setAttribute("amount",(double)one.getAmount(key));}
            }
        }
        for(int i=0;i<getInstrumentTrackCount();++i){
            juce::PluginDescription d;
            if(host.getInstrumentDescriptionForTrack(i,d)){auto*e=inserts->createNewChildElement("Plugin");e->setAttribute("kind","instrument");e->setAttribute("lane",i);e->setAttribute("identifier",d.fileOrIdentifier);juce::MemoryBlock state;if(host.getInstrumentStateForTrack(i,state)&&state.getSize()>0)e->setAttribute("state",state.toBase64Encoding());}
            for(int slot=0;slot<LibertyPluginHost::effectSlotsPerTrack;++slot){
                if(host.getEffectDescriptionForInstrumentTrackSlot(i,slot,d)){auto*e=inserts->createNewChildElement("Plugin");e->setAttribute("kind","instrumentFX");e->setAttribute("lane",i);e->setAttribute("slot",slot);e->setAttribute("identifier",d.fileOrIdentifier);juce::MemoryBlock state;if(host.getEffectStateForInstrumentTrackSlot(i,slot,state)&&state.getSize()>0)e->setAttribute("state",state.toBase64Encoding());}
                const int key=100000+i*8+slot;if(one.hasEffect(key)){auto*e=inserts->createNewChildElement("OneKnob");e->setAttribute("kind","instrument");e->setAttribute("lane",i);e->setAttribute("slot",slot);e->setAttribute("type",(int)one.getEffect(key));e->setAttribute("amount",(double)one.getAmount(key));}
            }
        }
    }

    saveLibertyMultiMidiClips(*this, project);
    saveStepSequencers(project);
    saveLibertyPerformSession(this,project,file);

    const auto tempFile = file.getSiblingFile(
        file.getFileName() + ".saving-" + juce::Uuid().toString());

    {
        auto output = tempFile.createOutputStream();
        if (output == nullptr)
        {
            for (auto& media : preparedMedia) media.tempFile.deleteFile();
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                   "Liberty - Project Save",
                                                   "Could not create the temporary project file.",
                                                   "OK");
            return false;
        }

        const auto xmlText = project.toString();
        if (!output->writeText(xmlText, false, false, "UTF-8"))
        {
            output.reset();
            tempFile.deleteFile();
            for (auto& media : preparedMedia) media.tempFile.deleteFile();
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                   "Liberty - Project Save",
                                                   "Could not write the Liberty project data.",
                                                   "OK");
            return false;
        }

        output->flush();
    }

    auto verifiedProject = juce::parseXML(tempFile);
    if (verifiedProject == nullptr || verifiedProject->getTagName() != "LibertyProject")
    {
        tempFile.deleteFile();
        for (auto& media : preparedMedia) media.tempFile.deleteFile();
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Save",
                                               "The temporary project file could not be verified. The previous project was left unchanged.",
                                               "OK");
        return false;
    }

    const auto rollbackMedia = [&preparedMedia]()
    {
        bool restoredAll = true;
        for (auto it = preparedMedia.rbegin(); it != preparedMedia.rend(); ++it)
        {
            bool restored = true;
            if (it->committed)
            {
                const bool finalRemoved = !it->finalFile.existsAsFile() || it->finalFile.deleteFile();
                if (!finalRemoved)
                {
                    restored = false;
                }
                else if (it->hadOriginal && it->backupFile.existsAsFile())
                {
                    restored = it->backupFile.moveFileTo(it->finalFile);
                }
            }
            it->tempFile.deleteFile();

            // Never destroy the last recoverable copy if the filesystem refused
            // to restore it. A leftover .backup is preferable to lost project audio.
            if (restored && it->backupFile.existsAsFile())
                it->backupFile.deleteFile();
            restoredAll = restoredAll && restored;
        }
        return restoredAll;
    };

    for (auto& media : preparedMedia)
    {
        media.hadOriginal = media.finalFile.existsAsFile();
        media.backupFile = media.finalFile.getSiblingFile(
            media.finalFile.getFileName() + ".backup-" + juce::Uuid().toString());
        if (media.hadOriginal && !media.finalFile.moveFileTo(media.backupFile))
        {
            const bool rollbackComplete = rollbackMedia();
            tempFile.deleteFile();
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                   "Liberty - Project Save",
                                                   rollbackComplete
                                                       ? "Could not protect the previous project audio. The project was not saved."
                                                       : "Project audio rollback was incomplete. Recovery .backup files were preserved in the project media folder.",
                                                   "OK");
            return false;
        }
        if (!media.tempFile.moveFileTo(media.finalFile))
        {
            // The original may already have been moved to .backup even though
            // the new media was not committed. Let the central rollback restore it
            // and report any restoration failure consistently.
            media.committed = media.hadOriginal;
            const bool rollbackComplete = rollbackMedia();
            tempFile.deleteFile();
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                   "Liberty - Project Save",
                                                   rollbackComplete
                                                       ? "Could not commit the project audio. The previous project was left unchanged."
                                                       : "Project audio rollback was incomplete. Recovery .backup files were preserved in the project media folder.",
                                                   "OK");
            return false;
        }
        media.committed = true;
    }

    if (!tempFile.replaceFileIn(file))
    {
        const bool rollbackComplete = rollbackMedia();
        tempFile.deleteFile();
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Save",
                                               rollbackComplete
                                                   ? "Could not replace the existing project file. The previous project was left unchanged."
                                                   : "Project file replacement failed and audio rollback was incomplete. Recovery .backup files were preserved in the project media folder.",
                                               "OK");
        return false;
    }

    for (auto& media : preparedMedia)
        media.backupFile.deleteFile();

    if(snapshotOnly)return true; // checkpoint is not a normal project save
    folderLiveHistory.clear();
    // The saved project now owns these media files. Keep the in-memory source
    // metadata aligned with what was serialized so dirty-state tracking and
    // subsequent saves do not keep referring to the pre-save source files.
    for (const auto& media : preparedMedia)
        if (media.trackIndex >= 0 && media.trackIndex < (int)trackSourceFiles.size())
            trackSourceFiles[(size_t)media.trackIndex] = media.finalFile;

    currentProjectFile = file;
    markProjectClean();
    rememberRecentLibertyProject(file);
    return true;
}

bool MainComponent::loadProjectFromFile(const juce::File& file,bool strictDuplication)
{
    auto project = juce::parseXML(file);
    if (project == nullptr || project->getTagName() != "LibertyProject")
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Open",
                                               "This is not a valid Liberty project file.",
                                               "OK");
        return false;
    }

    constexpr int currentProjectVersion = 18;
    const int projectVersion = project->getIntAttribute("version", 1);
    if (projectVersion < 1 || projectVersion > currentProjectVersion)
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Open",
                                               projectVersion > currentProjectVersion
                                                   ? "This project was created by a newer version of Liberty and cannot be opened safely."
                                                   : "This Liberty project version is invalid.",
                                               "OK");
        return false;
    }

    if(strictDuplication&&!LibertyTrackFolders::supportsLiveCheckpoint(*project))return false;
    // Decode and validate ALL kits before destroying the current project.
    struct RestoredDrum {int lane;bool primary;std::shared_ptr<LibertyDrumSampler> sampler;};
    std::vector<RestoredDrum> drums;
    {
        const int lanes=juce::jlimit(1,512,project->getIntAttribute("instrumentTrackCount",1));
        std::set<int> used;bool primarySeen=false;
        for(const auto* node:project->getChildIterator())
        {
            if(!node->hasTagName("DrumSampler"))continue;
            const int lane=node->getIntAttribute("instrumentTrack",-1);
            const bool primary=node->getBoolAttribute("primary",projectVersion<18);
            const auto path=node->getStringAttribute("kitFile");
            const auto kitFile=file.getParentDirectory().getChildFile(path);
            if(drums.size()>=513||lane < -1||lane>=lanes||(!primary&&lane<0)||
               (primary&&primarySeen)||(lane>=0&&!used.insert(lane).second)||
               path.isEmpty()||juce::File::isAbsolutePath(path)||!kitFile.isAChildOf(file.getParentDirectory()))
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
                    juce::String::fromUTF8("Configuration Drum Sampler invalide. Projet actif conservé."));return false;
            }
            auto sampler=std::make_shared<LibertyDrumSampler>();
            sampler->prepare(audioEngine.getSampleRate()>0.?audioEngine.getSampleRate():44100.);
            if(!sampler->importPortableKit(kitFile))
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
                    juce::String::fromUTF8("Kit Drum Sampler manquant ou invalide : ")+path);return false;
            }
            primarySeen|=primary;drums.push_back({lane,primary,std::move(sampler)});
        }
        if(!drums.empty()&&!primarySeen)return false;
    }
    if (!resetProjectState())
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Open",
                                               "Liberty could not reset the instrument engine because memory is unavailable.",
                                               "OK");
        return false;
    }

    // Optional in projects created before console reordering.
    mixerStripOrder.clear();
    if(auto* mixerOrderXml=project->getChildByName("MixerStripOrder"))
    {
        for(auto* element=mixerOrderXml->getFirstChildElement();element!=nullptr;
            element=element->getNextElement())
        {
            if(element->getTagName()!="Strip"||mixerStripOrder.size()>=2048)continue;
            const juce::String key=element->getStringAttribute("key");
            if(key.length()>1&&key.length()<12&&
               (key[0]=='A'||key[0]=='M'||key[0]=='I'||key[0]=='B'))
                mixerStripOrder.addIfNotAlreadyThere(key);
        }
    }
    constexpr int maxRestoredTracksPerType = 512;
    const int savedAudioTracks = juce::jlimit(AudioEngine::initialAudioTracks, maxRestoredTracksPerType,
                                              project->getIntAttribute("audioTrackCount", AudioEngine::initialAudioTracks));
    const int savedMidiTracks = juce::jlimit(1, maxRestoredTracksPerType,
                                             project->getIntAttribute("midiTrackCount", 1));
    const int savedInstrumentTracks = juce::jlimit(1, maxRestoredTracksPerType,
                                                   project->getIntAttribute("instrumentTrackCount", 1));
    while (getAudioTrackCount() < savedAudioTracks)
    {
        if (addAudioTrack() < 0)
            break;
    }
    if (getAudioTrackCount() < savedAudioTracks)
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Open",
                                               "Liberty could not create all audio tracks because memory is unavailable.",
                                               "OK");
        return false;
    }

    while (getMidiTrackCount() < savedMidiTracks) if(addMidiTrack()<0)return false;

    while (getInstrumentTrackCount() < savedInstrumentTracks)
    {
        if (addInstrumentTrack() < 0)
            break;
    }
    if (getInstrumentTrackCount() < savedInstrumentTracks)
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Open",
                                               "Liberty could not create all instrument tracks because memory is unavailable.",
                                               "OK");
        return false;
    }
    if (!audioEngine.resetInstrumentPlayback(getInstrumentTrackCount()))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Open",
                                               "Liberty could not reset the restored instrument tracks because memory is unavailable.",
                                               "OK");
        return false;
    }
    for(auto& drum:drums)if(drum.primary)
    {audioEngine.setDrumSampler(drum.sampler);audioEngine.setDrumSamplerTrack(drum.lane);}
    for(auto& drum:drums)if(!drum.primary)
        if(!audioEngine.installAdditionalDrumSampler(drum.lane,drum.sampler))return false;
    trackScrollRows = 0;

    const auto finiteOr = [](double value, double fallback) noexcept
    {
        return std::isfinite(value) ? value : fallback;
    };
    tempoBpm = juce::jlimit(20.0, 300.0, finiteOr(project->getDoubleAttribute("tempo", 120.0), 120.0));
    timeSignatureNumerator = juce::jlimit(1, 32, project->getIntAttribute("timeSignatureNumerator", 4));
    const int savedTimeSignatureDenominator = project->getIntAttribute("timeSignatureDenominator", 4);
    timeSignatureDenominator = (savedTimeSignatureDenominator == 2 || savedTimeSignatureDenominator == 4
                                || savedTimeSignatureDenominator == 8 || savedTimeSignatureDenominator == 16)
                                   ? savedTimeSignatureDenominator
                                   : 4;
    selectedTrack = juce::jlimit(0, juce::jmax(0, getTotalArrangeTrackCount() - 1), project->getIntAttribute("selectedTrack", 0));
    playheadSeconds = juce::jmax(0.0, finiteOr(project->getDoubleAttribute("playheadSeconds", 0.0), 0.0));
    audioEngine.setMasterGain(juce::jlimit(0.0f, 4.0f, (float) finiteOr(project->getDoubleAttribute("masterGain", 1.0), 1.0)));
    midiClipStartSeconds = juce::jmax(0.0, finiteOr(project->getDoubleAttribute("midiClipStartSeconds", 0.0), 0.0));
    setMidiClipLengthFromProject(juce::jmax(0.001, finiteOr(project->getDoubleAttribute("midiClipLengthSeconds", 2.0), 2.0)));
    setLibertyTrackColourId(getAudioTrackCount(), project->getIntAttribute("midiColourId", 0));
    setLibertyTrackColourId(getAudioTrackCount() + getMidiTrackCount(), project->getIntAttribute("instrumentColourId", 0));
    setLibertyTrackName(getAudioTrackCount(), project->getStringAttribute("midiTrackName", "MIDI 1"));
    setLibertyTrackName(getAudioTrackCount() + getMidiTrackCount(), project->getStringAttribute("instrumentTrackName", "Instrument 1"));
    audioEngine.setMidiTrackMuted(project->getBoolAttribute("midiMuted", false));
    audioEngine.setMidiTrackSolo(project->getBoolAttribute("midiSolo", false));
    audioEngine.setInstrumentTrackMuted(project->getBoolAttribute("instrumentMuted", false));
    audioEngine.setInstrumentTrackSolo(project->getBoolAttribute("instrumentSolo", false));

    if (auto* midi = project->getChildByName("MIDI"))
    {
        midiEngine.clear();
        struct RestoredProbability { std::int64_t tick; int pitch; int channel; int probability; };
        std::vector<RestoredProbability> restoredProbabilities;
        constexpr std::size_t maxVisitedLegacyMidiElements = 32768;
        std::size_t visitedLegacyMidiElements = 0;
        for (auto* noteElement = midi->getFirstChildElement(); noteElement != nullptr; noteElement = noteElement->getNextElement())
        {
            if (++visitedLegacyMidiElements > maxVisitedLegacyMidiElements) break;
            if (noteElement->getTagName() == "Controller")
            {
                const double tick = noteElement->getDoubleAttribute("tick", -1.0);
                if (std::isfinite(tick) && tick >= 0.0
                    && tick <= (double)std::numeric_limits<std::int64_t>::max())
                    midiEngine.setControllerEvent((std::int64_t)std::llround(tick),
                        noteElement->getIntAttribute("controller", -1),
                        noteElement->getIntAttribute("value", -1),
                        noteElement->getIntAttribute("channel", 1));
                continue;
            }
            if (noteElement->getTagName() != "Note") continue;
            const double rawStartTick = noteElement->getDoubleAttribute("startTick", 0.0);
            const double rawLengthTicks = noteElement->getDoubleAttribute("lengthTicks", (double) MidiEngine::ticksPerQuarterNote);
            if (!std::isfinite(rawStartTick) || !std::isfinite(rawLengthTicks)
                || rawStartTick < 0.0 || rawLengthTicks <= 0.0
                || rawStartTick > (double) std::numeric_limits<std::int64_t>::max()
                || rawLengthTicks > (double) std::numeric_limits<std::int64_t>::max())
                continue;
            const auto restoredStartTick = (std::int64_t) std::llround(rawStartTick);
            const auto restoredLengthTicks = (std::int64_t) std::llround(rawLengthTicks);
            if (restoredStartTick > std::numeric_limits<std::int64_t>::max() - restoredLengthTicks)
                continue;
            midiEngine.addNote(
                restoredStartTick,
                restoredLengthTicks,
                noteElement->getIntAttribute("pitch", 60),
                noteElement->getIntAttribute("velocity", 100),
                noteElement->getIntAttribute("channel", 1));
            restoredProbabilities.push_back({ restoredStartTick,
                noteElement->getIntAttribute("pitch", 60),
                noteElement->getIntAttribute("channel", 1),
                juce::jlimit(0, 100, noteElement->getIntAttribute("probability", 100)) });
        }
        if (!restoredProbabilities.empty())
        {
            auto restoredNotes = midiEngine.getNotesCopy();
            for (auto& note : restoredNotes)
            {
                const auto found = std::find_if(restoredProbabilities.begin(), restoredProbabilities.end(),
                    [&note](const auto& entry)
                    {
                        return entry.tick == note.startTick && entry.pitch == (int)note.pitch
                            && entry.channel == (int)note.channel;
                    });
                if (found != restoredProbabilities.end())
                    note.probability = (std::uint8_t)found->probability;
            }
            midiEngine.replaceNotes(restoredNotes);
        }
    }

    juce::String missingFiles;
    juce::String missingPlugins;
    juce::String pluginStateWarnings;
    constexpr int maxProjectDiagnosticChars = 32768;
    const auto appendProjectDiagnostic = [maxProjectDiagnosticChars](juce::String& target, const juce::String& message)
    {
        static constexpr auto omitted = "... additional messages omitted\n";
        if (target.endsWith(omitted)) return;
        if (target.length() + message.length() + 1 <= maxProjectDiagnosticChars)
        {
            target << message << "\n";
            return;
        }
        const int keep = juce::jmax(0, maxProjectDiagnosticChars - (int) juce::String(omitted).length());
        target = target.substring(0, keep);
        target << omitted;
    };
    constexpr std::size_t maxVisitedProjectTrackElements = 4096;
    std::size_t visitedProjectTrackElements = 0;
    std::vector<bool> restoredAudioTrackIndices((size_t) getAudioTrackCount(), false);
    for (auto* track = project->getFirstChildElement(); track != nullptr; track = track->getNextElement())
    {
        if (++visitedProjectTrackElements > maxVisitedProjectTrackElements) break;
        if (track->getTagName() != "Track") continue;
        const int index = track->getIntAttribute("index", -1);
        if (index < 0 || index >= getAudioTrackCount()) continue;
        if (restoredAudioTrackIndices[(size_t) index]) continue;
        restoredAudioTrackIndices[(size_t) index] = true;
        setLibertyTrackColourId(index, track->getIntAttribute("colourId", 0));
        setLibertyTrackName(index, track->getStringAttribute("trackName", "Audio " + juce::String(index + 1)));
        audioEngine.setTrackStartSeconds(index, juce::jmax(0.0, finiteOr(track->getDoubleAttribute("startSeconds", 0.0), 0.0)));
        audioEngine.setChannelProcessingSettings(index, LibertyChannelProjectState::read(*track));
        const auto liveChannel=audioEngine.getChannelProcessingSettings(index);
        const auto loadedAB=LibertyChannelProjectState::readVariants(*track,liveChannel);
        if(loadedAB.saved)audioEngine.setChannelABState(index,loadedAB);
        audioEngine.setTrackGain(index, juce::jlimit(0.0f, 2.0f, (float) finiteOr(track->getDoubleAttribute("gain", 1.0), 1.0)));
        audioEngine.setTrackPan(index, juce::jlimit(-1.0f, 1.0f, (float) finiteOr(track->getDoubleAttribute("pan", 0.0), 0.0)));
        audioEngine.setTrackMuted(index, track->getBoolAttribute("muted", false));
        audioEngine.setTrackSolo(index, track->getBoolAttribute("solo", false));
        if (!track->getBoolAttribute("loaded", false)) continue;

        pendingAudioFileNames[(size_t)index] = track->getStringAttribute("fileName");
        pendingAudioLengths[(size_t)index] = juce::jmax(0.0, finiteOr(track->getDoubleAttribute("lengthSeconds", 0.0), 0.0));
        pendingAudioStartSeconds[(size_t)index] = juce::jmax(0.0, finiteOr(track->getDoubleAttribute("startSeconds", 0.0), 0.0));
        auto& pendingWarp = pendingAudioWarpStates[(size_t)index];
        pendingWarp = {};
        if (projectVersion >= 16)
        {
            pendingWarp.enabled = track->getBoolAttribute("warpEnabled", false);
            pendingWarp.mode = juce::jlimit(0, 6, track->getIntAttribute("warpMode", 0));
            if (auto* warpMarkers = track->getChildByName("WarpMarkers"))
            {
                int visitedWarpMarkerElements = 0;
                for (auto* marker = warpMarkers->getFirstChildElement();
                     marker != nullptr && (int) pendingWarp.markers.size() < 128 && visitedWarpMarkerElements < 512;
                     marker = marker->getNextElement())
                {
                    ++visitedWarpMarkerElements;
                    if (marker->getTagName() != "Marker") continue;
                    const double sourceSeconds = finiteOr(marker->getDoubleAttribute("sourceSeconds", -1.0), -1.0);
                    const double targetSeconds = finiteOr(marker->getDoubleAttribute("targetSeconds", -1.0), -1.0);
                    const double pendingLength = pendingAudioLengths[(size_t)index];
                    if (sourceSeconds < 0.0 || targetSeconds < 0.0
                        || (pendingLength > 0.0 && targetSeconds > pendingLength))
                        continue;
                    if (!pendingWarp.markers.empty())
                    {
                        const auto& previous = pendingWarp.markers.back();
                        if (sourceSeconds <= previous.first || targetSeconds <= previous.second)
                            continue;
                    }
                    pendingWarp.markers.emplace_back(sourceSeconds, targetSeconds);
                }
            }
        }

        const auto sourcePath = track->getStringAttribute("sourceFile");
        juce::File sourceFile=sourcePath.isEmpty()?juce::File{}:(juce::File::isAbsolutePath(sourcePath)?juce::File(sourcePath):file.getParentDirectory().getChildFile(sourcePath));
        if (sourcePath.isNotEmpty() && !juce::File::isAbsolutePath(sourcePath))
            sourceFile = file.getParentDirectory().getChildFile(sourcePath);
        if (sourcePath.isNotEmpty())
            trackSourceFiles[(size_t)index] = sourceFile;

        // Only use the conventional project-media fallback when no source
        // path was serialized. If an explicit source path is missing, silently
        // substituting Audio_X.wav could load stale or unrelated media.
        if (!sourceFile.existsAsFile() && sourcePath.isEmpty())
        {
            const auto projectMediaFile = file.getSiblingFile(file.getFileNameWithoutExtension() + "_Media")
                                              .getChildFile("Audio_" + juce::String(index + 1) + ".wav");
            if (projectMediaFile.existsAsFile())
            {
                sourceFile = projectMediaFile;
                trackSourceFiles[(size_t)index] = sourceFile;
            }
        }

        if (!sourceFile.existsAsFile())
        {
            appendProjectDiagnostic(missingFiles, "Audio " + juce::String(index + 1) + ": " + sourcePath);
            continue;
        }

        juce::String error;
        if (!audioEngine.loadAudioFileIntoTrack(index, sourceFile, error))
        {
            appendProjectDiagnostic(missingFiles, "Audio " + juce::String(index + 1) + ": " + error);
            continue;
        }

        trackSourceFiles[(size_t)index] = sourceFile;
        audioEngine.setTrackClipGain(index,(float)track->getDoubleAttribute("clipGain",1));
        audioEngine.setTrackClipPitch(index,track->getDoubleAttribute("clipPitch",0));
        audioEngine.setTrackClipReverse(index,track->getBoolAttribute("clipReverse",false));
        const double savedTimelineStart = pendingAudioStartSeconds[(size_t)index];
        audioEngine.setTrackStartSeconds(index, savedTimelineStart);
        const double savedTimelineLength = pendingAudioLengths[(size_t)index];
        if (savedTimelineLength > 0.0)
            audioEngine.setAudioFileLengthSeconds(index, savedTimelineLength);
        const auto savedDisplayName = pendingAudioFileNames[(size_t)index];
        if (savedDisplayName.isNotEmpty())
            audioEngine.setAudioFileName(index, savedDisplayName);
        if (projectVersion >= 16 && track->getChildByName("PrimaryClipProperties")==nullptr)
        {
            const auto pendingWarp = pendingAudioWarpStates[(size_t)index];
            if (!audioEngine.restoreTrackWarpState(index, pendingWarp.enabled, pendingWarp.mode, pendingWarp.markers))
            {
                clearLibertyAudioClipResizeSource(audioEngine, index);
                audioEngine.clearAudioTrack(index);
                appendProjectDiagnostic(missingFiles, "Audio " + juce::String(index + 1) + ": warp state could not be restored.");
                continue;
            }
        }
        pendingAudioFileNames[(size_t)index].clear();
        pendingAudioLengths[(size_t)index] = 0.0;
        pendingAudioStartSeconds[(size_t)index] = 0.0;
        pendingAudioWarpStates[(size_t)index] = {};
        rebuildWaveformCache(index);
    }

    if (auto* trackMetadata = project->getChildByName("DynamicTrackMetadata"))
    {
        constexpr std::size_t maxVisitedTrackMetadataElements = 2048;
        std::size_t visitedTrackMetadataElements = 0;
        for (auto* track = trackMetadata->getFirstChildElement(); track != nullptr; track = track->getNextElement())
        {
            if (++visitedTrackMetadataElements > maxVisitedTrackMetadataElements) break;
            if (track->getTagName() != "Track") continue;
            const int index = track->getIntAttribute("index", -1);
            const auto kind = track->getStringAttribute("kind");
            int logical = -1;
            if (kind == "midi" && index >= 0 && index < getMidiTrackCount())
                logical = getAudioTrackCount() + index;
            else if (kind == "instrument" && index >= 0 && index < getInstrumentTrackCount())
                logical = getAudioTrackCount() + getMidiTrackCount() + index;
            if (logical < 0) continue;
            setLibertyTrackName(logical, track->getStringAttribute("name"));
            setLibertyTrackColourId(logical, track->getIntAttribute("colourId", 0));
        }
    }


    // Preserve legacy projects without MixerRouting: their tracks go to Master.
    // For projects with a saved BUS graph, validate every restored destination.
    juce::String mixerRoutingWarning;
    if(auto* busRouting=project->getChildByName("MixerRouting"))
    {
        setMixerMasterName(busRouting->getStringAttribute("masterName","MASTER"));
        setMixerMasterColourId(busRouting->getIntAttribute("masterColourId",0));
        const int count=juce::jlimit(0,AudioEngine::maxMixerBuses,
            busRouting->getIntAttribute("busCount",0));
        for(int bus=0;bus<count;++bus)audioEngine.addMixerBus();
        const int actualBusCount=audioEngine.getMixerBusCount();
        std::vector<bool> seenAudio((size_t)getAudioTrackCount(),false);
        std::vector<bool> seenInstrument((size_t)getInstrumentTrackCount(),false);
        int invalidDestinations=0, duplicateSources=0, failedRestores=0;
        int visited=0;
        for(auto* item=busRouting->getFirstChildElement();item!=nullptr;
            item=item->getNextElement())
        {
            if(++visited>4096)break;
            const int index=item->getIntAttribute("index",-1);
            if(item->getTagName()=="Bus"&&index>=0&&index<actualBusCount)
            {
                setMixerBusName(index,item->getStringAttribute("name"));
                setMixerBusColourId(index,item->getIntAttribute("colourId",0));
                audioEngine.setMixerBusGain(index,(float)finiteOr(item->getDoubleAttribute("gain",1.0),1.0));
                audioEngine.setMixerBusPan(index,(float)finiteOr(item->getDoubleAttribute("pan",0.0),0.0));
                audioEngine.setMixerBusMuted(index,item->getBoolAttribute("muted",false));
                audioEngine.setMixerBusSolo(index,item->getBoolAttribute("solo",false));
            }
            if(item->getTagName()!="Source")continue;
            const int savedDestination=item->getIntAttribute("bus",-1);
            const int checkedDestination=LibertyMixerBusRouting::destination(
                savedDestination,actualBusCount);
            const auto kind=item->getStringAttribute("kind");
            if(kind=="audio"&&index>=0&&index<getAudioTrackCount())
            {
                if(seenAudio[(size_t)index]){++duplicateSources;continue;}
                seenAudio[(size_t)index]=true;
                if(savedDestination!=checkedDestination)++invalidDestinations;
                audioEngine.setTrackMixerBus(index,checkedDestination);
                if(!LibertyMixerBusRouting::matchesRestored(
                       checkedDestination,audioEngine.getTrackMixerBus(index),actualBusCount))
                    ++failedRestores;
            }
            else if(kind=="instrument"&&index>=0&&index<getInstrumentTrackCount())
            {
                if(seenInstrument[(size_t)index]){++duplicateSources;continue;}
                seenInstrument[(size_t)index]=true;
                if(savedDestination!=checkedDestination)++invalidDestinations;
                audioEngine.setInstrumentMixerBus(index,checkedDestination);
                if(!LibertyMixerBusRouting::matchesRestored(
                       checkedDestination,audioEngine.getInstrumentMixerBus(index),actualBusCount))
                    ++failedRestores;
            }
        }
        const int missingSources=(int)std::count(seenAudio.begin(),seenAudio.end(),false)
            +(int)std::count(seenInstrument.begin(),seenInstrument.end(),false);
        if(actualBusCount!=count||invalidDestinations>0||duplicateSources>0||
           failedRestores>0||missingSources>0||visited>4096)
        {
            mixerRoutingWarning=juce::String::fromUTF8(
                "Vérification du routage à l'ouverture du projet :\n")
                +juce::String::fromUTF8("Destinations invalides (redirigées vers Master) : ")
                +juce::String(invalidDestinations)+"\n"
                +juce::String::fromUTF8("Sources en double ignorées : ")
                +juce::String(duplicateSources)+"\n"
                +juce::String::fromUTF8("Routages non restaurés : ")
                +juce::String(failedRestores)+"\n"
                +juce::String::fromUTF8("Sources manquantes (Master par défaut) : ")
                +juce::String(missingSources)+"\n"
                +juce::String::fromUTF8("Bus attendus / restaurés : ")
                +juce::String(count)+" / "+juce::String(actualBusCount);
        }
    }
    // Keep the visible arrangement order aligned with the saved mixer order
    // without moving stable audio, MIDI, clip or plugin identities.
    arrangeTrackOrder.clear();
    if(auto* order=project->getChildByName("ArrangementTrackOrder"))
    {
        int visited=0;
        for(auto* entry=order->getFirstChildElement();entry!=nullptr;
            entry=entry->getNextElement())
        {
            if(++visited>2048)break;
            if(entry->getTagName()!="Track")continue;
            const int logical=entry->getIntAttribute("logical",-1);
            if(logical>=0&&logical<getTotalArrangeTrackCount()&&
               std::find(arrangeTrackOrder.begin(),arrangeTrackOrder.end(),logical)==arrangeTrackOrder.end())
                arrangeTrackOrder.push_back(logical);
        }
    }
    reconcileArrangeTrackOrder();
    trackFolders.read(project->getChildByName("TrackFolders"),getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());
    selectedTrackFolder.clear();draggingTrackFolder.clear();dropTrackFolder.clear();

    if (auto* instrumentMixer = project->getChildByName("InstrumentMixer"))
    {
        constexpr std::size_t maxVisitedInstrumentMixerElements = 1024;
        std::size_t visitedInstrumentMixerElements = 0;
        for (auto* track = instrumentMixer->getFirstChildElement(); track != nullptr; track = track->getNextElement())
        {
            if (++visitedInstrumentMixerElements > maxVisitedInstrumentMixerElements) break;
            if (track->getTagName() != "Track") continue;
            const int index = track->getIntAttribute("index", -1);
            if (index < 0 || index >= getInstrumentTrackCount()) continue;
            audioEngine.setInstrumentTrackGain(index, juce::jlimit(0.0f, 4.0f, (float) finiteOr(track->getDoubleAttribute("gain", 1.0), 1.0)));
            audioEngine.setInstrumentTrackPan(index, juce::jlimit(-1.0f, 1.0f, (float) finiteOr(track->getDoubleAttribute("pan", 0.0), 0.0)));
            audioEngine.setInstrumentTrackMuted(index, track->getBoolAttribute("muted", false));
            audioEngine.setInstrumentTrackSolo(index, track->getBoolAttribute("solo", false));
            audioEngine.setInstrumentMidiInput(index,track->getStringAttribute("midiInput"));
        }
    }

    if(auto* inserts=project->getChildByName("DynamicInserts")){
        auto& host=LibertyPluginHost::instance(); auto& one=LibertyOneKnobManager::instance();
        constexpr std::size_t maxVisitedDynamicInsertElements = 16384;
        std::size_t visitedDynamicInsertElements = 0;
        std::set<juce::String> restoredInsertLocations;
        for(auto*e=inserts->getFirstChildElement();e;e=e->getNextElement()){
            if (++visitedDynamicInsertElements > maxVisitedDynamicInsertElements) break;
            const int lane=e->getIntAttribute("lane",-1); const auto kind=e->getStringAttribute("kind");
            const int insertSlot=e->getIntAttribute("slot",-1);
            const bool validInsertSlot=insertSlot>=0&&insertSlot<LibertyPluginHost::effectSlotsPerTrack;
            juce::String locationKey;
            if(e->getTagName()=="Plugin"&&kind=="instrument"&&lane>=0&&lane<getInstrumentTrackCount())locationKey="instrument:"+juce::String(lane);
            else if(e->getTagName()=="Plugin"&&kind=="audioFX"&&lane>=0&&lane<getAudioTrackCount()&&validInsertSlot)locationKey="audioSlot:"+juce::String(lane)+":"+juce::String(insertSlot);
            else if(e->getTagName()=="Plugin"&&kind=="instrumentFX"&&lane>=0&&lane<getInstrumentTrackCount()&&validInsertSlot)locationKey="instrumentSlot:"+juce::String(lane)+":"+juce::String(insertSlot);
            else if(e->getTagName()=="OneKnob"&&kind=="audio"&&lane>=0&&lane<getAudioTrackCount()&&validInsertSlot)locationKey="audioSlot:"+juce::String(lane)+":"+juce::String(insertSlot);
            else if(e->getTagName()=="OneKnob"&&kind=="instrument"&&lane>=0&&lane<getInstrumentTrackCount()&&validInsertSlot)locationKey="instrumentSlot:"+juce::String(lane)+":"+juce::String(insertSlot);
            if(locationKey.isNotEmpty()&&restoredInsertLocations.count(locationKey)>0)continue;
            if(e->getTagName()=="Plugin"){if(locationKey.isEmpty())continue;const auto identifier=e->getStringAttribute("identifier");juce::PluginDescription d;if(host.findKnownPluginByIdentifier(identifier,d)){juce::String error;bool loaded=false;if(kind=="instrument"&&lane<getInstrumentTrackCount())loaded=host.loadInstrumentForTrack(lane,d,error);else if(kind=="audioFX"&&lane<getAudioTrackCount())loaded=host.loadEffectForTrackSlot(lane,insertSlot,d,error);else if(kind=="instrumentFX"&&lane<getInstrumentTrackCount())loaded=host.loadEffectForInstrumentTrackSlot(lane,insertSlot,d,error);if(!loaded&&error.isNotEmpty())appendProjectDiagnostic(missingPlugins, identifier + " : " + error);if(loaded&&locationKey.isNotEmpty())restoredInsertLocations.insert(locationKey);if(loaded&&e->hasAttribute("state")){constexpr int maxSavedPluginStateBase64Chars=96*1024*1024;const auto savedState=e->getStringAttribute("state");if(savedState.length()>maxSavedPluginStateBase64Chars){appendProjectDiagnostic(pluginStateWarnings, identifier + " (saved state too large)");}else{juce::MemoryBlock state;const bool decoded=state.fromBase64Encoding(savedState);if(decoded&&state.getSize()>0&&state.getSize()<=64u*1024u*1024u){bool restored=false;if(kind=="instrument")restored=host.setInstrumentStateForTrack(lane,state);else if(kind=="audioFX")restored=host.setEffectStateForTrackSlot(lane,insertSlot,state);else if(kind=="instrumentFX")restored=host.setEffectStateForInstrumentTrackSlot(lane,insertSlot,state);if(!restored)appendProjectDiagnostic(pluginStateWarnings, identifier + " (state could not be applied)");}else appendProjectDiagnostic(pluginStateWarnings, identifier + " (invalid saved state)");}}}else if(identifier.isNotEmpty())appendProjectDiagnostic(missingPlugins, identifier + " (not found)");}
            else if(e->getTagName()=="OneKnob"){
                const bool validAudio = kind=="audio" && lane>=0 && lane<getAudioTrackCount() && validInsertSlot;
                const bool validInstrument = kind=="instrument" && lane>=0 && lane<getInstrumentTrackCount() && validInsertSlot;
                if(validAudio || validInstrument){
                    const int key=validInstrument?100000+lane*8+insertSlot:lane*8+insertSlot;
                    constexpr int lastOneKnobType = (int) LibertyOneKnobRack::Type::softClip;
                    const int savedType = juce::jlimit((int) LibertyOneKnobRack::Type::none,
                                                       lastOneKnobType,
                                                       e->getIntAttribute("type", 0));
                    const float savedAmount = juce::jlimit(0.0f, 1.0f,
                                                           (float) finiteOr(e->getDoubleAttribute("amount", 0.5), 0.5));
                    one.setEffect(key, (LibertyOneKnobRack::Type) savedType);
                    one.setAmount(key, savedAmount);
                    if(savedType != (int) LibertyOneKnobRack::Type::none && locationKey.isNotEmpty())
                        restoredInsertLocations.insert(locationKey);
                }
            }
        }
    }
    // Restore stable clip IDs after loading media, including legacy projects.
    for (const auto* trackElement : project->getChildIterator())
    {
        if (!trackElement->hasTagName("Track"))
            continue;
        const int index = trackElement->getIntAttribute("index", -1);
        if (index < 0 || index >= getAudioTrackCount())
            continue;
        auto clipId = trackElement->getStringAttribute("clipId");
        if (clipId.isEmpty())
            clipId = juce::Uuid().toString();
        audioEngine.setAudioClipId(index, clipId);
        audioEngine.clearAudioClipMetadata(index);
        if (const auto* clipsElement = trackElement->getChildByName("AudioClips"))
        {
            int imported = 0;
            for (const auto* element : clipsElement->getChildIterator())
            {
                if (!element->hasTagName("Clip") || ++imported > 1024)
                    continue;
                auto clip=AudioEngine::readAudioClipProperties(*element);
                if (audioEngine.addAudioClipMetadata(index, clip) && clip.sourcePath.isNotEmpty())
                {
                    juce::String clipLoadError;
                    const auto media=juce::File::isAbsolutePath(clip.sourcePath)?juce::File(clip.sourcePath)
                        :file.getParentDirectory().getChildFile(clip.sourcePath);
                    if(!audioEngine.loadAudioClipSource(index,clip.id,media,clipLoadError))
                        missingFiles << clip.sourceName << ": " << clipLoadError << "\n";
                }
            }
        }
    }

    for(const auto* track:project->getChildIterator()){
        if(!track->hasTagName("Track"))continue;
        const int index=track->getIntAttribute("index",-1);
        if(index<0||index>=getAudioTrackCount()||!audioEngine.hasAudioFile(index))continue;
        if(auto* saved=track->getChildByName("PrimaryClipProperties")){
            auto clips=audioEngine.getArrangementAudioClips(index);
            if(!clips.empty()){
                auto primary=AudioEngine::readAudioClipProperties(*saved);
                primary.sourceBuffer=clips.front().sourceBuffer;primary.sourceSampleRate=clips.front().sourceSampleRate;
                clips.front()=std::move(primary);
                if(!audioEngine.replaceArrangementAudioClips(index,clips))missingFiles<<"Audio "<<index+1<<": propriétés invalides\n";
            }
        }
    }
    // Resolve saved markers against the freshly loaded audio revision.
    // Older projects without this optional element retain default boundaries.
    juce::ValueTree restoredMarkers("AudioDockClipBounds");
    if (const auto* audioMarkers = project->getChildByName("AudioDockMarkers"))
    {
        for (const auto* marker : audioMarkers->getChildIterator())
        {
            if (!marker->hasTagName("Marker"))
                continue;
            const int trackIndex = marker->getIntAttribute("track", -1);
            if (trackIndex < 0 || trackIndex >= getAudioTrackCount()
                || !audioEngine.hasAudioFile(trackIndex))
                continue;
            const double start = marker->getDoubleAttribute("start", 0.0);
            const double end = marker->getDoubleAttribute("end", 1.0);
            if (!std::isfinite(start) || !std::isfinite(end)
                || start < 0.0 || end > 1.0 || start > end)
                continue;
            juce::ValueTree entry("ClipBounds");
            entry.setProperty("track", trackIndex, nullptr);
            entry.setProperty("revision",
                juce::String(audioEngine.getAudioContentRevision(trackIndex)), nullptr);
            entry.setProperty("start", start, nullptr);
            entry.setProperty("end", end, nullptr);
            restoredMarkers.addChild(entry, -1, nullptr);
        }
    }
    importAudioDockClipBounds(restoredMarkers);
    loadLibertyMultiMidiClips(*this, *project);
    loadStepSequencers(*project);
    loadLibertyPerformSession(this,*project,file);
    updateMidiClipTiming();
    audioEngine.setCurrentTimeSeconds(playheadSeconds);
    playheadSeconds = audioEngine.getCurrentTimeSeconds();
    isPlaying = false;
    audioEngine.setPlaying(false);
    if(strictDuplication)
    {
        if(missingFiles.isNotEmpty()||missingPlugins.isNotEmpty()||pluginStateWarnings.isNotEmpty()||mixerRoutingWarning.isNotEmpty())return false;
        if(auto* inserts=project->getChildByName("DynamicInserts"))
        {
            auto& host=LibertyPluginHost::instance();
            for(const auto* e:inserts->getChildIterator())
            {
                if(!e->hasTagName("Plugin"))continue;
                const auto kind=e->getStringAttribute("kind");
                const int lane=e->getIntAttribute("lane",-1),slot=e->getIntAttribute("slot",-1);
                juce::MemoryBlock expected,actual;juce::PluginDescription description;bool found=false,read=false;
                if(!expected.fromBase64Encoding(e->getStringAttribute("state")))return false;
                if(kind=="instrument"){found=host.getInstrumentDescriptionForTrack(lane,description);read=host.getInstrumentStateForTrack(lane,actual);}
                else if(kind=="audioFX"){found=host.getEffectDescriptionForTrackSlot(lane,slot,description);read=host.getEffectStateForTrackSlot(lane,slot,actual);}
                else if(kind=="instrumentFX"){found=host.getEffectDescriptionForInstrumentTrackSlot(lane,slot,description);read=host.getEffectStateForInstrumentTrackSlot(lane,slot,actual);}
                if(!found||!read||description.fileOrIdentifier!=e->getStringAttribute("identifier")||actual!=expected)return false;
            }
        }
    }
    // Verify that the graph contains the exact preflighted kit on each lane.
    // The portable comparator also catches unexpected control/PCM changes.
    for(const auto& drum:drums)
    {
        const auto actual=drum.primary?audioEngine.getDrumSampler():audioEngine.getDrumSamplerForTrack(drum.lane);
        if(!actual||(drum.primary&&audioEngine.getDrumSamplerTrack()!=drum.lane)||
           !drum.sampler->hasEquivalentPortableState(*actual))return false;
    }
    currentProjectFile = file;
    if(!strictDuplication)rememberRecentLibertyProject(file);
    tempoControls.refresh();
    refreshLibertyMixConsole(this);
    markProjectClean();
    repaint();

    if (missingFiles.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Media",
                                               "Some audio files could not be restored:\n\n" + missingFiles,
                                               "OK");
    if (missingPlugins.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Project Plugins",
                                               "Some plugins could not be restored:\n\n" + missingPlugins,
                                               "OK");
    if (pluginStateWarnings.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Plugin State",
                                               "Some plugin settings could not be restored. The plugins remain loaded with their current/default settings:\n\n" + pluginStateWarnings,
                                               "OK");

    if(mixerRoutingWarning.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync(
            juce::AlertWindow::WarningIcon,
            juce::String::fromUTF8("Liberty - Vérification des bus"),
            mixerRoutingWarning, "OK");

    return true;
}
