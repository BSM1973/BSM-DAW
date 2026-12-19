#include "LibertyDeferredUi.h"
#include "LibertyDesignSystem.h"
#define private public
#include "MainComponent.h"
#include "TrackInputPaletteLookAndFeel.h"
#undef private

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <map>
#include <vector>

int getLibertyTrackRowHeight() noexcept;
bool commitLibertyRecordedInstrumentMidiClip(MainComponent&, const std::vector<MidiEngine::NoteEvent>&, int, double, double);

class LibertyAudioRecordingController final : public juce::Component, private juce::Timer
{
public:
    explicit LibertyAudioRecordingController(MainComponent& ownerIn) : owner(ownerIn)
    {
        captureDeviceSignature();
        syncTrackControls();
        for (int i = 0; i < owner.getAudioTrackCount(); ++i)
        {
            armButtons[(size_t)i]->setButtonText("REC");
            armButtons[(size_t)i]->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202c37));
            armButtons[(size_t)i]->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffffcbd0));
            armButtons[(size_t)i]->setClickingTogglesState(false);
            armButtons[(size_t)i]->setMouseClickGrabsKeyboardFocus(false);
            armButtons[(size_t)i]->onClick = [this, i] { armTrack(i); };
            owner.addAndMakeVisible(*armButtons[(size_t)i]);

            monitorButtons[(size_t)i]->setButtonText("MON");
            monitorButtons[(size_t)i]->setClickingTogglesState(true);
            monitorButtons[(size_t)i]->setMouseClickGrabsKeyboardFocus(false);
            monitorButtons[(size_t)i]->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202c37));
            monitorButtons[(size_t)i]->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff24535d));
            monitorButtons[(size_t)i]->onClick = [this, i] { handleMonitorClick(i); };
            owner.addAndMakeVisible(*monitorButtons[(size_t)i]);
        }

        recButton.setButtonText("REC");
        // Existing recording controller remains the only owner of the REC action.
        // Obsidian styling does not change recording, arming, or audio callbacks.
        recButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff48242c));
        recButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff71313b));
        recButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffffcbd0));
        recButton.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        recButton.setClickingTogglesState(false);
        recButton.setMouseClickGrabsKeyboardFocus(false);
        recButton.onClick = [this] { toggleRecording(); };
        owner.addAndMakeVisible(recButton);
        // Fourth row when the track is tall enough; compact fallback on short tracks.
        for (int i = 0; i < owner.getAudioTrackCount(); ++i)
        {
            const int top = owner.getArrangeTrackTop(i);
            const int height = owner.getArrangeTrackHeight(i);
            const bool fourthRow = height >= 164;
            const int selectorY = top + (fourthRow ? 135 : 7);
            const bool visible = top >= owner.getArrangeTop()
                && selectorY + 24 <= owner.getMixerTop();
            inputSelectors[(size_t)i]->setVisible(visible);
            inputSelectors[(size_t)i]->setBounds(fourthRow ? 95 : 211, selectorY,
                                                fourthRow ? 220 : 106, 24);
        }
        recButton.setBounds(539, 38, 56, 28);
        recButton.toFront(false);
        startTimerHz(20);
    }

    ~LibertyAudioRecordingController() override
    {
        for (auto& state : monitoringEnabled)
            state->store(false, std::memory_order_relaxed);

        owner.audioEngine.setInputMonitoring(false);
        stopRecording(false);
        detachAudioCallback();
        stopTimer();

        for (auto& button : armButtons)
            if (button) button->setVisible(false);
        for (auto& button : monitorButtons)
            if (button) button->setVisible(false);
        recButton.setVisible(false);
    }

    void prepareForProjectReset()
    {
        if (recording)
            stopRecording(false);
        clearMonitoringState();
        armedTrack = -1;
        for (auto& button : armButtons)
            if (button) { button->setButtonText("REC"); button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202c37)); }
        updateMonitoringCallback();
    }

    void resized() override
    {
        // Audio input selectors are independent child controls; hide them as
        // soon as their full bounds no longer fit above the dock.
        for (int i = 0; i < owner.getAudioTrackCount() && i < (int) inputSelectors.size(); ++i)
        {
            const int top = owner.getArrangeTrackTop(i);
            const int height = owner.getArrangeTrackHeight(i);
            const bool fourthRow = height >= 164;
            const int selectorY = top + (fourthRow ? 135 : 7);
            auto& selector = *inputSelectors[(size_t) i];
            selector.setBounds(fourthRow ? 95 : 211, selectorY,
                               fourthRow ? 220 : 106, 24);
            selector.setVisible(top >= owner.getArrangeTop()
                                && selectorY + 24 <= owner.getMixerTop());
        }
        for (int i = 0; i < owner.getAudioTrackCount(); ++i)
        {
            // Align actual REC/MON buttons with the individual track geometry.
            const int rowTop = owner.getArrangeTrackTop(i);
            const int y = rowTop + 7;
            const bool visible = rowTop >= owner.getArrangeTop()
                              && y + 24 <= owner.getMixerTop();
            armButtons[(size_t)i]->setVisible(visible);
            monitorButtons[(size_t)i]->setVisible(visible);
            armButtons[(size_t)i]->setBounds(108, y, 46, 24);
            monitorButtons[(size_t)i]->setBounds(158, y, 48, 24);
        }

        recButton.setBounds(539, 38, 56, 28);
        recButton.setVisible(true);
        recButton.toFront(false);
    }

    bool isRecordingActive() const noexcept {return recording;}
    void triggerPunchRecording() { toggleRecording(); }

private:
    bool isArmedTrackMonitoring() const noexcept
    {
        return armedTrack >= 0
            && armedTrack < owner.getAudioTrackCount()
            && armedTrack < (int)monitoringEnabled.size()
            && monitoringEnabled[(size_t)armedTrack]->load(std::memory_order_relaxed);
    }

    void attachAudioCallback()
    {
        if (callbackRegistered)
            return;

        // Recording must not register a second hardware callback. AudioEngine
        // remains the sole owner of device output; recording input will be
        // routed through the central engine in the rebuilt architecture.
        callbackRegistered = false;
    }

    void detachAudioCallback()
    {
        if (!callbackRegistered)
            return;

        callbackRegistered = false;
    }

    void disableInputWhenIdle()
    {
        owner.audioEngine.setInputMonitoring(false);

        auto& manager = owner.audioEngine.getDeviceManager();
        auto setup = manager.getAudioDeviceSetup();
        if (setup.inputChannels.countNumberOfSetBits() == 0 && !setup.useDefaultInputChannels)
            return;

        setup.inputChannels.clear();
        setup.useDefaultInputChannels = false;
        if (manager.setAudioDeviceSetup(setup, true).isNotEmpty())
            return;

        inputIndices.clear();
        captureDeviceSignature();
    }

    void handleMonitorClick(int trackIndex)
    {
        const bool enable = !monitoringEnabled[(size_t)trackIndex]->load(std::memory_order_relaxed);
        if (enable && !configureInput())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                "Liberty - Monitoring",
                "Aucune entree audio disponible. Verifiez le peripherique et ses entrees dans les reglages audio.", "OK");
            return;
        }

        for (int track = 0; track < (int)monitoringEnabled.size(); ++track)
        {
            const bool active = enable && track == trackIndex;
            monitoringEnabled[(size_t)track]->store(active, std::memory_order_relaxed);
            monitorButtons[(size_t)track]->setButtonText("MON");
            monitorButtons[(size_t)track]->setColour(juce::TextButton::buttonColourId,
                active ? juce::Colour(0xff24535d) : juce::Colour(0xff202c37));
            monitorButtons[(size_t)track]->setColour(juce::TextButton::textColourOffId,
                active ? juce::Colours::white : juce::Colour(0xffd6e5ee));
        }

        if (enable)
        {
            const int left = inputIndices.empty() ? 0 : inputIndices[0];
            const int right = inputIndices.size() > 1 ? inputIndices[1] : left;
            owner.audioEngine.setInputMonitoring(true, left, right);
        }
        else
        {
            owner.audioEngine.setInputMonitoring(false);
            updateMonitoringCallback();
        }
        owner.repaint();
    }

    void clearMonitoringState()
    {
        for (int track = 0; track < (int) monitoringEnabled.size(); ++track)
        {
            monitoringEnabled[(size_t)track]->store(false, std::memory_order_relaxed);
            monitorButtons[(size_t)track]->setToggleState(false, juce::dontSendNotification);
            monitorButtons[(size_t)track]->setButtonText("MON");
            monitorButtons[(size_t)track]->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202c37));
        }
        owner.audioEngine.setInputMonitoring(false);
    }

    void updateMonitoringCallback()
    {
        if (recording)
        {
            attachAudioCallback();
            return;
        }

        if (isArmedTrackMonitoring())
        {
            if (configureInput())
            {
                attachAudioCallback();
                return;
            }

            clearMonitoringState();
            detachAudioCallback();
            disableInputWhenIdle();
        }
        else
        {
            detachAudioCallback();
            disableInputWhenIdle();
        }
    }

    void armTrack(int track)
    {
        if (recording)
            return;

        if (armedTrack != track && isArmedTrackMonitoring())
            clearMonitoringState();

        armedTrack = (armedTrack == track ? -1 : track);
        for (int i = 0; i < owner.getAudioTrackCount(); ++i)
        {
            armButtons[(size_t)i]->setButtonText("REC");
            armButtons[(size_t)i]->setColour(juce::TextButton::buttonColourId,
                i == armedTrack ? juce::Colour(0xff873340) : juce::Colour(0xff202c37));
        }

        owner.selectedTrack = track;
        updateMonitoringCallback();
        owner.repaint();
    }

    void finishMidiRecording()
    {
        const int track = owner.audioEngine.getMidiCaptureTrack();
        if (track < 0) return;
        auto events = owner.audioEngine.endMidiCapture();
        owner.punchRecordingRequested = false;
        owner.audioEngine.setPlaying(false);
        owner.isPlaying = false;
        recButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff48242c));
        std::map<std::pair<int,int>, std::pair<double,int>> active;
        std::vector<MidiEngine::NoteEvent> notes;
        double lastSeconds = 0.0;
        const double ticksPerSecond = MidiEngine::ticksPerQuarterNote * juce::jmax(1.0, owner.tempoBpm) / 60.0;
        for (const auto& event : events)
        {
            const auto& m = event.message;
            const auto key = std::make_pair(m.getChannel(), m.getNoteNumber());
            lastSeconds = juce::jmax(lastSeconds, event.seconds);
            if (m.isNoteOn())
                active[key] = {event.seconds, (int)m.getVelocity()};
            else if (m.isNoteOff())
            {
                auto it = active.find(key);
                if (it == active.end()) continue;
                MidiEngine::NoteEvent note;
                note.startTick = (std::int64_t)std::llround(it->second.first * ticksPerSecond);
                note.lengthTicks = juce::jmax<std::int64_t>(1, (std::int64_t)std::llround((event.seconds - it->second.first) * ticksPerSecond));
                note.pitch = (std::uint8_t)m.getNoteNumber();
                note.channel = (std::uint8_t)m.getChannel();
                note.velocity = (std::uint8_t)it->second.second;
                notes.push_back(note);
                active.erase(it);
            }
        }
        for (const auto& item : active)
        {
            MidiEngine::NoteEvent note;
            note.startTick = (std::int64_t)std::llround(item.second.first * ticksPerSecond);
            note.lengthTicks = juce::jmax<std::int64_t>(1, (std::int64_t)std::llround((lastSeconds + 0.1 - item.second.first) * ticksPerSecond));
            note.channel = (std::uint8_t)item.first.first;
            note.pitch = (std::uint8_t)item.first.second;
            note.velocity = (std::uint8_t)item.second.second;
            notes.push_back(note);
        }
        if (!notes.empty())
        {
            const double start = std::isfinite(midiRecordStartSeconds)
                ? juce::jmax(0.0, midiRecordStartSeconds) : 0.0;
            const double length = std::isfinite(lastSeconds)
                ? juce::jmax(0.1, lastSeconds + 0.1) : 0.1;
            if (!commitLibertyRecordedInstrumentMidiClip(owner, notes, track, start, length))
            {
                juce::String details = juce::String::fromUTF8("Le moteur a reçu ") + juce::String((int)notes.size())
                    + juce::String::fromUTF8(" notes MIDI, mais le clip n'a pas été créé.\\n")
                    + "Piste : " + juce::String(track + 1)
                    + " / " + juce::String(owner.getInstrumentTrackCount())
                    + " ; position : " + juce::String(start, 3)
                    + juce::String::fromUTF8(" s ; durée : ") + juce::String(length, 3) + " s.";
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                    "Liberty - MIDI REC", details, "OK");
            }
        }
        else
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon,
                "Liberty - MIDI REC",
                juce::String::fromUTF8("Aucune note MIDI reçue. Sélectionnez l'entrée MIDI du clavier maître, activez REC sur la piste instrument, puis lancez REC dans le transport. Le clavier graphique interne d'un plugin ne transmet pas nécessairement ses notes à Liberty."), "OK");
        owner.repaint();
    }

    void toggleRecording()
    {
        if (owner.punchWaitingForIn)
        {
            // A second REC press cancels a pending punch without starting capture.
            owner.punchWaitingForIn = false;
            recButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff48242c));
            return;
        }
        if (!recording && owner.audioEngine.getMidiCaptureTrack() < 0
            && owner.punchInEnabled
            && owner.audioEngine.getCurrentTimeSeconds() < owner.punchInSeconds)
        {
            owner.punchWaitingForIn = true;
            owner.audioEngine.setPlaying(true);
            recButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff725027));
            return;
        }
        if (owner.audioEngine.getMidiCaptureTrack() >= 0)
        {
            finishMidiRecording();
            return;
        }
        if (recording) { stopRecording(true); owner.punchRecordingRequested = false; return; }
        if (owner.armedInstrumentTrack >= 0)
        {
            // Recording must also monitor the armed instrument so incoming MIDI
            // is audible and the same selected input is used for capture.
            owner.monitoredInstrumentTrack = owner.armedInstrumentTrack;
            owner.audioEngine.setMonitoredInstrumentTrack(owner.armedInstrumentTrack);
            midiRecordStartSeconds = juce::jmax(0.0, owner.audioEngine.getCurrentTimeSeconds());
            owner.audioEngine.beginMidiCapture(owner.armedInstrumentTrack);
            owner.punchRecordingRequested = owner.punchOutEnabled;
            owner.audioEngine.setPlaying(true);
            owner.isPlaying = true;
            recButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff873340));
            owner.repaint();
            return;
        }
        startRecording();
        owner.punchRecordingRequested = recording && owner.punchOutEnabled;
    }

    bool configureInput()
    {
        auto& manager = owner.audioEngine.getDeviceManager();
        auto* device = manager.getCurrentAudioDevice();
        if (device == nullptr)
            return false;

        auto setup = manager.getAudioDeviceSetup();
        const int available = device->getInputChannelNames().size();
        if (available <= 0)
            return false;

        setup.inputChannels.clear();
        for (int i = 0; i < available; ++i)
            setup.inputChannels.setBit(i);
        setup.useDefaultInputChannels = false;

        if (manager.setAudioDeviceSetup(setup, true).isNotEmpty())
            return false;

        device = manager.getCurrentAudioDevice();
        if (device == nullptr)
            return false;

        inputIndices.clear();
        const auto active = device->getActiveInputChannels();
        for (int i = 0; i < available; ++i)
            if (active[i])
                inputIndices.push_back(i);

        if (inputIndices.empty())
            return false;
        if (armedTrack >= 0 && armedTrack < (int)selectedInputModes.size())
        {
            const int mode = selectedInputModes[(size_t)armedTrack];
            if (mode != 0)
            {
                const int first = std::abs(mode) - 1;
                const int second = mode < 0 ? first + 1 : first;
                if (first >= available || second >= available || !active[first] || !active[second])
                    return false;
                inputIndices = { first };
                if (mode < 0) inputIndices.push_back(second);
            }
            else if (inputIndices.size() > 2)
                inputIndices.resize(2);
        }
        captureDeviceSignature();
        return true;
    }

    bool createStereoRecordingFromActiveChannels(juce::File& stereoFile)
    {
        juce::WavAudioFormat wav;
        auto inputStream = recordingFile.createInputStream();
        if (inputStream == nullptr)
            return false;

        std::unique_ptr<juce::AudioFormatReader> reader(wav.createReaderFor(inputStream.release(), true));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels <= 0)
            return false;

        const int channels = static_cast<int>(reader->numChannels);
        const int chunkSize = 8192;
        juce::AudioBuffer<float> chunk(channels, chunkSize);
        std::vector<double> energy((size_t)channels, 0.0);
        std::vector<std::int64_t> counts((size_t)channels, 0);

        std::int64_t position = 0;
        while (position < reader->lengthInSamples)
        {
            const int samples = static_cast<int>(juce::jmin<std::int64_t>(chunkSize, reader->lengthInSamples - position));
            chunk.clear();
            if (!reader->read(&chunk, 0, samples, position, true, true))
                return false;

            for (int ch = 0; ch < channels; ++ch)
            {
                const float* data = chunk.getReadPointer(ch);
                double sum = 0.0;
                for (int n = 0; n < samples; ++n)
                    sum += static_cast<double>(data[n]) * static_cast<double>(data[n]);
                energy[(size_t)ch] += sum;
                counts[(size_t)ch] += samples;
            }
            position += samples;
        }

        std::vector<int> order((size_t)channels);
        for (int i = 0; i < channels; ++i)
            order[(size_t)i] = i;

        std::sort(order.begin(), order.end(), [&energy](int a, int b)
        {
            return energy[(size_t)a] > energy[(size_t)b];
        });

        const double bestRms = counts[(size_t)order[0]] > 0
            ? std::sqrt(energy[(size_t)order[0]] / static_cast<double>(counts[(size_t)order[0]]))
            : 0.0;

        if (bestRms < 0.00001)
            return false;

        // A chosen input pair must retain its physical L/R order.
        const bool explicitSelection = armedTrack >= 0
            && armedTrack < (int)selectedInputModes.size()
            && selectedInputModes[(size_t)armedTrack] != 0;
        const int leftChannel = explicitSelection ? 0 : order[0];
        const int rightChannel = channels > 1
            ? (explicitSelection ? 1 : order[1]) : leftChannel;

        stereoFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile("Liberty_Recording_Stereo", ".wav", false);
        auto output = stereoFile.createOutputStream();
        if (output == nullptr)
            return false;

        auto writer = std::unique_ptr<juce::AudioFormatWriter>(wav.createWriterFor(
            output.release(), reader->sampleRate, 2, 24, {}, 0));
        if (writer == nullptr)
            return false;

        reader.reset();
        inputStream = recordingFile.createInputStream();
        if (inputStream == nullptr)
            return false;

        reader.reset(wav.createReaderFor(inputStream.release(), true));
        if (reader == nullptr)
            return false;

        juce::AudioBuffer<float> source(channels, chunkSize);
        juce::AudioBuffer<float> stereo(2, chunkSize);
        position = 0;

        while (position < reader->lengthInSamples)
        {
            const int samples = static_cast<int>(juce::jmin<std::int64_t>(chunkSize, reader->lengthInSamples - position));
            source.clear();
            if (!reader->read(&source, 0, samples, position, true, true))
                return false;

            stereo.copyFrom(0, 0, source, leftChannel, 0, samples);
            stereo.copyFrom(1, 0, source, rightChannel, 0, samples);
            writer->writeFromAudioSampleBuffer(stereo, 0, samples);
            position += samples;
        }

        writer.reset();
        return stereoFile.existsAsFile() && stereoFile.getSize() > 44;
    }

    void startRecording()
    {
        if (armedTrack < 0)
        {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                "Liberty - Recording", "Arm an Audio track before pressing REC.", "OK");
            return;
        }

        if (!owner.audioEngine.hasAudioFile(armedTrack)
            && owner.trackSourceFiles[(size_t)armedTrack].getFullPathName().isNotEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                "Liberty - Recording",
                "This Audio track references media that is currently unavailable. Relink or erase that media before recording on this track.",
                "OK");
            return;
        }

        if (!configureInput())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                "Liberty - Recording", "Liberty could not activate the input channels on the selected audio device.", "OK");
            return;
        }

        auto& manager = owner.audioEngine.getDeviceManager();
        auto* device = manager.getCurrentAudioDevice();
        if (device == nullptr || device->getCurrentSampleRate() <= 0.0)
        {
            updateMonitoringCallback();
            return;
        }

        recordingFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getNonexistentChildFile("Liberty_Recording", ".wav", false);

        juce::WavAudioFormat wav;
        auto output = recordingFile.createOutputStream();
        if (output == nullptr)
        {
            if (recordingFile.existsAsFile())
                recordingFile.deleteFile();
            recordingFile = juce::File();
            updateMonitoringCallback();
            return;
        }

        auto writer = std::unique_ptr<juce::AudioFormatWriter>(wav.createWriterFor(
            output.release(), device->getCurrentSampleRate(),
            (unsigned int)inputIndices.size(), 24, {}, 0));
        if (writer == nullptr)
        {
            if (recordingFile.existsAsFile())
                recordingFile.deleteFile();
            recordingFile = juce::File();
            updateMonitoringCallback();
            return;
        }

        recordingThread = std::make_unique<juce::TimeSliceThread>("Liberty Recording Writer");
        recordingThread->startThread();
        threadedWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(
            writer.release(), *recordingThread, 32768);

        recordingBuffer.setSize((int)inputIndices.size(),
                                 juce::jmax(1, owner.audioEngine.getBufferSize()),
                                 false, false, true);

        recordStartSeconds = owner.audioEngine.getCurrentTimeSeconds();
        recordingWriteFailed.store(false, std::memory_order_relaxed);
        recording = true;
        attachAudioCallback();

        owner.audioEngine.setPlaying(true);
        recButton.setButtonText("REC");
        recButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff873340));
        owner.repaint();
    }

    void stopRecording(bool createClip)
    {
        if (!recording && threadedWriter == nullptr)
        {
            updateMonitoringCallback();
            return;
        }

        recording = false;
        owner.punchRecordingRequested = false;
        recordingWriteFailed.store(false, std::memory_order_release);
        owner.audioEngine.setPlaying(false);
        owner.isPlaying = false;

        threadedWriter.reset();
        if (recordingThread != nullptr)
        {
            recordingThread->stopThread(2000);
            recordingThread.reset();
        }

        recButton.setButtonText("REC");
        recButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff48242c));
        updateMonitoringCallback();

        if (!createClip)
        {
            if (recordingFile.existsAsFile())
                recordingFile.deleteFile();
            recordingFile = juce::File();
            owner.repaint();
            return;
        }

        if (armedTrack >= 0 && recordingFile.existsAsFile() && recordingFile.getSize() > 44)
        {
            juce::File stereoFile;
            if (!createStereoRecordingFromActiveChannels(stereoFile))
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                    "Liberty - Recording", juce::String::fromUTF8("Aucun signal audio détectable sur les entrées du périphérique sélectionné."), "OK");
                if (recordingFile.existsAsFile())
                    recordingFile.deleteFile();
                recordingFile = juce::File();
                owner.repaint();
                return;
            }

            juce::String error;
            if (owner.audioEngine.loadAudioFileIntoTrack(armedTrack, stereoFile, error))
            {
                owner.trackSourceFiles[(size_t)armedTrack] = stereoFile;
                owner.pendingAudioFileNames[(size_t)armedTrack].clear();
                owner.pendingAudioLengths[(size_t)armedTrack] = 0.0;
    owner.pendingAudioWarpStates[(size_t)armedTrack] = {};
                owner.audioEngine.setTrackStartSeconds(armedTrack, recordStartSeconds);
                owner.rebuildWaveformCache(armedTrack);
                owner.selectedTrack = armedTrack;
                owner.repaint();
            }
            else
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                    "Liberty - Recording", "Recording could not be loaded: " + error, "OK");
            }
        }

        if (recordingFile.existsAsFile())
            recordingFile.deleteFile();
        recordingFile = juce::File();
        owner.repaint();
    }

public:
    void processInputBlock(const float* const* inputChannelData, int numInputChannels, int numSamples)
    {
        if (inputChannelData == nullptr || !recording || threadedWriter == nullptr) return;
        const int channels = (int) inputIndices.size();
        if (recordingBuffer.getNumSamples() < numSamples || recordingBuffer.getNumChannels() != channels) return;
        for (int channel = 0; channel < channels; ++channel)
        {
            const int source = inputIndices[(size_t) channel];
            if (source < 0 || source >= numInputChannels || inputChannelData[source] == nullptr)
                recordingBuffer.clear(channel, 0, numSamples);
            else
                recordingBuffer.copyFrom(channel, 0, inputChannelData[source], numSamples);
        }
        if (!threadedWriter->write(recordingBuffer.getArrayOfReadPointers(), numSamples))
            recordingWriteFailed.store(true, std::memory_order_release);
    }

    void timerCallback() override
    {
        if (recordingWriteFailed.exchange(false, std::memory_order_acq_rel))
        {
            stopRecording(false);
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                "Liberty - Recording", "Recording stopped because audio data could not be written fast enough.", "OK");
        }

        // Transport STOP is authoritative even when recording is active.
        if (recording && !owner.audioEngine.isPlaying())
            stopRecording(true);
        if (owner.audioEngine.getMidiCaptureTrack() >= 0 && !owner.audioEngine.isPlaying())
            finishMidiRecording();

        handleDeviceChange();
        syncTrackControls();
        resized();
        if (recording)
        {
            owner.playheadSeconds = owner.audioEngine.getCurrentTimeSeconds();
            owner.isPlaying = true;
        }
        owner.repaint();
    }

    void syncTrackControls()
    {
        if (auto* device = owner.audioEngine.getDeviceManager().getCurrentAudioDevice())
        {
            const auto names = device->getInputChannelNames();
            if (names != knownInputNames || (inputSelectors.size() > 0 && inputSelectors.back()->getNumItems() == 0))
            {
                knownInputNames = names;
                for (int i = 0; i < (int)inputSelectors.size(); ++i)
                {
                    auto& combo = *inputSelectors[(size_t)i];
                    combo.clear(juce::dontSendNotification);
                    combo.addItem("Auto (1-2)", 1000);
                    for (int ch = 0; ch < names.size(); ++ch)
                    {
                        combo.addItem("Mono " + juce::String(ch + 1) + " - " + names[ch], 1001 + ch);
                        if (ch + 1 < names.size())
                            combo.addItem(juce::String::fromUTF8("Stéréo ") + juce::String(ch + 1) + "-" + juce::String(ch + 2),
                                          1000 - (ch + 1));
                    }
                    combo.setSelectedId(1000 + selectedInputModes[(size_t)i], juce::dontSendNotification);
                }
            }
        }
        const int count = owner.getAudioTrackCount();

        if ((int)armButtons.size() > count)
        {
            if (recording && armedTrack >= count)
                stopRecording(false);

            if (armedTrack >= count)
            {
                clearMonitoringState();
                armedTrack = -1;
                updateMonitoringCallback();
            }

            while ((int)armButtons.size() > count)
            {
                armButtons.pop_back();
                monitorButtons.pop_back();
                inputSelectors.pop_back();
                selectedInputModes.pop_back();
                monitoringEnabled.pop_back();
            }
        }

        while ((int)armButtons.size() < count)
        {
            const int i = (int)armButtons.size();
            auto arm = std::make_unique<juce::TextButton>("REC");
            arm->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202c37));
            arm->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffffcbd0));
            arm->setClickingTogglesState(false); arm->setMouseClickGrabsKeyboardFocus(false);
            arm->onClick = [this, i] { armTrack(i); }; owner.addAndMakeVisible(*arm); armButtons.push_back(std::move(arm));
            auto mon = std::make_unique<juce::TextButton>("MON");
            mon->setClickingTogglesState(false); mon->setMouseClickGrabsKeyboardFocus(false);
            mon->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff252a31));
            mon->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff2d6f8f));
            auto state = std::make_unique<std::atomic<bool>>(false);
            mon->onClick = [this, i] { handleMonitorClick(i); };
            owner.addAndMakeVisible(*mon); monitorButtons.push_back(std::move(mon)); monitoringEnabled.push_back(std::move(state));
            auto selector = std::make_unique<juce::ComboBox>();
            selector->setLookAndFeel(&libertyTrackInputPaletteStyle());
            selector->setColour(juce::ComboBox::backgroundColourId, LibertyUI::Colour::control);
            selector->setColour(juce::ComboBox::textColourId, LibertyUI::Colour::textPrimary);
            selector->setColour(juce::ComboBox::outlineColourId, LibertyUI::Colour::divider);
            selector->setTooltip(juce::String::fromUTF8("Entrée audio de cette piste : mono ou paire stéréo"));
            selector->onChange = [this, i]
            {
                if (i >= (int)inputSelectors.size() || recording) return;
                selectedInputModes[(size_t)i] = inputSelectors[(size_t)i]->getSelectedId() - 1000;
                if (armedTrack == i && isArmedTrackMonitoring() && configureInput())
                {
                    const int left = inputIndices.empty() ? 0 : inputIndices[0];
                    const int right = inputIndices.size() > 1 ? inputIndices[1] : left;
                    owner.audioEngine.setInputMonitoring(true, left, right);
                }
            };
            owner.addAndMakeVisible(*selector);
            inputSelectors.push_back(std::move(selector));
            selectedInputModes.push_back(0);
        }
    }

    void captureDeviceSignature()
    {
        deviceSignatureName = owner.audioEngine.getDeviceName();
        deviceSignatureRate = owner.audioEngine.getSampleRate();
        deviceSignatureBuffer = owner.audioEngine.getBufferSize();
    }

    void handleDeviceChange()
    {
        const auto name = owner.audioEngine.getDeviceName();
        const auto rate = owner.audioEngine.getSampleRate();
        const auto buffer = owner.audioEngine.getBufferSize();
        if (name == deviceSignatureName && rate == deviceSignatureRate && buffer == deviceSignatureBuffer)
            return;

        deviceSignatureName = name;
        deviceSignatureRate = rate;
        deviceSignatureBuffer = buffer;
        inputIndices.clear();

        if (recording)
        {
            stopRecording(false);
            return;
        }

        if (isArmedTrackMonitoring())
        {
            if (configureInput())
            {
                const int left = inputIndices.empty() ? 0 : inputIndices[0];
                const int right = inputIndices.size() > 1 ? inputIndices[1] : left;
                owner.audioEngine.setInputMonitoring(true, left, right);
                captureDeviceSignature();
                return;
            }

            clearMonitoringState();
        }

        disableInputWhenIdle();
        captureDeviceSignature();
    }

    double midiRecordStartSeconds = 0.0;
    MainComponent& owner;
    std::vector<std::unique_ptr<juce::TextButton>> armButtons;
    std::vector<std::unique_ptr<juce::TextButton>> monitorButtons;
    std::vector<std::unique_ptr<juce::ComboBox>> inputSelectors;
    std::vector<int> selectedInputModes; // 0 = default stereo, n = mono n, -n = stereo n/n+1
    juce::StringArray knownInputNames;
    std::vector<std::unique_ptr<std::atomic<bool>>> monitoringEnabled;
    juce::TextButton recButton;
    std::vector<int> inputIndices;
    std::unique_ptr<juce::TimeSliceThread> recordingThread;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> threadedWriter;
    juce::AudioBuffer<float> recordingBuffer;
    juce::File recordingFile;
    double recordStartSeconds = 0.0;
    int armedTrack = -1;
    bool recording = false;
    std::atomic<bool> recordingWriteFailed { false };
    bool callbackRegistered = false;
    juce::String deviceSignatureName;
    double deviceSignatureRate = 0.0;
    int deviceSignatureBuffer = 0;
};

class LibertyAudioRecordingBootstrap final : private juce::Timer
{
public:
    LibertyAudioRecordingBootstrap() { startTimerHz(10); }
    ~LibertyAudioRecordingBootstrap() override { shutdown(); }

    void processInput(AudioEngine* engine, const float* const* inputs, int numInputs, int numSamples)
    {
        if (engine == nullptr) return;
        for (auto& entry : controllers)
            if (entry.first != nullptr && &entry.first->audioEngine == engine && entry.second)
            {
                entry.second->processInputBlock(inputs, numInputs, numSamples);
                return;
            }
    }

    void triggerPunch(MainComponent* owner)
    {
        ensureAttached(owner);
        auto it = controllers.find(owner);
        if (it != controllers.end() && it->second)
            it->second->triggerPunchRecording();
    }

    void refreshTrackLayout(MainComponent* owner)
    {
        auto it = controllers.find(owner);
        if (it != controllers.end() && it->second) it->second->resized();
    }

    void ensureAttached(MainComponent* owner)
    {
        if (owner == nullptr || controllers.find(owner) != controllers.end())
            return;
        controllers.emplace(owner, std::make_unique<LibertyAudioRecordingController>(*owner));
    }

    bool isRecordingActive(MainComponent* owner) const
    {auto it=controllers.find(owner);return it!=controllers.end()&&it->second&&it->second->isRecordingActive();}

    void prepareForProjectReset(MainComponent* owner)
    {
        auto it = controllers.find(owner);
        if (it != controllers.end() && it->second)
            it->second->prepareForProjectReset();
    }

    void shutdown()
    {
        stopTimer();
        controllers.clear();
    }

private:
    void timerCallback() override
    {
        auto& desktop = juce::Desktop::getInstance();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
        {
            auto* topLevel = desktop.getComponent(i);
            auto* main = dynamic_cast<MainComponent*>(topLevel);
            if (main == nullptr)
                if (auto* window = dynamic_cast<juce::DocumentWindow*>(topLevel))
                    main = dynamic_cast<MainComponent*>(window->getContentComponent());
            if (main != nullptr && controllers.find(main) == controllers.end())
            {
                ensureAttached(main);
                return;
            }
        }
    }

    std::map<MainComponent*, std::unique_ptr<LibertyAudioRecordingController>> controllers;
};

static LibertyDeferredUi::Deferred<LibertyAudioRecordingBootstrap> libertyAudioRecordingBootstrap;

void processLibertyRecordingInput(AudioEngine* engine, const float* const* inputs, int numInputs, int numSamples)
{
    libertyAudioRecordingBootstrap->processInput(engine, inputs, numInputs, numSamples);
}

bool isLibertyAudioRecordingActive(MainComponent* owner)
{return owner!=nullptr&&libertyAudioRecordingBootstrap->isRecordingActive(owner);}

void prepareLibertyAudioRecordingForProjectReset(MainComponent* owner)
{
    if (owner != nullptr)
        libertyAudioRecordingBootstrap->prepareForProjectReset(owner);
}

void shutdownLibertyAudioRecordingController()
{
    libertyAudioRecordingBootstrap->shutdown();
}

void ensureLibertyAudioRecordingController(MainComponent* owner)
{
    libertyAudioRecordingBootstrap->ensureAttached(owner);
}

void refreshLibertyRecordingTrackLayout(MainComponent* owner)
{
    if (owner != nullptr) libertyAudioRecordingBootstrap->refreshTrackLayout(owner);
}

void triggerLibertyPunchRecording(MainComponent* owner)
{
    if (owner != nullptr) libertyAudioRecordingBootstrap->triggerPunch(owner);
}
