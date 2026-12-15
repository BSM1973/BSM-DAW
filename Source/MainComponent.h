#include <map>
#pragma once
class MainComponent;
void refreshLibertyMixConsole(MainComponent*);

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "AudioEngine.h"
#include "LibertyMusesFader.h"
#include "LibertyDeviceInterval.h"
#include "NoOverlapLayout.h"
#include "MidiEngine.h"
#include "StepSequencer.h"
#include "PolyphonicStepGridEditing.h"
#include "LibertyTrackFolders.h"
#include "LibertyTrackFolderDuplication.h"
#include <array>
#include <vector>
#include <functional>
#include <cmath>

int getLibertyTrackRowHeight() noexcept;
juce::String getLibertyTrackName(int);
class MainComponent;
void refreshLibertyRecordingTrackLayout(MainComponent* owner);
void refreshLibertyTrackHeaderMixLayout(MainComponent* owner);
bool commitLibertySequencerMidiClip(MainComponent&, const std::vector<MidiEngine::NoteEvent>&,
                                    int, double, double, bool revealEditor = true);
bool commitLibertySequencerInstrumentClip(MainComponent&, const std::vector<MidiEngine::NoteEvent>&,
                                          int, double, double, bool revealEditor = true);
namespace liberty::muses { struct Groove; }
namespace liberty::muses { struct Phrase; struct CustomSong; struct SongMix; struct ProjectFacts; }
bool commitLibertyConfirmedMusesSong(MainComponent&,const liberty::muses::CustomSong&,const liberty::muses::SongMix&,int,double,bool);
bool commitLibertyConfirmedMusesEnsemble(MainComponent&,const std::vector<liberty::muses::Phrase>&,int,double,bool);
bool commitLibertyConfirmedMusesPhrase(MainComponent&,const liberty::muses::Phrase&,int,double,bool);
bool commitLibertyConfirmedMusesGroove(MainComponent&,const liberty::muses::Groove&,int lane,double start,bool confirmed);
bool snapshotLibertyActiveMusesNotes(MainComponent&,bool instrument,int lane,std::vector<MidiEngine::NoteEvent>&,std::int64_t&);
bool snapshotLibertyMusesProjectTracks(MainComponent&,liberty::muses::ProjectFacts&);
bool copyLibertyActiveMidiClipNotes(MainComponent&, bool instrument, int lane,
                                   std::vector<MidiEngine::NoteEvent>&, std::int64_t& lengthTicks);
void syncLibertyMultiMidiPlayback(MainComponent&);

class MainComponent final : public juce::Component,
                            public juce::FileDragAndDropTarget,
                            private juce::Timer,
                            private juce::ScrollBar::Listener
{
public:
    MainComponent();
    ~MainComponent() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;
    bool openAudioClipInDockAt(juce::Point<int> arrangePosition);
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void performMainMenuAction(int commandId);
    // Controller-facing operations must have consistent access in every translation unit.
    // MSVC encodes access in decorated member function names.
    void rebuildWaveformCache(int);
    bool saveProjectToFile(const juce::File&, bool snapshotOnly=false);
    void exportDuplicatedTrackFolder(const juce::String&);
    bool loadProjectFromFile(const juce::File&,bool strictDuplication=false);
    void duplicateTrackFolderLive(const juce::String&);
    bool canDuplicateTrackFolderNative(const juce::String&) const;
    void duplicateTrackFolderNative(const juce::String&);
    bool canDuplicateMidiFolderNative(const juce::String&) const;
    void duplicateMidiFolderNative(const juce::String&);
    void restoreTrackFolderDuplication(bool redo);
    bool canRestoreTrackFolderDuplication(bool redo) const;
    LibertyTrackFolders::TransactionHistory folderLiveHistory;
    bool folderLiveReload=false;
    bool canStartFolderLiveReload() const;
    bool applyFolderLiveCheckpoint(const juce::File& target,const juce::File& fallback,
                                   const juce::File& project,const juce::String& savedSignature);
    void openAudioSettings();
    int getAudioTrackAtPosition(juce::Point<int>) const;
    bool isPointInsideAudioClip(int, juce::Point<int>) const;
    void applyTempoBpm(double value);
    void openProject();
    void auditionPianoKey(int lane, int pitch, bool on) { audioEngine.sendPianoPreviewMidi(lane, on ? juce::MidiMessage::noteOn(1, pitch, (juce::uint8)100) : juce::MidiMessage::noteOff(1, pitch)); }
    int getSelectedPianoInstrumentLane() const noexcept { return selectedTrack - getAudioTrackCount() - getMidiTrackCount(); }
    void openRecentProject(const juce::File& file, std::function<void()> onOpened);
    void updateLoopPunchButtons();
    double loopStartSeconds = 0.0, loopEndSeconds = 8.0;
    double punchInSeconds = 0.0, punchOutSeconds = 8.0;
    bool loopEnabled = false, punchInEnabled = false, punchOutEnabled = false;
    bool punchRecordingRequested = false, punchWaitingForIn = false;
    int draggingRangeMarker = 0;
    double loopDragAnchorSeconds = 0.0, loopDragInitialStartSeconds = 0.0;
    double loopDragInitialEndSeconds = 0.0;
    juce::TextButton punchInButton { "IN" }, loopButton { "LOOP" }, punchOutButton { "OUT" };
    bool hasUnsavedChanges() const;
    void requestClose(std::function<void(bool)> completion);
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    MidiEngine& getMidiEngine() noexcept { return midiEngine; }
    const MidiEngine& getMidiEngine() const noexcept { return midiEngine; }
    MidiEngine* getMidiEngine(int track) noexcept
    {
        if (track == 0) return &midiEngine;
        if (track < 0 || track >= dynamicMidiTrackCount || (size_t)(track - 1) >= additionalMidiEngines.size()) return nullptr;
        return additionalMidiEngines[(size_t)(track - 1)].get();
    }
    const MidiEngine* getMidiEngine(int track) const noexcept
    {
        if (track == 0) return &midiEngine;
        if (track < 0 || track >= dynamicMidiTrackCount || (size_t)(track - 1) >= additionalMidiEngines.size()) return nullptr;
        return additionalMidiEngines[(size_t)(track - 1)].get();
    }
    std::shared_ptr<LibertyDrumSampler> getMusesSelectedKit() const noexcept {
        const int lane=getSelectedPianoInstrumentLane();
        return lane>=0&&lane<getInstrumentTrackCount()?audioEngine.getDrumSamplerForTrack(lane):nullptr;
    }
    std::shared_ptr<LibertyDrumSampler> getMusesKitForLane(int lane)const noexcept{
        return lane>=0&&lane<getInstrumentTrackCount()?audioEngine.getDrumSamplerForTrack(lane):nullptr;
    }
    double getMusesSnappedInsertionTime()const noexcept{
        if(!std::isfinite(playheadSeconds)||playheadSeconds<0.||playheadSeconds>86400.||
           !std::isfinite(tempoBpm)||tempoBpm<20.||tempoBpm>400.)return -1.;
        constexpr auto snap=MidiEngine::ticksPerQuarterNote/4;
        const auto tick=MidiEngine::secondsToTick(playheadSeconds,tempoBpm);
        return MidiEngine::tickToSeconds((tick/snap)*snap,tempoBpm);
    }
    int getMusesSelectedLogicalTrack()const noexcept{return selectedTrack;}
    std::uint64_t getMusesDestinationRevision()const noexcept{return musesDestinationRevision;}
    std::function<bool(double)> bindMusesFader(int lane){
        auto bound=liberty::muses::FaderCapture::read(audioEngine,lane,musesDestinationRevision);
        if(!bound)return {};
        juce::Component::SafePointer<MainComponent> host(this);
        return [host,bound,version=musesFaderHistory.generation()](double db){
            auto* h=host.getComponent();
            if(!h||h->musesPrePostOwner||!h->canMusesListen()||
               h->musesFaderHistory.generation()!=version||
               !h->musesFaderHistory.apply(h->audioEngine,h->musesDestinationRevision,*bound,db))return false;
            h->repaint();
            return true;
        };
    }
    int musesHistoryLane(bool redo)const noexcept{
        return musesFaderHistory.lane(redo,musesDestinationRevision);
    }
    bool restoreMusesFader(bool redo,int lane){
        if(musesPrePostOwner||!canMusesListen()||
           !musesFaderHistory.restore(audioEngine,musesDestinationRevision,redo,lane))return false;
        repaint();return true;
    }
    bool monitorMusesCapture(int client,const liberty::muses::PrePostSnapshot* pcm,size_t delay,bool match,bool post){
        auto& monitor=audioEngine.musesMonitor();
        if(!pcm){monitor.stop(client);return true;}
        return canMusesListen()&&audioEngine.isAudioDeviceRunning()&&
            monitor.listen(client,*pcm,delay,match,post,audioEngine.getSampleRate());
    }
    bool canMusesListen()const noexcept{return !isAudioPlaying()&&!audioEngine.isInputMonitoringEnabled()&&!audioEngine.isStepPreviewPlaying();}
    // Message-thread lease: the dialogue and mixer share a single tap.
    // Only the client which armed it may consume or cancel that capture.
    bool armMusesPrePost(int lane,bool fromMixer=false)noexcept{
        if(musesPrePostOwner!=0||lane<0||lane>=getAudioTrackCount()||!isAudioPlaying()||
           audioEngine.isInputMonitoringEnabled()||audioEngine.isStepPreviewPlaying()||
           !audioEngine.musesPrePostTap().arm(lane))return false;
        musesPrePostOwner=fromMixer?2:1;
        musesPrePostTopology=musesDestinationRevision;
        musesPrePostTrackCount=getAudioTrackCount();
        return true;
    }
    bool takeMusesPrePost(liberty::muses::PrePostSnapshot& result,bool fromMixer=false)noexcept{
        if(musesPrePostOwner!=(fromMixer?2:1))return false;
        if(musesPrePostTopology!=musesDestinationRevision||musesPrePostTrackCount!=getAudioTrackCount()){
            cancelMusesPrePost(fromMixer);return false;
        }
        if(!audioEngine.musesPrePostTap().take(result))return false;
        musesPrePostOwner=0;
        return true;
    }
    void cancelMusesPrePost(bool fromMixer=false)noexcept{
        if(musesPrePostOwner!=(fromMixer?2:1))return;
        audioEngine.musesPrePostTap().cancel();
        musesPrePostOwner=0;
    }
    AudioEngine::AudioBufferSnapshot getMusesAudioTrackSnapshot(int lane)const noexcept{return audioEngine.getAudioTrackSnapshot(lane);}
    std::vector<AudioEngine::AudioClipMetadata> getMusesTimelineClips(int lane)const{return audioEngine.getArrangementAudioClips(lane);}
    juce::AudioDeviceManager& getMusesAudioDeviceManager() noexcept { return audioEngine.getDeviceManager(); }
    double getTempoBpm() const noexcept { return tempoBpm; }
    int getTimeSignatureNumerator() const noexcept { return timeSignatureNumerator; }
    int getTimeSignatureDenominator() const noexcept { return timeSignatureDenominator; }
    double getAudioCurrentTimeSeconds() const noexcept { return audioEngine.getCurrentTimeSeconds(); }
    bool isAudioPlaying() const noexcept { return audioEngine.isPlaying(); }
    double getProjectTempoBpm() const noexcept {return tempoBpm;}
    std::uint64_t getDrumMidiLearnEvent() const noexcept{return audioEngine.getPerformMidiLearnEvent();}
    void notifyInstrumentChanged() noexcept { audioEngine.notifyInstrumentChanged(); }
    double getMidiClipLengthSeconds() const noexcept { return midiClipLengthSeconds; }
    double getMidiClipStartSeconds(int track) const noexcept
    {
        if (track == 0) return midiClipStartSeconds;
        if (track < 0 || (size_t)(track - 1) >= additionalMidiClipStartSeconds.size()) return 0.0;
        return additionalMidiClipStartSeconds[(size_t)(track - 1)];
    }
    double getMidiClipLengthSeconds(int track) const noexcept
    {
        if (track == 0) return midiClipLengthSeconds;
        if (track < 0 || (size_t)(track - 1) >= additionalMidiClipLengthSeconds.size()) return 0.0;
        return additionalMidiClipLengthSeconds[(size_t)(track - 1)];
    }
    void selectMidiTrack() noexcept { selectedTrack = -1; repaint(); }
    // Shared drawing entry point for the detachable Step Sequencer window.
    int floatingStepSequencerTrack = -1;
    void paintFloatingStepSequencer(juce::Graphics& g, juce::Rectangle<int> area)
    {
        // The detached editor owns a snapshot of its source track. Track
        // selection in ARRANGE must not turn an open editor into an empty view.
        const int previousTrack = selectedTrack;
        const int firstInstrument = getAudioTrackCount() + getMidiTrackCount();
        if (floatingStepSequencerTrack >= getAudioTrackCount()
            && floatingStepSequencerTrack < firstInstrument + getInstrumentTrackCount())
            selectedTrack = floatingStepSequencerTrack;
        const int instrumentFirst = getAudioTrackCount() + getMidiTrackCount();
        if (selectedTrack >= instrumentFirst
            && selectedTrack < instrumentFirst + getInstrumentTrackCount())
            drawStepSequencerDock(g, area);
        else if (selectedTrack >= getAudioTrackCount() && selectedTrack < instrumentFirst)
            drawMidiStepSequencer(g, area);
        else
        {
            g.fillAll(juce::Colour(0xff101b2a));
            g.setColour(juce::Colours::white);
            g.setFont(juce::Font(17.0f, juce::Font::bold));
            g.drawText("STEP SEQUENCER", area.removeFromTop(65), juce::Justification::centred);
            g.setColour(juce::Colour(0xffa3b7cc));
            g.setFont(juce::Font(14.0f));
            g.drawText(juce::String::fromUTF8("Sélectionnez une piste Instrument pour éditer ses Patterns."),
                       area, juce::Justification::centred);
        }
        selectedTrack = previousTrack;
    }
    void paintOverChildren(juce::Graphics& g) override;
    juce::TextButton stepSequencerDockButton { "STEP SEQ" };
    void drawMidiStepSequencer(juce::Graphics& g, juce::Rectangle<int> area);
    void drawPolyphonicStepSequencer(juce::Graphics&, juce::Rectangle<int>,
        const LibertyStepSequencer::Pattern&, int activeBank, bool midi);
    bool clickPolyphonicStepSequencer(juce::Point<int>, juce::Rectangle<int>,
        LibertyStepSequencer::Pattern&, bool midi, int trackIndex);
    struct PolyGridGesture
    {
        enum class Mode { None, Paint, Move, Resize, Marquee, Parameter,
                          PendingNote, NoteParameter };
        Mode mode = Mode::None;
        bool active = false, midi = false, additive = false;
        bool fineParameter = false;
        int track = -1, bank = -1, startRow = -1, startStep = -1;
        int parameterSign = 0, parameterTab = 0;
        std::uint32_t noteId = 0;
        juce::Rectangle<int> area;
        juce::Point<int> down, current;
        LibertyPolyphonicGrid original;
        std::vector<LibertyPolyGridEditing::Key> originalSelection;
    };
    juce::Rectangle<int> polyGridDockArea() const noexcept;
    LibertyStepSequencer::Pattern* polyGridPattern(bool& midi, int& track, int& bank) noexcept;
    LibertyPolyGridEditing& polyGridEditor(bool midi, int track, int bank);
    void publishPolyGrid(bool midi, int track, LibertyStepSequencer::Pattern&);
    bool beginPolyGridPointer(juce::Point<int>, juce::Rectangle<int>,
                              juce::ModifierKeys, int clicks);
    bool dragPolyGridPointer(juce::Point<int>);
    bool endPolyGridPointer();
    bool polyGridKeyAction(const juce::KeyPress&, bool detached);
    bool beginFloatingPolyGrid(const juce::MouseEvent&, juce::Rectangle<int>);
    bool exportPolyGridToPianoRoll(bool midi, int track, bool openPianoRoll = true);
    bool importPianoRollToPolyGrid(bool midi, int track);
    bool togglePolyGridPreview(bool midi, int track);
    void stopPolyGridPreview();
    bool advancePolyGridPage(bool midi, int track);
    void clickMidiStepSequencer(juce::Point<int> point, juce::Rectangle<int> area);
    void showFloatingStepSequencer();
    void clickFloatingStepSequencer(juce::Point<int> point, juce::Rectangle<int> area);
    void handleStepSequencerClick(juce::Point<int> point, juce::Rectangle<int> area);
    bool configureStartupTracks(int audioCount, int instrumentCount);
    int addAudioTrack()
    {
        const int index = audioEngine.addAudioTrack();
        if (index < 0)
            return -1;
        waveformMin.resize((size_t) audioEngine.getAudioTrackCount());
        waveformMax.resize((size_t) audioEngine.getAudioTrackCount());
        trackSourceFiles.resize((size_t) audioEngine.getAudioTrackCount());
        pendingAudioFileNames.resize((size_t) audioEngine.getAudioTrackCount());
        pendingAudioLengths.resize((size_t) audioEngine.getAudioTrackCount());
        pendingAudioStartSeconds.resize((size_t) audioEngine.getAudioTrackCount());
        pendingAudioWarpStates.resize((size_t) audioEngine.getAudioTrackCount());
        repaint();
        refreshLibertyMixConsole(this);
        return index;
    }
    juce::String getTrackDisplayName(int logical) const
    {
        const auto sharedName=getLibertyTrackName(logical);
        if(sharedName.isNotEmpty())return sharedName;
        auto it = customTrackNames.find(logical);
        if (it != customTrackNames.end()) return it->second;
        if (logical < getAudioTrackCount()) return "Audio " + juce::String(logical + 1);
        if (logical < getAudioTrackCount() + getMidiTrackCount()) return "MIDI " + juce::String(logical - getAudioTrackCount() + 1);
        return "Instrument " + juce::String(logical - getAudioTrackCount() - getMidiTrackCount() + 1);
    }
    int getAudioTrackCount() const noexcept { return audioEngine.getAudioTrackCount(); }
    int getMidiTrackCount() const noexcept { return dynamicMidiTrackCount; }
    int getInstrumentTrackCount() const noexcept { return dynamicInstrumentTrackCount; }
    // BUS and Master labels/colors are independent of Arrangement lane IDs.
    // Used by the same 32-color chooser and inline mixer rename editor.
    juce::String getMixerBusName(int bus) const
    {
        if(bus<0||bus>=AudioEngine::maxMixerBuses)return {};
        const auto& label=mixerBusNames[(size_t)bus];
        return label.isNotEmpty()?label:"BUS "+juce::String(bus+1);
    }
    void setMixerBusName(int bus,const juce::String& name)
    {
        if(bus>=0&&bus<AudioEngine::maxMixerBuses)
            mixerBusNames[(size_t)bus]=name.trim().substring(0,32);
    }
    int getMixerBusColourId(int bus) const noexcept
    {
        return bus>=0&&bus<AudioEngine::maxMixerBuses
            ?mixerBusColourIds[(size_t)bus]:0;
    }
    void setMixerBusColourId(int bus,int id) noexcept
    {
        if(bus>=0&&bus<AudioEngine::maxMixerBuses)
            mixerBusColourIds[(size_t)bus]=juce::jlimit(0,32,id);
    }
    juce::String getMixerMasterName() const {return mixerMasterName;}
    void setMixerMasterName(const juce::String& label)
    {
        auto clean=label.trim().substring(0,32);
        mixerMasterName=clean.isNotEmpty()?clean:"MASTER";
    }
    int getMixerMasterColourId() const noexcept {return mixerMasterColourId;}
    void setMixerMasterColourId(int id) noexcept {mixerMasterColourId=juce::jlimit(0,32,id);}
    int addMixerBusTrack() noexcept
    {
        const int index=audioEngine.addMixerBus();
        if(index>=0)
        {
            refreshLibertyMixConsole(this);
            repaint();
        }
        return index;
    }
    int addMidiTrack() noexcept
    {
        const int i = dynamicMidiTrackCount;
        try
        {
            additionalMidiEngines.push_back(std::make_unique<MidiEngine>());
            additionalMidiClipStartSeconds.push_back(0.0);
            additionalMidiClipLengthSeconds.push_back(2.0);
            additionalMidiClipLengthUserDefined.push_back(false);
            midiStepSequencers.resize((size_t)i + 1);
        }
        catch (...) { return -1; }
        ++dynamicMidiTrackCount;++musesDestinationRevision;
        repaint(); refreshLibertyMixConsole(this); return i;
    }
    int addInstrumentTrack() noexcept
    {
        const int i = dynamicInstrumentTrackCount;
        if (!audioEngine.ensureInstrumentPlaybackTracks(i + 1)) return -1;
        try { instrumentStepSequencers.resize((size_t)i + 1); } catch (...) { return -1; }
        ++dynamicInstrumentTrackCount;++musesDestinationRevision;
        repaint(); refreshLibertyMixConsole(this); return i;
    }
    LibertyStepSequencer::Pattern* getInstrumentStepSequencer(int track) noexcept
    {
        if (track < 0 || track >= (int)instrumentStepSequencers.size()) return nullptr;
        auto& bank = instrumentStepSequencers[(size_t)track];
        bank.activePattern = juce::jlimit(0, 7, bank.activePattern);
        return &bank.patterns[(size_t)bank.activePattern];
    }
    bool publishInstrumentStepSequencer(int track) noexcept
    {
        auto* pattern = getInstrumentStepSequencer(track);
        if (pattern == nullptr) return false;
        try
        {
            const auto notes = LibertyStepSequencer::render(*pattern);
            const auto baseStepTicks = juce::jmax<std::int64_t>(1, pattern->stepTicks);
            const auto effectiveStepTicks = pattern->rateModifier == 1 ? juce::jmax<std::int64_t>(1, baseStepTicks * 2 / 3)
                                          : pattern->rateModifier == 2 ? juce::jmax<std::int64_t>(1, baseStepTicks * 3 / 2)
                                          : baseStepTicks;
            const auto lengthTicks = pattern->polyGrid.active
                ? LibertyStepSequencer::getCycleLengthTicks(*pattern)
                : (std::int64_t)juce::jlimit(1, juce::jlimit(1, LibertyStepSequencer::maxSteps, pattern->stepCount), pattern->cycleSteps) * effectiveStepTicks;
            if (lengthTicks <= 0) return false;
            const auto lengthSeconds = MidiEngine::tickToSeconds(lengthTicks, tempoBpm);
            // Editing the step grid only updates audition notes, not previously placed clips.
            audioEngine.setInstrumentTrackNotes(track, notes, 0.0, lengthSeconds, tempoBpm,
                                                 pattern->polyGrid.active);
            return true;
        }
        catch (...) { return false; }
    }
    void publishInstrumentArrangementClips(int instrumentIndex)
    {
        if (instrumentIndex < 0 || instrumentIndex >= (int) instrumentStepSequencers.size()) return;
        std::vector<AudioEngine::InstrumentArrangementClip> clips;
        for (const auto& patternClip : instrumentStepSequencers[(size_t) instrumentIndex].timelineClips)
        {
            AudioEngine::InstrumentArrangementClip clip;
            clip.startSeconds = patternClip.startSeconds;
            clip.lengthSeconds = patternClip.lengthSeconds;
            clip.notes = patternClip.notes;
            clips.push_back(std::move(clip));
        }
        audioEngine.setInstrumentArrangementClips(instrumentIndex, clips, tempoBpm);
        // The Piano Roll controller merges its own clips with these legacy
        // Pattern clips; otherwise one publisher would hide the other.
        syncLibertyMultiMidiPlayback(*this);
    }
    bool createInstrumentPatternClip(int instrumentIndex) noexcept
    {
        if (instrumentIndex < 0 || instrumentIndex >= (int) instrumentStepSequencers.size()) return false;
        auto* pattern = getInstrumentStepSequencer(instrumentIndex);
        if (pattern == nullptr) return false;
        const auto notes = LibertyStepSequencer::render(*pattern);
        // The project loader restores at most 8192 notes per Pattern clip.
        // Reject oversized renders instead of silently truncating on reopen.
        if (notes.empty() || notes.size() > 8192) return false;
        const auto lengthTicks = LibertyStepSequencer::getCycleLengthTicks(*pattern);
        if (lengthTicks <= 0) return false;
        auto& bank = instrumentStepSequencers[(size_t) instrumentIndex];
        // Keep the same bound as project loading. Without this guard, a long
        // session could create clips that would silently disappear on reopen.
        if (bank.timelineClips.size() >= 2048) return false;
        InstrumentStepSequencerBank::TimelinePatternClip clip;
        // Use the same integer MIDI-tick snapping as Pattern drag/move.
        constexpr auto sixteenthTicks = MidiEngine::ticksPerQuarterNote / 4;
        const auto playheadTick = juce::jmax<std::int64_t>(
            0, MidiEngine::secondsToTick(juce::jmax(0.0, playheadSeconds), tempoBpm));
        const auto snappedTick = ((playheadTick + sixteenthTicks / 2) / sixteenthTicks)
                                 * sixteenthTicks;
        clip.startSeconds = MidiEngine::tickToSeconds(snappedTick, tempoBpm);
        clip.lengthSeconds = juce::jmax(0.001, MidiEngine::tickToSeconds(lengthTicks, tempoBpm));
        clip.name = "Pattern " + juce::String(bank.activePattern + 1);
        clip.notes = notes;
        bank.timelineClips.push_back(std::move(clip));
        publishInstrumentArrangementClips(instrumentIndex);
        repaint();
        return true;
    }
    bool insertDrumPatternClip(const std::vector<MidiEngine::NoteEvent>& notes,int lane)
    {
        if(lane<0||lane>=getInstrumentTrackCount()
           ||!audioEngine.hasNativeDrumSamplerForTrack(lane)||isFolderTrackLocked(getAudioTrackCount()+getMidiTrackCount()+lane)||notes.empty()||notes.size()>256)
            return false;
        constexpr auto snapTicks=MidiEngine::ticksPerQuarterNote/4;
        const auto current=juce::jmax<std::int64_t>(0,
            MidiEngine::secondsToTick(juce::jmax(0.0,playheadSeconds),tempoBpm));
        const auto snapped=(current/snapTicks)*snapTicks;
        const double start=MidiEngine::tickToSeconds(snapped,tempoBpm);
        const double duration=MidiEngine::tickToSeconds(LibertyDrumSampler::patternLengthTicks,tempoBpm);
        for(const auto& clip:instrumentStepSequencers[(size_t)lane].timelineClips)
            if(start<clip.startSeconds+clip.lengthSeconds &&
               clip.startSeconds<start+duration)return false;
        // Existing clip controller creates the actual persistent MIDI clip,
        // publishes it to the native instrument and rejects overlapping clips.
        return commitLibertySequencerInstrumentClip(*this,notes,lane,start,duration,false);
    }
    // Per-track heights are indexed by the logical arranger track order.
    // A zero entry inherits the global default height.
    std::vector<int> individualTrackHeights;
    int getArrangeTrackHeight(int logicalRow) const noexcept
    {
        if (logicalRow >= 0 && (size_t) logicalRow < individualTrackHeights.size()
            && individualTrackHeights[(size_t) logicalRow] > 0)
            return individualTrackHeights[(size_t) logicalRow];
        return getLibertyTrackRowHeight();
    }
    void setArrangeTrackHeight(int logicalRow, int pixels)
    {
        if (logicalRow < 0 || logicalRow >= getTotalArrangeTrackCount()) return;
        if ((size_t) logicalRow >= individualTrackHeights.size())
            individualTrackHeights.resize((size_t) logicalRow + 1, 0);
        // Drag below the collapse threshold to retain only the first header row.
        individualTrackHeights[(size_t) logicalRow] = pixels < 92 ? 38 : juce::jlimit(144, 240, pixels);
        refreshLibertyRecordingTrackLayout(this);
        refreshLibertyTrackHeaderMixLayout(this);
        repaint();
    }
    // A global preset applies to every track; individual edge resizing remains available.
    void applyArrangeTrackHeightPreset()
    {
        individualTrackHeights.clear();
        refreshLibertyRecordingTrackLayout(this);
        refreshLibertyTrackHeaderMixLayout(this);
        repaint();
    }
    // Separate visual rows from the audio/MIDI lane identity and mixer order.
    static constexpr int folderRowHeight=38;
    const std::vector<LibertyTrackFolders::VisualRow>& getArrangeVisualRows() const
    {
        const int a=getAudioTrackCount(),m=getMidiTrackCount(),i=getInstrumentTrackCount();
        if(visualFolderVersion!=trackFolders.version()||visualAudio!=a||visualMidi!=m||visualInstrument!=i||visualOrder!=arrangeTrackOrder)
        {
            std::vector<int> order;
            for(int r=0;r<a+m+i;++r)order.push_back(getLogicalTrackAtDisplayRow(r));
            visualRows=trackFolders.visualRows(order,a,m,i);
            visualOrder=arrangeTrackOrder;
            visualFolderVersion=trackFolders.version();visualAudio=a;visualMidi=m;visualInstrument=i;
        }
        return visualRows;
    }
    int getArrangeVisualRowCount() const noexcept {return (int)getArrangeVisualRows().size();}
    int getArrangeVisualHeight(int r) const noexcept
    {
        const auto& v=getArrangeVisualRows();
        if(r<0||r>=(int)v.size())return 0;
        return v[(size_t)r].logical<0?folderRowHeight:getArrangeTrackHeight(v[(size_t)r].logical);
    }
    int getArrangeVisualTop(int r) const noexcept
    {
        const int first=getTrackScrollRows();
        int y=getArrangeTop();
        if(r<first)for(int j=r;j<first;++j)y-=getArrangeVisualHeight(j);
        else for(int j=first;j<r;++j)y+=getArrangeVisualHeight(j);
        return y;
    }
    int getArrangeTrackTop(int logicalRow) const noexcept
    {
        if(logicalRow<0||logicalRow>=getTotalArrangeTrackCount())return -100000;
        const auto& v=getArrangeVisualRows();
        for(int r=0;r<(int)v.size();++r)if(v[(size_t)r].logical==logicalRow)return getArrangeVisualTop(r);
        return -100000; // hidden rows never intersect the arranger viewport
    }
    int getArrangeVisualAtY(int y) const noexcept
    {
        if(y<getArrangeTop()||y>=getMixerTop())return -1;
        int top=getArrangeTop();
        for(int r=getTrackScrollRows();r<getArrangeVisualRowCount();++r)
        {top+=getArrangeVisualHeight(r);if(y<top)return r;}
        return -1;
    }
    int getArrangeTrackAtY(int y) const noexcept
    {
        const int r=getArrangeVisualAtY(y);
        return r<0?-1:getArrangeVisualRows()[(size_t)r].logical;
    }
    juce::String getArrangeFolderAtY(int y) const
    {
        const int r=getArrangeVisualAtY(y);
        return r<0?juce::String():getArrangeVisualRows()[(size_t)r].folder;
    }
    int getArrangeTrackDepth(int logical) const
    {
        for(const auto& r:getArrangeVisualRows())if(r.logical==logical)return r.depth;
        return 0;
    }
    void refreshTrackFolderLayout()
    {
        trackScrollRows=getTrackScrollRows();
        refreshLibertyRecordingTrackLayout(this);
        refreshLibertyTrackHeaderMixLayout(this);
        repaint();
    }
    void showTrackFolderMenu(const juce::String&,juce::Point<int>);
    juce::String selectedTrackFolder,draggingTrackFolder,dropTrackFolder;
    int folderDropZone=0;
    bool isFolderTrackSelected(int logical) const
    {
        return selectedTrackFolder.isNotEmpty()&&trackFolders.isDescendant(
            trackFolders.folderFor(LibertyTrackFolders::fromLogical(logical,getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount())),selectedTrackFolder);
    }
    bool isFolderTrackLocked(int logical) const
    {
        return trackFolders.hasLocks()&&trackFolders.isTrackLocked(LibertyTrackFolders::fromLogical(logical,getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount()));
    }
    void selectTrackFolder(const juce::String& id)
    {
        selectedTrackFolder=id;
        const auto members=trackFolders.membersRecursive(id);
        if(!members.empty())
        {
            const int lane=LibertyTrackFolders::toLogical(members.front(),getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());
            if(lane>=0)selectedTrack=lane;
        }
        repaint();
    }
    bool draggingPlayheadMarker = false;
    int getTrackScrollRows() const noexcept {return juce::jlimit(0,juce::jmax(0,getArrangeVisualRowCount()-1),trackScrollRows);}
    void setTrackScrollRows(int rows) noexcept
    {
        const int next=juce::jlimit(0,juce::jmax(0,getArrangeVisualRowCount()-1),rows);
        if(trackScrollRows==next)return;
        trackScrollRows=next;
        refreshLibertyRecordingTrackLayout(this);
        refreshLibertyTrackHeaderMixLayout(this);
        repaint();
    }
    int getTotalArrangeTrackCount() const noexcept { return getAudioTrackCount() + dynamicMidiTrackCount + dynamicInstrumentTrackCount; }
    // Display order is independent of stable audio/MIDI/instrument track identities.
    // Existing routing and clips continue to use logical track IDs.
    void reconcileArrangeTrackOrder()
    {
        const int count = getTotalArrangeTrackCount();
        std::vector<int> next;
        next.reserve((size_t) count);
        for (const int id : arrangeTrackOrder)
            if (id >= 0 && id < count && std::find(next.begin(), next.end(), id) == next.end())
                next.push_back(id);
        for (int id = 0; id < count; ++id)
            if (std::find(next.begin(), next.end(), id) == next.end())
                next.push_back(id);
        arrangeTrackOrder.swap(next);
    }
    int getLogicalTrackAtDisplayRow(int displayRow) const noexcept
    {
        if (displayRow < 0 || displayRow >= getTotalArrangeTrackCount()) return -1;
        if ((int) arrangeTrackOrder.size() != getTotalArrangeTrackCount()) return displayRow;
        return arrangeTrackOrder[(size_t) displayRow];
    }
    int getDisplayRowForLogicalTrack(int logicalTrack) const noexcept
    {
        if (logicalTrack < 0 || logicalTrack >= getTotalArrangeTrackCount()) return -1;
        if ((int) arrangeTrackOrder.size() != getTotalArrangeTrackCount()) return logicalTrack;
        const auto it = std::find(arrangeTrackOrder.begin(), arrangeTrackOrder.end(), logicalTrack);
        return it == arrangeTrackOrder.end() ? logicalTrack : (int) std::distance(arrangeTrackOrder.begin(), it);
    }
    bool moveArrangeTrackToDisplayRow(int logicalTrack, int destinationRow)
    {
        reconcileArrangeTrackOrder();
        const int from = getDisplayRowForLogicalTrack(logicalTrack);
        if (from < 0 || destinationRow < 0 || destinationRow >= (int) arrangeTrackOrder.size()
            || from == destinationRow) return false;
        arrangeTrackOrder.erase(arrangeTrackOrder.begin() + from);
        arrangeTrackOrder.insert(arrangeTrackOrder.begin() + destinationRow, logicalTrack);
        return true;
    }
    // Mixer omits MIDI-only lanes but preserves the relative ARRANGE order.
    int getArrangeMixerLogicalTrack(int mixerSlot) const noexcept
    {
        int slot = 0;
        for (int row = 0; row < getTotalArrangeTrackCount(); ++row)
        {
            const int logical = getLogicalTrackAtDisplayRow(row);
            const bool isAudio = logical >= 0 && logical < getAudioTrackCount();
            const bool isInstrument = logical >= getAudioTrackCount() + getMidiTrackCount()
                && logical < getTotalArrangeTrackCount();
            if (isAudio || isInstrument)
            {
                if (slot == mixerSlot) return logical;
                ++slot;
            }
        }
        return -1;
    }
    std::vector<int> arrangeTrackOrder;
    LibertyTrackFolders::Model trackFolders;
    mutable std::vector<LibertyTrackFolders::VisualRow> visualRows;
    mutable std::vector<int> visualOrder;
    mutable std::uint64_t visualFolderVersion=0;
    mutable int visualAudio=-1,visualMidi=-1,visualInstrument=-1;
    // Stable presentation IDs (A, M, I, B) for the Console de mixage.
    // Does not mutate audio, MIDI, instrument or clip identity.
    juce::StringArray mixerStripOrder;
    int draggingArrangeTrack = -1;
    int arrangeDropDisplayRow = -1;

    static constexpr int transportHeight = 76;
    static constexpr int trackRulerHeight = 32;
    struct DockResizeHandle final : juce::Component
    {
        std::function<void(int)> onDragDelta;
        int startScreenY = 0;
        std::function<void()> onStart;
        void mouseEnter(const juce::MouseEvent&) override { setMouseCursor(juce::MouseCursor::UpDownResizeCursor); }
        void mouseMove(const juce::MouseEvent&) override { setMouseCursor(juce::MouseCursor::UpDownResizeCursor); }
        void mouseDown(const juce::MouseEvent& e) override
        {
            startScreenY = e.getScreenY();
            if (onStart) onStart();
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (onDragDelta) onDragDelta(startScreenY - e.getScreenY());
        }
    };
    // Dedicated input surface above full-window overlays. It intercepts only
    // the actual mini-mixer strips, leaving editor tabs and dock resizing free.
    class DockMixerInputLayer final : public juce::Component
    {
    public:
        explicit DockMixerInputLayer(MainComponent& parent) : owner(parent) { setInterceptsMouseClicks(true, false); }
        bool hitTest(int x, int y) override
        {
            if (!owner.dockMixerMode)
                return false;
            const int count = owner.getAudioTrackCount() + owner.getInstrumentTrackCount();
            for (int i = 0; i <= count; ++i)
                if (juce::Rectangle<int>(220 + i * 125 - owner.mixerHorizontalOffset, 12, 116, juce::jmax(1, getHeight() - 22)).contains(x, y))
                    return true;
            return false;
        }
        void mouseDown(const juce::MouseEvent& e) override
        {
            // The second press of a double-click must not first move the fader.
            resettingFader = e.getNumberOfClicks() >= 2
                && owner.resetDockMixerFaderOnDoubleClick(e.getEventRelativeTo(&owner));
            if (!resettingFader) owner.handleMixerMouse(e.getEventRelativeTo(&owner));
        }
        void mouseDoubleClick(const juce::MouseEvent& e) override
        {
            if (!resettingFader)
                resettingFader = owner.resetDockMixerFaderOnDoubleClick(
                    e.getEventRelativeTo(&owner));
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (resettingFader) return;
            // Mute/Solo are click actions, not continuous drag actions.
            const auto down = e.getMouseDownPosition();
            const int localY = down.y;
            if (localY >= 44 && localY < 64) return;
            owner.handleMixerMouse(e.getEventRelativeTo(&owner));
        }
        void mouseUp(const juce::MouseEvent&) override { resettingFader = false; }
    private:
        MainComponent& owner;
        bool resettingFader = false;
    };
    // One dock navigation hit layer: same 32px-spaced geometry as paint().
    // A single owner receives the clicks instead of separate painted and
    // interactive elements whose positions can drift apart.
    void activateDockTab(int index);
    class DockNavigationHitLayer final : public juce::Component
    {
    public:
        explicit DockNavigationHitLayer(MainComponent& parent) : owner(parent)
        {
            setInterceptsMouseClicks(true, false);
        }
        bool hitTest(int x, int y) override
        {
            if (owner.dockCollapsed || x < 8 || x >= 156) return false;
            for (int i = 0; i < 4; ++i)
                if (y >= 12 + i * 32 && y < 40 + i * 32) return true;
            return false;
        }
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) return;
            const int index = (e.y - 12) / 32;
            if (index >= 0 && index < 4) owner.activateDockTab(index);
        }
    private:
        MainComponent& owner;
    };
    DockNavigationHitLayer dockNavigationHitLayer { *this };
    DockMixerInputLayer dockMixerInputLayer { *this };
    juce::ScrollBar mixerHorizontalScrollBar { false };
    int mixerHorizontalOffset = 0;
    void scrollBarMoved(juce::ScrollBar* bar, double newRangeStart) override
    {
        if (bar == &mixerHorizontalScrollBar)
        {
            mixerHorizontalOffset = juce::jmax(0, (int) std::lround(newRangeStart));
            repaint();
        }
    }
    void updateMixerHorizontalScrollBar()
    {
        const int channelCount = getAudioTrackCount() + getInstrumentTrackCount() + 1;
        const int viewportWidth = juce::jmax(1, getWidth() - 220);
        const int contentWidth = channelCount * 125;
        const int maximumOffset = juce::jmax(0, contentWidth - viewportWidth);
        mixerHorizontalOffset = juce::jlimit(0, maximumOffset, mixerHorizontalOffset);
        const bool show = dockMixerMode && maximumOffset > 0;
        mixerHorizontalScrollBar.setVisible(show);
        mixerHorizontalScrollBar.setBounds(220, getHeight() - 13,
                                          juce::jmax(0, getWidth() - 228), 9);
        mixerHorizontalScrollBar.setRangeLimits(0.0, (double)juce::jmax(contentWidth, viewportWidth));
        mixerHorizontalScrollBar.setCurrentRange((double)mixerHorizontalOffset, (double)viewportWidth,
                                                juce::dontSendNotification);
        mixerHorizontalScrollBar.setSingleStepSize(125.0);
        if (show) mixerHorizontalScrollBar.toFront(false);
    }

    DockResizeHandle dockResizeHandle;
    // Audio dock navigation state (display-only; no changes to audio samples).
    double audioDockZoom = 1.0;
    double audioDockScroll = 0.0;
    bool audioDockSnapEnabled = true;
    bool audioDockTransientEnabled = false;
    double audioDockTransientSensitivity = 50.0;
    void refreshAudioDockTransientMarkers(int track);
    std::map<int, std::vector<double>> audioDockAutomaticMarkers;
    int audioDockSnapDivision = 4; // Subdivisions per beat: 1, 2, 4, 8, 16.
    int draggingDockWarpMarker = -1;
    int draggingDockWarpTrack = -1;
    double snapAudioDockWarpTime(double seconds, int track) const;
    void showAudioDockSnapDialog();

    int audioDockTimeFormat = 3; // Default: bars/beats.
    void showAudioDockTimeFormatDialog();
    bool audioDockLoopEnabled = false;
    double audioDockLoopStartFraction = 0.0;
    double audioDockLoopEndFraction = 1.0;
    int draggingAudioDockLoopMarker = 0;
    bool draggingAudioDockNavigator = false; // 1 start, 2 end.

    double audioSelectionStart = 0.0, audioSelectionEnd = 0.0;
    bool audioSelectionActive = false, draggingAudioSelection = false;
    int audioSelectionDragHandle = 0; // 0: new selection, 1: start, 2: end
    double snapAudioDockFraction(double fraction) const;
    int audioSelectionTrack = -1;
    // Non-destructive clip boundaries in the audio dock (display state only).
    double audioClipStartFraction = 0.0, audioClipEndFraction = 1.0;
    int audioClipBoundaryTrack = -1;
    int selectedExtraAudioClipTrack = -1;
    juce::String selectedExtraAudioClipId;
    int draggingAudioClipBoundary = 0; // 0 none, 1 start, 2 end
    struct AudioDockClipBounds { double start = 0.0, end = 1.0; };
    std::map<std::pair<int, std::uint64_t>, AudioDockClipBounds> audioDockClipBoundsByContent;
    std::uint64_t audioClipBoundaryRevision = 0;
    void saveAudioDockClipBounds();
    void restoreAudioDockClipBounds(int track);
    // Serializable representation for eventual project-file integration.
    juce::ValueTree exportAudioDockClipBounds() const;
    void importAudioDockClipBounds(const juce::ValueTree& tree);
    juce::Rectangle<int> getAudioDockWaveBounds() const;
    double audioDockFractionAt(int x) const;
    int mixerHeight = 492;
    bool dockCollapsed = false;
    juce::TextButton dockVisibilityButton;
    bool draggingDockHeight = false;
    int dockDragStartY = 0;
    int dockDragStartHeight = 492;
    static constexpr int trackHeaderWidth = 330;
    int getArrangeTop() const noexcept { return transportHeight + trackRulerHeight; }
    int getMixerTop() const noexcept { return juce::jmax(getArrangeTop(), getHeight() - (dockCollapsed ? 32 : mixerHeight)); }
    juce::Rectangle<int> getArrangeRowsBounds() const noexcept
    {
        return { 0, getArrangeTop(), getWidth(), juce::jmax(0, getMixerTop() - getArrangeTop()) };
    }

    void saveStepSequencers(juce::XmlElement& root) const;
    void loadStepSequencers(const juce::XmlElement& root);

    bool commitInstrumentStepSequencerToMidiClip(int instrumentIndex, int midiTrack = 0)
    {
        const auto* pattern = getInstrumentStepSequencer(instrumentIndex);
        if (pattern == nullptr || midiTrack < 0 || midiTrack >= getMidiTrackCount()) return false;
        auto notes = LibertyStepSequencer::render(*pattern, 0);
        if (notes.empty()) return false;
        const auto lengthTicks = LibertyStepSequencer::getCycleLengthTicks(*pattern);
        if (lengthTicks <= 0) return false;
        const auto lengthSeconds = juce::jmax(0.001, MidiEngine::tickToSeconds(lengthTicks, tempoBpm));
        return commitLibertySequencerMidiClip(*this, notes, midiTrack, playheadSeconds, lengthSeconds);
    }

    void publishPianoRollControllers() noexcept
    {
        const int lane = getSelectedPianoInstrumentLane();
        if (lane >= 0 && lane < getInstrumentTrackCount())
            audioEngine.setInstrumentTrackControllers(lane, midiEngine.getControllerEventsCopy(), tempoBpm);
    }

    void updateMidiClipTiming() noexcept
    {
        const auto notes = midiEngine.getNotesCopy();
        if (notes.empty())
        {
            audioEngine.setMidiNotes(notes, midiClipStartSeconds, midiClipLengthSeconds, tempoBpm);
            audioEngine.setProjectExtraLengthSeconds(0.0);
            return;
        }
        const double secondsPerBeat = 60.0 / juce::jmax(1.0, tempoBpm) * (4.0 / static_cast<double>(juce::jmax(1, timeSignatureDenominator)));
        const double secondsPerMeasure = secondsPerBeat * static_cast<double>(juce::jmax(1, timeSignatureNumerator));
        double noteEndSeconds = 0.0;
        for (const auto& note : notes)
            noteEndSeconds = juce::jmax(noteEndSeconds, MidiEngine::tickToSeconds(note.startTick + note.lengthTicks, tempoBpm));
        if (!midiClipLengthUserDefined)
        {
            const auto requiredMeasures = std::ceil(juce::jmax(secondsPerMeasure, noteEndSeconds) / secondsPerMeasure);
            const auto requiredLength = juce::jmax(secondsPerMeasure, requiredMeasures * secondsPerMeasure);
            if (requiredLength > midiClipLengthSeconds + 0.000001)
                midiClipLengthSeconds = requiredLength;
        }
        audioEngine.setMidiNotes(notes, midiClipStartSeconds, midiClipLengthSeconds, tempoBpm);
        audioEngine.setProjectExtraLengthSeconds(midiClipStartSeconds + midiClipLengthSeconds);
    }

    void setMidiClipLengthFromProject(double lengthSeconds) noexcept
    {
        midiClipLengthSeconds = juce::jmax(0.0, lengthSeconds);
        midiClipLengthUserDefined = true;
    }

private:
    std::array<juce::String,AudioEngine::maxMixerBuses> mixerBusNames{};
    std::array<int,AudioEngine::maxMixerBuses> mixerBusColourIds{};
    juce::String mixerMasterName{"MASTER"};
    int mixerMasterColourId=0;
    int headerGainDragTrack = -1;
    class AudioSettingsWindow final : public juce::DocumentWindow
    {
        class AudioSettingsContent final : public juce::Component, private juce::Timer
        {
        class AudioControlsLookAndFeel final : public juce::LookAndFeel_V4
        {
        public:
            AudioControlsLookAndFeel()
            {
                setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff1d2935));
                setColour(juce::ComboBox::textColourId, juce::Colour(0xfff0f6f8));
                setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff314553));
                setColour(juce::ComboBox::arrowColourId, juce::Colour(0xff65e0dc));
                setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1d2935));
                setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff286674));
                setColour(juce::TextButton::textColourOffId, juce::Colour(0xfff0f6f8));
                setColour(juce::TextButton::textColourOnId, juce::Colours::white);
                setColour(juce::Label::textColourId, juce::Colour(0xffd6e4ed));
                setColour(juce::ToggleButton::textColourId, juce::Colour(0xffd6e4ed));
                setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff141e28));
                setColour(juce::ListBox::outlineColourId, juce::Colour(0xff314553));
                setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff1d2935));
                setColour(juce::PopupMenu::textColourId, juce::Colour(0xfff0f6f8));
                setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xff286674));
                setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
                setColour(juce::ScrollBar::thumbColourId, juce::Colour(0xff427e89));
                setColour(juce::ScrollBar::trackColourId, juce::Colour(0xff141e28));

            }

            void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                      const juce::Colour&, bool isOver, bool isDown) override
            {
                const auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
                const auto fill = isDown ? juce::Colour(0xff286674)
                    : isOver ? juce::Colour(0xff263c49) : juce::Colour(0xff1d2935);
                g.setColour(fill);
                g.fillRoundedRectangle(bounds, 7.0f);
                g.setColour(juce::Colour(button.hasKeyboardFocus(true)
                    ? 0xff65e0dc : 0xff314553));
                g.drawRoundedRectangle(bounds, 7.0f, 1.0f);
            }

            void drawToggleButton(juce::Graphics& g, juce::ToggleButton& button,
                                  bool isOver, bool isDown) override
            {
                const auto area = button.getLocalBounds().toFloat();
                const float side = juce::jmin(18.0f, juce::jmax(0.0f, area.getHeight() - 4.0f));
                const juce::Rectangle<float> check(2.0f, (area.getHeight() - side) * 0.5f,
                                                    side, side);
                g.setColour(button.getToggleState() ? juce::Colour(0xff286674)
                    : juce::Colour(isDown ? 0xff263c49 : 0xff1d2935));
                g.fillRoundedRectangle(check, 4.0f);
                g.setColour(juce::Colour(isOver || button.hasKeyboardFocus(true)
                    ? 0xff65e0dc : 0xff516878));
                g.drawRoundedRectangle(check.reduced(0.5f), 4.0f, 1.3f);
                if (button.getToggleState())
                {
                    juce::Path tick;
                    tick.startNewSubPath(check.getX() + 4.0f, check.getCentreY());
                    tick.lineTo(check.getX() + 7.5f, check.getBottom() - 4.0f);
                    tick.lineTo(check.getRight() - 3.0f, check.getY() + 4.0f);
                    g.setColour(juce::Colour(0xfff0f6f8));
                    g.strokePath(tick, juce::PathStrokeType(1.8f));
                }
                g.setColour(button.findColour(juce::ToggleButton::textColourId));
                g.setFont(juce::Font(14.0f));
                g.drawFittedText(button.getButtonText(),
                    juce::Rectangle<int>((int) (check.getRight() + 8.0f), 0,
                        juce::jmax(0, button.getWidth() - (int) check.getRight() - 10),
                        button.getHeight()),
                    juce::Justification::centredLeft, 1);
            }

            void drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                              int, int, int, int, juce::ComboBox& box) override
            {
                auto bounds = juce::Rectangle<float>(0.5f, 0.5f,
                    (float) juce::jmax(0, width - 1), (float) juce::jmax(0, height - 1));
                g.setColour(juce::Colour(isButtonDown ? 0xff263c49 : 0xff1d2935));
                g.fillRoundedRectangle(bounds, 7.0f);
                g.setColour(juce::Colour(box.hasKeyboardFocus(true) ? 0xff65e0dc : 0xff314553));
                g.drawRoundedRectangle(bounds, 7.0f, 1.2f);
                const float cx = (float) width - 17.0f;
                const float cy = (float) height * 0.5f;
                juce::Path arrow;
                arrow.startNewSubPath(cx - 4.0f, cy - 2.0f);
                arrow.lineTo(cx, cy + 2.0f);
                arrow.lineTo(cx + 4.0f, cy - 2.0f);
                g.setColour(juce::Colour(0xff65e0dc));
                g.strokePath(arrow, juce::PathStrokeType(1.8f,
                    juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        };
        static void translateAudioControls(juce::Component& parent)
        {
            for (int i = 0; i < parent.getNumChildComponents(); ++i)
            {
                if (auto* child = parent.getChildComponent(i))
                {
                    if (auto* label = dynamic_cast<juce::Label*>(child))
                    {
                        const auto original = label->getText().trim();
                        if (original == "Output:")
                            label->setText("Sortie :", juce::dontSendNotification);
                        else if (original == "Input:")
                            label->setText(juce::String("Entr")
                                + juce::String::charToString((juce::juce_wchar) 0x00E9)
                                + "e :", juce::dontSendNotification);
                        else if (original == "Sample rate:")
                            label->setText(juce::String("Fr")
                                + juce::String::charToString((juce::juce_wchar) 0x00E9)
                                + "quence :", juce::dontSendNotification);
                        else if (original == "Audio buffer size:")
                            label->setText("Taille du buffer :", juce::dontSendNotification);
                        else if (original == "MIDI Output:")
                            label->setText("Sortie MIDI :", juce::dontSendNotification);
                        else if (original == "Active output channels:")
                            label->setText("Canaux de sortie :", juce::dontSendNotification);
                        else if (original == "Active input channels:")
                            label->setText(juce::String("Canaux d'entr")
                                + juce::String::charToString((juce::juce_wchar) 0x00E9)
                                + "e :", juce::dontSendNotification);
                        else if (original == "MIDI Input:")
                            label->setText(juce::String("Entr")
                                + juce::String::charToString((juce::juce_wchar) 0x00E9)
                                + "e MIDI :", juce::dontSendNotification);
                    }
                    else if (auto* button = dynamic_cast<juce::TextButton*>(child))
                    {
                        if (button->getButtonText() == "Test")
                            button->setButtonText("Tester");
                    }
                    translateAudioControls(*child);
                }
            }
        }
        AudioControlsLookAndFeel controlsLookAndFeel;
        public:
            explicit AudioSettingsContent(AudioEngine& engine) : audioEngine(engine)
            {
                midiInputLabel.setText(juce::String("Entr") + juce::String::charToString((juce::juce_wchar) 0x00E9) + "e MIDI :", juce::dontSendNotification);
                midiInputLabel.setColour(juce::Label::textColourId, juce::Colour(0xffe4f0f5));
                addAndMakeVisible(midiInputLabel);
                midiInputBox.setLookAndFeel(&controlsLookAndFeel);
                midiInputBox.onChange = [this]
                {
                    const int index = midiInputBox.getSelectedId() - 1;
                    if (index >= 0 && index < (int)midiInputIdentifiers.size())
                        audioEngine.selectMidiInput(midiInputIdentifiers[(size_t)index]);
                };
                addAndMakeVisible(midiInputBox);
                midiOutputLabel.setText("Sortie MIDI :", juce::dontSendNotification);
                addAndMakeVisible(midiOutputLabel);
                midiOutputBox.setLookAndFeel(&controlsLookAndFeel);
                midiOutputBox.onChange = [this]
                {
                    const int index = midiOutputBox.getSelectedId() - 1;
                    if (index >= 0 && index < (int)midiOutputIdentifiers.size())
                        audioEngine.getDeviceManager().setDefaultMidiOutputDevice(midiOutputIdentifiers[(size_t)index]);
                };
                addAndMakeVisible(midiOutputBox);
                refreshMidiInputs();
                refreshMidiOutputs();
                selector = std::make_unique<juce::AudioDeviceSelectorComponent>(
                    engine.getDeviceManager(), 0, 2, 1, 2, false, false, false, false);
                selector->setLookAndFeel(&controlsLookAndFeel);
                // Localise only known static labels in the JUCE selector.
                // Device names and dynamic values must never be modified.
                translateAudioControls(*selector);
                viewport.setViewedComponent(selector.get(), false);
                viewport.setScrollBarsShown(true, false);
                viewport.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
                viewport.setScrollBarThickness(9);
                viewport.setLookAndFeel(&controlsLookAndFeel);
                addAndMakeVisible(viewport);
                for(auto* button:{&measureButton,&copyButton}){
                    button->setLookAndFeel(&controlsLookAndFeel);
                    addAndMakeVisible(*button);
                }
                measureButton.onClick=[this]{ refreshMeasurement(true); };
                copyButton.onClick=[this]{
                    refreshMeasurement(false);
                    if(report.isEmpty())return;
                    juce::SystemClipboard::copyTextToClipboard(report);
                    copyButton.setButtonText(juce::String::fromUTF8("Bilan copié"));
                };
                copyButton.setEnabled(false);
                setSize(760, 650);
                startTimerHz(1);
            }

            ~AudioSettingsContent() override
            {
                // Disconnect before the look-and-feel member is destroyed.
                stopTimer();
                measureButton.setLookAndFeel(nullptr);
                copyButton.setLookAndFeel(nullptr);
                viewport.setViewedComponent(nullptr, false);
                viewport.setLookAndFeel(nullptr);
                selector->setLookAndFeel(nullptr);
                midiInputBox.setLookAndFeel(nullptr);
                midiOutputBox.setLookAndFeel(nullptr);
            }

            void paint(juce::Graphics& g) override
            {
                g.fillAll(juce::Colour(0xff0f141b));
                const int w = getWidth();
                g.setColour(juce::Colour(0xff65e0dc));
                // Sliders icon, entirely inside its own 28px-wide region.
                for (int i = 0; i < 2; ++i)
                {
                    const float y = 31.0f + (float)i * 12.0f;
                    g.drawLine(20.0f, y, 43.0f, y, 2.0f);
                    g.fillEllipse((i == 0 ? 32.0f : 25.0f), y - 3.0f, 6.0f, 6.0f);
                }
                g.setColour(juce::Colour(0xfff0f6f8));
                g.setFont(juce::Font(22.0f, juce::Font::plain));
                // Use a Unicode code point for È, independent of source-file encoding.
                const juce::String heading = juce::String("PARAM")
                    + juce::String::charToString((juce::juce_wchar) 0x00C8) + "TRES AUDIO ET MIDI";
                g.drawFittedText(heading, 55, 17, juce::jmax(0, w - 70), 43,
                                 juce::Justification::centredLeft, 1);

                const auto panel = juce::Rectangle<float>(18.0f, 80.0f,
                                                           (float)juce::jmax(0, w - 36), 80.0f);
                g.setColour(juce::Colour(0xff1d2935));
                g.fillRoundedRectangle(panel, 11.0f);
                g.setColour(juce::Colour(0xff314553));
                g.drawRoundedRectangle(panel.reduced(0.5f), 11.0f, 1.2f);
                g.setColour(juce::Colour(0xff65e0dc));
                g.fillRoundedRectangle(38.0f, 107.0f, 4.0f, 27.0f, 2.0f);
                g.setColour(juce::Colour(0xfff0f6f8));
                g.setFont(juce::Font(19.0f, juce::Font::bold));
                const juce::String panelTitle = juce::String("CONFIGURATION AUDIO ET MIDI");
                g.drawFittedText(panelTitle, 56, 100, juce::jmax(0, w - 78), 42,
                                 juce::Justification::centredLeft, 1);
                // A dedicated recessed bay for the live device selector.
                // The selector remains an actual JUCE child component on top.
                const auto deviceBay = juce::Rectangle<float>(18.0f, 173.0f,
                    (float) juce::jmax(0, w - 36),
                    (float) juce::jmax(0, getHeight() - 190));
                g.setColour(juce::Colour(0xff141e28));
                g.fillRoundedRectangle(deviceBay, 11.0f);
                g.setColour(juce::Colour(0xff314553));
                g.drawRoundedRectangle(deviceBay.reduced(0.5f), 11.0f, 1.0f);
                // Clearly visible section header, separated from interactive JUCE controls.
                g.setColour(juce::Colour(0xff65e0dc));
                g.fillRoundedRectangle(37.0f, 194.0f, 3.0f, 19.0f, 1.5f);
                g.setColour(juce::Colour(0xffe4f0f5));
                g.setFont(juce::Font(15.0f, juce::Font::bold));
                const juce::String deviceHeading = juce::String("P")
                    + juce::String::charToString((juce::juce_wchar) 0x00C9)
                    + "RIPH" + juce::String::charToString((juce::juce_wchar) 0x00C9)
                    + "RIQUES ET LATENCE";
                g.drawFittedText(deviceHeading, 50, 187,
                    juce::jmax(0, w - 90), 32, juce::Justification::centredLeft, 1);
                g.setColour(juce::Colour(0xff314553));
                g.drawLine(37.0f, 226.0f, (float) juce::jmax(37, w - 37), 226.0f, 1.0f);
                const int y=getHeight()-65;
                g.setColour(juce::Colour(0xff314553));
                g.drawLine(37.f,float(y),float(w-37),float(y));
                g.setColour(juce::Colour(warning?0xffffc274:0xff65e0dc));
                g.setFont(juce::Font(13.f,juce::Font::bold));
                g.drawFittedText(status,37,y+4,w-336,18,juce::Justification::centredLeft,1);
                g.setFont(juce::Font(12.f));
                g.setColour(juce::Colour(0xffd6e4ed));
                g.drawFittedText(detail,37,y+22,w-336,18,juce::Justification::centredLeft,1);

                // Bottom accent is inside the bay, away from all interactive controls.
                const float railY = (float) getHeight() - 20.0f;
                if (railY > deviceBay.getY() + 24.0f)
                {
                    g.setColour(juce::Colour(0xff65e0dc).withAlpha(0.45f));
                    g.fillRoundedRectangle(36.0f, railY,
                        (float) juce::jmax(0, juce::jmin(112, w - 72)), 2.0f, 1.0f);
                }


            }

            void resized() override
            {
                // Preserve the fully operational JUCE audio-device selector.
                const int availableWidth = juce::jmax(0, getWidth() - 60);
                const int availableHeight = juce::jmax(0, getHeight() - 319);
                midiInputLabel.setBounds(37, 234, 255, 28);
                midiInputBox.setBounds(300, 234, juce::jmax(160, getWidth() - 340), 28);
                midiOutputLabel.setBounds(37, 270, 255, 28);
                midiOutputBox.setBounds(300, 270, juce::jmax(160, getWidth() - 340), 28);
                viewport.setBounds(30, 310, availableWidth, juce::jmax(0, availableHeight - 72));
                measureButton.setBounds(getWidth()-286,getHeight()-59,125,32);
                copyButton.setBounds(getWidth()-154,getHeight()-59,118,32);
                translateAudioControls(*selector);
                // JUCE lays out the audio controls internally; allow scrolling
                // instead of clipping controls at smaller window sizes.
                // The dialog's minimum width already guarantees sufficient
                // space for the selector. Fit it to the viewport to avoid
                // horizontal overflow and reserve room for the scroll bar.
                // Keep the selector's internal layout tall enough for all
                // device, channel, sample-rate, buffer and MIDI controls.
                // A slightly larger content height provides breathing room
                // without forcing a scrollbar when the window is spacious.
                // JUCE's device selector contains several vertically stacked
                // controls whose visibility depends on the active device.
                // Keep enough scrollable content height for the bottom controls.
                selector->setSize(juce::jmax(0, availableWidth - 12),
                                  juce::jmax(520, availableHeight));
                // Clamp the scroll offset to the actual visible viewport area,
                // which may shrink when the vertical scrollbar is displayed.
                const int visibleWidth = viewport.getViewWidth();
                const int visibleHeight = viewport.getViewHeight();
                viewport.setViewPosition(
                    juce::jlimit(0, juce::jmax(0, selector->getWidth() - visibleWidth),
                                 viewport.getViewPositionX()),
                    juce::jlimit(0, juce::jmax(0, selector->getHeight() - visibleHeight),
                                 viewport.getViewPositionY()));
            }
        private:
            void timerCallback() override
            {
                // JUCE may rebuild its device controls after hardware changes.
                // Re-apply only translations of recognised static English labels.
                if (selector != nullptr && isShowing()){
                    translateAudioControls(*selector);
                    refreshMeasurement(false);
                }else if(measuring){
                    // Continue sampling the driver while the operator uses
                    // the mixer. Do not rebuild a hidden report every second.
                    auto* device=audioEngine.getDeviceManager().getCurrentAudioDevice();
                    xrunTracker.observe(device?device->getXRunCount():-1);
                }
                refreshMidiInputs();
                refreshMidiOutputs();
            }

            LibertyCpu::DevicePoint marker;
            LibertyCpu::XRunTracker xrunTracker;
            juce::TextButton measureButton{"Nouvelle mesure"},copyButton{"Copier le bilan"};
            juce::String status=juce::String::fromUTF8("Temps réel  /  Mix Advisor");
            juce::String detail=juce::String::fromUTF8("Lancez une mesure avant la capture et l’écoute A/B.");
            juce::String report;
            bool measuring=false,warning=false;
            void refreshMeasurement(bool begin)
            {
                if(!begin&&!measuring)return;
                LibertyCpu::DevicePoint now;
                now.starts=audioEngine.getDeviceStartCount();
                now.stops=audioEngine.getDeviceStopCount();
                auto* device=audioEngine.getDeviceManager().getCurrentAudioDevice();
                now.rate=audioEngine.getSampleRate();
                now.frames=audioEngine.getBufferSize();
                now.outputs=audioEngine.getOutputChannels();
                now.cpu=audioEngine.getCpuPerformance();
                now.capture=audioEngine.captureActivity();
                now.preview=audioEngine.previewActivity();
                now.oversized=audioEngine.getOversizedCallbackCount();
                now.captures=audioEngine.musesPrePostTap().deliveredCount();
                auto& monitor=audioEngine.musesMonitor();
                now.pre=monitor.renderedFrames(false);
                now.post=monitor.renderedFrames(true);
                now.switches=monitor.renderedSwitches();
                now.comparedCapture=monitor.lastComparedCapture();
                now.xruns=xrunTracker.observe(device?device->getXRunCount():-1,begin);
                now.running=device && audioEngine.isAudioDeviceRunning() &&
                    now.starts==audioEngine.getDeviceStartCount() &&
                    now.stops==audioEngine.getDeviceStopCount();
                if(begin)marker=now;
                LibertyCpu::DeviceInterval d;
                measuring=LibertyCpu::measureInterval(marker,now,d);
                report.clear();
                copyButton.setButtonText("Copier le bilan");
                warning=!measuring||d.misses||d.oversized||d.xruns>0||xrunTracker.lostContinuity();
                const auto tr=[](const char* t){return juce::String::fromUTF8(t);};
                const auto num=[](std::uint64_t x){return juce::String((juce::int64)x);};
                if(!measuring){
                    status=tr("Mesure interrompue");
                    detail=tr("Vérifiez la sortie audio et relancez la mesure.");
                }else if(!d.hasData()){
                    status=tr("Mesure en cours");
                    detail=tr("En attente des premiers blocs audio…");
                }else{
                    const auto xr=xrunTracker.lostContinuity()?tr("indéterminés"):
                        d.xruns<0?tr("indisponible"):juce::String(d.xruns);
                    status=num(d.blocks)+tr(" blocs   ·   Dépassements ")+num(d.misses)+tr("   ·   XRuns ")+xr;
                    detail=tr("Captures ")+num(d.captures)+tr("   ·   A ")+juce::String(d.pre/now.rate,2)
                        +tr(" s   ·   B ")+juce::String(d.post/now.rate,2)+tr(" s   ·   Bascules ")+num(d.switches);
                    report=tr("Liberty DAW — Mix Advisor / Mesure locale\n");
                    report<<juce::Time::getCurrentTime().toISO8601(true)<<"\n"
                          <<device->getTypeName()<<" / "<<device->getName()<<"\n"
                          <<juce::String(now.rate,1)<<" Hz, "<<now.frames<<tr(" échantillons, ")
                          <<now.outputs<<" sorties\n"
                          <<tr("Latences déclarées en échantillons, entrée ")<<audioEngine.getInputLatencySamples()
                          <<tr(", sortie ")<<audioEngine.getOutputLatencySamples()<<"\n"
                          <<status<<"\n"<<detail<<"\n";
                    if(xrunTracker.lostContinuity())
                        report<<tr("XRuns observés avant interruption du compteur ")<<xrunTracker.observedBeforeGap()
                              <<tr(". Total inconnu. Relancez une mesure.\n");
                    report
                          <<tr("Pendant la capture PRE/POST, blocs hors délai ")<<num(d.capture.overruns)
                          <<" / "<<num(d.capture.blocks)<<"\n"
                          <<tr("Pendant la préécoute A/B, blocs hors délai ")<<num(d.preview.overruns)
                          <<" / "<<num(d.preview.blocks)<<"\n"
                          <<(d.includesComparison()?tr("Signal confirmé en A et en B hors transition sur la même capture.")
                                                   :tr("Essai incomplet. Capturez puis écoutez A et B sur le même extrait, volume ouvert."))
                          <<"\n"
                          <<tr("Temps audio cumulé ")<<juce::String(double(d.budgetNs)*1.e-9,3)<<" s\n"
                          <<tr("Temps moyen du moteur en % du délai ")<<juce::String(d.averagePercent(),3)<<" %\n"
                          <<tr("Blocs au-delà de la capacité préparée ")<<num(d.oversized)<<"\n"
                          <<tr("Les dépassements concernent le bloc audio entier. XRuns fournis par le pilote.\n")
                          <<tr("Durées A/B rendues, transitions incluses. Sortie physique non vérifiée.");
                }
                copyButton.setEnabled(measuring&&d.hasData());
                repaint(0,getHeight()-65,getWidth(),65);
            }

            void refreshMidiOutputs()
            {
                const auto devices = juce::MidiOutput::getAvailableDevices();
                midiOutputIdentifiers.clear();
                midiOutputBox.clear(juce::dontSendNotification);
                for (const auto& device : devices)
                {
                    midiOutputIdentifiers.push_back(device.identifier);
                    midiOutputBox.addItem(device.name, (int)midiOutputIdentifiers.size());
                }
                const auto selected = audioEngine.getDeviceManager().getDefaultMidiOutputIdentifier();
                int selectedId = 0;
                for (int i = 0; i < (int)midiOutputIdentifiers.size(); ++i)
                    if (midiOutputIdentifiers[(size_t)i] == selected) selectedId = i + 1;
                midiOutputBox.setSelectedId(selectedId, juce::dontSendNotification);
                midiOutputBox.setTextWhenNothingSelected("Choisir une sortie MIDI");
            }

            void refreshMidiInputs()
            {
                const auto devices = juce::MidiInput::getAvailableDevices();
                bool same = (int)midiInputIdentifiers.size() == devices.size();
                if (same)
                    for (int i = 0; i < devices.size(); ++i)
                        if (midiInputIdentifiers[(size_t)i] != devices[i].identifier) same = false;
                if (!same)
                {
                    midiInputIdentifiers.clear();
                    midiInputBox.clear(juce::dontSendNotification);
                    for (const auto& device : devices)
                    {
                        midiInputIdentifiers.push_back(device.identifier);
                        midiInputBox.addItem(device.name, (int)midiInputIdentifiers.size());
                    }
                }
                int selectedId = 0;
                for (int i = 0; i < (int)midiInputIdentifiers.size(); ++i)
                    if (midiInputIdentifiers[(size_t)i] == audioEngine.getSelectedMidiInput())
                        selectedId = i + 1;
                midiInputBox.setSelectedId(selectedId, juce::dontSendNotification);
                midiInputBox.setTextWhenNothingSelected(devices.isEmpty() ? "Aucune entrée MIDI" : "Choisir une entrée MIDI");
            }
            AudioEngine& audioEngine;
            juce::Label midiInputLabel;
            juce::ComboBox midiInputBox;
            juce::Label midiOutputLabel;
            juce::ComboBox midiOutputBox;
            std::vector<juce::String> midiInputIdentifiers;
            std::vector<juce::String> midiOutputIdentifiers;
            juce::Viewport viewport;
            std::unique_ptr<juce::AudioDeviceSelectorComponent> selector;
        };
    public:
        explicit AudioSettingsWindow(AudioEngine& engine)
            : juce::DocumentWindow(juce::String("Liberty - Param")
                + juce::String::charToString((juce::juce_wchar) 0x00E8)
                + "tres audio et MIDI", juce::Colour(0xff0f141b), juce::DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar(true);
            setContentOwned(new AudioSettingsContent(engine), true);
            setResizable(true, true);
            setResizeLimits(680, 620, 1400, 1100);
            centreWithSize(760, 650);
            setVisible(false);
        }
        void closeButtonPressed() override { setVisible(false); }
    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioSettingsWindow)
    };
    class TempoControls final : public juce::Component
    {
    public:
        explicit TempoControls(MainComponent* ownerIn) : owner(ownerIn)
        {
            tempoButton.setButtonText("120.00 BPM"); meterButton.setButtonText("4/4");
            // Same compact segmented transport style as the playback controls.
            tempoButton.setConnectedEdges(juce::Button::ConnectedOnRight);
            meterButton.setConnectedEdges(juce::Button::ConnectedOnLeft);
            for (auto* button : { &tempoButton, &meterButton })
            {
                button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202c37));
                button->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff24535d));
                button->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffe7f0f6));
                button->setColour(juce::TextButton::textColourOnId, juce::Colours::white);
                button->setMouseClickGrabsKeyboardFocus(false); addAndMakeVisible(button);
            }
            tempoButton.onClick = [this] { owner->editTempo(); }; meterButton.onClick = [this] { owner->editTimeSignature(); };
            setBounds(1110, 34, 120, 36); owner->addAndMakeVisible(this);
        }
        void refresh() { tempoButton.setButtonText(juce::String(owner->tempoBpm, 2) + " BPM"); meterButton.setButtonText(juce::String(owner->timeSignatureNumerator) + "/" + juce::String(owner->timeSignatureDenominator)); repaint(); }
        void resized() override { tempoButton.setBounds(0, 4, 80, 28); meterButton.setBounds(80, 4, 40, 28); }
    private: MainComponent* owner; juce::TextButton tempoButton; juce::TextButton meterButton;
    };
    class ProjectButton final : public juce::Component
    {
    public:
        explicit ProjectButton(MainComponent* ownerIn) : owner(ownerIn)
        {
            setOpaque(true);
            button.setButtonText("PROJECT"); button.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff252a31)); button.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff303640)); button.setColour(juce::TextButton::textColourOffId, juce::Colours::white); button.setColour(juce::TextButton::textColourOnId, juce::Colours::white); button.setMouseClickGrabsKeyboardFocus(false); button.onClick = [this] { owner->showProjectMenu(); }; addAndMakeVisible(button); setBounds(215, 10, 90, 24); owner->addAndMakeVisible(this); owner->initializeProjectTracking(); updateLabel();
        }
        void resized() override { button.setBounds(getLocalBounds()); }
        void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff15181d)); }
    public:
        void updateLabel() { const auto label = owner->hasUnsavedChanges() ? "PROJECT *" : "PROJECT"; if (button.getButtonText() != label) button.setButtonText(label); }
    private:
        MainComponent* owner; juce::TextButton button;
    };
    class MidiClipOverlay final : public juce::Component, private juce::Timer
    {
    public:
        explicit MidiClipOverlay(MainComponent* ownerIn) : owner(ownerIn)
        {
            setInterceptsMouseClicks(true, false);
            owner->addAndMakeVisible(this);
            startTimerHz(30);
        }
        // The modern multi-clip controller exclusively owns MIDI arrangement
        // painting, hit testing and playback publication after takeover.
        void retireForMultiClipController() noexcept
        {
            retired = true;
            stopTimer();
            dragging = resizing = false;
            resizeSide = ResizeSide::none;
            setInterceptsMouseClicks(false, false);
            setVisible(false);
        }
        bool isRetired() const noexcept { return retired && !isTimerRunning(); }
        void resized() override {}
        void paint(juce::Graphics& g) override
        {
            if (retired) return;
            const auto notes = owner->midiEngine.getNotesCopy();
            if (notes.empty()) return;
            constexpr float pixelsPerSecond = 80.0f;
            const auto clipWidth = static_cast<float>(owner->midiClipLengthSeconds * pixelsPerSecond);
            auto clip = juce::Rectangle<float>(static_cast<float>(owner->midiClipStartSeconds * pixelsPerSecond), 4.0f,
                                                juce::jmin(juce::jmax(80.0f, clipWidth), static_cast<float>(getWidth())),
                                                static_cast<float>(getHeight() - 8));
            g.setColour(owner->selectedTrack < 0 ? juce::Colour(0xff245b70) : juce::Colour(0xff204756));
            g.fillRoundedRectangle(clip, 5.0f);
            g.setColour(juce::Colour(0xff63c7e8)); g.drawRoundedRectangle(clip, 5.0f, 1.0f);
            g.saveState(); g.reduceClipRegion(clip.toNearestInt());
            for (const auto& note : notes)
            {
                const auto x = clip.getX() + static_cast<float>(MidiEngine::tickToSeconds(note.startTick, owner->tempoBpm) * pixelsPerSecond);
                const auto w = juce::jmax(2.0f, static_cast<float>(MidiEngine::tickToSeconds(note.lengthTicks, owner->tempoBpm) * pixelsPerSecond));
                const auto y = clip.getY() + clip.getHeight() * (1.0f - static_cast<float>(note.pitch) / 127.0f);
                const auto noteRight = juce::jmin(clip.getRight(), x + w);
                if (noteRight <= clip.getX() || x >= clip.getRight()) continue;
                g.setColour(juce::Colour(0xffd8f5ff));
                g.fillRoundedRectangle(juce::Rectangle<float>(juce::jmax(clip.getX(), x), juce::jlimit(clip.getY() + 3.0f, clip.getBottom() - 7.0f, y), juce::jmax(2.0f, noteRight - juce::jmax(clip.getX(), x)), 4.0f), 2.0f);
            }
            g.restoreState();
            g.setColour(juce::Colour(0xffd8f5ff)); g.setFont(juce::Font(10.0f, juce::Font::bold)); g.drawText("MIDI CLIP", clip.reduced(8.0f, 4.0f), juce::Justification::topLeft, true);
            if (owner->selectedTrack < 0)
            {
                g.setColour(juce::Colour(0xffaee8fa));
                g.fillRoundedRectangle(clip.getX(), clip.getY() + 2.0f, 3.0f, clip.getHeight() - 4.0f, 1.5f);
                g.fillRoundedRectangle(clip.getRight() - 3.0f, clip.getY() + 2.0f, 3.0f, clip.getHeight() - 4.0f, 1.5f);
            }
        }
        void mouseMove(const juce::MouseEvent& event) override { updateCursor(event.position.x); }
        void mouseExit(const juce::MouseEvent&) override { setMouseCursor(juce::MouseCursor::NormalCursor); }
        void mouseDown(const juce::MouseEvent& event) override
        {
            const auto notes = owner->midiEngine.getNotesCopy();
            if (notes.empty()) return;
            const auto clip = getClipRectangle();
            if (!clip.contains(event.position)) return;
            // Do not switch an Instrument track to MIDI when its Piano Roll
            // clip is clicked: the instrument lane must remain the playback target.
            if (owner->getSelectedPianoInstrumentLane() < 0)
                owner->selectMidiTrack();
            const auto side = getResizeSide(event.position.x, clip);
            if (side != ResizeSide::none)
            {
                resizing = true;
                resizeSide = side;
                dragStartX = event.position.x;
                dragStartSeconds = owner->midiClipStartSeconds;
                dragStartLengthSeconds = owner->midiClipLengthSeconds;
                owner->midiClipLengthUserDefined = true;
                return;
            }
            dragging = true;
            dragStartX = event.position.x;
            dragStartSeconds = owner->midiClipStartSeconds;
        }
        void mouseDrag(const juce::MouseEvent& event) override
        {
            constexpr float pixelsPerSecond = 80.0f;
            const auto delta = (static_cast<double>(event.position.x) - static_cast<double>(dragStartX)) / pixelsPerSecond;
            const auto secondsPerMeasure = getSecondsPerMeasure();
            if (resizing)
            {
                if (resizeSide == ResizeSide::right)
                {
                    const auto newRight = juce::jmax(dragStartSeconds + getMinimumLengthSeconds(), dragStartSeconds + dragStartLengthSeconds + delta);
                    const auto snappedRight = std::round(newRight / secondsPerMeasure) * secondsPerMeasure;
                    owner->midiClipLengthSeconds = juce::jmax(getMinimumLengthSeconds(), snappedRight - dragStartSeconds);
                }
                else if (resizeSide == ResizeSide::left)
                {
                    const auto originalRight = dragStartSeconds + dragStartLengthSeconds;
                    const auto newStart = juce::jlimit(0.0, originalRight - getMinimumLengthSeconds(), dragStartSeconds + delta);
                    const auto snappedStart = juce::jmax(0.0, std::round(newStart / secondsPerMeasure) * secondsPerMeasure);
                    owner->midiClipStartSeconds = juce::jmin(snappedStart, originalRight - getMinimumLengthSeconds());
                    owner->midiClipLengthSeconds = juce::jmax(getMinimumLengthSeconds(), originalRight - owner->midiClipStartSeconds);
                }
                repaint(); owner->repaint(); return;
            }
            if (dragging)
            {
                owner->midiClipStartSeconds = juce::jmax(0.0, std::round((dragStartSeconds + delta) / secondsPerMeasure) * secondsPerMeasure);
                repaint(); owner->repaint();
            }
        }
        void mouseUp(const juce::MouseEvent&) override { dragging = false; resizing = false; resizeSide = ResizeSide::none; }
    private:
        enum class ResizeSide { none, left, right };
        static constexpr float resizeZone = 14.0f;
        juce::Rectangle<float> getClipRectangle() const
        {
            constexpr float pixelsPerSecond = 80.0f;
            return juce::Rectangle<float>(static_cast<float>(owner->midiClipStartSeconds * pixelsPerSecond), 4.0f,
                                          juce::jmax(80.0f, static_cast<float>(owner->midiClipLengthSeconds * pixelsPerSecond)),
                                          static_cast<float>(getHeight() - 8));
        }
        double getSecondsPerMeasure() const
        {
            const double secondsPerBeat = 60.0 / juce::jmax(1.0, owner->tempoBpm) * (4.0 / static_cast<double>(juce::jmax(1, owner->timeSignatureDenominator)));
            return secondsPerBeat * static_cast<double>(juce::jmax(1, owner->timeSignatureNumerator));
        }
        double getMinimumLengthSeconds() const { return getSecondsPerMeasure(); }
        ResizeSide getResizeSide(float x, const juce::Rectangle<float>& clip) const
        {
            if (x <= clip.getX() + resizeZone) return ResizeSide::left;
            if (x >= clip.getRight() - resizeZone) return ResizeSide::right;
            return ResizeSide::none;
        }
        void updateCursor(float x)
        {
            const auto clip = getClipRectangle();
            if (!clip.contains(x, static_cast<float>(getHeight() / 2))) { setMouseCursor(juce::MouseCursor::NormalCursor); return; }
            const auto side = getResizeSide(x, clip);
            setMouseCursor(side != ResizeSide::none ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);
        }
        void timerCallback() override
        {
            if (retired) return;
            owner->updateMidiClipTiming();
            // Keep Piano Roll notes visible on MIDI and Instrument tracks.
            const int firstMidiTrack = owner->getAudioTrackCount();
            const int lastPlayableTrack = firstMidiTrack + owner->getMidiTrackCount()
                                         + owner->getInstrumentTrackCount();
            const bool selectedPlayableTrack = owner->selectedTrack >= firstMidiTrack
                                               && owner->selectedTrack < lastPlayableTrack;
            const bool inArrange = selectedPlayableTrack
                && owner->getArrangeTrackTop(owner->selectedTrack) >= owner->getArrangeTop()
                && owner->getArrangeTrackTop(owner->selectedTrack)
                   + owner->getArrangeTrackHeight(owner->selectedTrack) <= owner->getMixerTop();
            setVisible(inArrange);
            if (!inArrange) return;
            const int rowY = owner->getArrangeTrackTop(owner->selectedTrack);
            const int rowH = owner->getArrangeTrackHeight(owner->selectedTrack);
            setBounds(owner->trackHeaderWidth, rowY,
                      juce::jmax(1, owner->getWidth() - owner->trackHeaderWidth), rowH);
            repaint();
        }
        MainComponent* owner;
        bool retired = false;
        bool dragging = false;
        bool resizing = false;
        ResizeSide resizeSide = ResizeSide::none;
        float dragStartX = 0.0f;
        double dragStartSeconds = 0.0;
        double dragStartLengthSeconds = 0.0;
    };
    void timerCallback() override; void drawTransport(juce::Graphics&, juce::Rectangle<int>); void drawTrackArea(juce::Graphics&, juce::Rectangle<int>); void drawStepSequencerDock(juce::Graphics&, juce::Rectangle<int>); void drawMixer(juce::Graphics&, juce::Rectangle<int>);  void editTempo();  void editTimeSignature();  bool resetDockMixerFaderOnDoubleClick(const juce::MouseEvent&); bool handleMixerMouse(const juce::MouseEvent&);   void showProjectMenu(); void newProject();  void saveProject(); void saveProjectAs();    bool resetProjectState(); void initializeProjectTracking(); juce::String getProjectStateSignature() const; void markProjectClean(); void confirmBeforeProjectAction(std::function<void()> action);
    struct PendingAudioWarpState
    {
        bool enabled = false;
        int mode = 0;
        std::vector<std::pair<double, double>> markers;
    };

    int musesPrePostOwner=0; // Message thread only: none, dialogue, mixer.
    std::uint64_t musesPrePostTopology=0;
    int musesPrePostTrackCount=0;
    AudioEngine audioEngine; MidiEngine midiEngine;
    std::vector<std::unique_ptr<MidiEngine>> additionalMidiEngines;
    std::vector<double> additionalMidiClipStartSeconds;
    std::vector<double> additionalMidiClipLengthSeconds;
    std::vector<bool> additionalMidiClipLengthUserDefined;
    struct InstrumentStepSequencerBank
    {
        std::array<LibertyStepSequencer::Pattern, 8> patterns {};
        int activePattern = 0;
        struct TimelinePatternClip
        {
            double startSeconds = 0.0;
            double lengthSeconds = 0.0;
            juce::String name = "Pattern";
            std::vector<MidiEngine::NoteEvent> notes;
            juce::String namingId=juce::Uuid().toString();
        };
        std::vector<TimelinePatternClip> timelineClips;
    };
    // MIDI tracks keep independent Pattern banks; they never alias instrument banks.
    struct MidiStepSequencerBank
    {
        std::array<LibertyStepSequencer::Pattern, 8> patterns {};
        int activePattern = 0;
    };
    std::vector<MidiStepSequencerBank> midiStepSequencers;
    LibertyStepSequencer::Pattern* getMidiStepSequencer(int track) noexcept
    {
        if (track < 0 || track >= (int)midiStepSequencers.size()) return nullptr;
        auto& bank = midiStepSequencers[(size_t)track];
        bank.activePattern = juce::jlimit(0, 7, bank.activePattern);
        return &bank.patterns[(size_t)bank.activePattern];
    }
    std::vector<InstrumentStepSequencerBank> instrumentStepSequencers; bool dockStepSequencerMode = false; bool dockMixerMode = true; bool dockFxMode = false; bool drumSamplerDockSelected = false; int stepSequencerPage = 0; int stepSequencerSelectedStep = 0;
    int polyGridSelectedLane = -1;
    std::uint32_t polyGridSelectedEvent = 0;
    int polyGridEditorTab = 0;
    // The Step Sequencer audition is independent of ARRANGE playback.
    int polyPreviewLogicalTrack = -1;
    int polyPreviewTargetTrack = -1;
    bool polyPreviewMidiSource = false;
    PolyGridGesture polyGesture;
    std::map<std::pair<int, int>, LibertyPolyGridEditing> polyGridEditors;
    liberty::muses::FaderHistory musesFaderHistory;
    std::uint64_t musesDestinationRevision=0;
    int stepSequencerMidiTarget = 0; bool draggingStepSequencerPattern = false; int draggedStepSequencerInstrument = -1; std::map<int, juce::String> customTrackNames; std::unique_ptr<AudioSettingsWindow> audioSettingsWindow; std::unique_ptr<juce::FileChooser> projectFileChooser; std::vector<std::vector<float>> waveformMin; std::vector<std::vector<float>> waveformMax; std::vector<juce::File> trackSourceFiles; std::vector<juce::String> pendingAudioFileNames; std::vector<double> pendingAudioLengths; std::vector<double> pendingAudioStartSeconds; std::vector<PendingAudioWarpState> pendingAudioWarpStates; juce::File currentProjectFile; juce::String savedProjectStateSignature; std::function<void()> pendingProjectAction; int selectedTrack = 0; int armedInstrumentTrack = -1; int monitoredInstrumentTrack = -1; int dynamicMidiTrackCount = 1; int dynamicInstrumentTrackCount = 1; int trackScrollRows = 0; bool isPlaying = false; double playheadSeconds = 0.0; double tempoBpm = 120.0; int timeSignatureNumerator = 4; int timeSignatureDenominator = 4; double midiClipStartSeconds = 0.0; double midiClipLengthSeconds = 2.0; bool midiClipLengthUserDefined = false; TempoControls tempoControls { this }; std::unique_ptr<ProjectButton> projectButton; MidiClipOverlay midiClipOverlay { this }; bool draggingClip = false; int draggedTrack = -1; int draggedPatternInstrument = -1; int draggedPatternClip = -1; float dragStartMouseX = 0.0f; double dragStartSeconds = 0.0; int mixerDragMode = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};