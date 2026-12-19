double snapLibertyTimelineTime(double seconds, double bpm) noexcept;
double getLibertySnapStepSeconds(double bpm) noexcept;
#include "MainComponent.h"
#include "PluginHost.h"
#include "DockMixerDbScale.h"
void ensureLibertyTrackHeaderMixControls(MainComponent* owner);
void showLibertyTrackHeaderColourMenu(MainComponent&, juce::Point<int>, int);
int getLibertyTrackColourId(int);
juce::Colour libertySharedTrackColour(int);
void showLibertyMixerColourPalette(juce::Point<int>,int,std::function<void(int)>);
void visitLibertyFolderMidiRegions(MainComponent&,bool,int,const std::function<void(double,double)>&);
void selectLibertyFolderClips(MainComponent&,const juce::String&);
constexpr juce::uint32 libertyTrackPalette[33] = {
    0xff31506a, 0xff3b82f6, 0xff22c55e, 0xffeab308, 0xfff97316,
    0xffef4444, 0xffa855f7, 0xffec4899, 0xff14b8a6,
    0xff60a5fa, 0xff84cc16, 0xfffacc15, 0xfffb923c,
    0xfff87171, 0xffc084fc, 0xfff472b6, 0xff2dd4bf,
    0xff1d4ed8, 0xff15803d, 0xffa16207, 0xffc2410c,
    0xffb91c1c, 0xff7e22ce, 0xffbe185d, 0xff0f766e,
    0xff93c5fd, 0xffbbf7d0, 0xfffde68a, 0xfffed7aa,
    0xfffecaca, 0xffe9d5ff, 0xfffbcfe8, 0xff99f6e4
};
#include "LibertyDrumSampler.h"
#include "MidiEditor.h"
#include "LibertyDesignSystem.h"
void closeFloatingStepSequencerWindow();
void closeFloatingDrumSamplerWindow();
void showLibertySoundMatchForPad(MainComponent*,std::shared_ptr<const juce::AudioBuffer<float>>,double,juce::String,juce::File,std::function<void(const juce::File&)>);
void showFloatingDrumSamplerWindow(AudioEngine&,MainComponent&,int);
void resizeLibertyDynamicTrackController(MainComponent*);
void ensureLibertyPageModeCoordinator(MainComponent*);
void resizeLibertyGridSnapController(MainComponent*);
void clearLibertyAudioClipResizeSource(AudioEngine&, int);

void resizeLibertyMixConsole(MainComponent*);
void resizeLibertyBrowserResizeController(MainComponent*);
void resizeLibertyMultiMidiClipController(MainComponent*);
bool handleLibertyInstrumentGridDoubleClick(MainComponent&, juce::Point<int>);
void ensureLibertyAudioRecordingController(MainComponent*);
void ensureLibertyBrowserController(MainComponent*);
bool isLibertyMixConsoleVisible(MainComponent*);
bool isLibertyPerformVisible(MainComponent*);
bool commitLibertySequencerMidiClip(MainComponent&, const std::vector<MidiEngine::NoteEvent>&, int, double, double, bool revealEditor);

double getLibertyTimelinePixelsPerSecond() noexcept;
int getLibertyTrackRowHeight() noexcept;
int getLibertyActiveTool();

namespace
{
constexpr int menuNew = 1;
constexpr int menuOpen = 2;
constexpr int menuSave = 3;
constexpr int menuSaveAs = 4;

bool isSupportedAudioFile(const juce::String& path)
{
    const auto extension = juce::File(path).getFileExtension().toLowerCase();
    return extension == ".wav" || extension == ".aif" || extension == ".aiff";
}

bool exportTrackToProjectMedia(const juce::File& projectFile,
                               int trackIndex,
                               const juce::AudioBuffer<float>* buffer,
                               double sampleRate,
                               juce::File& exportedFile)
{
    if (buffer == nullptr || buffer->getNumSamples() <= 0 || buffer->getNumChannels() <= 0 || sampleRate <= 0.0)
        return false;

    auto mediaFolder = projectFile.getSiblingFile(projectFile.getFileNameWithoutExtension() + "_Media");
    if (!mediaFolder.createDirectory().wasOk() && !mediaFolder.isDirectory())
        return false;

    exportedFile = mediaFolder.getChildFile("Audio_" + juce::String(trackIndex + 1) + ".wav");
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::FileOutputStream> outputStream(exportedFile.createOutputStream());
    if (outputStream == nullptr)
        return false;

    std::unique_ptr<juce::AudioFormatWriter> writer(wavFormat.createWriterFor(outputStream.get(), sampleRate,
                                                                                static_cast<unsigned int>(buffer->getNumChannels()),
                                                                                24, {}, 0));
    if (writer == nullptr)
        return false;
    outputStream.release();
    return writer->writeFromAudioSampleBuffer(*buffer, 0, buffer->getNumSamples());
}
}

void triggerLibertyPunchRecording(MainComponent*);

void MainComponent::updateLoopPunchButtons()
{
    for (auto* b : { &punchInButton, &loopButton, &punchOutButton })
    {
        b->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202c37));
        b->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffdbe6ed));
    }
    if (punchInEnabled) punchInButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff725027));
    if (loopEnabled) loopButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff246a58));
    if (punchOutEnabled) punchOutButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff725027));
    repaint();
}

bool handleLibertyClipNameDoubleClick(MainComponent&,juce::Point<int>);
bool isLibertyClipNameAt(MainComponent&,juce::Point<int>);
void setLibertyClipManualName(MainComponent&,const juce::String&,const juce::String&);

MainComponent::MainComponent()
{
    addAndMakeVisible(dockMixerInputLayer);
    mixerHorizontalScrollBar.addListener(this);
    addAndMakeVisible(mixerHorizontalScrollBar);
    dockMixerInputLayer.setBounds(0, getMixerTop(), getWidth(), juce::jmax(0, getHeight() - getMixerTop()));
    // Native child button receives clicks even if another controller overlays
    // the dock; the sequencer itself stays embedded in the original dock.
    stepSequencerDockButton.setMouseClickGrabsKeyboardFocus(false);
    stepSequencerDockButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff23535d));
    stepSequencerDockButton.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    stepSequencerDockButton.onClick = [this]
    {
        const int instrumentFirst = getAudioTrackCount() + getMidiTrackCount();
        const bool validInstrument = selectedTrack >= instrumentFirst
            && selectedTrack < instrumentFirst + getInstrumentTrackCount();
        const bool validMidi = selectedTrack >= getAudioTrackCount()
            && selectedTrack < instrumentFirst;
        if (!validInstrument && !validMidi)
        {
            if (getInstrumentTrackCount() > 0) selectedTrack = instrumentFirst;
            else if (getMidiTrackCount() > 0) selectedTrack = getAudioTrackCount();
            else return;
        }
        dockStepSequencerMode = true;
        dockMixerMode = false;
        repaint();
    };
    addAndMakeVisible(stepSequencerDockButton);
    punchInButton.setButtonText("IN");
    loopButton.setButtonText("LOOP");
    punchOutButton.setButtonText("OUT");
    for (auto* b : { &punchInButton, &loopButton, &punchOutButton })
    {
        b->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    punchInButton.setBounds(600, 38, 39, 28);
    loopButton.setBounds(643, 38, 52, 28);
    punchOutButton.setBounds(699, 38, 39, 28);
    punchInButton.onClick = [this]
    {
        punchInEnabled = !punchInEnabled;
        if (punchInEnabled) punchInSeconds = juce::jmax(0.0, playheadSeconds);
        updateLoopPunchButtons();
    };
    loopButton.onClick = [this]
    {
        loopEnabled = !loopEnabled;
        if (loopEndSeconds <= loopStartSeconds)
            loopEndSeconds = loopStartSeconds + 4.0 * 60.0 / juce::jmax(1.0, tempoBpm);
        audioEngine.setLoopTransportEndSeconds(loopEnabled ? loopEndSeconds : 0.0);
        updateLoopPunchButtons();
    };
    punchOutButton.onClick = [this]
    {
        punchOutEnabled = !punchOutEnabled;
        if (punchOutEnabled) punchOutSeconds = juce::jmax(punchInSeconds + 0.1, playheadSeconds);
        updateLoopPunchButtons();
    };
    updateLoopPunchButtons();
    // Extra height is intentional: six 96+ px track rows plus the mixer must fit
    // without controls colliding or being pushed under the mixer.
    setSize(1440, 980);
    waveformMin.resize((size_t) audioEngine.getAudioTrackCount());
    waveformMax.resize((size_t) audioEngine.getAudioTrackCount());
    trackSourceFiles.resize((size_t) audioEngine.getAudioTrackCount());
    pendingAudioFileNames.resize((size_t) audioEngine.getAudioTrackCount());
    pendingAudioLengths.resize((size_t) audioEngine.getAudioTrackCount());
    pendingAudioStartSeconds.resize((size_t) audioEngine.getAudioTrackCount());
    pendingAudioWarpStates.resize((size_t) audioEngine.getAudioTrackCount());
    instrumentStepSequencers.resize((size_t) dynamicInstrumentTrackCount);
    midiStepSequencers.resize((size_t) dynamicMidiTrackCount);
    audioEngine.initialise();
    auto drumSampler = std::make_shared<LibertyDrumSampler>();
    drumSampler->prepare(audioEngine.getDeviceManager().getCurrentAudioDevice() != nullptr
        ? audioEngine.getDeviceManager().getCurrentAudioDevice()->getCurrentSampleRate() : 44100.0);
    // A new empty project must have audible pads when the user presses PLAY.
    // User kits and saved projects can replace the built-in kit afterwards.
    drumSampler->loadFactoryKit(0);
    drumSampler->loadStarterPattern();
    audioEngine.setDrumSampler(std::move(drumSampler));
    initializeProjectTracking(); // Project actions now live in the Fichier menu.
    dockResizeHandle.setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    dockResizeHandle.onStart = [this] { dockDragStartHeight = mixerHeight; };
    dockResizeHandle.onDragDelta = [this](int delta)
    {
        // Keep the drag origin stable for the full gesture.
        if (!dockResizeHandle.isMouseButtonDown()) return;
        const int maximumHeight = juce::jmax(246, getHeight() - getArrangeTop() - 110);
        mixerHeight = juce::jlimit(180, maximumHeight, dockDragStartHeight + delta);
        resized();
    };
    addAndMakeVisible(dockResizeHandle);
    dockVisibilityButton.setButtonText(juce::String::fromUTF8("▾"));
    dockVisibilityButton.setTooltip(juce::String::fromUTF8("Masquer le dock"));
    dockVisibilityButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff263644));
    dockVisibilityButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffb8e8ec));
    dockVisibilityButton.onClick = [this]
    {
        dockCollapsed = !dockCollapsed;
        dockVisibilityButton.setButtonText(dockCollapsed ? juce::String::fromUTF8("▴") : juce::String::fromUTF8("▾"));
        dockVisibilityButton.setTooltip(dockCollapsed ? juce::String::fromUTF8("Afficher le dock") : juce::String::fromUTF8("Masquer le dock"));
        resized();
    };
    addAndMakeVisible(dockVisibilityButton);
    addAndMakeVisible(dockNavigationHitLayer);
    // Do not register MainComponent as its own recursive mouse listener:
    // a click on the component would be dispatched twice, immediately
    // toggling PLAY / instrument MON / REC back to their previous state.
    // DockNavigationHitLayer handles the dock tabs independently.
    setWantsKeyboardFocus(true);
    startTimerHz(30);
}

MainComponent::~MainComponent() { closeFloatingDrumSamplerWindow(); closeFloatingStepSequencerWindow(); }

bool isLibertyFloatingDrumSamplerVisible() noexcept;

void MainComponent::paintOverChildren(juce::Graphics& g)
{
    // Only ARRANGEMENT owns this playhead. paintOverChildren runs after all
    // child pages are painted, so without both guards the orange timeline
    // cursor bleeds through the independent PERFORMANCE clip/scene grid.
    if (isLibertyMixConsoleVisible(this) || isLibertyPerformVisible(this)) return;
    // Paint only the playhead above child clip components. The original
    // playhead/ruler and dock navigation remain in paint(); no MIDI state,
    // clip ownership, hit testing, or audio routing is changed here.
    const float x = static_cast<float>(trackHeaderWidth)
        + static_cast<float>(playheadSeconds * getLibertyTimelinePixelsPerSecond());
    if (x < static_cast<float>(trackHeaderWidth) || x > static_cast<float>(getWidth()))
        return;
    const int top = getArrangeTop();
    const int bottom = getMixerTop();
    if (bottom <= top)
        return;
    const juce::Graphics::ScopedSaveState saved(g);
    g.reduceClipRegion(juce::Rectangle<int>(trackHeaderWidth, top,
                                            juce::jmax(0, getWidth() - trackHeaderWidth),
                                            bottom - top));
    const auto cursor=LibertyUI::Colour::accentAmber.brighter(isPlaying?0.14f:0.f);
    g.setColour(LibertyUI::Colour::canvasDeep.withAlpha(0.78f));
    g.drawLine(x,static_cast<float>(top),x,static_cast<float>(bottom),4.f);
    g.setColour(cursor.withAlpha(isPlaying?0.24f:0.12f));
    g.drawLine(x,static_cast<float>(top),x,static_cast<float>(bottom),3.f);
    g.setColour(cursor);
    g.drawLine(x,static_cast<float>(top),x,static_cast<float>(bottom),1.2f);
}

void MainComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds();
    // Liberty Pro design system: shared canvas across transport, arrange and dock.
    g.fillAll(LibertyUI::Colour::canvas);
    auto transport = bounds.removeFromTop(transportHeight);
    auto mixer = bounds.removeFromBottom(juce::jmin(dockCollapsed ? 32 : mixerHeight, juce::jmax(0, bounds.getHeight() - trackRulerHeight)));
    drawTransport(g, transport);
    {
        // Clip the complete arranger paint pass, including partially visible track controls.
        const juce::Graphics::ScopedSaveState arrangeClip(g);
        g.reduceClipRegion(bounds);
        drawTrackArea(g, bounds);
    }
    if (dockCollapsed)
    {
        g.setColour(juce::Colour(0xff182530));
        g.fillRect(mixer);
        g.setColour(juce::Colour(0xff40515f));
        g.fillRect(mixer.getX(), mixer.getY(), mixer.getWidth(), 1);
        g.setColour(juce::Colour(0xffb8e8ec));
        g.setFont(juce::Font(12.0f));
        g.drawText("DOCK", 12, mixer.getY() + 6, 100, 20, juce::Justification::centredLeft);
        return;
    }
    // A fine two-tone docking seam replaces the former heavy gold bar.
    // The draggable hit area is unchanged; this is paint-only.
    g.setColour(LibertyUI::Colour::canvasDeep);
    g.fillRect(0,mixer.getY()-5,getWidth(),7);
    g.setGradientFill(juce::ColourGradient(
        LibertyUI::Colour::accent.withAlpha(0.85f),0.f,(float)mixer.getY(),
        LibertyUI::Colour::accentBlue.withAlpha(0.4f),
        (float)getWidth(),(float)mixer.getY(),false));
    g.fillRect(0,mixer.getY()-2,getWidth(),2);
    g.setColour(LibertyUI::Colour::dividerSoft);
    g.fillRect(0,mixer.getY(),getWidth(),1);
    const int instrumentFirst = getAudioTrackCount() + getMidiTrackCount();
    const bool showStepSequencer = selectedTrack >= instrumentFirst && selectedTrack < instrumentFirst + getInstrumentTrackCount();
    const bool isMidiDockTrack = selectedTrack >= getAudioTrackCount() && selectedTrack < instrumentFirst;
    const bool isAudioDockTrack = selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
                                  && audioEngine.hasAudioFile(selectedTrack);
    const auto editorArea = (!dockMixerMode && (isMidiDockTrack || showStepSequencer || isAudioDockTrack))
        ? mixer.withTrimmedTop(36).withTrimmedLeft(310) : mixer;
    if (dockFxMode && selectedTrack >= 0 && selectedTrack < getAudioTrackCount())
    {
        auto& host = LibertyPluginHost::instance();
        const auto rack = mixer.withTrimmedLeft(220).reduced(18, 16);
        g.setColour(juce::Colour(0xff101d2b));
        g.fillRoundedRectangle(rack.toFloat(), 9.0f);
        g.setColour(juce::Colour(0xff54d6dc));
        g.setFont(juce::Font(16.0f, juce::Font::bold));
        g.drawText("EFFETS AUDIO", rack.getX()+18, rack.getY()+10, 260, 30, juce::Justification::centredLeft);
        const int cardWidth = 168;
        const int gap = 12;
        const int cardY = rack.getY() + 52;
        const int cardHeight = juce::jmin(94, juce::jmax(0, rack.getBottom() - cardY - 12));
        for (int slot = 0; slot < LibertyPluginHost::effectSlotsPerTrack; ++slot)
        {
            const int x = rack.getX() + 16 + slot * (cardWidth + gap);
            if (x + cardWidth > rack.getRight() - 8 || cardHeight < 48) break;
            const auto card = juce::Rectangle<int>(x, cardY, cardWidth, cardHeight);
            const bool loaded = host.hasEffectForTrackSlot(selectedTrack, slot);
            g.setColour(juce::Colour(0xff0c1826));
            g.fillRoundedRectangle(card.toFloat(), 10.0f);
            g.setColour(loaded ? juce::Colour(0xff4ac5d3) : juce::Colour(0xff364e60));
            g.drawRoundedRectangle(card.toFloat().reduced(0.7f), 10.0f, loaded ? 1.6f : 1.0f);
            const auto icon = juce::Rectangle<float>((float)x + 13, (float)cardY + 13, 34.0f, 34.0f);
            g.setColour(loaded ? juce::Colour(0xff205d6e) : juce::Colour(0xff263a49));
            g.fillRoundedRectangle(icon, 8.0f);
            // Vector waveform icon, crisp at all display scales.
            g.setColour(loaded ? juce::Colour(0xff9cecf0) : juce::Colour(0xff68808c));
            juce::Path waveIcon;
            waveIcon.startNewSubPath(icon.getX()+5,icon.getCentreY());
            waveIcon.lineTo(icon.getX()+10,icon.getCentreY()-6);
            waveIcon.lineTo(icon.getX()+15,icon.getCentreY()+6);
            waveIcon.lineTo(icon.getX()+20,icon.getCentreY()-9);
            waveIcon.lineTo(icon.getX()+25,icon.getCentreY()+4);
            waveIcon.lineTo(icon.getRight()-4,icon.getCentreY());
            g.strokePath(waveIcon, juce::PathStrokeType(1.8f));
            g.setColour(juce::Colour(0xff92aeba));
            g.setFont(juce::Font(10.0f));
            g.drawText("EFFET " + juce::String(slot+1), x+55, cardY+14, cardWidth-65, 15, juce::Justification::centredLeft);
            g.setColour(loaded ? juce::Colour(0xffedfaff) : juce::Colour(0xff718a9b));
            g.setFont(juce::Font(12.0f, juce::Font::bold));
            g.drawFittedText(loaded ? host.getEffectNameForTrackSlot(selectedTrack,slot) : "Ajouter un effet",
                             x+12,cardY+54,cardWidth-24,25,juce::Justification::centredLeft,1);
        }
    }
    else if (!dockMixerMode && isAudioDockTrack)
    {
        // First audio-dock surface: a non-destructive, scalable waveform view.
        // It reuses the waveform cache already drawn by the arranger.
        g.setColour(juce::Colour(0xff0b1521));
        g.fillRect(editorArea);
        const auto inner = editorArea.reduced(14, 12);
        g.setColour(juce::Colour(0xffdcebf4));
        g.setFont(juce::Font(15.0f, juce::Font::bold));
        g.drawText("EDITEUR AUDIO  |  " + getTrackDisplayName(selectedTrack),
                   inner.getX(), inner.getY(), inner.getWidth(), 24,
                   juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff92b7c8));
        g.setFont(juce::Font(11.0f));
        // Reserve the right-hand area for selection controls: no text overlap.
        const bool compactSelectionBar = inner.getWidth() < 600;
        const int toolbarWidth = juce::jmin(280, juce::jmax(0, inner.getWidth()));
        const int helpWidth = compactSelectionBar ? inner.getWidth()
            : juce::jmax(0, inner.getWidth() - toolbarWidth - 12);
        g.drawText("Molette : zoom  |  Maj + molette : deplacement  |  Zoom "
                       + juce::String(audioDockZoom, 1) + "x",
                   inner.getX(), inner.getY() + 23, helpWidth, 18,
                   juce::Justification::centredLeft, true);
        // Audio selection controls share the existing dock header.
        const auto selectionBar = juce::Rectangle<int>(inner.getRight() - toolbarWidth,
            inner.getY() + (compactSelectionBar ? 44 : 22), toolbarWidth, 21);
        const char* selectionLabels[] = { "TOUT", "EFFACER", "DEBUT", "FIN" };
        const char* shortLabels[] = { "T", "X", "D", "F" };
        for (int buttonIndex = 0; buttonIndex < 4; ++buttonIndex)
        {
            const int slotWidth = selectionBar.getWidth() / 4;
            const auto button = selectionBar.withX(selectionBar.getX() + buttonIndex * slotWidth)
                                            .withWidth(juce::jmax(0, slotWidth - 3));
            g.setColour(juce::Colour(0xff203b4d));
            g.fillRoundedRectangle(button.toFloat(), 3.0f);
            g.setColour(juce::Colour(0xff83bed4));
            g.drawRoundedRectangle(button.toFloat(), 3.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText(slotWidth >= 48 ? selectionLabels[buttonIndex]
                                        : shortLabels[buttonIndex],
                       button, juce::Justification::centred);
        }
        const auto formatButton = juce::Rectangle<int>(
            inner.getX(), inner.getY() + (compactSelectionBar ? 70 : 46),
            juce::jmin(126, juce::jmax(0, inner.getWidth())), 20);
        const char* formatNames[] = { "SECONDES", "MIN:SEC", "ECHANTILLONS", "MESURES" };
        g.setColour(juce::Colour(0xff203b4d));
        g.fillRoundedRectangle(formatButton.toFloat(), 3.0f);
        g.setColour(juce::Colour(0xff83bed4));
        g.drawRoundedRectangle(formatButton.toFloat(), 3.0f, 1.0f);
        g.setFont(juce::Font(10.0f, juce::Font::bold));
        g.drawText(juce::String(formatNames[juce::jlimit(0, 3, audioDockTimeFormat)]),
                   formatButton, juce::Justification::centred);
        // Ableton-style focus: fit the selected audio range to the dock width.
        const auto focusButton = juce::Rectangle<int>(
            formatButton.getRight() + 6, formatButton.getY(),
            juce::jmin(116, juce::jmax(0, inner.getRight() - formatButton.getRight() - 6)), 20);
        if (focusButton.getWidth() >= 45)
        {
            g.setColour(juce::Colour(0xff203b4d));
            g.fillRoundedRectangle(focusButton.toFloat(), 3.0f);
            g.setColour(juce::Colour(0xff83bed4));
            g.drawRoundedRectangle(focusButton.toFloat(), 3.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText(focusButton.getWidth() >= 95 ? "ZOOM SELECTION" : "ZOOM",
                focusButton, juce::Justification::centred);
        }
        // Compact Warp access reuses the existing track warp engine.
        const auto warpButton = juce::Rectangle<int>(
            focusButton.getRight() + 6, formatButton.getY(),
            juce::jmin(112, juce::jmax(0, inner.getRight() - focusButton.getRight() - 6)), 20);
        if (warpButton.getWidth() >= 55)
        {
            const bool warpOn = audioEngine.isTrackWarpEnabled(selectedTrack);
            g.setColour(warpOn ? juce::Colour(0xff285b76) : juce::Colour(0xff203b4d));
            g.fillRoundedRectangle(warpButton.toFloat(), 3.0f);
            g.setColour(warpOn ? juce::Colour(0xffa4e1f2) : juce::Colour(0xff83bed4));
            g.drawRoundedRectangle(warpButton.toFloat(), 3.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText(warpOn ? "WARP : ON" : "WARP : OFF",
                       warpButton, juce::Justification::centred);
        }
        const auto snapButton = juce::Rectangle<int>(
            warpButton.getRight() + 6, formatButton.getY(),
            juce::jmin(110, juce::jmax(0, inner.getRight() - warpButton.getRight() - 6)), 20);
        if (snapButton.getWidth() >= 50)
        {
            g.setColour(audioDockSnapEnabled ? juce::Colour(0xff355674) : juce::Colour(0xff203344));
            g.fillRoundedRectangle(snapButton.toFloat(), 4.0f);
            g.setColour(juce::Colour(0xffd9ad65));
            g.drawRoundedRectangle(snapButton.toFloat(), 4.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText(audioDockSnapEnabled ? "SNAP ON" : "SNAP OFF",
                snapButton, juce::Justification::centred);
        }
        const auto loopButton = juce::Rectangle<int>(
            snapButton.getRight() + 6, formatButton.getY(),
            juce::jmin(100, juce::jmax(0, inner.getRight() - snapButton.getRight() - 6)), 20);
        if (loopButton.getWidth() >= 48)
        {
            g.setColour(audioDockLoopEnabled ? juce::Colour(0xff276957) : juce::Colour(0xff203b4d));
            g.fillRoundedRectangle(loopButton.toFloat(), 4.0f);
            g.setColour(juce::Colour(0xff39d7b5));
            g.drawRoundedRectangle(loopButton.toFloat(), 4.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText(audioDockLoopEnabled ? "LOOP ON" : "LOOP OFF",
                loopButton, juce::Justification::centred);
        }
        const auto transientButton = juce::Rectangle<int>(
            loopButton.getRight() + 6, formatButton.getY(),
            juce::jmin(98, juce::jmax(0, inner.getRight() - loopButton.getRight() - 6)), 20);
        if (transientButton.getWidth() >= 65)
        {
            g.setColour(audioDockTransientEnabled ? juce::Colour(0xff246a62) : juce::Colour(0xff29475f));
            g.fillRoundedRectangle(transientButton.toFloat(), 4.0f);
            g.setColour(juce::Colour(0xff79d7c4));
            g.drawRoundedRectangle(transientButton.toFloat(), 4.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText(audioDockTransientEnabled ? "TRANS ON" : "TRANS OFF",
                transientButton, juce::Justification::centred);
        }
        const auto gainPitchButton = juce::Rectangle<int>(
            transientButton.getRight() + 6, formatButton.getY(),
            juce::jmin(114, juce::jmax(0, inner.getRight() - transientButton.getRight() - 6)), 20);
        if (gainPitchButton.getWidth() >= 65)
        {
            g.setColour(juce::Colour(0xff29475f));
            g.fillRoundedRectangle(gainPitchButton.toFloat(), 4.0f);
            g.setColour(juce::Colour(0xff7fcbea));
            g.drawRoundedRectangle(gainPitchButton.toFloat(), 4.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText("PROPRIETES", gainPitchButton, juce::Justification::centred);
        }
        const auto reverseButton = juce::Rectangle<int>(
            gainPitchButton.getRight() + 6, formatButton.getY(),
            juce::jmin(84, juce::jmax(0, inner.getRight() - gainPitchButton.getRight() - 6)), 20);
        if (reverseButton.getWidth() >= 55)
        {
            g.setColour(audioEngine.isTrackClipReversed(selectedTrack)
                ? juce::Colour(0xff654c86) : juce::Colour(0xff29475f));
            g.fillRoundedRectangle(reverseButton.toFloat(), 4.0f);
            g.setColour(juce::Colour(0xffc6a6f2));
            g.drawRoundedRectangle(reverseButton.toFloat(), 4.0f, 1.0f);
            g.setFont(juce::Font(10.0f, juce::Font::bold));
            g.drawText("REVERSE", reverseButton, juce::Justification::centred);
        }
        // Adaptive time ruler: seconds, milliseconds and individual samples.
        const int rulerTop = compactSelectionBar ? 94 : 70;
        const auto ruler = inner.withTrimmedTop(rulerTop).withHeight(24);
        const auto wave = inner.withTrimmedTop(rulerTop + 28).reduced(0, 8);
        const auto rulerSnapshot = audioEngine.getAudioBufferSnapshot(selectedTrack);
        const int rulerSamples = rulerSnapshot != nullptr ? rulerSnapshot->getNumSamples() : 0;
        const double rulerDuration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
        if (ruler.getWidth() > 10 && rulerSamples > 0 && rulerDuration > 0.0)
        {
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            const double spanSeconds = rulerDuration * visible;
            const double secondsPerPixel = spanSeconds / (double) ruler.getWidth();
            const double samplesPerPixel = (double) rulerSamples * visible / (double) ruler.getWidth();
            const bool sampleMode = audioDockTimeFormat == 2;
            const bool milliMode = audioDockTimeFormat == 0 && spanSeconds < 1.0;
            const bool beatMode = audioDockTimeFormat == 3;
            const double beatSeconds = 60.0 / juce::jmax(1.0, tempoBpm)
                * (4.0 / (double) juce::jmax(1, timeSignatureDenominator));
            const int beatsPerMeasure = juce::jmax(1, timeSignatureNumerator);
            const double unitsPerSecond = beatMode ? 1.0 / beatSeconds : 1.0;
            const double desiredStep = sampleMode ? samplesPerPixel * 85.0
                                     : milliMode ? secondsPerPixel * 85000.0
                                                 : secondsPerPixel * 85.0 * unitsPerSecond;
            const double magnitude = std::pow(10.0, std::floor(std::log10(juce::jmax(1.0e-12, desiredStep))));
            const double normalized = desiredStep / magnitude;
            const double step = magnitude * (normalized <= 1.0 ? 1.0 : normalized <= 2.0 ? 2.0
                                                : normalized <= 5.0 ? 5.0 : 10.0);
            const double rangeStart = offset * (sampleMode ? (double) rulerSamples
                                                 : milliMode ? rulerDuration * 1000.0
                                                 : rulerDuration * unitsPerSecond);
            const double rangeLength = visible * (sampleMode ? (double) rulerSamples
                                                   : milliMode ? rulerDuration * 1000.0
                                                   : rulerDuration * unitsPerSecond);
            g.setColour(juce::Colour(0xff172d3d));
            g.fillRect(ruler);
            g.setColour(juce::Colour(0xff527184));
            g.drawHorizontalLine(ruler.getBottom() - 1, (float) ruler.getX(), (float) ruler.getRight());
            g.setFont(juce::Font(10.0f));
            const double firstTick = std::ceil(rangeStart / step) * step;
            for (double tick = firstTick; tick <= rangeStart + rangeLength;
                 tick += step)
            {
                const int x = ruler.getX() + (int) std::lround(
                    (tick - rangeStart) / rangeLength * (double) ruler.getWidth());
                if (x < ruler.getX() || x >= ruler.getRight()) continue;
                g.setColour(juce::Colour(0xff638ba2));
                g.drawVerticalLine(x, (float) ruler.getBottom() - 7, (float) ruler.getBottom());
                g.setColour(juce::Colour(0xffb9d4e2));
                const double tickSeconds = sampleMode
                    ? tick * rulerDuration / (double) rulerSamples
                    : milliMode ? tick / 1000.0 : tick / unitsPerSecond;
                const juce::int64 clockMs = (juce::int64) std::llround(tickSeconds * 1000.0);
                const juce::String clock = juce::String(clockMs / 60000).paddedLeft('0', 2)
                    + ":" + juce::String((clockMs / 1000) % 60).paddedLeft('0', 2)
                    + "." + juce::String(clockMs % 1000).paddedLeft('0', 3);
                const juce::int64 beatIndex = (juce::int64) std::floor(tick);
                const juce::String label = sampleMode
                    ? juce::String((juce::int64) std::llround(tick)) + " ech"
                    : beatMode ? juce::String(beatIndex / beatsPerMeasure + 1) + "."
                        + juce::String(beatIndex % beatsPerMeasure + 1)
                    : audioDockTimeFormat == 1 ? clock
                    : milliMode ? juce::String(tick, step < 1.0 ? 2 : 0) + " ms"
                                : juce::String(tick, step < 1.0 ? 2 : 0) + " s";
                g.drawText(label, x + 3, ruler.getY() + 1, 82, 15,
                           juce::Justification::centredLeft, true);
            }
        }
        g.setColour(juce::Colour(0xff152b3b));
        g.fillRoundedRectangle(wave.toFloat(), 5.0f);
        if (audioSelectionActive && audioSelectionTrack == selectedTrack)
        {
            const double left = juce::jmin(audioSelectionStart, audioSelectionEnd);
            const double right = juce::jmax(audioSelectionStart, audioSelectionEnd);
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            const int x1 = wave.getX() + (int) std::lround((left - offset) / visible * wave.getWidth());
            const int x2 = wave.getX() + (int) std::lround((right - offset) / visible * wave.getWidth());
            const auto selection = juce::Rectangle<int>(juce::jmax(wave.getX(), x1), wave.getY(),
                juce::jmax(0, juce::jmin(wave.getRight(), x2) - juce::jmax(wave.getX(), x1)), wave.getHeight());
            g.setColour(juce::Colour(0xff276d90).withAlpha(0.35f));
            g.fillRect(selection);
            g.setColour(juce::Colour(0xff9ee4f3));
            for (int handleX : { x1, x2 })
            {
                if (handleX >= wave.getX() && handleX < wave.getRight())
                {
                    g.drawVerticalLine(handleX, (float) wave.getY(), (float) wave.getBottom());
                    g.fillRoundedRectangle((float) handleX - 4.0f, (float) wave.getY() + 4.0f,
                                           8.0f, 18.0f, 3.0f);
                }
            }
            // Floating readout follows the active selection handle during drag.
            if (draggingAudioSelection && wave.getWidth() > 140)
            {
                const double activeFraction = audioSelectionDragHandle == 1
                    ? audioSelectionStart : audioSelectionEnd;
                const double clipSeconds = audioEngine.getAudioFileLengthSeconds(selectedTrack);
                const auto audioSnapshot = audioEngine.getAudioBufferSnapshot(selectedTrack);
                const juce::int64 totalSamples = audioSnapshot != nullptr
                    ? audioSnapshot->getNumSamples() : 0;
                const juce::int64 samplePosition = (juce::int64) std::llround(
                    activeFraction * (double) totalSamples);
                const double seconds = activeFraction * clipSeconds;
                const double milliseconds = seconds * 1000.0;
                // Round once to milliseconds so 59.9996s becomes 01:00.000.
                const juce::int64 totalMilliseconds = (juce::int64) std::llround(milliseconds);
                const juce::int64 minutesPart = totalMilliseconds / 60000;
                const juce::int64 secondsPart = (totalMilliseconds / 1000) % 60;
                const juce::int64 millisPart = totalMilliseconds % 1000;
                const juce::String clock = juce::String(minutesPart).paddedLeft('0', 2)
                    + ":" + juce::String(secondsPart).paddedLeft('0', 2)
                    + "." + juce::String(millisPart).paddedLeft('0', 3);
                // Match the tooltip's primary value to the selected ruler format.
                const double beatSeconds = 60.0 / juce::jmax(1.0, tempoBpm)
                    * (4.0 / (double) juce::jmax(1, timeSignatureDenominator));
                const int beatsPerMeasure = juce::jmax(1, timeSignatureNumerator);
                const double beatPosition = seconds / beatSeconds;
                const juce::int64 wholeBeat = (juce::int64) std::floor(beatPosition);
                const juce::String musicalPosition =
                    juce::String(wholeBeat / beatsPerMeasure + 1) + "."
                    + juce::String(wholeBeat % beatsPerMeasure + 1) + "."
                    + juce::String((int) std::floor(
                        (beatPosition - (double) wholeBeat) * 960.0));
                const juce::String primaryValue = audioDockTimeFormat == 1 ? clock
                    : audioDockTimeFormat == 2 ? juce::String(samplePosition) + " ech"
                    : audioDockTimeFormat == 3 ? musicalPosition
                    : juce::String(seconds, 5) + " s";
                const juce::String readout = primaryValue + "  |  "
                    + clock + "  |  " + juce::String(samplePosition) + " ech";
                const int handleX = wave.getX() + (int) std::lround(
                    (activeFraction - offset) / visible * wave.getWidth());
                const int bubbleWidth = 290;
                const int bubbleX = juce::jlimit(wave.getX(),
                    juce::jmax(wave.getX(), wave.getRight() - bubbleWidth),
                    handleX - bubbleWidth / 2);
                const auto bubble = juce::Rectangle<int>(bubbleX, wave.getY() + 27,
                    juce::jmin(bubbleWidth, wave.getWidth()), 25);
                g.setColour(juce::Colour(0xff10283a));
                g.fillRoundedRectangle(bubble.toFloat(), 5.0f);
                g.setColour(juce::Colour(0xff71cbe5));
                g.drawRoundedRectangle(bubble.toFloat(), 5.0f, 1.0f);
                g.setColour(juce::Colour(0xffe0f4fb));
                g.setFont(juce::Font(11.0f, juce::Font::bold));
                g.drawText(readout, bubble.reduced(7, 0),
                    juce::Justification::centred, true);
            }
            const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
            g.setColour(juce::Colour(0xffc3e8f7));
            g.setFont(juce::Font(11.0f));
            const auto pcm = audioEngine.getAudioBufferSnapshot(selectedTrack);
            const juce::int64 sampleCount = pcm != nullptr ? pcm->getNumSamples() : 0;
            const juce::int64 firstSample = (juce::int64) std::llround(left * (double) sampleCount);
            const juce::int64 lastSample = (juce::int64) std::llround(right * (double) sampleCount);
            const juce::String timing = "DEBUT " + juce::String(left * duration, 4)
                + " s   FIN " + juce::String(right * duration, 4)
                + " s   DUREE " + juce::String((right - left) * duration, 4) + " s";
            const juce::String samples = "ECH " + juce::String(firstSample)
                + " - " + juce::String(lastSample)
                + "   (" + juce::String(lastSample - firstSample) + " echantillons)";

        }
        const int cy = wave.getCentreY();
        g.setColour(juce::Colour(0xff44647a));
        g.drawHorizontalLine(cy, (float)wave.getX(), (float)wave.getRight());
        const auto index = (size_t) selectedTrack;
        if (index < waveformMin.size() && index < waveformMax.size()
            && !waveformMin[index].empty()
            && waveformMin[index].size() == waveformMax[index].size()
            && wave.getWidth() > 2 && wave.getHeight() > 2)
        {
            const int count = (int) waveformMin[index].size();
            const double visibleFraction = 1.0 / audioDockZoom;
            const double scroll = juce::jlimit(0.0, 1.0 - visibleFraction, audioDockScroll);
            const float amplitude = (float) wave.getHeight() * 0.47f;
            const int columns = wave.getWidth();
            // A true waveform is a per-pixel min/max amplitude envelope,
            // not a smoothed polygon interpolated between sparse points.
            // Each column includes every cached peak bin in its time range.
            const juce::Graphics::ScopedSaveState clipped(g);
            g.reduceClipRegion(wave);
            // Switch to the actual PCM samples when there are at most two
            // samples per screen pixel. No peak-cache interpolation at this scale.
            const auto snapshot = audioEngine.getAudioBufferSnapshot(selectedTrack);
            const auto* pcm = snapshot.get();
            const int sampleCount = pcm != nullptr ? pcm->getNumSamples() : 0;
            // Map dock target-time pixels back to source PCM through Warp markers.
            // Recalculate on every repaint so dragging updates the waveform live.
            const double targetDuration = juce::jmax(0.000001,
                audioEngine.getAudioFileLengthSeconds(selectedTrack));
            const double sourceRate = audioEngine.getAudioBufferSampleRate(selectedTrack);
            const double sourceDuration = sourceRate > 0.0 && sampleCount > 0
                ? (double)sampleCount / sourceRate : targetDuration;
            const int warpCount = audioEngine.getTrackWarpMarkerCount(selectedTrack);
            const bool showWarpShape = audioEngine.isTrackWarpEnabled(selectedTrack) && warpCount >= 2;
            const auto regions=audioEngine.getArrangementAudioClips(selectedTrack);
            const auto region=regions.empty()?AudioEngine::AudioClipMetadata{}:regions.front();
            const bool canonicalSource=region.offsetSeconds==0&&!region.reverse&&region.pitchSemitones==0
                &&region.trimStartFraction==0&&region.trimEndFraction==1&&std::abs(targetDuration-sourceDuration)<.000001;
            const auto sourceFractionForTarget = [&](double targetFraction)
            {
                if (!showWarpShape){
                    const double position=(region.offsetSeconds+targetFraction*targetDuration)*std::pow(2.0,region.pitchSemitones/12.0)/sourceDuration;
                    return juce::jlimit(0.0,1.0,region.reverse?region.trimEndFraction-position:region.trimStartFraction+position);
                }
                const double target = region.offsetSeconds+juce::jlimit(0.0, targetDuration, targetFraction * targetDuration);
                for (int i = 0; i < warpCount - 1; ++i)
                {
                    const double ta = audioEngine.getTrackWarpMarkerTargetSeconds(selectedTrack, i);
                    const double tb = audioEngine.getTrackWarpMarkerTargetSeconds(selectedTrack, i + 1);
                    if (target > tb && i < warpCount - 2) continue;
                    const double sa = audioEngine.getTrackWarpMarkerSourceSeconds(selectedTrack, i);
                    const double sb = audioEngine.getTrackWarpMarkerSourceSeconds(selectedTrack, i + 1);
                    const double alpha = juce::jlimit(0.0, 1.0, (target - ta) / juce::jmax(0.000001, tb - ta));
                    return juce::jlimit(0.0, 1.0, (sa + (sb - sa) * alpha) / juce::jmax(0.000001, sourceDuration));
                }
                return targetFraction;
            };
            const double samplesPerPixel = columns > 0
                ? (double) sampleCount * visibleFraction / (double) columns : 0.0;
            if (pcm != nullptr && pcm->getNumChannels() > 0 && sampleCount > 1
                && samplesPerPixel <= 2.0 && columns > 1 && !showWarpShape && canonicalSource)
            {
                const int channels = juce::jmin(2, pcm->getNumChannels());
                for (int channel = 0; channel < channels; ++channel)
                {
                    // Stereo channels occupy separate lanes; mono uses full height.
                    const float laneHeight = (float) wave.getHeight() / (float) channels;
                    const float laneCentre = (float) wave.getY()
                        + ((float) channel + 0.5f) * laneHeight;
                    const float laneAmplitude = laneHeight * 0.44f;
                    g.setColour(juce::Colour(0xff42647a));
                    g.drawHorizontalLine((int) laneCentre, (float) wave.getX(), (float) wave.getRight());
                    juce::Path signal;
                    const int firstSample = juce::jlimit(0, sampleCount - 1,
                        (int) std::floor(scroll * (double) sampleCount));
                    const int lastSample = juce::jlimit(firstSample, sampleCount - 1,
                        (int) std::ceil((scroll + visibleFraction) * (double) sampleCount));
                    const auto* data = pcm->getReadPointer(channel);
                    for (int sample = firstSample; sample <= lastSample; ++sample)
                    {
                        const float x = (float) wave.getX()
                            + (float) (((double) sample / (double) sampleCount - scroll)
                                       / visibleFraction * (double) columns);
                        const float y = laneCentre - data[sample] * laneAmplitude;
                        if (sample == firstSample) signal.startNewSubPath(x, y);
                        else signal.lineTo(x, y);
                    }
                    g.setColour(LibertyUI::Colour::accentLight);
                    g.strokePath(signal, juce::PathStrokeType(1.35f));
                    // At sample-level magnification show each actual sample point.
                    if (samplesPerPixel <= 0.5)
                    {
                        for (int sample = firstSample; sample <= lastSample; ++sample)
                        {
                            const float x = (float) wave.getX()
                                + (float) (((double) sample / (double) sampleCount - scroll)
                                           / visibleFraction * (double) columns);
                            g.fillEllipse(x - 2.0f, laneCentre - data[sample] * laneAmplitude - 2.0f,
                                          4.0f, 4.0f);
                        }
                    }
                }
            }
            else
            {
                // Resolve peaks from the actual PCM at the current viewport.
                // This avoids sparse cached bins turning short transients into
                // oversized rectangles at intermediate zoom levels.
                const int channels = pcm != nullptr ? juce::jmin(2, pcm->getNumChannels()) : 0;
                const bool usePCM = channels > 0 && sampleCount > 0;
                const int lanes = usePCM ? channels : 1;
                for (int channel = 0; channel < lanes; ++channel)
                {
                    const float laneHeight = (float)wave.getHeight() / (float)lanes;
                    const float laneCentre = (float)wave.getY() + ((float)channel + 0.5f) * laneHeight;
                    const float laneAmplitude = laneHeight * 0.45f;
                    g.setColour(juce::Colour(0xff507080).withAlpha(0.55f));
                    g.drawHorizontalLine((int)laneCentre, (float)wave.getX(), (float)wave.getRight());
                    const float* samples = usePCM ? pcm->getReadPointer(channel) : nullptr;
                    for (int x = 0; x < columns; ++x)
                    {
                        const double mapped0 = sourceFractionForTarget(scroll + visibleFraction * (double)x / (double)columns);
                        const double mapped1 = sourceFractionForTarget(scroll + visibleFraction * (double)(x + 1) / (double)columns);
                        const double t0=juce::jmin(mapped0,mapped1),t1=juce::jmax(mapped0,mapped1);
                        float low = 1.0f, high = -1.0f;
                        if (usePCM)
                        {
                            const int first = juce::jlimit(0, sampleCount - 1, (int)std::floor(t0 * sampleCount));
                            const int last = juce::jlimit(first + 1, sampleCount, (int)std::ceil(t1 * sampleCount));
                            // Full min/max retains every transient, including
                            // peaks narrower than one display pixel.
                            for (int sample = first; sample < last; ++sample)
                            {
                                low = juce::jmin(low, samples[sample]);
                                high = juce::jmax(high, samples[sample]);
                            }
                        }
                        else
                        {
                            const int first = juce::jlimit(0, count - 1, (int)std::floor(t0 * count));
                            const int last = juce::jlimit(first + 1, count, (int)std::ceil(t1 * count));
                            for (int bin = first; bin < last; ++bin)
                            {
                                low = juce::jmin(low, waveformMin[index][(size_t)bin]);
                                high = juce::jmax(high, waveformMax[index][(size_t)bin]);
                            }
                        }
                        const float top = laneCentre - high * laneAmplitude;
                        const float bottom = laneCentre - low * laneAmplitude;
                        const int pixel = wave.getX() + x;
                        g.setColour((channel==0?LibertyUI::Colour::accent:
                            LibertyUI::Colour::accentBlue).withAlpha(0.72f));
                        g.drawVerticalLine(pixel,top,bottom);
                        g.setColour(LibertyUI::Colour::accentLight.withAlpha(0.94f));
                        g.fillRect((float)pixel, top, 1.0f, 1.0f);
                        g.fillRect((float)pixel, bottom - 1.0f, 1.0f, 1.0f);
                    }
                }
            }
        }
        // Paint the selection readout after the waveform so the waveform
        // strokes cannot obscure its translucent background or text.
        if (audioSelectionActive && audioSelectionTrack == selectedTrack)
        {
            const double left = juce::jmin(audioSelectionStart, audioSelectionEnd);
            const double right = juce::jmax(audioSelectionStart, audioSelectionEnd);
            const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
            const auto snapshot = audioEngine.getAudioBufferSnapshot(selectedTrack);
            const juce::int64 sampleCount = snapshot != nullptr ? snapshot->getNumSamples() : 0;
            const juce::int64 firstSample = (juce::int64) std::llround(left * (double) sampleCount);
            const juce::int64 lastSample = (juce::int64) std::llround(right * (double) sampleCount);
            const juce::String timing = juce::String(left * duration, 3) + " - "
                + juce::String(right * duration, 3) + " s ("
                + juce::String((right - left) * duration, 3) + " s)";
            const juce::String samples = juce::String(firstSample) + " - "
                + juce::String(lastSample) + " ("
                + juce::String(lastSample - firstSample) + " echantillons)";
            // Keep selection details inside the waveform rather than on top of
            // the compact toolbar, format selector or time ruler.
            const auto selectionInfo = juce::Rectangle<int>(
                wave.getX() + 4, wave.getBottom() - 23,
                juce::jmax(0, wave.getWidth() - 8), 19);
            if (selectionInfo.getWidth() >= 80 && wave.getHeight() >= 28)
            {
                g.setColour(juce::Colour(0xff10283a).withAlpha(0.91f));
                g.fillRoundedRectangle(selectionInfo.toFloat(), 3.0f);
                g.setColour(juce::Colour(0xffc3e8f7));
                g.drawText(timing + "   |   " + samples,
                    selectionInfo.reduced(5, 0),
                    juce::Justification::centredRight, true);
            }
        }
        // Subdivision grid aligned to project beats and the audio clip's position.
        if (wave.getWidth() > 0)
        {
            const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
            const double beat = 60.0 / juce::jmax(1.0, tempoBpm)
                * (4.0 / (double)juce::jmax(1, timeSignatureDenominator));
            const double step = audioDockSnapDivision < 0
        ? beat * (double)juce::jmax(1, timeSignatureNumerator) * (double)(-audioDockSnapDivision)
        : beat / (double)juce::jmax(1, audioDockSnapDivision);
            if (duration > 0.0 && std::isfinite(duration) && step > 0.0)
            {
                const double visible = 1.0 / audioDockZoom;
                const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
                const double clipStart = audioEngine.getTrackStartSeconds(selectedTrack);
                const double first = clipStart + duration * offset;
                const double last = first + duration * visible;
                if (step / (duration * visible) * wave.getWidth() >= 7.0)
                {
                    const juce::Graphics::ScopedSaveState gridClip(g);
                    g.reduceClipRegion(wave);
                    for (double t = std::ceil(first / step) * step; t <= last; t += step)
                    {
                        const int x = wave.getX() + (int)std::lround(
                            ((t - clipStart) / duration - offset) / visible * wave.getWidth());
                        const double beatIndex = t / beat;
                        const bool strong = std::abs(beatIndex - std::round(beatIndex)) < 0.0001;
                        g.setColour(strong ? juce::Colour(0xff55718a).withAlpha(0.55f)
                                           : juce::Colour(0xff40546a).withAlpha(0.35f));
                        g.drawVerticalLine(x, (float)wave.getY(), (float)wave.getBottom());
                    }
                }
            }
        }
        // Independent audio-dock loop region, never reuses arrangement loop markers.
        if (audioDockLoopEnabled && wave.getWidth() > 0)
        {
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            const auto loopX = [&](double fraction)
            {
                return wave.getX() + (int)std::lround(
                    (fraction - offset) / visible * wave.getWidth());
            };
            const int left = loopX(audioDockLoopStartFraction);
            const int right = loopX(audioDockLoopEndFraction);
            const juce::Graphics::ScopedSaveState loopClip(g);
            g.reduceClipRegion(wave);
            g.setColour(juce::Colour(0x2234d9b1));
            g.fillRect(left, wave.getY(), juce::jmax(0, right - left), wave.getHeight());
            g.setColour(juce::Colour(0xff39d7b5));
            g.drawVerticalLine(left, (float)wave.getY(), (float)wave.getBottom());
            g.drawVerticalLine(right, (float)wave.getY(), (float)wave.getBottom());
        }
        // Warp markers and the arrangement transport share the dock's time scale.
        if (wave.getWidth() > 0)
        {
            const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
            if (duration > 0.0 && std::isfinite(duration))
            {
                const double visible = 1.0 / audioDockZoom;
                const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
                const int markerCount = audioEngine.getTrackWarpMarkerCount(selectedTrack);
                for (int marker = 1; marker < markerCount - 1; ++marker)
                {
                    const double seconds = audioEngine.getTrackWarpMarkerTargetSeconds(selectedTrack, marker);
                    const double fraction = seconds / duration;
                    if (!std::isfinite(fraction) || fraction < offset || fraction > offset + visible) continue;
                    const int x = wave.getX() + (int)std::lround((fraction - offset) / visible * wave.getWidth());
                    g.setColour(juce::Colour(0xffffc857));
                    g.drawVerticalLine(x, (float)wave.getY(), (float)wave.getBottom());
                    g.fillEllipse((float)x - 4.0f, (float)wave.getY() + 3.0f, 8.0f, 8.0f);
                }
                const double playhead = audioEngine.getCurrentTimeSeconds()
                    - audioEngine.getTrackStartSeconds(selectedTrack);
                const double fraction = playhead / duration;
                if (std::isfinite(fraction) && fraction >= offset && fraction <= offset + visible)
                {
                    const int x = wave.getX() + (int)std::lround((fraction - offset) / visible * wave.getWidth());
                    g.setColour(juce::Colour(0xfffff1d2));
                    g.fillRect(x, ruler.getY(), 2, wave.getBottom() - ruler.getY());
                    juce::Path triangle;
                    triangle.addTriangle((float)x - 5.0f, (float)ruler.getY(),
                        (float)x + 7.0f, (float)ruler.getY(),
                        (float)x + 1.0f, (float)ruler.getY() + 7.0f);
                    g.fillPath(triangle);
                }
            }
        }
        // Horizontal waveform navigator: viewport thumb reflects zoom and scroll.
        if (wave.getWidth() > 24)
        {
            const auto rail = juce::Rectangle<int>(wave.getX(), wave.getBottom() - 11,
                wave.getWidth(), 9);
            g.setColour(juce::Colour(0xff122638));
            g.fillRoundedRectangle(rail.toFloat(), 4.0f);
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            const int thumbX = rail.getX() + (int)std::round(offset * rail.getWidth());
            const int thumbW = juce::jmax(12, (int)std::round(visible * rail.getWidth()));
            g.setColour(juce::Colour(0xff569ac2));
            g.fillRoundedRectangle(juce::Rectangle<int>(thumbX, rail.getY(),
                juce::jmin(thumbW, rail.getRight() - thumbX), rail.getHeight()).toFloat(), 4.0f);
        }
        // Boundary markers must be painted above the waveform, not underneath it.
        // Distinct clip-boundary guides; do not alter the underlying audio.
        if (wave.getWidth() > 0)
        {
            const auto revision = audioEngine.getAudioContentRevision(selectedTrack);
            const auto savedBounds = audioDockClipBoundsByContent.find({selectedTrack, revision});
            const bool currentContent = audioClipBoundaryTrack == selectedTrack
                && audioClipBoundaryRevision == revision;
            const double displayedStart = currentContent
                ? audioClipStartFraction
                : (savedBounds != audioDockClipBoundsByContent.end() ? savedBounds->second.start : 0.0);
            const double displayedEnd = currentContent
                ? audioClipEndFraction
                : (savedBounds != audioDockClipBoundsByContent.end() ? savedBounds->second.end : 1.0);
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            const auto drawBoundary = [&](double fraction, juce::Colour colour,
                                          const juce::String& label)
            {
                const double position = (fraction - offset) / visible;
                if (position >= 0.0 && position <= 1.0)
                {
                    // Keep markers at exact clip edges visible and grabbable.
                    const int x = juce::jlimit(wave.getX(), wave.getRight() - 1,
                        wave.getX() + (int) std::lround(position * wave.getWidth()));
                    g.setColour(colour);
                    g.drawVerticalLine(x, (float) wave.getY(), (float) wave.getBottom());
                    const int handleX = juce::jlimit(wave.getX(), wave.getRight() - 8, x - 4);
                    g.fillRoundedRectangle((float) handleX,
                        (float) wave.getY() + 2.0f, 8.0f, 17.0f, 2.5f);
                    g.setColour(juce::Colour(0xffffffff));
                    const int labelX = x + 40 <= wave.getRight() ? x + 6 : x - 39;
                    g.drawText(label, labelX, wave.getY() + 3, 34, 15,
                        juce::Justification::centredLeft, true);
                }
            };
            drawBoundary(displayedStart, juce::Colour(0xff73dfac), "DEB");
            drawBoundary(displayedEnd, juce::Colour(0xffffb870), "FIN");
            if (audioClipBoundaryTrack == selectedTrack && draggingAudioClipBoundary != 0 && wave.getWidth() >= 150)
            {
                const double fraction = draggingAudioClipBoundary == 1
                    ? audioClipStartFraction : audioClipEndFraction;
                const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
                const auto snapshot = audioEngine.getAudioBufferSnapshot(selectedTrack);
                const juce::int64 sampleCount = snapshot != nullptr
                    ? snapshot->getNumSamples() : 0;
                const double seconds = fraction * duration;
                const juce::int64 milliseconds = (juce::int64) std::llround(seconds * 1000.0);
                const juce::String clock =
                    juce::String(milliseconds / 60000).paddedLeft('0', 2) + ":"
                    + juce::String((milliseconds / 1000) % 60).paddedLeft('0', 2)
                    + "." + juce::String(milliseconds % 1000).paddedLeft('0', 3);
                const juce::String text = (draggingAudioClipBoundary == 1 ? "DEB  " : "FIN  ")
                    + clock + "  |  "
                    + juce::String((juce::int64) std::llround(fraction * (double) sampleCount))
                    + " ech";
                const int x = wave.getX() + (int) std::lround(
                    (fraction - offset) / visible * wave.getWidth());
                const int width = juce::jmin(230, wave.getWidth() - 8);
                const int left = juce::jlimit(wave.getX() + 4,
                    wave.getRight() - width - 4, x - width / 2);
                const auto bubble = juce::Rectangle<int>(left, wave.getY() + 23, width, 22);
                g.setColour(juce::Colour(0xff10283a).withAlpha(0.96f));
                g.fillRoundedRectangle(bubble.toFloat(), 4.0f);
                g.setColour(juce::Colour(0xffb8e7f0));
                g.drawText(text, bubble.reduced(5, 0),
                    juce::Justification::centred, true);
            }
        }
    }
    else if (!dockMixerMode && dockStepSequencerMode && isMidiDockTrack)
        drawMidiStepSequencer(g, editorArea);
    else if (!dockMixerMode && showStepSequencer && dockStepSequencerMode)
        drawStepSequencerDock(g, editorArea);
    else if (!dockMixerMode && !dockStepSequencerMode && (isMidiDockTrack || showStepSequencer))
    {
        // The embedded Piano Roll owns the editor surface; never draw mixer
        // strips underneath its native JUCE component.
        g.setColour(juce::Colour(0xff0b0d10));
        g.fillRect(editorArea);
    }
    else if (!dockFxMode)
        drawMixer(g, editorArea);

    const bool drumSamplerActive = drumSamplerDockSelected && isLibertyFloatingDrumSamplerVisible();
    // Shared editor navigation for MIDI and instrument tracks.
    const bool isMidi = selectedTrack >= getAudioTrackCount()
                     && selectedTrack < instrumentFirst;
    // The editor tabs must remain reachable even when an Audio track is selected.
    // Previously the STEP SEQ tab disappeared with the selected Instrument track.
    {
        auto tabs = juce::Rectangle<int>(8, mixer.getY() + 12, 148, 28);
        const auto piano = tabs.removeFromLeft(148);
        const auto seq = juce::Rectangle<int>(8, piano.getY() + 64, 148, piano.getHeight());
        const auto drawTab = [&](juce::Rectangle<int> rect, const juce::String& label, bool active)
        {
            g.setColour(active ? juce::Colour(0xff23535d) : juce::Colour(0xff202c37));
            g.fillRoundedRectangle(rect.toFloat(), 5.0f);
            g.setColour(juce::Colour(0xffe8eff7).withAlpha(active ? 0.11f : 0.045f));
            g.fillRoundedRectangle(rect.toFloat().withHeight(6.0f), 4.0f);
            // Distinct inactive outlines improve dock navigation on graphite surfaces.
            g.setColour(active ? juce::Colour(0xff54d6dc) : juce::Colour(0xff48606d));
            g.drawRoundedRectangle(rect.toFloat().reduced(0.5f), 5.0f, active ? 1.5f : 1.0f);
            if (active)
                g.fillRoundedRectangle((float)rect.getX() + 8.0f, (float)rect.getBottom() - 3.0f,
                                       (float)juce::jmax(1, rect.getWidth() - 16), 2.0f, 1.0f);
            // Obsidian dock tabs: selected editor reads first, inactive tabs remain clear.
            g.setColour(active ? juce::Colour(0xffeffcfd) : juce::Colour(0xffb9ccd6));
            g.setFont(juce::Font(12.0f, juce::Font::bold));
            g.drawText(label, rect, juce::Justification::centred);
        };
        drawTab(juce::Rectangle<int>(8, mixer.getY() + 12, 148, 28), "MIXER", dockMixerMode);
        const bool audioSelected = selectedTrack >= 0 && selectedTrack < getAudioTrackCount();
        if (audioSelected)
            drawTab(juce::Rectangle<int>(8, mixer.getY() + 76, 148, 28), "FX", dockFxMode);
        drawTab(juce::Rectangle<int>(8, mixer.getY() + 44, 148, 28),
                audioSelected ? "AUDIO" : "PIANO ROLL",
                !dockMixerMode && !dockStepSequencerMode && !dockFxMode);
        // Detach icons aligned with their editors (not the Mixer).
        const auto detachIcon = [&](int top)
        {
            const int x = 174, y = mixer.getY() + top;
            g.setColour(juce::Colour(0xff263644));
            g.fillRoundedRectangle(juce::Rectangle<float>((float)x, (float)y, 28.0f, 28.0f), 5.0f);
            g.setColour(juce::Colour(0xffc4e7ee));
            g.drawRect(x + 6, y + 12, 11, 9, 1);
            g.drawLine((float)x + 13, (float)y + 15, (float)x + 21, (float)y + 7, 1.6f);
            g.drawLine((float)x + 16, (float)y + 7, (float)x + 21, (float)y + 7, 1.6f);
            g.drawLine((float)x + 21, (float)y + 7, (float)x + 21, (float)y + 12, 1.6f);
        };
        if (!audioSelected)
        {
            detachIcon(44);
        }
        if (!audioSelected)
        {
            detachIcon(76);
            drawTab(seq, "STEP SEQ", !dockMixerMode && dockStepSequencerMode && (showStepSequencer || isMidi));
            drawTab(juce::Rectangle<int>(8, seq.getBottom() + 4, 148, seq.getHeight()), "DRUM SAMPLER", drumSamplerActive);
        }

    }
}

namespace
{
class FloatingStepSequencerContent final : public juce::Component, private juce::Timer
{
public:
    explicit FloatingStepSequencerContent(MainComponent& main) : owner(main)
    {
        setWantsKeyboardFocus(true);
        startTimerHz(15);
    }
    void paint(juce::Graphics& g) override
    {
        owner.paintFloatingStepSequencer(g, getLocalBounds());
    }
    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!owner.beginFloatingPolyGrid(event, getLocalBounds()))
            owner.clickFloatingStepSequencer(event.getPosition(), getLocalBounds());
        grabKeyboardFocus();
        repaint();
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (owner.dragPolyGridPointer(e.getPosition())) repaint();
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        if (owner.endPolyGridPointer()) repaint();
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (!owner.beginFloatingPolyGrid(e, getLocalBounds()))
            owner.clickFloatingStepSequencer(e.getPosition(), getLocalBounds());
        owner.endPolyGridPointer();
        repaint();
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        return owner.polyGridKeyAction(key, true);
    }
private:
    void timerCallback() override { repaint(); }
    MainComponent& owner;
};

class FloatingStepSequencerWindow final : public juce::DocumentWindow
{
public:
    explicit FloatingStepSequencerWindow(MainComponent& main)
        : juce::DocumentWindow("Liberty - Step Sequencer", juce::Colour(0xff101821),
                               juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar(true);
        auto* editor = new FloatingStepSequencerContent(main);
        editor->setSize(1150, 500);
        setContentOwned(editor, true);
        setResizable(true, true);
        setResizeLimits(760, 300, 2200, 850);
        // Keep a restored detached window visible after monitor changes.
        auto target = lastFloatingStepSequencerBounds.isEmpty()
            ? juce::Rectangle<int>(0, 0, 1150, 500)
            : lastFloatingStepSequencerBounds;
        if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        {
            const auto usable = display->userArea.reduced(12);
            target.setSize(juce::jmin(target.getWidth(), juce::jmax(760, usable.getWidth())),
                           juce::jmin(target.getHeight(), juce::jmax(300, usable.getHeight())));
            if (lastFloatingStepSequencerBounds.isEmpty())
                target.setCentre(usable.getCentre());
            target.setPosition(juce::jlimit(usable.getX(),
                                          juce::jmax(usable.getX(), usable.getRight()-target.getWidth()),
                                          target.getX()),
                               juce::jlimit(usable.getY(),
                                          juce::jmax(usable.getY(), usable.getBottom()-target.getHeight()),
                                          target.getY()));
        }
        setBounds(target);
        boundsReady = true;
        setVisible(true);
    }
    void closeButtonPressed() override { setVisible(false); }
    void moved() override { rememberBounds(); }
    void resized() override
    {
        juce::DocumentWindow::resized();
        rememberBounds();
    }
private:
    bool boundsReady = false;
    void rememberBounds()
    {
        if (boundsReady && getWidth() >= 760 && getHeight() >= 300)
            lastFloatingStepSequencerBounds = getBounds();
    }
public:
    static juce::Rectangle<int> lastFloatingStepSequencerBounds;
};
juce::Rectangle<int> FloatingStepSequencerWindow::lastFloatingStepSequencerBounds;
std::unique_ptr<FloatingStepSequencerWindow> floatingStepSequencerWindow;
}

void closeFloatingStepSequencerWindow() { floatingStepSequencerWindow.reset(); }
class FloatingDrumSamplerWindow final : public juce::DocumentWindow
{
public:
    FloatingDrumSamplerWindow(std::shared_ptr<LibertyDrumSampler> instance,MainComponent& owner,int lane)
        : juce::DocumentWindow("Liberty - Drum Studio",LibertyUI::Colour::canvasDeep,
                               juce::DocumentWindow::closeButton), heldSampler(std::move(instance))
    {
        auto& sampler=*heldSampler;
        setUsingNativeTitleBar(true);
        setContentOwned(new LibertyDrumSamplerPanel(sampler,
            [&owner,instance=heldSampler](int destination){
                return owner.insertDrumPatternClip(instance->patternMidiNotes(),destination);},
            [&owner]{return owner.isAudioPlaying();},
            [&owner]{return owner.getProjectTempoBpm();},lane,
            [&owner]{return owner.getDrumMidiLearnEvent();},
            [&owner](auto audio,double rate,juce::String name,juce::File source,auto replace){showLibertySoundMatchForPad(&owner,std::move(audio),rate,name,source,std::move(replace));}),true);
        setResizable(false,false);
        centreWithSize(960,700);
    }
    ~FloatingDrumSamplerWindow() override {clearContentComponent();}
    std::shared_ptr<LibertyDrumSampler> heldSampler;
    void setTargetInstrumentLane(int lane)
    {
        if(auto* panel=dynamic_cast<LibertyDrumSamplerPanel*>(getContentComponent()))
            panel->setTargetInstrumentLane(lane);
    }
    void closeButtonPressed() override
    {
        if(auto* panel=dynamic_cast<LibertyDrumSamplerPanel*>(getContentComponent()))
            panel->stopPreview(true);
        setVisible(false);
    }
};
std::unique_ptr<FloatingDrumSamplerWindow> floatingDrumSamplerWindow;
int floatingDrumSamplerSourceTrack = -1;
bool isLibertyFloatingDrumSamplerVisible() noexcept
{
    return floatingDrumSamplerWindow != nullptr && floatingDrumSamplerWindow->isVisible();
}


void closeFloatingDrumSamplerWindow() { floatingDrumSamplerWindow.reset();floatingDrumSamplerSourceTrack=-1; }
void showFloatingDrumSamplerWindow(AudioEngine& engine,MainComponent& owner,int lane)
{
    if(lane<0||lane>=owner.getInstrumentTrackCount())return;
    const int logical=owner.getAudioTrackCount()+owner.getMidiTrackCount()+lane;
    if(owner.isFolderTrackLocked(logical))return;
    auto sampler=engine.getDrumSamplerForTrack(lane);
    if(!sampler)
    {
        if(engine.isPlaying()||engine.getMidiCaptureTrack()>=0||
           LibertyPluginHost::instance().hasInstrumentForTrack(lane))return;
        auto primary=engine.getDrumSampler();if(!primary)return;
        if(engine.getDrumSamplerTrack()<0){engine.setDrumSamplerTrack(lane);sampler=primary;}
        else
        {
            sampler=primary->cloneForTrack(engine.getSampleRate()>0.?engine.getSampleRate():44100.);
            if(!engine.installAdditionalDrumSampler(lane,sampler))return;
        }
    }
    if(floatingDrumSamplerWindow&&floatingDrumSamplerWindow->heldSampler!=sampler)
    {
        floatingDrumSamplerWindow->closeButtonPressed();
        closeFloatingDrumSamplerWindow();
    }
    floatingDrumSamplerSourceTrack=logical;
    if(!floatingDrumSamplerWindow)
        floatingDrumSamplerWindow=std::make_unique<FloatingDrumSamplerWindow>(sampler,owner,lane);
    floatingDrumSamplerWindow->setTargetInstrumentLane(lane);
    floatingDrumSamplerWindow->setVisible(true);
    floatingDrumSamplerWindow->toFront(true);
}

void MainComponent::showFloatingStepSequencer()
{
    // Detaching is a window operation, not a track-selection operation.
    // Preserve the instrument/MIDI lane in ARRANGE while the editor gains focus.
    const int sourceTrack = selectedTrack;
    const int firstInstrument = getAudioTrackCount() + getMidiTrackCount();
    const bool validSource = selectedTrack >= getAudioTrackCount()
        && selectedTrack < firstInstrument + getInstrumentTrackCount();
    if (validSource)
        floatingStepSequencerTrack = selectedTrack;
    else if (floatingStepSequencerTrack < getAudioTrackCount()
             || floatingStepSequencerTrack >= firstInstrument + getInstrumentTrackCount())
        floatingStepSequencerTrack = getInstrumentTrackCount() > 0 ? firstInstrument
            : (getMidiTrackCount() > 0 ? getAudioTrackCount() : -1);
    if (!floatingStepSequencerWindow)
        floatingStepSequencerWindow = std::make_unique<FloatingStepSequencerWindow>(*this);
    floatingStepSequencerWindow->setVisible(true);
    // Bringing a secondary editor forward must not transfer keyboard focus
    // away from the selected instrument lane in the main arrangement.
    floatingStepSequencerWindow->toFront(false);
    selectedTrack = sourceTrack;
    repaint();
}

#include "PolyphonicStepGridUI.inc"
#include "PolyphonicStepGridGestures.inc"
#include "PolyphonicStepGridMidiIntegration.inc"

void MainComponent::handleStepSequencerClick(juce::Point<int> p, juce::Rectangle<int> area)
{
    const int audioTrackCount = getAudioTrackCount();
    const int midiTrackCount = getMidiTrackCount();
    const int instrumentTrackCount = getInstrumentTrackCount();
    // Step Sequencer hit-test for the selected Instrument row.
    {
        if (p.y >= area.getY())
        {
            const int logicalRow = selectedTrack;
            const int instrumentFirst = audioTrackCount + midiTrackCount;
            if (logicalRow >= instrumentFirst && logicalRow < instrumentFirst + instrumentTrackCount)
            {
                const int instrumentIndex = logicalRow - instrumentFirst;
                if (auto* pattern = getInstrumentStepSequencer(instrumentIndex))
                {
                    if (polyShowNewGrid(*pattern))
                    {
                        clickPolyphonicStepSequencer(p, area, *pattern, false, instrumentIndex);
                        return;
                    }
                    auto panel = area;
                    const int dockInset = 8;
                    panel = panel.reduced(dockInset, 6);
                    const auto stretchedControl = [&](int x, int w, int y, int h, int designWidth)
                    {
                        const int availableWidth = juce::jmax(1, panel.getWidth());
                        const int left = panel.getX() + (int) std::round((double)(x - panel.getX()) * availableWidth / designWidth);
                        const int right = panel.getX() + (int) std::round((double)(x - panel.getX() + w) * availableWidth / designWidth);
                        return juce::Rectangle<int>(left, y, juce::jmax(1, right - left), h);
                    };
                    const int titleWidth = 132;
                    auto onOff = juce::Rectangle<int>(panel.getX(), panel.getY(), titleWidth - 8 - 55, 30);
                    auto seqPlay = juce::Rectangle<int>(onOff.getRight(), onOff.getY(), 55, 30);
                    if (seqPlay.contains(p))
                    {
                        if (audioEngine.isStepPreviewPlaying()) audioEngine.setStepPreview(instrumentIndex, false);
                        else if (!audioEngine.isPlaying()) audioEngine.setStepPreview(instrumentIndex, true);
                        repaint(); return;
                    }
                    if (onOff.contains(p))
                    {
                        pattern->enabled = !pattern->enabled;
                        publishInstrumentStepSequencer(instrumentIndex);
                        repaint();
                        return;
                    }
                    const int available = juce::jmax(0, panel.getWidth() - titleWidth);
                    const int stepW = juce::jmax(12, juce::jmin(42, available / 16));
                    const int firstStep = juce::jlimit(0, 3, stepSequencerPage) * 16;
                    for (int s = 0; s < 16; ++s)
                    {
                        const int absoluteStep = firstStep + s;
                        auto pad = juce::Rectangle<int>(panel.getX() + titleWidth + (s * available) / 16, panel.getY(), juce::jmax(1, ((s + 1) * available) / 16 - (s * available) / 16 - 4), 30);
                        if (pad.contains(p) && absoluteStep < pattern->stepCount)
                        {
                            stepSequencerSelectedStep = absoluteStep;
                            pattern->steps[(size_t)absoluteStep].enabled = !pattern->steps[(size_t)absoluteStep].enabled;
                            publishInstrumentStepSequencer(instrumentIndex); repaint(); return;
                        }
                    }
                    const int controlsY = panel.getY() + 42;
                    auto hit = [&](int x, int w) { return stretchedControl(x, w, controlsY, 26, 550 + 34 * juce::jmax(1, (pattern->stepCount + 15) / 16)).contains(p); };
                    int cx = panel.getX();
                    const int counts[] = {16,32,64};
                    for (int n = 0; n < 3; ++n) { if (hit(cx,30)) { pattern->stepCount=counts[n]; stepSequencerPage=juce::jmin(stepSequencerPage,(counts[n]-1)/16); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } cx+=(n == 2 ? 42 : 34); }
                    const std::int64_t rates[] = { MidiEngine::ticksPerQuarterNote, MidiEngine::ticksPerQuarterNote/2, MidiEngine::ticksPerQuarterNote/4, MidiEngine::ticksPerQuarterNote/8, MidiEngine::ticksPerQuarterNote/16 };
                    for (int r=0;r<5;++r) { if(hit(cx,38)) { pattern->stepTicks=rates[r]; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } cx+=42; }
                    for (int m=0;m<3;++m) { if(hit(cx,34)) { pattern->rateModifier=(std::uint8_t)m; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } cx+=38; }
                    if (hit(cx,44)) { pattern->direction=(LibertyStepSequencer::Direction)(((int)pattern->direction+1)%4); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } cx+=48;
                    if (hit(cx,62)) { pattern->swing = pattern->swing >= 0.50f ? 0.0f : pattern->swing + 0.10f; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; }
                    cx += 68;
                    const int pages = juce::jmax(1,(pattern->stepCount+15)/16);
                    for(int page=0;page<pages;++page) { if(hit(cx,30)) { stepSequencerPage=page; repaint(); return; } cx+=34; }
                    const int selectedStep = juce::jlimit(0, pattern->stepCount - 1, stepSequencerSelectedStep);
                    auto& editStep = pattern->steps[(size_t)selectedStep];
                    const int editY = controlsY + 36;
                    auto editHit = [&](int x, int w) { return stretchedControl(x, w, editY, 26, 780).contains(p); };
                    int ex = panel.getX() + 56;
                    if (editHit(ex,64)) { editStep.pitch = (std::uint8_t)(editStep.pitch >= 84 ? 36 : editStep.pitch + 1); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 68;
                    if (editHit(ex,54)) { editStep.velocity = (std::uint8_t)(editStep.velocity >= 127 ? 20 : juce::jmin(127, (int)editStep.velocity + 10)); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 58;
                    if (editHit(ex,66)) { editStep.gate = editStep.gate >= 1.0f ? 0.10f : juce::jmin(1.0f, editStep.gate + 0.10f); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 70;
                    if (editHit(ex,66)) { editStep.probability = (std::uint8_t)(editStep.probability >= 100 ? 10 : juce::jmin(100, (int)editStep.probability + 10)); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 70;
                    if (editHit(ex,62)) { editStep.ratchet = (std::uint8_t)(editStep.ratchet >= 8 ? 1 : editStep.ratchet + 1); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 66;
                    if (editHit(ex,38)) { editStep.accent = !editStep.accent; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 42;
                    if (editHit(ex,48)) { editStep.octave = editStep.octave >= 2 ? -2 : editStep.octave + 1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 52;
                    if (editHit(ex,38)) { editStep.tie = !editStep.tie; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 42;
                    if (editHit(ex,42)) { editStep.channel = (std::uint8_t)(editStep.channel >= 16 ? 1 : editStep.channel + 1); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 46;
                    if (editHit(ex,70)) { editStep.microTiming = editStep.microTiming >= 0.50f ? -0.50f : editStep.microTiming + 0.10f; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ex += 74;
                    if (editHit(ex,76)) { editStep.chord=(LibertyStepSequencer::Chord)(((int)editStep.chord+1)%5); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; }
                    const int actionY = editY + 36;
                    auto actionHit = [&](int x, int w) { return stretchedControl(x, w, actionY, 26, 1260).contains(p); };
                    int ax = panel.getX();
                    if (actionHit(ax,48)) { for (int s=0;s<pattern->stepCount;++s) pattern->steps[(size_t)s] = {}; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 52;
                    if (actionHit(ax,58))
                    {
                        for (int s=0;s<pattern->stepCount;++s)
                        {
                            auto& st=pattern->steps[(size_t)s];
                            const unsigned h=(unsigned)(s*1664525u+1013904223u);
                            st.enabled=(h%100u)<55u; st.velocity=(std::uint8_t)(70u+(h%58u)); st.probability=(std::uint8_t)(70u+(h%31u));
                        }
                        publishInstrumentStepSequencer(instrumentIndex); repaint(); return;
                    }
                    ax += 62;
                    if (actionHit(ax,62)) { std::reverse(pattern->steps.begin(), pattern->steps.begin()+pattern->stepCount); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 66;
                    if (actionHit(ax,56))
                    {
                        if(pattern->stepCount>1) std::rotate(pattern->steps.begin(), pattern->steps.begin()+pattern->stepCount-1, pattern->steps.begin()+pattern->stepCount);
                        publishInstrumentStepSequencer(instrumentIndex); repaint(); return;
                    }
                    ax += 60;
                    if (actionHit(ax,72))
                    {
                        const int half=pattern->stepCount/2;
                        if(half>0) for(int s=0;s<half && s+half<pattern->stepCount;++s) pattern->steps[(size_t)(s+half)]=pattern->steps[(size_t)s];
                        publishInstrumentStepSequencer(instrumentIndex); repaint(); return;
                    }
                    ax += 80;
                    if (actionHit(ax,52)) { if (commitInstrumentStepSequencerToMidiClip(instrumentIndex, juce::jlimit(0, juce::jmax(0, getMidiTrackCount() - 1), stepSequencerMidiTarget))) repaint(); return; } ax += 56;
                    if (actionHit(ax,58)) { draggingStepSequencerPattern=true; draggedStepSequencerInstrument=instrumentIndex; repaint(); return; } ax += 62;
                    if (actionHit(ax,58)) { pattern->root=(std::uint8_t)((pattern->root+1)%12); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 62;
                    if (actionHit(ax,82)) { pattern->scale=(LibertyStepSequencer::Scale)(((int)pattern->scale+1)%4); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 86;
                    if (actionHit(ax,66)) { pattern->transpose=pattern->transpose>=12 ? -12 : pattern->transpose+1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 70;
                    if (actionHit(ax,52)) { pattern->octaveShift=pattern->octaveShift>=4 ? -4 : pattern->octaveShift+1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 56;
                    if (actionHit(ax,60)) { pattern->humanize=pattern->humanize>=1.0f ? 0.0f : juce::jmin(1.0f,pattern->humanize+0.10f); publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 64;
                    if (actionHit(ax,68))
                    {
                        pattern->euclideanPulses = pattern->euclideanPulses >= pattern->stepCount ? 1 : pattern->euclideanPulses + 1;
                        const int pulses = juce::jlimit(1, pattern->stepCount, pattern->euclideanPulses);
                        for (int s=0; s<pattern->stepCount; ++s)
                        {
                            int rotated=(s-pattern->euclideanRotation)%pattern->stepCount; if(rotated<0) rotated+=pattern->stepCount;
                            pattern->steps[(size_t)s].enabled = ((rotated * pulses) % pattern->stepCount) < pulses;
                        }
                        publishInstrumentStepSequencer(instrumentIndex); repaint(); return;
                    }
                    ax += 72;
                    if (actionHit(ax,70))
                    {
                        pattern->euclideanRotation = (pattern->euclideanRotation + 1) % juce::jmax(1,pattern->stepCount);
                        const int pulses=juce::jlimit(1,pattern->stepCount,pattern->euclideanPulses);
                        for(int s=0;s<pattern->stepCount;++s)
                        {
                            int rotated=(s-pattern->euclideanRotation)%pattern->stepCount; if(rotated<0) rotated+=pattern->stepCount;
                            pattern->steps[(size_t)s].enabled=((rotated*pulses)%pattern->stepCount)<pulses;
                        }
                        publishInstrumentStepSequencer(instrumentIndex); repaint(); return;
                    } ax += 74;
                    if (actionHit(ax,66)) { pattern->cycleSteps = pattern->cycleSteps >= pattern->stepCount ? 1 : pattern->cycleSteps + 1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 70;
                    if (actionHit(ax,42)) { pattern->velocityLaneSteps=pattern->velocityLaneSteps>=pattern->cycleSteps?1:pattern->velocityLaneSteps+1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 46;
                    if (actionHit(ax,42)) { pattern->gateLaneSteps=pattern->gateLaneSteps>=pattern->cycleSteps?1:pattern->gateLaneSteps+1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 46;
                    if (actionHit(ax,42)) { pattern->probabilityLaneSteps=pattern->probabilityLaneSteps>=pattern->cycleSteps?1:pattern->probabilityLaneSteps+1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; } ax += 46;
                    if (actionHit(ax,42)) { pattern->ratchetLaneSteps=pattern->ratchetLaneSteps>=pattern->cycleSteps?1:pattern->ratchetLaneSteps+1; publishInstrumentStepSequencer(instrumentIndex); repaint(); return; }
                    ax += 46;
                    const auto createClipButton = juce::Rectangle<int>(panel.getX(), actionY + 30, 156, 23);
                    if (createClipButton.contains(p))
                    {
                        createInstrumentPatternClip(instrumentIndex);
                        return;
                    }
                    if ((size_t)instrumentIndex < instrumentStepSequencers.size())
                    {
                        for (int bankIndex=0; bankIndex<8; ++bankIndex)
                        {
                            const int gap = 5;
                            const int width = juce::jmax(1, (panel.getWidth() - 7 * gap) / 8);
                            const auto patRect = juce::Rectangle<int>(panel.getX() + bankIndex * (width + gap), panel.getBottom() - 30, width, 28);
                            if (patRect.contains(p))
                            {
                                instrumentStepSequencers[(size_t)instrumentIndex].activePattern = bankIndex;
                                stepSequencerPage = 0; stepSequencerSelectedStep = 0;
                                publishInstrumentStepSequencer(instrumentIndex); repaint(); return;
                            }
                            ax += 48;
                        }
                    }
                }
            }
        }
    }

}

void MainComponent::drawMidiStepSequencer(juce::Graphics& g, juce::Rectangle<int> area)
{
    // Obsidian editor surface matches the graphite hierarchy of the floating dock.
    juce::ColourGradient surface(juce::Colour(0xff1b2833), (float)area.getX(), (float)area.getY(),
                                 juce::Colour(0xff0b0f14), (float)area.getX(), (float)area.getBottom(), false);
    g.setGradientFill(surface);
    g.fillRect(area);
    if (area.getWidth() < 360 || area.getHeight() < 220)
    {
        // Obsidian resize hint remains legible in compact floating windows.
        g.setColour(juce::Colour(0xffc2d8e2));
        g.setFont(juce::Font(13.0f));
        g.drawFittedText(juce::String::fromUTF8("Agrandissez la fenêtre pour afficher le Step Sequencer MIDI"),
                         area.reduced(12), juce::Justification::centred, 2);
        return;
    }
    const int midiIndex = selectedTrack - getAudioTrackCount();
    auto* pattern = getMidiStepSequencer(midiIndex);
    if (!pattern) return;
    if (polyShowNewGrid(*pattern))
    {
        drawPolyphonicStepSequencer(g, area, *pattern,
            midiStepSequencers[(size_t)midiIndex].activePattern, true);
        return;
    }
    const int left = area.getX() + 12, width = juce::jmax(1, area.getWidth() - 24);
    // Obsidian dock title echoes the selected-pattern turquoise hierarchy.
    g.setColour(juce::Colour(0xffb8e8ec));
    g.setFont(juce::Font(16.0f, juce::Font::bold));
    g.drawText("STEP SEQ MIDI " + juce::String(midiIndex + 1), left, area.getY() + 8, 210, 28, juce::Justification::left);
    // Quiet Obsidian header seam separates the title from pattern banks.
    g.setColour(juce::Colour(0xff48606d).withAlpha(0.50f));
    g.fillRect(left, area.getY() + 41, width, 1);
    auto& bank = midiStepSequencers[(size_t)midiIndex];
    for (int i = 0; i < 8; ++i)
    {
        const int bankStart = i * width / 8;
        const int bankEnd = (i + 1) * width / 8;
        auto r = juce::Rectangle<int>(left + bankStart, area.getY() + 48,
                                      juce::jmax(1, bankEnd - bankStart - 5), 29);
        const auto& bankPattern = bank.patterns[(size_t) i];
        const int bankCycleSteps = juce::jlimit(1, LibertyStepSequencer::maxSteps,
                                               bankPattern.cycleSteps);
        const bool hasNotes = std::any_of(bankPattern.steps.begin(),
                                          bankPattern.steps.begin() + bankCycleSteps,
                                          [](const auto& step) { return step.enabled; });
        // Obsidian bank surfaces match inactive MIDI page navigation.
        g.setColour(i == bank.activePattern ? juce::Colour(0xff23535d) : juce::Colour(0xff1b2833));
        g.fillRoundedRectangle(r.toFloat(), 5.0f);
        // Every pattern bank has a defined edge; selection keeps the turquoise focus.
        g.setColour(i == bank.activePattern ? juce::Colour(0xff54d6dc).withAlpha(0.85f)
                                            : juce::Colour(0xff48606d).withAlpha(0.85f));
        g.drawRoundedRectangle(r.toFloat().reduced(0.5f), 5.0f, 1.0f);
        if (hasNotes)
        {
            g.setColour(juce::Colour(0xff54d6dc));
            g.fillEllipse((float) r.getRight() - 9.0f, (float) r.getY() + 4.0f, 5.0f, 5.0f);
        }
        g.setColour(i == bank.activePattern ? juce::Colour(0xffeffcfd) : juce::Colour(0xffb9ccd6));
        g.setFont(juce::Font(r.getWidth() < 42 ? 10.0f : 12.0f, juce::Font::bold));
        g.drawFittedText("P" + juce::String(i + 1), r.reduced(2, 0),
                         juce::Justification::centred, 1);
    }
    const int steps = 16;
    const int page = juce::jlimit(0, 3, stepSequencerPage);
    const int firstStep = page * 16;
    const int gap = 4, availableCellsWidth = width - (steps - 1) * gap;
    for (int i = 0; i < steps; ++i)
    {
        const int cellStart = (i * availableCellsWidth) / steps;
        const int cellEnd = ((i + 1) * availableCellsWidth) / steps;
        const int cellWidth = cellEnd - cellStart;
        auto r = juce::Rectangle<int>(left + cellStart + i * gap, area.getY() + 95, cellWidth, 52);
        const bool active = pattern->steps[(size_t)(firstStep + i)].enabled;
        const bool inCycle = firstStep + i < pattern->cycleSteps;
        // Three visual levels: playable notes, empty steps and steps outside the cycle.
        g.setColour(!inCycle ? juce::Colour(0xff18222c)
                             : active ? juce::Colour(0xff54d6dc)
                                      : juce::Colour(0xff304452));
        g.fillRoundedRectangle(r.toFloat(), 4.0f);
        if (i % 4 == 0)
        {
            // Group downbeats remain legible, but out-of-cycle cells recede.
            // Obsidian downbeat outline: focused in-cycle, quiet outside the pattern.
            g.setColour(inCycle ? juce::Colour(0xff54d6dc).withAlpha(0.85f)
                                : juce::Colour(0xff48606d).withAlpha(0.40f));
            g.drawRoundedRectangle(r.toFloat().reduced(0.5f), 4.0f, 1.0f);
        }
        if (i > 0 && i % 4 == 0)
        {
            // Bar-group markers recede when the following group is outside the cycle.
            // Obsidian rhythmic group markers: clearer in-cycle, subdued beyond cycle.
            g.setColour(inCycle ? juce::Colour(0xff91bbc3).withAlpha(0.70f)
                                : juce::Colour(0xff48606d).withAlpha(0.45f));
            const float markerX = (float) r.getX() - 2.0f;
            g.drawVerticalLine((int) markerX, (float) r.getY() + 5.0f,
                               (float) r.getBottom() - 5.0f);
        }
        // Downbeat numbers read first on empty cells; active notes retain dark ink.
        // Out-of-cycle labels follow the subdued Obsidian secondary-text palette.
        g.setColour(!inCycle ? juce::Colour(0xff667d8d)
                             : active ? juce::Colour(0xff10242b)
                                      : (i % 4 == 0) ? juce::Colour(0xffeffcfd)
                                                     : juce::Colour(0xffdce6ee));
        g.setFont(juce::Font(cellWidth < 25 ? 10.0f : 12.0f, juce::Font::bold));
        g.drawFittedText(juce::String(firstStep + i + 1), r.reduced(1, 0),
                         juce::Justification::centred, 1);
    }
    g.setColour(juce::Colour(0xffb5c3d1));
    g.setFont(juce::Font(12.0f));
    const auto exportButton = juce::Rectangle<int>(left, area.getY() + 161, juce::jmin(180, width), 29);
    const int playableCycleSteps = juce::jlimit(1, LibertyStepSequencer::maxSteps, pattern->cycleSteps);
    const bool hasPlayableNotes = std::any_of(pattern->steps.begin(),
        pattern->steps.begin() + playableCycleSteps,
        [](const auto& step) { return step.enabled; });
    // Empty-pattern action shares the subdued graphite surface of inactive banks.
    g.setColour(hasPlayableNotes ? juce::Colour(0xff23535d) : juce::Colour(0xff1b2833));
    g.fillRoundedRectangle(exportButton.toFloat(), 5.0f);
    // Obsidian clip action: an available pattern is accented, an empty one recedes.
    g.setColour(hasPlayableNotes ? juce::Colour(0xff54d6dc).withAlpha(0.85f)
                                 : juce::Colour(0xff48606d).withAlpha(0.70f));
    g.drawRoundedRectangle(exportButton.toFloat().reduced(0.5f), 5.0f, 1.0f);
    // Empty-pattern status stays readable without competing with the enabled action.
    g.setColour(hasPlayableNotes ? juce::Colour(0xffeffcfd) : juce::Colour(0xffb9ccd6));
    g.setFont(juce::Font(12.0f, juce::Font::bold));
    g.drawText(hasPlayableNotes ? juce::String::fromUTF8("CRÉER CLIP MIDI")
                               : juce::String("PATTERN VIDE"),
               exportButton, juce::Justification::centred);
    for (int pageIndex = 0; pageIndex < 4; ++pageIndex)
    {
        const auto pageRect = juce::Rectangle<int>(left + 190 + pageIndex * ((width - 190) / 4), area.getY() + 161, juce::jmax(1, (width - 190) / 4 - 4), 29);
        // Inactive page surfaces match the Obsidian MIDI editor graphite.
        g.setColour(pageIndex == page ? juce::Colour(0xff23535d) : juce::Colour(0xff1b2833));
        g.fillRoundedRectangle(pageRect.toFloat(), 5.0f);
        // Obsidian page navigation: inactive pages remain outlined and legible.
        g.setColour(pageIndex == page ? juce::Colour(0xff54d6dc).withAlpha(0.85f)
                                       : juce::Colour(0xff48606d).withAlpha(0.85f));
        g.drawRoundedRectangle(pageRect.toFloat().reduced(0.5f), 5.0f, 1.0f);
        g.setColour(pageIndex == page ? juce::Colour(0xffeffcfd) : juce::Colour(0xffb9ccd6));
        const bool compactPageButton = pageRect.getWidth() < 60;
        g.drawFittedText(compactPageButton ? "P" + juce::String(pageIndex + 1)
                                          : juce::String(pageIndex * 16 + 1) + "-" + juce::String((pageIndex + 1) * 16),
                         pageRect.reduced(2, 0), juce::Justification::centred, 1);
    }
    g.setColour(juce::Colour(0xffb5c3d1));
    g.setFont(juce::Font(12.0f));
    const int safeCycleSteps = juce::jlimit(1, LibertyStepSequencer::maxSteps,
                                           pattern->cycleSteps);
    const int activeSteps = (int) std::count_if(
        pattern->steps.begin(), pattern->steps.begin() + safeCycleSteps,
        [](const auto& step) { return step.enabled; });
    const auto infoY = area.getY() + 197;
    const auto patternCaption = "P" + juce::String(bank.activePattern + 1);
    g.setColour(juce::Colour(0xff54d6dc));
    g.setFont(juce::Font(12.0f, juce::Font::bold));
    g.drawText(patternCaption, left, infoY, 28, 20, juce::Justification::left);
    // Secondary pattern metadata stays legible against the Obsidian dock.
    g.setColour(juce::Colour(0xffc2d8e2));
    g.setFont(juce::Font(12.0f));
    g.drawFittedText(juce::String(safeCycleSteps) + " pas  |  "
                         + juce::String(activeSteps) + juce::String::fromUTF8(" notes  |  Piano Roll indépendant"),
                     left + 28, infoY, juce::jmax(1, width - 28), 20,
                     juce::Justification::centredLeft, 1);
}

void MainComponent::clickMidiStepSequencer(juce::Point<int> point, juce::Rectangle<int> area)
{
    if (!area.contains(point) || area.getWidth() < 360 || area.getHeight() < 220)
        return;
    const int midiIndex = selectedTrack - getAudioTrackCount();
    auto* pattern = getMidiStepSequencer(midiIndex);
    if (!pattern) return;
    if (polyShowNewGrid(*pattern))
    {
        clickPolyphonicStepSequencer(point, area, *pattern, true, midiIndex);
        return;
    }
    const int left = area.getX() + 12, width = juce::jmax(1, area.getWidth() - 24);
    const auto exportButton = juce::Rectangle<int>(left, area.getY() + 161, juce::jmin(180, width), 29);
    if (exportButton.contains(point))
    {
        // Never create a timeline clip from an empty or disabled bank.
        // In particular, inactive notes outside the cycle must not be
        // mistaken for a playable Pattern.
        const int playableCycleSteps = juce::jlimit(1, LibertyStepSequencer::maxSteps,
                                                   pattern->cycleSteps);
        const bool hasPlayableNotes = std::any_of(
            pattern->steps.begin(), pattern->steps.begin() + playableCycleSteps,
            [](const auto& step) { return step.enabled; });
        if (!hasPlayableNotes)
        {
            repaint();
            return;
        }
        // Render from a temporary normalized copy: exporting must not mutate
        // the saved Pattern or mark the project dirty just by clicking Export.
        auto exportPattern = *pattern;
        exportPattern.enabled = true;
        const auto notes = LibertyStepSequencer::render(exportPattern);
        if (!notes.empty())
        {
            const double lengthSeconds = MidiEngine::tickToSeconds(
                LibertyStepSequencer::getCycleLengthTicks(exportPattern), tempoBpm);
            commitLibertySequencerMidiClip(*this, notes, midiIndex,
                                           playheadSeconds, juce::jmax(0.01, lengthSeconds));
        }
        repaint();
        return;
    }
    for (int pageIndex = 0; pageIndex < 4; ++pageIndex)
    {
        const auto pageRect = juce::Rectangle<int>(left + 190 + pageIndex * ((width - 190) / 4), area.getY() + 161, juce::jmax(1, (width - 190) / 4 - 4), 29);
        if (pageRect.contains(point))
        {
            // Page navigation is visual only: merely inspecting steps 49-64
            // must not silently expand the musical length of the Pattern.
            stepSequencerPage = pageIndex;
            repaint();
            return;
        }
    }
    auto& bank = midiStepSequencers[(size_t)midiIndex];
    for (int i = 0; i < 8; ++i)
    {
        const int bankStart = i * width / 8;
        const int bankEnd = (i + 1) * width / 8;
        auto r = juce::Rectangle<int>(left + bankStart, area.getY() + 48,
                                      juce::jmax(1, bankEnd - bankStart - 5), 29);
        if (r.contains(point))
        {
            bank.activePattern = i;
            stepSequencerPage = 0;
            stepSequencerSelectedStep = 0;
            repaint();
            return;
        }
    }
    const int steps = 16;
    const int page = juce::jlimit(0, 3, stepSequencerPage);
    const int firstStep = page * 16;
    const int gap = 4, availableCellsWidth = width - (steps - 1) * gap;
    for (int i = 0; i < steps; ++i)
    {
        const int cellStart = (i * availableCellsWidth) / steps;
        const int cellEnd = ((i + 1) * availableCellsWidth) / steps;
        const int cellWidth = cellEnd - cellStart;
        auto r = juce::Rectangle<int>(left + cellStart + i * gap, area.getY() + 95, cellWidth, 52);
        if (r.contains(point))
        {
            auto& step = pattern->steps[(size_t)(firstStep + i)];
            step.enabled = !step.enabled;
            if (step.enabled)
            {
                // Only enabling a note extends the musical cycle. Disabling a
                // step must never lengthen an otherwise shorter Pattern.
                pattern->stepCount = juce::jmax(pattern->stepCount, firstStep + i + 1);
                pattern->cycleSteps = juce::jmax(pattern->cycleSteps, pattern->stepCount);
            }
            // A bank with no enabled notes should not be exported as an
            // active Pattern; preserve its length for later editing.
            const int cycleSteps = juce::jlimit(1, LibertyStepSequencer::maxSteps,
                                               pattern->cycleSteps);
            pattern->enabled = std::any_of(pattern->steps.begin(),
                                           pattern->steps.begin() + cycleSteps,
                                           [](const auto& candidate) { return candidate.enabled; });
            repaint();
            return;
        }
    }
}

void MainComponent::clickFloatingStepSequencer(juce::Point<int> point, juce::Rectangle<int> area)
{
    const int previousTrack = selectedTrack;
    const int firstInstrument = getAudioTrackCount() + getMidiTrackCount();
    if (floatingStepSequencerTrack >= getAudioTrackCount()
        && floatingStepSequencerTrack < firstInstrument + getInstrumentTrackCount())
        selectedTrack = floatingStepSequencerTrack;
    if (selectedTrack >= getAudioTrackCount() && selectedTrack < firstInstrument)
        clickMidiStepSequencer(point, area);
    else
        handleStepSequencerClick(point, area);
    selectedTrack = previousTrack;
}

// Liberty Pro / Obsidian: transport palette is intentionally local to the
// drawing layer. Keep all existing hit rectangles and transport behaviour.
namespace LibertyProTransport
{
constexpr juce::uint32 surface = 0xff18212b;
constexpr juce::uint32 outline = 0xff344452;
constexpr juce::uint32 button = 0xff25323e;
constexpr juce::uint32 accent = 0xff54d6dc;
constexpr juce::uint32 text = 0xffe8eff7;
constexpr juce::uint32 muted = 0xffb5c3d1;
}

void MainComponent::drawTransport(juce::Graphics& g, juce::Rectangle<int> area)
{
    juce::ColourGradient transportSurface(LibertyUI::Colour::surface, (float)area.getX(), (float)area.getY(),
                                          LibertyUI::Colour::canvas, (float)area.getX(), (float)area.getBottom(), false);
    g.setGradientFill(transportSurface);
    g.fillRect(area);
    // Neutral transport bottom border: no blue line beneath the metronome / tap tempo.
    g.setColour(LibertyUI::Colour::divider);
    g.drawHorizontalLine(area.getBottom() - 1, 0.0f, (float)getWidth());
    g.setColour(juce::Colour(0xff54d6dc).withAlpha(0.45f));
    g.fillRect(area.getX(), area.getBottom() - 2, juce::jmin(182, area.getWidth()), 1);

    // LIBERTY PRO 2.0: a modern, custom vector brand panel replacing the old
    // scripted logo. Everything is drawn inside the existing 182 x 66 region.
    const auto logoBounds=LibertyNoOverlap::logo;
    const auto brandPanel=juce::Rectangle<float>((float)logoBounds.x,(float)logoBounds.y,
                                                 (float)logoBounds.w,(float)logoBounds.h);
    LibertyUI::fillPanel(g,brandPanel,false,10.f);
    LibertyUI::accentRule(g,{brandPanel.getX()+10.f,
        brandPanel.getBottom()-2.f,brandPanel.getWidth()-20.f,1.f},
        LibertyUI::Colour::accentBlue);
    g.setColour(LibertyUI::Colour::accent);
    g.fillRoundedRectangle(15.0f, 17.0f, 3.0f, 42.0f, 1.5f);

    // Signal emblem has a reserved 34px region and never touches the wordmark.
    juce::Path signal;
    signal.startNewSubPath(26.0f, 41.0f);
    signal.lineTo(30.0f, 41.0f);
    signal.lineTo(34.0f, 30.0f);
    signal.lineTo(39.0f, 48.0f);
    signal.lineTo(44.0f, 35.0f);
    signal.lineTo(49.0f, 41.0f);
    signal.lineTo(54.0f, 41.0f);
    g.setColour(LibertyUI::Colour::accent);
    g.strokePath(signal, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));

    g.setColour(LibertyUI::Colour::textPrimary);
    g.setFont(juce::Font(23.0f, juce::Font::bold));
    g.drawFittedText("LIBERTY", juce::Rectangle<int>(62, 17, 116, 29),
                     juce::Justification::centredLeft, 1);
    g.setColour(LibertyUI::Colour::textMuted);
    g.setFont(juce::Font(9.0f, juce::Font::bold));
    g.drawFittedText("PRO  /  DIGITAL AUDIO", juce::Rectangle<int>(63, 47, 115, 13),
                     juce::Justification::centredLeft, 1);

    // Unified transport deck: five transport controls and the existing
    // interactive BPM/signature component share one Obsidian panel.
    // The controls retain their exact bounds and callbacks.
    const auto commandDeck = juce::Rectangle<float>(205.0f, 31.0f, 1035.0f, 42.0f);
    LibertyUI::fillPanel(g,commandDeck,false,11.f);
    // Obsidian deck: a restrained top-edge highlight and a quiet lower
    // cyan guide reinforce the command group without covering controls.
    g.setColour(juce::Colour(0xff526978).withAlpha(0.65f));
    g.drawHorizontalLine(32, 218.0f, 720.0f);
    // No cyan underline beneath the transport controls.

    // Liberty Pro transport: high-contrast segmented controls with no geometry changes.
    // Hit targets remain exactly 56 x 28 at the existing coordinates.
    // Draw actual transport paths rather than font-dependent glyphs.
    for (int i = 0; i < 5; ++i)
    {
        const auto r = juce::Rectangle<int>(215 + i * 62, 38, 56, 28);
        const bool primary = (i == 2);
        const bool playing = primary && isPlaying;
        const auto face = primary ? (playing ? juce::Colour(0xff177f83) : juce::Colour(0xff24535d))
                                  : LibertyUI::Colour::surface;
        const auto rect=r.toFloat();
        g.setGradientFill(juce::ColourGradient(
            face.brighter(0.13f),rect.getX(),rect.getY(),
            face.darker(0.22f),rect.getX(),rect.getBottom(),false));
        g.fillRoundedRectangle(rect,7.f);
        g.setColour(primary ? LibertyUI::Colour::accent : LibertyUI::Colour::divider);
        g.drawRoundedRectangle(r.toFloat().reduced(0.5f), 7.0f, primary ? 1.7f : 1.0f);

        if (primary)
        {
            // A visible accent rail is contained inside PLAY/STOP's own bounds.
            g.setColour(LibertyUI::Colour::accent);
            g.fillRoundedRectangle((float)r.getX() + 9.0f, (float)r.getBottom() - 4.0f,
                                   (float)r.getWidth() - 18.0f, 2.0f, 1.0f);
        }

        const auto textArea = r.reduced(4, 3);
        g.setColour(primary ? LibertyUI::Colour::textPrimary : LibertyUI::Colour::textCyan);
        g.setFont(juce::Font(primary ? 12.0f : 11.0f, juce::Font::bold));
        if(primary)
        {
            // Explicit text remains present: never substitute a letter with a glyph.
            g.drawFittedText(playing?"STOP":"PLAY",textArea,
                juce::Justification::centred,1);
        }
        else
        {
            const bool forward=i>2;
            const bool edge=i==0||i==4;
            const float cx=(float)r.getCentreX(),cy=(float)r.getCentreY();
            const float sign=forward?1.f:-1.f;
            juce::Path mark;
            mark.startNewSubPath(cx+sign*5.f,cy);
            mark.lineTo(cx-sign*4.f,cy-5.5f);
            mark.lineTo(cx-sign*4.f,cy+5.5f);
            mark.closeSubPath();
            g.fillPath(mark);
            if(edge)g.fillRoundedRectangle(cx+sign*8.f-0.9f,
                cy-6.f,1.8f,12.f,0.9f);
        }
    }

    const double secondsPerBeat = 60.0 / juce::jmax(1.0, tempoBpm) * (4.0 / (double) juce::jmax(1, timeSignatureDenominator));
    const double beatsPerMeasure = (double) juce::jmax(1, timeSignatureNumerator);
    const double secondsPerMeasure = secondsPerBeat * beatsPerMeasure;
    const auto safeTime = juce::jmax(0.0, playheadSeconds);
    const auto measure = static_cast<long long>(std::floor(safeTime / secondsPerMeasure)) + 1;
    const auto beat = static_cast<int>(std::floor(std::fmod(safeTime, secondsPerMeasure) / secondsPerBeat)) + 1;

    // Readouts use dedicated, non-overlapping regions. Preserve existing hit targets.
    const auto positionBox = juce::Rectangle<int>(740, 34, 90, 36);
    LibertyUI::fillPanel(g,positionBox.toFloat(),true,7.f);
    g.setColour(LibertyUI::Colour::accent);
    g.fillRoundedRectangle((float)positionBox.getX() + 10.0f, (float)positionBox.getBottom() - 4.0f,
                           (float)positionBox.getWidth() - 20.0f, 2.0f, 1.0f);
    g.setColour(LibertyUI::Colour::textPrimary);
    g.setFont(juce::Font(16.0f, juce::Font::bold));
    g.drawFittedText(juce::String(measure) + ":" + juce::String(beat),
                     positionBox.reduced(5, 5), juce::Justification::centred, 1);

    // Audio settings is already a real top-bar control elsewhere in Liberty.
    // Do not paint a duplicate over that control: it hides the real UI and
    // creates a mismatch between visual layout and hit testing.

}

void MainComponent::drawTrackArea(juce::Graphics& g, juce::Rectangle<int> area)
{
    constexpr int headerW = trackHeaderWidth, rulerH = trackRulerHeight;
    const int audioCount = audioEngine.getAudioTrackCount();
    const int midiCount = getMidiTrackCount();
    const int instrumentCount = getInstrumentTrackCount();
    const int rowH = getLibertyTrackRowHeight();
    const int scrollRows = getTrackScrollRows();
    const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
    const double secondsPerBeat = 60.0 / juce::jmax(1.0, tempoBpm) * (4.0 / (double) juce::jmax(1, timeSignatureDenominator));
    const double secondsPerMeasure = secondsPerBeat * (double) juce::jmax(1, timeSignatureNumerator);
    const float pixelsPerMeasure = (float)(secondsPerMeasure * pixelsPerSecond);

    auto ruler = area.removeFromTop(rulerH);
    auto rows = area;
    // Deeper Obsidian ruler surface improves label and playhead contrast.
    g.setGradientFill(juce::ColourGradient(
        LibertyUI::Colour::header,(float)ruler.getX(),(float)ruler.getY(),
        LibertyUI::Colour::canvas,(float)ruler.getRight(),
        (float)ruler.getBottom(),false));
    g.fillRect(ruler);
    // Track headers and time ruler use the shared Obsidian surfaces.
    g.setColour(LibertyUI::Colour::surface);
    g.fillRect(ruler.withWidth(headerW));
    // Continue the header/timeline seam through the ruler corner.
    g.setColour(juce::Colour(0xff40515f));
    g.drawVerticalLine(headerW - 1, (float)ruler.getY(), (float)ruler.getBottom());
    g.setColour(LibertyUI::Colour::panel);g.fillRect(rows.withWidth(headerW));
    g.setColour(LibertyUI::Colour::canvasDeep);g.fillRect(rows.withTrimmedLeft(headerW));
    // Thin boundary keeps the time ruler distinct from the track canvas.
    g.setColour(juce::Colour(0xff344452));
    g.drawHorizontalLine(ruler.getBottom() - 1, (float)area.getX(), (float)area.getRight());

    // Loop and punch range overlays use the same timeline coordinate as clips.
    const auto markerX = [headerW, pixelsPerSecond](double seconds)
    {
        return headerW + (int)std::lround(seconds * pixelsPerSecond);
    };
    if (loopEnabled && loopEndSeconds > loopStartSeconds)
    {
        const int left = markerX(loopStartSeconds), right = markerX(loopEndSeconds);
        g.setColour(juce::Colour(0xff3cbd92).withAlpha(0.12f));
        g.fillRect(juce::Rectangle<int>(left, ruler.getY(), juce::jmax(0, right - left), ruler.getHeight()));
    }
    const auto drawMarker = [&](double seconds, juce::Colour colour, const juce::String& label, int labelY)
    {
        const int x = markerX(seconds);
        if (x < headerW || x >= getWidth()) return;
        g.setColour(colour);
        g.fillRect(x - 1, ruler.getY(), 2, ruler.getHeight());
        g.fillRoundedRectangle((float)x - 10.0f, (float)labelY, 20.0f, 11.0f, 2.0f);
        g.setColour(juce::Colours::black);
        g.setFont(juce::Font(8.0f, juce::Font::bold));
        g.drawText(label, x - 10, labelY, 20, 11, juce::Justification::centred);
    };
    drawMarker(loopStartSeconds, juce::Colour(0xff58e2aa), "L", ruler.getY() + 1);
    drawMarker(loopEndSeconds, juce::Colour(0xff58e2aa), "R", ruler.getY() + 1);
    if (punchInEnabled) drawMarker(punchInSeconds, juce::Colour(0xffffb95c), "IN", ruler.getY() + 19);
    if (punchOutEnabled) drawMarker(punchOutSeconds, juce::Colour(0xffffb95c), "OUT", ruler.getY() + 19);

    // Four-bar anchors stand out while intermediate measure lines recede.
    for (int measureIndex = 0; measureIndex < 100; ++measureIndex)
    {
        const int x = headerW + (int)std::round(measureIndex * pixelsPerMeasure);
        if (x >= getWidth()) break;
        const bool fourBarAnchor = (measureIndex % 4) == 0;
        g.setColour(fourBarAnchor ? juce::Colour(0xff607787)
                                  : juce::Colour(0xff2b3946));
        g.drawVerticalLine(x, (float)ruler.getY(), (float)rows.getBottom());
        // Short ruler-only accent: clear four-bar grouping without extra
        // vertical weight over clips and waveforms.
        if (fourBarAnchor && x >= headerW && x < ruler.getRight())
        {
            g.setColour(juce::Colour(0xff6db8c5).withAlpha(0.72f));
            g.fillRect(x, ruler.getBottom() - 5, 2, 4);
        }
    }
    // Measure numbers are clearer at bar-group boundaries, subdued elsewhere.
    g.setFont(juce::Font(11.0f));
    for (int i = 0; i < 100; ++i)
    {
        const int x = headerW + (int)std::round(i * pixelsPerMeasure);
        if (x >= getWidth()) break;
        const bool groupStart = (i % 4) == 0;
        g.setColour(groupStart ? juce::Colour(0xffe8f3f5)
                               : juce::Colour(0xff8499aa));
        g.setFont(juce::Font(groupStart ? 12.0f : 11.0f,
                             groupStart ? juce::Font::bold : juce::Font::plain));
        g.drawText(juce::String(i + 1), x + 6, ruler.getY() + 7, 35, 18, juce::Justification::left);
    }

    const auto& visual=getArrangeVisualRows();
    const int totalRows=(int)visual.size();
    for (int displayRow = scrollRows; displayRow < totalRows; ++displayRow)
    {
        const auto& visualRow=visual[(size_t)displayRow];
        const int logicalRow=visualRow.logical;
        const int laneTop=getArrangeVisualTop(displayRow);
        const int laneHeight=getArrangeVisualHeight(displayRow);
        if(logicalRow<0)
        {
            const auto* folder=trackFolders.find(visualRow.folder);
            if(laneTop>=rows.getBottom())break;
            if(!folder)continue;
            const auto lane=juce::Rectangle<int>(rows.getX(),laneTop,rows.getWidth(),laneHeight).getIntersection(rows);
            if(lane.isEmpty())continue;
            juce::Graphics::ScopedSaveState state(g);g.reduceClipRegion(lane);
            const auto accent=libertySharedTrackColour(folder->colour);
            g.setColour(juce::Colour(0xff22323e));g.fillRect(lane);
            g.setColour(accent.withAlpha(selectedTrackFolder==folder->id?.66f:.32f));g.fillRect(lane.withWidth(headerW));
            g.setColour(accent.brighter(.4f));
            for(int grip=0;grip<3;++grip)g.fillRoundedRectangle(5.f,(float)laneTop+12+grip*6.f,6.f,2.f,1.f);
            g.setColour(accent);g.fillRect(0,laneTop,4,laneHeight);
            const int x=17+juce::jmin(visualRow.depth,8)*12;
            juce::Path arrow;
            if(folder->collapsed){arrow.startNewSubPath((float)x,(float)laneTop+12);arrow.lineTo((float)x+6,(float)laneTop+19);arrow.lineTo((float)x,(float)laneTop+26);}
            else{arrow.startNewSubPath((float)x-2,(float)laneTop+15);arrow.lineTo((float)x+4,(float)laneTop+21);arrow.lineTo((float)x+10,(float)laneTop+15);}
            g.setColour(juce::Colour(0xffe6f0f5));g.strokePath(arrow,juce::PathStrokeType(1.6f));
            const float ix=(float)x+16,iy=(float)laneTop+11;
            g.setColour(accent.brighter(.45f));
            if(folder->icon==1){g.fillEllipse(ix,iy,15.f,15.f);}
            else if(folder->icon==2){g.drawRoundedRectangle(ix,iy,16.f,16.f,2.f,1.5f);g.drawLine(ix+4,iy+4,ix+12,iy+12,1.4f);}
            else if(folder->icon==3){juce::Path diamond;diamond.startNewSubPath(ix+8,iy);diamond.lineTo(ix+16,iy+8);diamond.lineTo(ix+8,iy+16);diamond.lineTo(ix,iy+8);diamond.closeSubPath();g.fillPath(diamond);}
            else{g.fillRoundedRectangle(ix,iy+4,18.f,12.f,2.f);g.fillRoundedRectangle(ix+1,iy,8.f,6.f,1.5f);}
            const auto members=trackFolders.membersRecursive(folder->id);
            g.setColour(juce::Colour(0xffe8f2f6));g.setFont(juce::Font(13.f,juce::Font::bold));
            g.drawFittedText(folder->name,x+40,laneTop+3,juce::jmax(1,headerW-x-126),laneHeight-6,juce::Justification::centredLeft,1);
            g.setFont(juce::Font(11.f));g.setColour(juce::Colour(0xff9db8c6));
            g.drawFittedText(juce::String((int)members.size())+" pistes",headerW-84,laneTop+3,68,laneHeight-6,juce::Justification::centredRight,1);
            const auto region=lane.withTrimmedLeft(headerW);
            auto drawRegion=[&](double start,double length)
            {
                if(!std::isfinite(start)||!std::isfinite(length)||length<=0)return;
                const double left=headerW+start*pixelsPerSecond,right=left+length*pixelsPerSecond;
                const int l=(int)juce::jlimit((double)region.getX(),(double)region.getRight(),left);
                const int r=(int)juce::jlimit((double)region.getX(),(double)region.getRight(),right);
                if(r<=l)return;
                g.setColour(accent.withAlpha(.58f));g.fillRoundedRectangle((float)l,(float)laneTop+13,(float)(r-l),12.f,2.f);
            };
            for(auto key:members)
            {
                if(!key.valid(audioCount,midiCount,instrumentCount))continue;
                if(key.kind==0)for(const auto& clip:audioEngine.getArrangementAudioClips(key.lane))drawRegion(clip.startSeconds,clip.lengthSeconds);
                else
                {
                    visitLibertyFolderMidiRegions(*this,key.kind==2,key.lane,drawRegion);
                    if(key.kind==2&&(size_t)key.lane<instrumentStepSequencers.size())
                        for(const auto& clip:instrumentStepSequencers[(size_t)key.lane].timelineClips)drawRegion(clip.startSeconds,clip.lengthSeconds);
                }
            }
            if(trackFolders.isLocked(folder->id)){g.setColour(juce::Colour(0xffe0b66a));g.drawRoundedRectangle((float)headerW-14,(float)laneTop+17,9.f,9.f,1.f,1.f);g.drawRoundedRectangle((float)headerW-12,(float)laneTop+11,5.f,8.f,2.f,1.f);}
            if(dropTrackFolder==folder->id){g.setColour(juce::Colour(0xff5ee0e7));if(folderDropZone==0)g.drawRect(lane.reduced(1),2);else g.fillRect(0,folderDropZone<0?lane.getY():lane.getBottom()-3,headerW,3);}
            g.setColour(juce::Colour(0xff405563));g.drawHorizontalLine(lane.getBottom()-1,0.f,(float)lane.getRight());
            continue;
        }
        auto row = juce::Rectangle<int>(rows.getX(), laneTop, rows.getWidth(), laneHeight);
        if (row.getY() >= rows.getBottom()) break;
        row = row.getIntersection(rows);
        // Restrained graphite zebra lanes keep large sessions readable.
        // Selection remains distinct without overpowering clip colours.
        // Keep the source instrument visually highlighted while its detached
        // Step Sequencer owns the active desktop window. This is a paint-only
        // fallback; it does not change MIDI routing or the actual track selection.
        const bool detachedSource = floatingStepSequencerWindow != nullptr
            && floatingStepSequencerWindow->isVisible()
            && logicalRow == floatingStepSequencerTrack;
        const bool detachedDrumSource = floatingDrumSamplerWindow != nullptr
            && floatingDrumSamplerWindow->isVisible()
            && logicalRow == floatingDrumSamplerSourceTrack;
        const bool activeLane = logicalRow == selectedTrack || detachedSource || detachedDrumSource || isFolderTrackSelected(logicalRow);
        g.setColour(activeLane ? LibertyUI::Colour::selection.withAlpha(0.52f)
                     : (logicalRow % 2 == 0 ? LibertyUI::Colour::panel
                                            : LibertyUI::Colour::canvas));
        g.fillRect(row);
        auto header = row.withWidth(headerW);
        if(isFolderTrackSelected(logicalRow)){g.setColour(juce::Colour(0xff55d5df));g.fillRect(headerW-4,laneTop,3,juce::jmin(laneHeight,rows.getBottom()-laneTop));}
        // Dedicated reorder grip stays visible on every track type.
        g.setColour(juce::Colour(0xff6d9aa8));
        for (int grip = 0; grip < 3; ++grip)
            g.fillRoundedRectangle(4.0f, (float)row.getY() + 12.0f + grip * 6.0f,
                                   6.0f, 2.0f, 1.0f);
        if (draggingArrangeTrack >= 0 && arrangeDropDisplayRow == getDisplayRowForLogicalTrack(logicalRow))
        {
            g.setColour(juce::Colour(0xff5ee0e7));
            g.fillRoundedRectangle(1.0f, (float)row.getY(), (float)juce::jmax(1,headerW - 2), 3.0f, 1.5f);
        }
        bool selected = false;
        juce::String title;
        if (logicalRow < audioCount)
        {
            const int i = logicalRow;
            selected = selectedTrack == i;
            title = "Audio " + juce::String(i + 1);
            g.setColour(selected ? juce::Colour(0xff23434c) : juce::Colour(0xff1b2833)); g.fillRect(header);
            auto clip = row.withTrimmedLeft(headerW + 20).reduced(4);
            if (audioEngine.hasAudioFile(i))
            {
                clip.setWidth(juce::jmax(1, (int)std::round(audioEngine.getAudioFileLengthSeconds(i) * pixelsPerSecond)));
                clip.setX(headerW + (int)std::round(audioEngine.getTrackStartSeconds(i) * pixelsPerSecond));
                LibertyUI::musicalBlock(g,clip.toFloat(),
                    selected?juce::Colour(0xff315e73):juce::Colour(0xff24475b),selected);
                g.setColour(selected ? juce::Colour(0xff89d6e5)
                                     : juce::Colour(0xff5598b3));
                // Inset selection rim stays inside the clip and preserves hit geometry.
                if (selected && clip.getWidth() > 8 && clip.getHeight() > 8)
                {
                    g.setColour(juce::Colour(0xffb4eaf1).withAlpha(0.22f));
                    g.drawRoundedRectangle(clip.toFloat().reduced(2.0f), 4.0f, 1.0f);
                    g.setColour(juce::Colour(0xff89d6e5));
                }
                g.drawRoundedRectangle(clip.toFloat().reduced(0.5f), 5.0f, selected ? 1.5f : 1.0f);
                // Additional clips are metadata-only until multi-source playback is wired.
                // Draw them as distinct, clearly identified non-playing regions.
                for (const auto& extra : audioEngine.getAudioClips(i))
                {
                    const int extraX = headerW + (int) std::round(extra.startSeconds * pixelsPerSecond);
                    const int extraW = juce::jmax(1, (int) std::round(extra.lengthSeconds * pixelsPerSecond));
                    const juce::Rectangle<int> extraBounds(extraX, clip.getY(), extraW, clip.getHeight());
                    if (!extraBounds.intersects(row.withTrimmedLeft(headerW)))
                        continue;
                    const bool extraSelected = selectedExtraAudioClipTrack == i
                        && selectedExtraAudioClipId == extra.id;
                    LibertyUI::musicalBlock(g,extraBounds.toFloat(),
                        extraSelected?juce::Colour(0xff38657c):
                                      juce::Colour(0xff304258),extraSelected);
                    g.setColour(extraSelected ? juce::Colour(0xffb5eafa)
                                              : juce::Colour(0xff8bb2d5));
                    g.drawRoundedRectangle(extraBounds.toFloat().reduced(0.5f), 5.0f, 1.0f);
                    g.setFont(11.0f);
                    // The common overlay draws the persistent clip title.
                }
                if ((size_t)i < waveformMin.size() && !waveformMin[(size_t)i].empty())
                {
                    const auto centreY=clip.getCentreY(); const auto amplitude=juce::jmax(1.0f,clip.getHeight()*0.42f);
                    const int points=(int)waveformMin[(size_t)i].size(); juce::Path waveform;
                    for(int p=0;p<points;++p){const auto x=clip.getX()+4.0f+(clip.getWidth()-8.0f)*(float)p/(float)juce::jmax(1,points-1);const auto y=(float)centreY-waveformMax[(size_t)i][(size_t)p]*amplitude;if(p==0)waveform.startNewSubPath(x,y);else waveform.lineTo(x,y);}
                    for(int p=points-1;p>=0;--p){const auto x=clip.getX()+4.0f+(clip.getWidth()-8.0f)*(float)p/(float)juce::jmax(1,points-1);waveform.lineTo(x,(float)centreY-waveformMin[(size_t)i][(size_t)p]*amplitude);}
                    waveform.closeSubPath();
                    // A soft underlay adds depth without altering waveform geometry.
                    g.setColour(juce::Colour(0xff0c2432).withAlpha(0.30f));
                    g.fillPath(waveform);
                    LibertyUI::waveformEnvelope(g,waveform,clip.toFloat(),selected);
                }
                // File names follow the same selected/inactive hierarchy as track headers.
                g.setColour(selected ? juce::Colour(0xfff5fcfd)
                                     : juce::Colour(0xffd1e2ec));
                g.setFont(juce::Font(selected ? 11.5f : 11.0f,
                                     selected ? juce::Font::bold : juce::Font::plain));
                // Source media names remain in the model; the overlay draws clip names.
            }
        }
        else if (logicalRow < audioCount + midiCount)
        {
            const int i = logicalRow - audioCount;
            title = "MIDI " + juce::String(i + 1);
            selected = selectedTrack == audioCount + i || detachedSource;
            g.setColour(selected ? juce::Colour(0xff23434c) : juce::Colour(0xff1b2833)); g.fillRect(header);
        }
        else
        {
            const int i = logicalRow - audioCount - midiCount;
            title = "Instrument " + juce::String(i + 1);
            selected = selectedTrack == audioCount + midiCount + i || detachedSource || detachedDrumSource;
            g.setColour(selected ? juce::Colour(0xff23434c) : juce::Colour(0xff1b2833)); g.fillRect(header);

        }
        // Category accents are painted once in the clipped header pass below.
        // Avoid a redundant rail beneath the Obsidian header surface.
        // Obsidian Pro: category accent and subtle selected-track surface.
        const juce::Colour categoryAccent = logicalRow < audioCount ? juce::Colour(0xff55b9d8)
                                           : logicalRow < audioCount + midiCount ? juce::Colour(0xffae91ed)
                                                                                 : juce::Colour(0xffe0ae65);
        {
            const juce::Graphics::ScopedSaveState headerState(g);
            g.reduceClipRegion(header);
            g.setColour(selected ? juce::Colour(0xff29414b)
                                 : (logicalRow % 2 == 0 ? juce::Colour(0xff1b2935)
                                                        : juce::Colour(0xff192631)));
            g.fillRect(header);
            if (selected)
            {
                // Restrained category tint and a crisp inset edge keep
                // the active header legible without obscuring its controls.
                g.setColour(categoryAccent.withAlpha(0.14f));
                g.fillRect(header.withTrimmedLeft(10));
                g.setColour(categoryAccent.withAlpha(0.52f));
                g.drawHorizontalLine(header.getY(), (float) header.getX() + 10.0f,
                                     (float) header.getRight() - 1.0f);
            }
            // Fine two-tone category rail: bright core, soft neighbouring edge.
            g.setColour(categoryAccent.withAlpha(selected ? 0.22f : 0.12f));
            g.fillRect(header.getX() + 4, header.getY() + 7, 5,
                       juce::jmax(0, header.getHeight() - 14));
            g.setColour(categoryAccent.withAlpha(selected ? 0.98f : 0.72f));
            g.fillRect(header.getX() + 5, header.getY() + 7, 2,
                       juce::jmax(0, header.getHeight() - 14));
            g.setColour(juce::Colour(0xff344653));
            g.drawVerticalLine(header.getRight() - 1, (float) header.getY(), (float) header.getBottom());
        }
        g.setColour(juce::Colour(0xffe8eff7)); g.setFont(juce::Font(14.0f, juce::Font::bold));
        if (selected)
        {
            g.setColour(juce::Colour(0xff54d6dc));
            g.fillRect(header.getX(), header.getY(), 3, header.getHeight());
        }
        // Selected track labels carry stronger contrast than inactive headers.
        g.setColour(selected ? juce::Colour(0xfff4fbfc)
                             : juce::Colour(0xffc0ceda));
        g.setFont(juce::Font(selected ? 14.0f : 13.5f,
                             selected ? juce::Font::bold : juce::Font::plain));
        g.drawFittedText(getTrackDisplayName(logicalRow), header.getX() + 18, header.getY() + 8, juce::jmax(0, header.getWidth() - 28), juce::jmax(0, juce::jmin(24, header.getHeight() - 8)), juce::Justification::centredLeft, 1, 0.85f);
        // Obsidian Pro track strip: real M/S switches and live gain for Audio
        // and Instrument lanes. The audio ARM/MON components occupy the first
        // row and remain independent of these painted, hit-tested controls.
        if (logicalRow < audioCount || logicalRow >= audioCount + midiCount)
        {
            const bool audioLane = logicalRow < audioCount;
            const int channel = audioLane ? logicalRow : logicalRow - audioCount - midiCount;
            const bool muted = audioLane ? audioEngine.isTrackMuted(channel) : audioEngine.isInstrumentTrackMuted(channel);
            const bool soloed = audioLane ? audioEngine.isTrackSolo(channel) : audioEngine.isInstrumentTrackSolo(channel);
            const float gain = audioLane ? audioEngine.getTrackGain(channel) : audioEngine.getInstrumentTrackGain(channel);
            const int controlsY = header.getY() + 36;
            if (!audioLane)
            {
                const bool armed = armedInstrumentTrack == channel;
                const auto recRect = juce::Rectangle<int>(header.getX() + 108, header.getY() + 7, 46, 24);
                g.setColour(armed ? juce::Colour(0xff873340) : juce::Colour(0xff202c37));
                g.fillRoundedRectangle(recRect.toFloat(), 5.0f);
                g.setColour(armed ? juce::Colour(0xffff8994) : juce::Colour(0xff405360));
                g.drawRoundedRectangle(recRect.toFloat().reduced(0.5f), 5.0f, 1.0f);
                g.setColour(armed ? juce::Colours::white : juce::Colour(0xffffcbd0));
                g.setFont(juce::Font(10.0f, juce::Font::bold));
                g.drawText("REC", recRect, juce::Justification::centred);
                const bool monitoring = monitoredInstrumentTrack == channel;
                const auto monRect = juce::Rectangle<int>(header.getX() + 158, header.getY() + 7, 48, 24);
                g.setColour(monitoring ? juce::Colour(0xff24535d) : juce::Colour(0xff202c37));
                g.fillRoundedRectangle(monRect.toFloat(), 5.0f);
                g.setColour(monitoring ? juce::Colour(0xff54d6dc) : juce::Colour(0xff405360));
                g.drawRoundedRectangle(monRect.toFloat().reduced(0.5f), 5.0f, 1.0f);
                g.setColour(monitoring ? juce::Colours::white : juce::Colour(0xffd6e5ee));
                g.drawText("MON", monRect, juce::Justification::centred);

            }
            // Interactive M/S/VOL/PAN controls are rendered by TrackHeaderMixControls.
            // VOL and PAN are real interactive controls rendered by
            // TrackHeaderMixControls. Avoid painting a second overlapping bar.
        }
        // Draw the timeline grid inside EVERY visible row, including the
        // final clipped row immediately above the mixer.  Previously the only
        // vertical lines were painted before the rows; each row background then
        // painted over them, which is why the last track could appear gridless.
        {
            const juce::Graphics::ScopedSaveState rowGridState(g);
            g.reduceClipRegion(row.withTrimmedLeft(headerW));
            g.setColour(juce::Colour(0xff202c37));
            // Uniform 1/16 Arrange grid on every row, including the final clipped row.
            constexpr int subdivisions = 16;
            const float pixelsPerSubdivision = pixelsPerMeasure / (float) subdivisions;
            for (int subdivisionIndex = 0; subdivisionIndex < 100 * subdivisions; ++subdivisionIndex)
            {
                const int x = headerW + (int) std::round(subdivisionIndex * pixelsPerSubdivision);
                if (x >= row.getRight()) break;
                if (x < headerW) continue;
                const bool measureLine = (subdivisionIndex % subdivisions) == 0;
                const bool beatLine = (subdivisionIndex % 4) == 0;
                // Visual hierarchy only: bar > quarter-note beat > sixteenth subdivision.
                g.setColour(measureLine ? (selected ? juce::Colour(0xff66818e)
                                                    : juce::Colour(0xff526777))
                                        : beatLine ? (selected ? juce::Colour(0xff3b5360)
                                                               : juce::Colour(0xff30414e))
                                                   : (selected ? juce::Colour(0xff253743)
                                                               : juce::Colour(0xff202c37)));
                g.drawVerticalLine(x, (float) row.getY(), (float) row.getBottom());
            }
        }
        if (logicalRow >= audioCount + midiCount)
        {
            const int instrumentIndex = logicalRow - audioCount - midiCount;
            if (instrumentIndex >= 0 && instrumentIndex < (int) instrumentStepSequencers.size())
            {
                const auto& bank = instrumentStepSequencers[(size_t) instrumentIndex];
                for (const auto& patternClip : bank.timelineClips)
                {
                    if (patternClip.lengthSeconds <= 0.0) continue;
                    const int clipX = headerW + (int) std::round(patternClip.startSeconds * pixelsPerSecond);
                    const int clipWidth = juce::jmax(1, (int) std::round(patternClip.lengthSeconds * pixelsPerSecond));
                    auto clip = juce::Rectangle<int>(clipX, row.getY() + 5, clipWidth, juce::jmax(1, row.getHeight() - 10))
                                    .getIntersection(row.withTrimmedLeft(headerW));
                    if (!clip.isEmpty())
                    {
                        LibertyUI::musicalBlock(g,clip.toFloat(),
                            selected?juce::Colour(0xff645034):
                                     juce::Colour(0xff463b2c),selected);
                        g.setColour(selected ? juce::Colour(0xffe0ae65)
                                             : juce::Colour(0xffae8954));
                        if (selected && clip.getWidth() > 8 && clip.getHeight() > 8)
                        {
                            g.setColour(juce::Colour(0xfff3d7a6).withAlpha(0.20f));
                            g.drawRoundedRectangle(clip.toFloat().reduced(2.0f), 4.0f, 1.0f);
                            g.setColour(juce::Colour(0xffe0ae65));
                        }
                        g.drawRoundedRectangle(clip.toFloat().reduced(0.5f), 5.0f, selected ? 1.5f : 1.0f);
                        g.setColour(selected ? juce::Colour(0xfff8f2e8)
                                             : juce::Colour(0xffe2d4bf));
                        g.setFont(juce::Font(selected ? 11.5f : 11.0f, juce::Font::bold));
                        // Shared MIDI naming is drawn by the arrangement overlay.
                    }
                }
            }
        }
        // Stronger dividers only where the next track changes category.
        const int nextRow = logicalRow + 1;
        const bool categoryBoundary = (nextRow == audioCount && midiCount + instrumentCount > 0)
                                   || (nextRow == audioCount + midiCount && instrumentCount > 0);
        // Crisp, low-contrast lane dividers; category changes get a stronger cue.
        g.setColour(categoryBoundary ? juce::Colour(0xff526475)
                                     : selected ? juce::Colour(0xff3e5963)
                                                : juce::Colour(0xff263440));
        // Stronger 3px divider in the track HEADER only; keep the timeline
        // grid at its original 1px weight and preserve resize hit geometry.
        const int dividerY = row.getBottom() - 1;
        g.fillRect(row.getX(), dividerY - 2, headerW, 3);
        g.drawHorizontalLine(dividerY, (float)headerW, (float)row.getRight());
        // Header-only highlight creates a refined inset edge on the selected track.
        if (selected && row.getHeight() > 2)
        {
            g.setColour(juce::Colour(0xff42606a).withAlpha(0.42f));
            g.drawHorizontalLine(row.getBottom() - 2, (float) row.getX() + 10.0f,
                                 (float) juce::jmin(row.getRight(), headerW - 2));
        }
    }

    // Two-tone divider gives the header/canvas junction subtle depth
    // without changing the actual track-header width or hit regions.
    g.setColour(juce::Colour(0xff09121a).withAlpha(0.72f));
    g.drawVerticalLine(headerW, (float)rows.getY(), (float)rows.getBottom());
    g.setColour(juce::Colour(0xff536777).withAlpha(0.88f));
    g.drawVerticalLine(headerW - 1, (float)rows.getY(), (float)rows.getBottom());

    const float playheadX = headerW + (float)(playheadSeconds * pixelsPerSecond);
    if (playheadX >= headerW && playheadX <= (float)getWidth())
    {
        // Keep the entire locator in the ruler/timeline region, including at time zero.
        const juce::Graphics::ScopedSaveState cursorClip(g);
        g.reduceClipRegion(area.withTrimmedLeft(headerW));
        const auto cursor=LibertyUI::Colour::accentAmber.brighter(isPlaying?0.14f:0.f);
        g.setColour(cursor.withAlpha(isPlaying?0.24f:0.12f));
        g.drawLine(playheadX,(float)ruler.getY(),playheadX,(float)area.getBottom(),4.f);
        g.setColour(cursor);
        g.drawLine(playheadX,(float)ruler.getY(),playheadX,(float)area.getBottom(),1.2f);
        const float markerY=(float)ruler.getY()+2.f;
        juce::Path playheadMarker;
        playheadMarker.startNewSubPath(playheadX-7.f,markerY);
        playheadMarker.lineTo(playheadX+7.f,markerY);
        playheadMarker.lineTo(playheadX+7.f,markerY+6.f);
        playheadMarker.lineTo(playheadX,markerY+13.f);
        playheadMarker.lineTo(playheadX-7.f,markerY+6.f);
        playheadMarker.closeSubPath();
        g.fillPath(playheadMarker);
    }
    // Render track colours in the main arranger paint pass, above its own
    // header backgrounds. The independent overlay can be occluded by other
    // child components, so it must not be the only visible colour indicator.

    for (int track = 0; track < audioCount + midiCount + instrumentCount; ++track)
    {
        const int y = getArrangeTrackTop(track);
        const int trackHeight=getArrangeTrackHeight(track);
        if(y<rows.getY()||y>=rows.getBottom())continue;
        const int colourId = getLibertyTrackColourId(track);
        if (colourId <= 0 || colourId >= 33) continue;
        const auto colour = juce::Colour(libertyTrackPalette[colourId]);
        g.setColour(colour.withAlpha(0.16f));
        g.fillRect(0, y, headerW, juce::jmin(trackHeight, rows.getBottom() - y));
        g.setColour(colour);
        // Preserve the original left-edge track-type stripe (drawn earlier).
        g.fillRect(10, y, 4, juce::jmin(trackHeight, rows.getBottom() - y));
        g.fillRect(10, y, headerW - 10, 3);
    }

}

void MainComponent::drawStepSequencerDock(juce::Graphics& g, juce::Rectangle<int> area)
{
    juce::ColourGradient dockGradient(juce::Colour(0xff202c37), (float)area.getX(), (float)area.getY(),
                                      juce::Colour(0xff0b0f14), (float)area.getX(), (float)area.getBottom(), false);
    g.setGradientFill(dockGradient);
    g.fillRect(area);
    g.setColour(juce::Colour(0xff070b10));
    g.fillRect(area.getX(), area.getY(), area.getWidth(), 2);
    g.setColour(juce::Colour(0xff344452));
    g.fillRect(area.getX(), area.getY() + 2, area.getWidth(), 1);
    g.setColour(juce::Colour(0xff54d6dc).withAlpha(0.8f));
    g.fillRect(area.getX() + 8, area.getY() + 2,
               juce::jmax(0, juce::jmin(144, area.getWidth() - 16)), 1);
    const int instrumentFirst = getAudioTrackCount() + getMidiTrackCount();
    const int instrumentIndex = selectedTrack - instrumentFirst;
    if (instrumentIndex < 0 || instrumentIndex >= getInstrumentTrackCount()) return;
    if (auto* pattern = getInstrumentStepSequencer(instrumentIndex))
    {
                    if (polyShowNewGrid(*pattern))
                    {
                        drawPolyphonicStepSequencer(g, area, *pattern,
                            instrumentStepSequencers[(size_t)instrumentIndex].activePattern, false);
                        return;
                    }
                    auto panel = area;
                    const int dockInset = 8;
                    panel = panel.reduced(dockInset, 6);
                    const auto wideRow = [&](int index, int count, int y, int height)
                    {
                        const int gap = 5;
                        const int width = juce::jmax(1, (panel.getWidth() - (count - 1) * gap) / count);
                        return juce::Rectangle<int>(panel.getX() + index * (width + gap), y, width, height);
                    };
                    const auto stretchedControl = [&](int x, int w, int y, int h, int designWidth)
                    {
                        const int availableWidth = juce::jmax(1, panel.getWidth());
                        const int left = panel.getX() + (int) std::round((double)(x - panel.getX()) * availableWidth / designWidth);
                        const int right = panel.getX() + (int) std::round((double)(x - panel.getX() + w) * availableWidth / designWidth);
                        return juce::Rectangle<int>(left, y, juce::jmax(1, right - left), h);
                    };
                    const int titleWidth = 132;
                    auto onOff = juce::Rectangle<int>(panel.getX(), panel.getY(), titleWidth - 8 - 55, 30);
                    g.setColour(pattern->enabled ? juce::Colour(0xff23535d) : juce::Colour(0xff25323e));
                    g.fillRoundedRectangle(onOff.toFloat(), 7.0f);
                    g.setColour(juce::Colour(0xffe8eff7).withAlpha(pattern->enabled ? 0.12f : 0.045f));
                    g.fillRoundedRectangle(onOff.toFloat().withHeight(4.0f), 3.0f);
                    if (pattern->enabled)
                    {
                        g.setColour(juce::Colour(0x4454d6dc));
                        g.fillRoundedRectangle((float)onOff.getX() + 4.0f, (float)onOff.getY() + 3.0f,
                                               (float)juce::jmax(1, onOff.getWidth() - 8), 4.0f, 2.0f);
                    }
                    g.setColour(pattern->enabled ? juce::Colour(0xff54d6dc) : juce::Colour(0xff667d8d));
                    g.drawRoundedRectangle(onOff.toFloat(), 7.0f, 1.5f);
                    // Obsidian enabled-state text remains clear without overpowering the dock.
                    g.setColour(pattern->enabled ? juce::Colour(0xffeffcfd) : juce::Colour(0xffaabfcb));
                    g.setFont(juce::Font(10.0f, juce::Font::bold));
                    g.drawText(pattern->enabled ? "STEP SEQ ON" : "STEP SEQ OFF", onOff, juce::Justification::centred);
                    const auto seqPlay = juce::Rectangle<int>(onOff.getRight(), onOff.getY(), 55, onOff.getHeight());
                    const bool previewActive = audioEngine.isStepPreviewPlaying() && audioEngine.getStepPreviewTrack() == instrumentIndex;
                    g.setColour(previewActive ? juce::Colour(0xff23535d) : juce::Colour(0xff25323e));
                    g.fillRoundedRectangle(seqPlay.toFloat(), 7.0f);
                    g.setColour(juce::Colour(0xffe8eff7).withAlpha(previewActive ? 0.12f : 0.045f));
                    g.fillRoundedRectangle(seqPlay.toFloat().withHeight(4.0f), 3.0f);
                    g.setColour(previewActive ? juce::Colour(0xff54d6dc) : juce::Colour(0xff667d8d));
                    g.drawRoundedRectangle(seqPlay.toFloat(), 7.0f, 1.2f);
                    if (previewActive)
                    {
                        g.setColour(juce::Colour(0xff54d6dc).withAlpha(0.85f));
                        g.fillRoundedRectangle((float)seqPlay.getX() + 7.0f, (float)seqPlay.getBottom() - 4.0f,
                                               (float)juce::jmax(1, seqPlay.getWidth() - 14), 2.0f, 1.0f);
                    }
                    // Obsidian preview transport: active STOP is crisp, idle PLAY stays secondary.
                    g.setColour(previewActive ? juce::Colour(0xffeffcfd) : juce::Colour(0xffb9ccd6));
                    g.setFont(juce::Font(9.0f, juce::Font::bold));
                    g.drawText(previewActive ? "STOP" : "PLAY", seqPlay, juce::Justification::centred);
                    const int available = juce::jmax(0, panel.getWidth() - titleWidth);
                    const int stepW = juce::jmax(1, available / 16);
                    const int firstStep = juce::jlimit(0, 3, stepSequencerPage) * 16;
                    for (int s = 0; s < 16; ++s)
                    {
                        const int absoluteStep = firstStep + s;
                        auto pad = juce::Rectangle<int>(panel.getX() + titleWidth + (s * available) / 16, panel.getY(), juce::jmax(1, ((s + 1) * available) / 16 - (s * available) / 16 - 4), 30);
                        const bool availableStep = absoluteStep < pattern->stepCount;
                        const bool active = availableStep && pattern->steps[(size_t)absoluteStep].enabled;
                        // Obsidian step hierarchy: active, available and out-of-pattern cells.
                        g.setColour(active ? juce::Colour(0xff286674)
                                           : (availableStep ? juce::Colour(0xff304452)
                                                            : juce::Colour(0xff18222c)));
                        g.fillRoundedRectangle(pad.toFloat(), 6.0f);
                        if (availableStep)
                        {
                            g.setColour(juce::Colour(0xffe8eff7).withAlpha(active ? 0.12f : 0.04f));
                            g.fillRoundedRectangle(pad.toFloat().withHeight(3.0f), 2.0f);
                        }
                        if (active)
                        {
                            g.setColour(juce::Colour(0x4454d6dc));
                            g.fillRoundedRectangle((float)pad.getX() + 2.0f, (float)pad.getY() + 2.0f,
                                                   (float)juce::jmax(1, pad.getWidth() - 4), 5.0f, 2.0f);
                        }
                        if (s % 4 == 0)
                        {
                            g.setColour(active ? juce::Colour(0xffe8eff7) : juce::Colour(0xff667d8d));
                            g.fillRoundedRectangle((float)pad.getX() + 2.0f, (float)pad.getY() + 4.0f,
                                                   2.0f, (float)juce::jmax(1, pad.getHeight() - 8), 1.0f);
                        }
                        // Four-step accents follow the playable range; inactive cells recede.
                        g.setColour(!availableStep ? juce::Colour(0xff344452)
                                                   : (s % 4) == 0 ? juce::Colour(0xff91bbc3)
                                                                  : juce::Colour(0xff48606d));
                        g.drawRoundedRectangle(pad.toFloat(), 6.0f, 1.0f);
                        if (active)
                        {
                            g.setColour(juce::Colour(0xff54d6dc));
                            g.fillRoundedRectangle((float)pad.getX() + 5.0f, (float)pad.getBottom() - 4.0f,
                                                   (float)juce::jmax(1, pad.getWidth() - 10), 2.0f, 1.0f);
                        }
                        // Obsidian step numbers: notes, group downbeats and out-of-range steps.
                        g.setColour(!availableStep ? juce::Colour(0xff667d8d)
                                                   : active ? juce::Colour(0xffeffcfd)
                                                            : (s % 4) == 0 ? juce::Colour(0xffdceef1)
                                                                           : juce::Colour(0xffb9ccd6));
                        g.setFont(juce::Font(10.5f, juce::Font::bold));
                        g.drawText(juce::String(absoluteStep + 1), pad, juce::Justification::centred);
                    }
                    const int controlsY = panel.getY() + 42;
                    g.setColour(juce::Colour(0xff344452));
                    g.fillRect(panel.getX(), controlsY - 7, panel.getWidth(), 1);
                    g.setColour(juce::Colour(0xff54d6dc).withAlpha(0.35f));
                    g.fillRect(panel.getX(), controlsY - 7,
                               juce::jmax(0, juce::jmin(96, panel.getWidth())), 1);
                    g.setColour(juce::Colour(0xff344452).withAlpha(0.75f));
                    g.fillRect(panel.getX(), controlsY + 30, panel.getWidth(), 1);
                    g.setColour(juce::Colour(0xffc4adff).withAlpha(0.28f));
                    g.fillRect(panel.getX(), controlsY + 30,
                               juce::jmax(0, juce::jmin(72, panel.getWidth())), 1);
                    g.setColour(juce::Colour(0xff344452).withAlpha(0.75f));
                    g.fillRect(panel.getX(), controlsY + 66, panel.getWidth(), 1);
                    // Subtle graphite end-cap completes the editor group without competing with its violet header.
                    g.setColour(juce::Colour(0xff728394).withAlpha(0.22f));
                    g.fillRect(panel.getX(), controlsY + 66,
                               juce::jmax(0, juce::jmin(48, panel.getWidth())), 1);
                    auto drawControl = [&](juce::String text, int x, int w, bool active)
                    {
                        auto r = stretchedControl(x, w, controlsY, 26, 550 + 34 * juce::jmax(1, (pattern->stepCount + 15) / 16));
                        g.setColour(active ? juce::Colour(0xff23535d) : juce::Colour(0xff25323e)); g.fillRoundedRectangle(r.toFloat(), 6.0f);
                        g.setColour(juce::Colour(0xffe8eff7).withAlpha(active ? 0.11f : 0.045f));
                        g.fillRoundedRectangle(r.toFloat().withHeight(4.0f), 3.0f);
                        if (active) { g.setColour(juce::Colour(0xff54d6dc)); g.fillRoundedRectangle((float)r.getX() + 5.0f, (float)r.getBottom() - 3.0f, (float)juce::jmax(1, r.getWidth() - 10), 2.0f, 1.0f); }
                        // Obsidian rhythm controls: clear selection edge and restrained idle border.
                        g.setColour(active ? juce::Colour(0xff54d6dc) : juce::Colour(0xff48606d));
                        g.drawRoundedRectangle(r.toFloat(), 6.0f, active ? 1.5f : 1.0f);
                        // Obsidian rhythm controls: selected settings read brighter than idle ones.
                        g.setColour(active ? juce::Colour(0xffeffcfd) : juce::Colour(0xffb9ccd6));
                        g.setFont(juce::Font(9.0f, juce::Font::bold));
                        g.drawText(text, r, juce::Justification::centred);
                    };
                    int cx = panel.getX();
                    drawControl("16", cx, 30, pattern->stepCount == 16); cx += 34;
                    drawControl("32", cx, 30, pattern->stepCount == 32); cx += 34;
                    drawControl("64", cx, 30, pattern->stepCount == 64); cx += 42;
                    const std::int64_t rates[] = { MidiEngine::ticksPerQuarterNote, MidiEngine::ticksPerQuarterNote/2, MidiEngine::ticksPerQuarterNote/4, MidiEngine::ticksPerQuarterNote/8, MidiEngine::ticksPerQuarterNote/16 };
                    const char* rateNames[] = { "1/4", "1/8", "1/16", "1/32", "1/64" };
                    for (int r = 0; r < 5; ++r) { drawControl(rateNames[r], cx, 38, pattern->stepTicks == rates[r]); cx += 42; }
                    const char* modifierNames[] = { "STR", "TRI", "DOT" };
                    for (int m=0;m<3;++m) { drawControl(modifierNames[m], cx, 34, pattern->rateModifier == m); cx += 38; }
                    static constexpr const char* directionNames[] = { "FWD", "REV", "PING", "RND" };
                    drawControl(directionNames[juce::jlimit(0,3,(int)pattern->direction)], cx, 44, pattern->direction != LibertyStepSequencer::Direction::Forward); cx += 48;
                    drawControl("SW " + juce::String((int)std::round(pattern->swing * 100.0f)) + "%", cx, 62, pattern->swing > 0.0f); cx += 68;
                    const int pages = juce::jmax(1, (pattern->stepCount + 15) / 16);
                    for (int page = 0; page < pages; ++page) { drawControl("P" + juce::String(page + 1), cx, 30, stepSequencerPage == page); cx += 34; }
                    const int selectedStep = juce::jlimit(0, pattern->stepCount - 1, stepSequencerSelectedStep);
                    const auto& editStep = pattern->steps[(size_t)selectedStep];
                    const int editY = controlsY + 36;
                    auto drawEdit = [&](juce::String text, int x, int w, bool active)
                    {
                        auto r = stretchedControl(x, w, editY, 26, 780);
                        g.setColour(active ? juce::Colour(0xff594780) : juce::Colour(0xff273143)); g.fillRoundedRectangle(r.toFloat(), 6.0f);
                        g.setColour(juce::Colour(0xffe8eff7).withAlpha(active ? 0.12f : 0.045f));
                        g.fillRoundedRectangle(r.toFloat().withHeight(4.0f), 3.0f);
                        if (active) { g.setColour(juce::Colour(0xffc4adff)); g.fillRoundedRectangle((float)r.getX() + 5.0f, (float)r.getBottom() - 3.0f, (float)juce::jmax(1, r.getWidth() - 10), 2.0f, 1.0f); }
                        // Obsidian note editing: violet selection with a legible slate idle edge.
                        g.setColour(active ? juce::Colour(0xffc2aaff) : juce::Colour(0xff68788f));
                        g.drawRoundedRectangle(r.toFloat(), 6.0f, active ? 1.5f : 1.0f);
                        // Obsidian note editor: brighter violet-white focus, quieter idle labels.
                        g.setColour(active ? juce::Colour(0xfff8f0ff) : juce::Colour(0xffbfc9dc));
                        g.setFont(juce::Font(9.0f, juce::Font::bold));
                        g.drawText(text, r, juce::Justification::centred);
                    };
                    int ex = panel.getX();
                    drawEdit("STEP " + juce::String(selectedStep + 1), ex, 52, true); ex += 56;
                    drawEdit("NOTE " + juce::String((int)editStep.pitch + editStep.octave * 12), ex, 64, false); ex += 68;
                    drawEdit("VEL " + juce::String((int)editStep.velocity), ex, 54, false); ex += 58;
                    drawEdit("GATE " + juce::String((int)std::round(editStep.gate * 100.0f)) + "%", ex, 66, false); ex += 70;
                    drawEdit("PROB " + juce::String((int)editStep.probability) + "%", ex, 66, false); ex += 70;
                    drawEdit("RATCH x" + juce::String((int)editStep.ratchet), ex, 62, editStep.ratchet > 1); ex += 66;
                    drawEdit("ACC", ex, 38, editStep.accent); ex += 42;
                    drawEdit("OCT " + juce::String(editStep.octave), ex, 48, editStep.octave != 0); ex += 52;
                    drawEdit("TIE", ex, 38, editStep.tie); ex += 42;
                    drawEdit("CH " + juce::String((int)editStep.channel), ex, 42, editStep.channel != 1); ex += 46;
                    drawEdit("MICRO " + juce::String((int)std::round(editStep.microTiming * 100.0f)) + "%", ex, 70, editStep.microTiming != 0.0f); ex += 74;
                    static constexpr const char* chordNames[]={"OFF","MAJ","MIN","POWER","7TH"};
                    drawEdit("CHORD " + juce::String(chordNames[juce::jlimit(0,4,(int)editStep.chord)]), ex, 76, editStep.chord != LibertyStepSequencer::Chord::Off);
                    const int actionY = editY + 36;
                    auto drawAction = [&](juce::String text, int x, int w)
                    {
                        auto r = stretchedControl(x, w, actionY, 26, 1260);
                        g.setColour(juce::Colour(0xff25323e)); g.fillRoundedRectangle(r.toFloat(), 6.0f);
                        g.setColour(juce::Colour(0xff3b5362));
                        g.fillRoundedRectangle((float)r.getX() + 2.0f, (float)r.getY() + 2.0f,
                                               (float)juce::jmax(1, r.getWidth() - 4), 2.0f, 1.0f);
                        // Obsidian action row: readable graphite edges without a selection accent.
                        g.setColour(juce::Colour(0xff48606d)); g.drawRoundedRectangle(r.toFloat(), 6.0f, 1.0f);
                        g.setColour(juce::Colour(0xff172433));
                        g.fillRoundedRectangle((float)r.getX() + 6.0f, (float)r.getBottom() - 3.0f,
                                               (float)juce::jmax(1, r.getWidth() - 12), 1.0f, 0.5f);
                        g.setColour(juce::Colour(0xffc2d8e2));
                        g.setFont(juce::Font(9.0f, juce::Font::bold));
                        g.drawText(text, r, juce::Justification::centred);
                    };
                    int ax = panel.getX();
                    drawAction("CLEAR", ax, 48); ax += 52;
                    drawAction("RANDOM", ax, 58); ax += 62;
                    drawAction("REVERSE", ax, 62); ax += 66;
                    drawAction("ROTATE", ax, 56); ax += 60;
                    drawAction("DUPLICATE", ax, 72); ax += 80;
                    drawAction("SEND MIDI", ax, 52); ax += 56;
                    drawAction("DRAG CLIP", ax, 58); ax += 62;
                    static constexpr const char* rootNames[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
                    static constexpr const char* scaleNames[] = {"OFF","MAJOR","MINOR","PENTA"};
                    drawAction("ROOT " + juce::String(rootNames[juce::jlimit(0,11,(int)pattern->root)]), ax, 58); ax += 62;
                    drawAction("SCALE " + juce::String(scaleNames[juce::jlimit(0,3,(int)pattern->scale)]), ax, 82); ax += 86;
                    drawAction("TRANS " + juce::String(pattern->transpose), ax, 66); ax += 70;
                    drawAction("OCT " + juce::String(pattern->octaveShift), ax, 52); ax += 56;
                    drawAction("HUM " + juce::String((int)std::round(pattern->humanize * 100.0f)) + "%", ax, 60); ax += 64;
                    
                    drawAction("EUC " + juce::String(pattern->euclideanPulses) + "/" + juce::String(pattern->stepCount), ax, 68); ax += 72;
                    drawAction("EUC ROT " + juce::String(pattern->euclideanRotation), ax, 70); ax += 74;
                    drawAction("CYCLE " + juce::String(pattern->cycleSteps), ax, 66); ax += 70;
                    drawAction("VL " + juce::String(pattern->velocityLaneSteps), ax, 42); ax += 46;
                    drawAction("GL " + juce::String(pattern->gateLaneSteps), ax, 42); ax += 46;
                    drawAction("PL " + juce::String(pattern->probabilityLaneSteps), ax, 42); ax += 46;
                    drawAction("RL " + juce::String(pattern->ratchetLaneSteps), ax, 42);
                    ax += 46;
                    // Dedicated instrument-lane clip creation, separate from MIDI export.
                    const auto createClipButton = juce::Rectangle<int>(panel.getX(), actionY + 30, 156, 23);
                    g.setColour(juce::Colour(0xff23535d));
                    g.fillRoundedRectangle(createClipButton.toFloat(), 5.0f);
                    g.setColour(juce::Colour(0xffe8eff7).withAlpha(0.12f));
                    g.fillRoundedRectangle(createClipButton.toFloat().withHeight(4.0f), 3.0f);
                    g.setColour(juce::Colour(0xff54d6dc));
                    g.drawRoundedRectangle(createClipButton.toFloat(), 5.0f, 1.2f);
                    g.fillRoundedRectangle((float)createClipButton.getX() + 8.0f,
                                           (float)createClipButton.getBottom() - 3.0f,
                                           (float)juce::jmax(1, createClipButton.getWidth() - 16), 2.0f, 1.0f);
                    g.setFont(juce::Font(10.0f, juce::Font::bold));
                    // Obsidian clip creation follows the MIDI clip action hierarchy.
                    g.setColour(juce::Colour(0xffeffcfd));
                    g.drawText("CREATE PATTERN CLIP", createClipButton, juce::Justification::centred);
                    if ((size_t)instrumentIndex < instrumentStepSequencers.size())
                    {
                        const auto activePattern = instrumentStepSequencers[(size_t)instrumentIndex].activePattern;
                        for (int bankIndex = 0; bankIndex < 8; ++bankIndex)
                        {
                            const auto patRect = wideRow(bankIndex, 8, panel.getBottom() - 30, 28);
                            ax = patRect.getX();
                            const bool selectedPattern = bankIndex == activePattern;
                            g.setColour(selectedPattern ? juce::Colour(0xff23535d) : juce::Colour(0xff25323e));
                            g.fillRoundedRectangle(patRect.toFloat(), 6.0f);
                            if (selectedPattern)
                            {
                                g.setColour(juce::Colour(0x4454d6dc));
                                g.fillRoundedRectangle((float)patRect.getX() + 3.0f, (float)patRect.getY() + 2.0f,
                                                       (float)juce::jmax(1, patRect.getWidth() - 6), 5.0f, 2.0f);
                            }
                            // Obsidian pattern banks match the MIDI P1-P8 focus hierarchy.
                            g.setColour(selectedPattern ? juce::Colour(0xff54d6dc) : juce::Colour(0xff48606d));
                            g.drawRoundedRectangle(patRect.toFloat(), 6.0f, selectedPattern ? 1.5f : 1.0f);
                            g.setColour(selectedPattern ? juce::Colour(0xffeffcfd) : juce::Colour(0xffb9ccd6));
                            g.setFont(juce::Font(11.0f, juce::Font::bold));
                            g.drawText("PAT " + juce::String(bankIndex + 1), patRect, juce::Justification::centred);
                            if (bankIndex == activePattern)
                            {
                                auto active = patRect;
                                g.setColour(juce::Colour(0xffb6f2f2));
                                g.fillRoundedRectangle((float)active.getX() + 9.0f, (float)active.getBottom() - 4.0f,
                                                       (float)juce::jmax(1, active.getWidth() - 18), 2.0f, 1.0f);
                            }
                            ax += 48;
                        }
                    }
                
    }
}
void MainComponent::drawMixer(juce::Graphics& g, juce::Rectangle<int> area)
{
    // Reserve the dock navigation column: mixer channels must never paint beneath tabs.
    area = area.withTrimmedLeft(juce::jmax(0, 220 - area.getX()));
    g.saveState();
    g.reduceClipRegion(area.withTrimmedBottom(18));
    g.setColour(LibertyUI::Colour::canvas);g.fillRect(area);

    const int audioTracks = getAudioTrackCount();
    const int instrumentTracks = getInstrumentTrackCount();
    const int channelCount = audioTracks + instrumentTracks;

    for (int channel = 0; channel < channelCount + 1; ++channel)
    {
        const bool master = channel == channelCount;
        const int logicalTrack = master ? -1 : getArrangeMixerLogicalTrack(channel);
        const bool isAudio = !master && logicalTrack < audioTracks;
        const bool isInstrument = !master && !isAudio;
        const int sourceIndex = isAudio ? logicalTrack
            : logicalTrack - audioTracks - getMidiTrackCount();

        auto c = juce::Rectangle<int>(220 + channel * 125 - mixerHorizontalOffset, area.getY() + 12, 116, area.getHeight() - 22);
        // Group dividers occupy the existing inter-strip gutter only.
        if (master)
        {
            g.setColour(master ? juce::Colour(0xff54d6dc).withAlpha(0.48f)
                               : juce::Colour(0xff427887).withAlpha(0.60f));
            const int separatorX = c.getX() - 5;
            g.drawVerticalLine(separatorX, (float)c.getY() + 9.0f, (float)c.getBottom() - 9.0f);
        }
        LibertyUI::fillPanel(g,c.toFloat(),master,7.f);
        if(isInstrument && !master)
        {
            LibertyUI::accentRule(g,juce::Rectangle<float>(
                (float)c.getX()+10.f,(float)c.getY()+3.f,
                (float)c.getWidth()-20.f,2.f),
                LibertyUI::Colour::accentPurple.withAlpha(0.65f));
        }
        // The mini mixer shares the arranger's single selectedTrack index.
        // Instrument lanes follow MIDI lanes in the arranger.
        const int dockLogicalTrack = logicalTrack;
        const bool dockSelected = !master && selectedTrack == dockLogicalTrack;
        if (dockSelected)
        {
            g.setColour(juce::Colour(0xff54d6dc).withAlpha(0.13f));
            g.fillRoundedRectangle(c.toFloat().reduced(2.0f), 4.0f);
            g.setColour(juce::Colour(0xff54d6dc));
            g.drawRoundedRectangle(c.toFloat().reduced(1.5f), 5.0f, 2.5f);
            g.fillRoundedRectangle((float)c.getX() + 2.0f, (float)c.getY() + 9.0f,
                                   3.0f, (float)c.getHeight() - 18.0f, 1.5f);
        }
        // Mirror the arranger colour on each audio/instrument mini-mixer strip.
        // Instrument tracks follow MIDI tracks in the arranger index.
        if (!master)
        {
            const int arrangeTrack = logicalTrack;
            const int colourId = getLibertyTrackColourId(arrangeTrack);

            if (colourId > 0 && colourId < 33)
            {
                const auto trackColour = juce::Colour(libertyTrackPalette[colourId]);
                g.setColour(trackColour.withAlpha(0.20f));
                g.fillRoundedRectangle(c.toFloat().reduced(2.0f), 4.0f);
                g.setColour(trackColour);
                g.fillRoundedRectangle((float)c.getX() + 3.0f, (float)c.getY() + 3.0f,
                                       (float)c.getWidth() - 6.0f, 4.0f, 2.0f);
                g.drawRoundedRectangle(c.toFloat(), 5.0f, 1.5f);
            }
        }
        // A restrained turquoise header accent distinguishes the master bus.
        if (master)
        {
            g.setColour(juce::Colour(0xff54d6dc));
            g.fillRoundedRectangle(juce::Rectangle<float>((float)c.getX() + 12.0f, (float)c.getY() + 3.0f,
                                                         (float)c.getWidth() - 24.0f, 2.0f), 1.0f);
        }

        const juce::String channelName = master ? "MASTER"
                                                : (isAudio ? "Audio " + juce::String(sourceIndex + 1)
                                                           : "Instrument " + juce::String(sourceIndex + 1));
        // Mixer strip titles follow the Obsidian channel hierarchy.
        g.setColour(master ? juce::Colour(0xfff0fafb)
                           : (isInstrument ? juce::Colour(0xffb8e8ec)
                                           : juce::Colour(0xffd1e0e9)));
        g.setFont(juce::Font(12.0f, juce::Font::bold));
        g.drawText(channelName, c.getX(), c.getY() + 8, c.getWidth(), 20, juce::Justification::centred);

        // Audio channels keep their existing live mute/solo/gain/pan controls.
        // Instrument strips are shown in the Arrange mini mixer now; their
        // dedicated audio controls can be wired when per-instrument mixer state
        // is introduced, without incorrectly controlling an audio track.
        if (isAudio)
        {
            const bool muted = audioEngine.isTrackMuted(sourceIndex);
            const bool solo = audioEngine.isTrackSolo(sourceIndex);
            auto mute = juce::Rectangle<int>(c.getX() + 8, c.getY() + 32, 44, 20);
            auto soloButton = juce::Rectangle<int>(c.getX() + 58, c.getY() + 32, 44, 20);
            g.setColour(muted ? juce::Colour(0xffb15358) : juce::Colour(0xff253540)); g.fillRoundedRectangle(mute.toFloat(), 4.0f);
            g.setColour(solo ? juce::Colour(0xffa18a3e) : juce::Colour(0xff253540)); g.fillRoundedRectangle(soloButton.toFloat(), 4.0f);
            g.setColour(muted ? juce::Colour(0xffd57c80) : juce::Colour(0xff49606d));
            g.drawRoundedRectangle(mute.toFloat(), 4.0f, 1.0f);
            g.setColour(solo ? juce::Colour(0xffcbb35e) : juce::Colour(0xff49606d));
            g.drawRoundedRectangle(soloButton.toFloat(), 4.0f, 1.0f);
            g.setFont(juce::Font(9.0f, juce::Font::bold));
            g.setColour(muted ? juce::Colour(0xfffdf4f4) : juce::Colour(0xffb9ceda));
            g.drawText("M", mute, juce::Justification::centred);
            g.setColour(solo ? juce::Colour(0xfffff7db) : juce::Colour(0xffb9ceda));
            g.drawText("S", soloButton, juce::Justification::centred);
        }
        else if (isInstrument)
        {
            auto mute = juce::Rectangle<int>(c.getX() + 8, c.getY() + 32, 44, 20);
            auto soloButton = juce::Rectangle<int>(c.getX() + 58, c.getY() + 32, 44, 20);
            const bool muted = audioEngine.isInstrumentTrackMuted(sourceIndex);
            const bool solo = audioEngine.isInstrumentTrackSolo(sourceIndex);
            g.setColour(muted ? juce::Colour(0xffb15358) : juce::Colour(0xff253540)); g.fillRoundedRectangle(mute.toFloat(), 4.0f);
            g.setColour(solo ? juce::Colour(0xffa18a3e) : juce::Colour(0xff253540)); g.fillRoundedRectangle(soloButton.toFloat(), 4.0f);
            g.setColour(muted ? juce::Colour(0xffd57c80) : juce::Colour(0xff49606d));
            g.drawRoundedRectangle(mute.toFloat(), 4.0f, 1.0f);
            g.setColour(solo ? juce::Colour(0xffcbb35e) : juce::Colour(0xff49606d));
            g.drawRoundedRectangle(soloButton.toFloat(), 4.0f, 1.0f);
            g.setFont(juce::Font(9.0f, juce::Font::bold));
            g.setColour(muted ? juce::Colour(0xfffdf4f4) : juce::Colour(0xffb9ceda));
            g.drawText("M", mute, juce::Justification::centred);
            g.setColour(solo ? juce::Colour(0xfffff7db) : juce::Colour(0xffb9ceda));
            g.drawText("S", soloButton, juce::Justification::centred);
        }

        const int faderTop = c.getY() + 58, faderBottom = c.getBottom() - 45;
        const auto fader = juce::Rectangle<float>(
            (float)c.getCentreX() - 7.0f, (float)faderTop, 14.0f,
            (float)juce::jmax(0, faderBottom - faderTop));
        const float gain = master ? audioEngine.getMasterGain()
            : (isAudio ? audioEngine.getTrackGain(sourceIndex)
                       : audioEngine.getInstrumentTrackGain(sourceIndex));
        if (fader.getHeight() > 0.0f)
        {
            // All mini-mixer channels (audio, instruments, master) display a
            // real signed dB gain scale; the 0 dB marker is unity gain.
            g.setColour(juce::Colour(0xff0c1720));
            g.fillRoundedRectangle(fader, 3.0f);
            const auto graduations = LibertyDockMixerDbScale::atPixels(faderTop, faderBottom);
            for (const auto& mark : graduations)
            {
                const bool unity = mark.db == 0.0f;
                g.setColour(unity ? juce::Colour(0xff65dbe1)
                                  : juce::Colour(master ? 0xffb9dce1 : 0xff92abb9)
                                        .withAlpha(mark.major ? 0.82f : 0.48f));
                g.drawHorizontalLine(mark.y, fader.getRight() + 3.0f,
                                     fader.getRight() + (mark.major ? 9.0f : 6.0f));
                if (mark.showLabel)
                {
                    // 37px of dedicated space to the right of each fader:
                    // outside the thumb, strip title, M/S and numeric readout.
                    g.setFont(juce::Font(9.0f));
                    g.drawFittedText(mark.label,
                        c.getX() + 76, mark.y - 6, c.getWidth() - 79, 12,
                        juce::Justification::centredLeft, 1, 0.8f);
                }
            }
            const float normalized = LibertyDockMixerDbScale::gainToPosition(gain);
            const float knobY = fader.getBottom() - normalized * fader.getHeight();
            const auto cap=juce::Rectangle<float>(fader.getX()-2.f,knobY-6.f,
                fader.getWidth()+4.f,12.f);
            g.setGradientFill(juce::ColourGradient(
                juce::Colour(0xffe7f0f7),cap.getX(),cap.getY(),
                juce::Colour(0xff8398aa),cap.getX(),cap.getBottom(),false));
            g.fillRoundedRectangle(cap,3.f);
            g.setColour(master?LibertyUI::Colour::accentLight:
                              LibertyUI::Colour::textMuted);
            g.drawRoundedRectangle(cap.reduced(0.4f),3.f,0.8f);
            g.setColour(LibertyUI::Colour::canvasDeep);
            g.drawHorizontalLine(juce::roundToInt(knobY),
                                 fader.getX()+1.f,fader.getRight()-1.f);
        }

        const auto db = 20.0f * std::log10(juce::jmax(0.000001f, gain));
        // Obsidian mixer readouts: prioritize gain, keep pan as secondary metadata.
        g.setFont(juce::Font(10.0f));
        g.setColour(master ? juce::Colour(0xffd9f3f5) : juce::Colour(0xffc2d8e2));
        g.drawText(db < -59.9f ? "-inf dB" : juce::String(db, 1) + " dB", c.getX(), c.getBottom() - 38, c.getWidth(), 16, juce::Justification::centred);
        g.setColour(master ? juce::Colour(0xff91bbc3) : juce::Colour(0xff829eae));
        g.drawText(master ? "MASTER" : (isAudio ? "PAN " + juce::String(audioEngine.getTrackPan(sourceIndex), 2) : "PAN " + juce::String(audioEngine.getInstrumentTrackPan(sourceIndex), 2)),
                   c.getX(), c.getBottom() - 22, c.getWidth(), 16, juce::Justification::centred);
    }
    g.restoreState();
}

void MainComponent::resized() { resizeLibertyMixConsole(this); resizeLibertyDynamicTrackController(this); ensureLibertyPageModeCoordinator(this); resizeLibertyGridSnapController(this); resizeLibertyBrowserResizeController(this); resizeLibertyMultiMidiClipController(this); dockResizeHandle.setBounds(0, getMixerTop() - 7, getWidth(), 14); dockResizeHandle.setVisible(!dockCollapsed); dockVisibilityButton.setBounds(juce::jmax(0, getWidth()-43), dockCollapsed ? getMixerTop()+3 : getMixerTop()+8, 30, 26); dockVisibilityButton.toFront(false); dockMixerInputLayer.setBounds(0, getMixerTop(), getWidth(), juce::jmax(0, getHeight() - getMixerTop())); dockMixerInputLayer.setVisible(dockMixerMode && !isLibertyMixConsoleVisible(this) && !isLibertyPerformVisible(this)); dockMixerInputLayer.toFront(false); if (!dockCollapsed) dockResizeHandle.toFront(false); dockVisibilityButton.toFront(false);
    dockNavigationHitLayer.setBounds(0, getMixerTop(), 220, juce::jmax(0, getHeight() - getMixerTop()));
    dockNavigationHitLayer.setVisible(!dockCollapsed && !isLibertyMixConsoleVisible(this) && !isLibertyPerformVisible(this));
    if (dockNavigationHitLayer.isVisible()) dockNavigationHitLayer.toFront(false);
    dockVisibilityButton.toFront(false); updateMixerHorizontalScrollBar(); repaint(); }

void MainComponent::timerCallback()
{
    if(isLibertyFloatingDrumSamplerVisible())
    {
        const int lane=getSelectedPianoInstrumentLane();
        if(lane>=0&&lane<getInstrumentTrackCount()&&audioEngine.hasNativeDrumSamplerForTrack(lane)&&
           !isFolderTrackLocked(selectedTrack)&&floatingDrumSamplerSourceTrack!=selectedTrack)
            showFloatingDrumSamplerWindow(audioEngine,*this,lane);
        else if(floatingDrumSamplerSourceTrack>=0&&isFolderTrackLocked(floatingDrumSamplerSourceTrack))
            closeFloatingDrumSamplerWindow();
    }
    if (polyPreviewLogicalTrack >= 0 && !audioEngine.isStepPreviewPlaying())
        stopPolyGridPreview();
    // Repaint the selected preview cursor while the independent sample clock
    // advances; never modify ARRANGE's playback position.
    if (audioEngine.isStepPreviewPlaying() && dockStepSequencerMode &&
        !dockCollapsed && !dockMixerMode)
        repaint(polyGridDockArea());
    // A 30 Hz series of toFront() calls previously competed with the floating
    // duration palette, causing the dock layers to repeatedly cover it.
    // Preserve the dock's current z-order while that short-lived palette is open.
    bool durationPaletteOpen = false;
    for (int i = 0; i < getNumChildComponents(); ++i)
        if (auto* child = getChildComponent(i))
            if (child->getName() == "LibertyDurationPaletteOverlay" && child->isVisible())
            {
                durationPaletteOpen = true;
                break;
            }

    // Attach the real REC controller directly from the live MainComponent.
    // Do not depend on desktop window discovery or an extra drawn placeholder.
    resizeLibertyDynamicTrackController(this);
    ensureLibertyPageModeCoordinator(this);
    ensureLibertyAudioRecordingController(this);
    ensureLibertyTrackHeaderMixControls(this);
    ensureLibertyBrowserController(this);
    if (!durationPaletteOpen) dockResizeHandle.toFront(false);
    updateMixerHorizontalScrollBar();
    // Keep mixer hit-testing above overlays that repaint or reorder themselves.
    dockMixerInputLayer.setBounds(0, getMixerTop(), getWidth(), juce::jmax(0, getHeight() - getMixerTop()));
    dockMixerInputLayer.setVisible(dockMixerMode
        && !isLibertyMixConsoleVisible(this) && !isLibertyPerformVisible(this));
    if (!durationPaletteOpen && (dockMixerInputLayer.isVisible())) dockMixerInputLayer.toFront(false);
    if (!durationPaletteOpen) dockResizeHandle.toFront(false);
    if (!durationPaletteOpen && (mixerHorizontalScrollBar.isVisible())) mixerHorizontalScrollBar.toFront(false);
    // Keep the clickable dock navigation surface above refreshed overlays.
    dockNavigationHitLayer.setBounds(0, getMixerTop(), 220, juce::jmax(0, getHeight() - getMixerTop()));
    dockNavigationHitLayer.setVisible(!dockCollapsed && !isLibertyMixConsoleVisible(this) && !isLibertyPerformVisible(this));
    if (!durationPaletteOpen && (dockNavigationHitLayer.isVisible())) dockNavigationHitLayer.toFront(false);
    dockVisibilityButton.setVisible(!isLibertyMixConsoleVisible(this) && !isLibertyPerformVisible(this));
    if (!durationPaletteOpen && (dockVisibilityButton.isVisible())) dockVisibilityButton.toFront(false);
    const int dockY = getMixerTop();
    const int firstInstrument = getAudioTrackCount() + getMidiTrackCount();
    const bool editableTrack = selectedTrack >= getAudioTrackCount()
        && selectedTrack < firstInstrument + getInstrumentTrackCount();
    layoutLibertyPianoRollDock(*this,
        juce::Rectangle<int>(310, dockY + 36, juce::jmax(0, getWidth() - 310),
                             juce::jmax(0, getHeight() - dockY - 36)),
        !dockCollapsed && !dockMixerMode && !dockStepSequencerMode && editableTrack
            && !isLibertyMixConsoleVisible(this) && !isLibertyPerformVisible(this));
    stepSequencerDockButton.setBounds(8, dockY + 76, 148, 28);
    stepSequencerDockButton.setColour(juce::TextButton::buttonColourId,
        dockStepSequencerMode && !(isLibertyFloatingDrumSamplerVisible())
            ? juce::Colour(0xff23535d) : juce::Colour(0xff202c37));
    stepSequencerDockButton.setVisible(false); // The dock paints and handles its own STEP SEQ tab.
    if (!durationPaletteOpen && (stepSequencerDockButton.isVisible())) stepSequencerDockButton.toFront(false);
    // Keep audio render states allocated for instrument lanes even without MIDI clips.
    // Otherwise plugin GUI keyboards have no audio processing path at all.
    audioEngine.ensureInstrumentPlaybackTracks(getInstrumentTrackCount());
    // The dock loop is independent of the arrangement loop settings.
    const bool dockLoopValid = audioDockLoopEnabled && !dockCollapsed && !dockMixerMode
        && !dockStepSequencerMode && selectedTrack >= 0
        && selectedTrack < getAudioTrackCount() && audioEngine.hasAudioFile(selectedTrack)
        && audioDockLoopEndFraction > audioDockLoopStartFraction;
    // Clip boundary markers define a non-destructive playback window.
    // Loop selection has priority when explicitly enabled.
    const bool clipBoundsValid = !dockLoopValid && !dockCollapsed && !dockMixerMode
        && !dockStepSequencerMode && selectedTrack >= 0
        && selectedTrack < getAudioTrackCount() && audioEngine.hasAudioFile(selectedTrack);
    if (clipBoundsValid)
        restoreAudioDockClipBounds(selectedTrack);
    const double clipStartTime = clipBoundsValid ? audioEngine.getTrackStartSeconds(selectedTrack) : 0.0;
    const double clipDuration = clipBoundsValid ? audioEngine.getAudioFileLengthSeconds(selectedTrack) : 0.0;
    const double clipBoundaryStart = clipStartTime + audioClipStartFraction * clipDuration;
    const double clipBoundaryEnd = clipStartTime + audioClipEndFraction * clipDuration;
    const double dockClipStart = dockLoopValid ? audioEngine.getTrackStartSeconds(selectedTrack) : 0.0;
    const double dockDuration = dockLoopValid ? audioEngine.getAudioFileLengthSeconds(selectedTrack) : 0.0;
    const double dockLoopStart = dockClipStart + audioDockLoopStartFraction * dockDuration;
    const double dockLoopEnd = dockClipStart + audioDockLoopEndFraction * dockDuration;
    audioEngine.setLoopTransportEndSeconds(dockLoopValid ? dockLoopEnd
        : loopEnabled && loopEndSeconds > loopStartSeconds ? loopEndSeconds : 0.0);
    double transportTime = audioEngine.getCurrentTimeSeconds();
    if (punchWaitingForIn && audioEngine.isPlaying()
        && transportTime >= punchInSeconds)
    {
        punchWaitingForIn = false;
        triggerLibertyPunchRecording(this);
    }
    if (punchRecordingRequested && !audioEngine.isPlaying())
        punchRecordingRequested = false;
    if (audioEngine.isPlaying())
    {
        if (punchRecordingRequested && punchOutEnabled && transportTime >= punchOutSeconds)
        {
            triggerLibertyPunchRecording(this);
            punchRecordingRequested = false;
            // Existing REC controller stops transport; continue playback outside the punch region.
            audioEngine.setCurrentTimeSeconds(punchOutSeconds);
            audioEngine.setPlaying(true);
            transportTime = punchOutSeconds;
        }
        if (clipBoundsValid && clipDuration > 0.0
            && audioClipEndFraction > audioClipStartFraction
            && (audioClipStartFraction > 0.0 || audioClipEndFraction < 1.0)
            && transportTime >= clipStartTime && transportTime < clipBoundaryStart)
        {
            audioEngine.setCurrentTimeSeconds(clipBoundaryStart);
            transportTime = clipBoundaryStart;
        }
        if (clipBoundsValid && clipDuration > 0.0
            && audioClipEndFraction < 1.0 && transportTime >= clipBoundaryEnd
            && transportTime < clipStartTime + clipDuration)
        {
            audioEngine.setPlaying(false);
            audioEngine.setCurrentTimeSeconds(clipBoundaryEnd);
            transportTime = clipBoundaryEnd;
        }
        if (dockLoopValid && transportTime >= dockLoopEnd)
        {
            audioEngine.setCurrentTimeSeconds(dockLoopStart);
            transportTime = dockLoopStart;
        }
        else if (!dockLoopValid && loopEnabled && loopEndSeconds > loopStartSeconds
            && transportTime >= loopEndSeconds)
        {
            audioEngine.setCurrentTimeSeconds(loopStartSeconds);
            transportTime = loopStartSeconds;
        }
    }
    const auto newPlayhead = transportTime;
    const bool newPlaying = audioEngine.isPlaying();
    const bool changed = newPlaying != isPlaying || (newPlaying && std::abs(newPlayhead - playheadSeconds) > 0.0001);
    playheadSeconds = newPlayhead;
    isPlaying = newPlaying;
    if(changed)
    {
        // The position/PLAY readouts live above transportHeight, not inside
        // the arrangement. Refresh just their existing rectangles.
        repaint(339,38,56,28);
        repaint(740,34,90,36);
        repaint(0,transportHeight,getWidth(),juce::jmax(0,getHeight()-transportHeight));
    }
}

void showLibertyAIMusicPanel(MainComponent&);
void showLibertyAIComposer2(MainComponent&);
void showLibertyAIArranger(MainComponent&);
void showLibertyAISongBrain(MainComponent&);

void MainComponent::showTrackFolderMenu(const juce::String& id,juce::Point<int> screenPoint)
{
    const auto* f=trackFolders.find(id);if(!f)return;
    juce::PopupMenu menu,icons,parents;
    menu.addItem(1,f->collapsed?juce::String::fromUTF8("Déplier"):juce::String("Replier"));
    menu.addItem(2,"Renommer...",!f->locked);
    menu.addItem(3,"Couleur...",!f->locked);
    const juce::StringArray labels{"Dossier","Cercle","Module","Losange"};
    for(int i=0;i<labels.size();++i)icons.addItem(20+i,labels[i],!f->locked,f->icon==i);
    menu.addSubMenu(juce::String::fromUTF8("Icône"),icons,!f->locked);
    menu.addItem(4,"Verrouiller l'organisation",true,f->locked);
    menu.addItem(5,"Monter le dossier",!f->locked);menu.addItem(6,"Descendre le dossier",!f->locked);
    parents.addItem(7,"Racine",!f->locked,f->parent.isEmpty());
    std::vector<juce::String> ids;
    for(const auto& candidate:trackFolders.all())
        if(candidate.id!=id&&!trackFolders.isDescendant(candidate.id,id))
        {ids.push_back(candidate.id);parents.addItem(100+(int)ids.size()-1,candidate.name,!candidate.locked,candidate.id==f->parent);}
    menu.addSubMenu("Placer dans un dossier",parents,!f->locked);
    menu.addItem(8,"Dissocier (conserver les pistes)",!f->locked);
    menu.addItem(9,juce::String::fromUTF8("Sélectionner les pistes du dossier"));
    menu.addItem(12,juce::String::fromUTF8("Sélectionner les clips du dossier"));
    menu.addItem(13,"Dupliquer le dossier vide",!trackFolders.isLocked(id)&&trackFolders.membersRecursive(id).empty());
    menu.addItem(14,juce::String::fromUTF8("Exporter un projet avec ce dossier dupliqué..."),!trackFolders.isLocked(id)&&!trackFolders.membersRecursive(id).empty());
    menu.addItem(19,juce::String::fromUTF8("Dupliquer le dossier dans le projet"),canDuplicateMidiFolderNative(id));
    menu.addItem(15,juce::String::fromUTF8("Dupliquer dans le projet (rechargement contrôlé)..."),!trackFolders.isLocked(id)&&!trackFolders.membersRecursive(id).empty()&&canStartFolderLiveReload());
    menu.addItem(16,"Annuler la duplication du projet",canRestoreTrackFolderDuplication(false));
    menu.addItem(17,juce::String::fromUTF8("Rétablir la duplication du projet"),canRestoreTrackFolderDuplication(true));
    menu.addSeparator();menu.addItem(10,"Annuler une action dossier",trackFolders.canUndo());
    menu.addItem(11,juce::String::fromUTF8("Rétablir une action dossier"),trackFolders.canRedo());
    juce::Component::SafePointer<MainComponent> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screenPoint.x,screenPoint.y,1,1}),
        [safe,id,ids,screenPoint](int result)
    {
        if(!safe||result==0)return;
        auto& model=safe->trackFolders;const auto* folder=model.find(id);if(!folder)return;
        if(result==1)model.setCollapsed(id,!folder->collapsed);
        else if(result==4)model.setLocked(id,!folder->locked);
        else if(result==5||result==6)model.moveSibling(id,result==5?-1:1);
        else if(result==7)model.setParent(id,{});
        else if(result==8)model.erase(id);
        else if(result==9)safe->selectTrackFolder(id);
        else if(result==10)model.undo();
        else if(result==11)model.redo();
        else if(result==12){safe->selectTrackFolder(id);selectLibertyFolderClips(*safe,id);}
        else if(result==13){const auto copy=model.duplicateEmpty(id);if(copy.isNotEmpty())safe->selectTrackFolder(copy);}
        else if(result==14)safe->exportDuplicatedTrackFolder(id);
        else if(result==15){safe->duplicateTrackFolderLive(id);return;}
        else if(result==18){safe->duplicateTrackFolderNative(id);return;}
        else if(result==19){safe->duplicateMidiFolderNative(id);return;}
        else if(result==16||result==17){safe->restoreTrackFolderDuplication(result==17);return;}
        else if(result>=20&&result<24)model.setIcon(id,result-20);
        else if(result>=100&&result-100<(int)ids.size())model.setParent(id,ids[(size_t)(result-100)]);
        else if(result==3)
            showLibertyMixerColourPalette(screenPoint,folder->colour,[safe,id](int colour)
            {if(safe){safe->trackFolders.setColour(id,colour);safe->refreshTrackFolderLayout();}});
        else if(result==2)
        {
            auto* dialog=new juce::AlertWindow("Renommer le dossier","Nom :",juce::AlertWindow::NoIcon);
            dialog->addTextEditor("name",folder->name,"Nom");
            dialog->addButton("Annuler",0);dialog->addButton("OK",1);
            dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,id,dialog](int accepted)
            {if(safe&&accepted==1){safe->trackFolders.rename(id,dialog->getTextEditorContents("name"));safe->refreshTrackFolderLayout();}}),true);
        }
        safe->refreshTrackFolderLayout();
    });
}

void MainComponent::performMainMenuAction(int commandId)
{
    switch (commandId)
    {
        case 1001: newProject(); break;
        case 1002: openProject(); break;
        case 1003: saveProject(); break;
        case 1004: saveProjectAs(); break;
        case 3003:
        {
            using namespace LibertyTrackFolders;
            const auto key=fromLogical(selectedTrack,getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());
            const bool hasTrack=key.valid(getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());
            const auto current=trackFolders.folderFor(key);
            juce::PopupMenu menu, assign;
            menu.addItem(1,juce::String::fromUTF8("Créer un dossier..."));
            menu.addItem(2,juce::String::fromUTF8("Renommer le dossier de la piste..."),current.isNotEmpty());
            menu.addItem(3,"Retirer la piste du dossier",current.isNotEmpty());
            menu.addItem(4,"Dissocier le dossier de la piste",current.isNotEmpty());
            std::vector<juce::String> ids;
            for(const auto& f:trackFolders.all())
            {
                ids.push_back(f.id);
                assign.addItem(100+static_cast<int>(ids.size())-1,
                    f.name+" ("+juce::String(static_cast<int>(f.members.size()))+")",
                    hasTrack&&!f.locked,f.id==current);
            }
            menu.addSubMenu("Affecter la piste au dossier",assign,hasTrack&&!ids.empty());
            juce::Component::SafePointer<MainComponent> safe(this);
            menu.showMenuAsync(juce::PopupMenu::Options(),[safe,key,hasTrack,current,ids](int result)
            {
                if(!safe || result==0)return;
                auto& model=safe->trackFolders;
                if(result>=100 && result-100<static_cast<int>(ids.size()))
                    model.assign(ids[static_cast<size_t>(result-100)],key,safe->getAudioTrackCount(),safe->getMidiTrackCount(),safe->getInstrumentTrackCount());
                else if(result==3)model.detach(key);
                else if(result==4)model.erase(current);
                else if(result==1 || result==2)
                {
                    const auto* folder=model.find(current);
                    if(result==2 && !folder)return;
                    auto* dialog=new juce::AlertWindow(result==1?juce::String::fromUTF8("Créer un dossier"):juce::String("Renommer le dossier"),
                        result==1&&hasTrack?juce::String::fromUTF8("La piste sélectionnée sera ajoutée au dossier."):juce::String("Nom du dossier :"),juce::AlertWindow::NoIcon);
                    dialog->addTextEditor("name",result==2?folder->name:juce::String("Dossier"),"Nom");
                    dialog->addButton("Annuler",0);dialog->addButton("OK",1);
                    dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,key,hasTrack,current,result,dialog](int accepted)
                    {
                        if(!safe||accepted!=1)return;
                        const auto name=dialog->getTextEditorContents("name");
                        if(result==2)safe->trackFolders.rename(current,name);
                        else
                        {
                            auto id=safe->trackFolders.create(name);
                            if(id.isNotEmpty()&&hasTrack)safe->trackFolders.assign(id,key,safe->getAudioTrackCount(),safe->getMidiTrackCount(),safe->getInstrumentTrackCount());
                        }
                        safe->refreshTrackFolderLayout();
                    }),true);
                }
                safe->refreshTrackFolderLayout();
            });
            break;
        }
        case 4001:
            isPlaying = !audioEngine.isPlaying();
            audioEngine.setPlaying(isPlaying);
            repaint();
            break;
        case 4002:
            isPlaying = false;
            audioEngine.setPlaying(false);
            repaint();
            break;
        case 6501: showLibertyAIMusicPanel(*this); break;
        case 6502: showLibertyAIMusicPanel(*this); showLibertyAIComposer2(*this); break;
        case 6503: showLibertyAIMusicPanel(*this); showLibertyAIArranger(*this); break;
        case 6504: showLibertyAISongBrain(*this); break;
        case 7001: openAudioSettings(); break;
        case 8001:
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::InfoIcon,
                "Liberty",
                "Liberty DAW - BSM Studio Music");
            break;
        default: break;
    }
}

void MainComponent::openAudioSettings()
{
    if (audioSettingsWindow == nullptr) audioSettingsWindow = std::make_unique<AudioSettingsWindow>(audioEngine);
    audioSettingsWindow->setVisible(true);
    audioSettingsWindow->toFront(true);
}

void MainComponent::rebuildWaveformCache(int trackIndex)
{
    if (trackIndex < 0 || trackIndex >= audioEngine.getAudioTrackCount()) return;
    waveformMin[(size_t)trackIndex].clear(); waveformMax[(size_t)trackIndex].clear();
    const auto bufferSnapshot = audioEngine.getAudioBufferSnapshot(trackIndex);
    const auto* buffer = bufferSnapshot.get();
    if (buffer == nullptr || buffer->getNumSamples() <= 0 || buffer->getNumChannels() <= 0) return;
    // Dense peak envelope for a professional, pixel-accurate dock display.
    // Keep the existing arranger cache shared with the dock.
    constexpr int points = 16384;
    auto& minCache = waveformMin[(size_t)trackIndex]; auto& maxCache = waveformMax[(size_t)trackIndex];
    minCache.resize(points, 0.0f); maxCache.resize(points, 0.0f);
    const auto totalSamples = buffer->getNumSamples(); const auto channels = buffer->getNumChannels();
    for (int point = 0; point < points; ++point)
    {
        const auto start = static_cast<int>((static_cast<std::int64_t>(point) * totalSamples) / points);
        const auto end = static_cast<int>((static_cast<std::int64_t>(point + 1) * totalSamples) / points);
        const auto safeEnd = juce::jmax(start + 1, end); float minValue = 0.0f; float maxValue = 0.0f;
        for (int sample = start; sample < safeEnd && sample < totalSamples; ++sample) for (int channel = 0; channel < channels; ++channel)
        { const auto value = buffer->getSample(channel, sample); minValue = std::min(minValue, value); maxValue = std::max(maxValue, value); }
        minCache[(size_t)point] = juce::jlimit(-1.0f, 1.0f, minValue); maxCache[(size_t)point] = juce::jlimit(-1.0f, 1.0f, maxValue);
    }
}

bool MainComponent::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& path : files)
        if (isSupportedAudioFile(path))
            return true;
    return false;
}

void MainComponent::filesDropped(const juce::StringArray& files, int x, int y)
{
    const int trackToLoad = getAudioTrackAtPosition({ x, y });
    if (trackToLoad < 0)
        return;

    juce::File file;
    for (const auto& path : files)
    {
        if (isSupportedAudioFile(path))
        {
            file = juce::File(path);
            break;
        }
    }

    if (!file.existsAsFile())
        return;

    juce::String error;
    if (!audioEngine.loadAudioFileIntoTrack(trackToLoad, file, error))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                               "Liberty - Audio Import",
                                               error,
                                               "OK");
        return;
    }

    constexpr int headerW = trackHeaderWidth;
    const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
    const double dropStartSeconds = x >= headerW ? juce::jmax(0.0, (x - headerW) / pixelsPerSecond) : 0.0;

    trackSourceFiles[(size_t)trackToLoad] = file;
    pendingAudioFileNames[(size_t)trackToLoad].clear();
    pendingAudioLengths[(size_t)trackToLoad] = 0.0;
    pendingAudioStartSeconds[(size_t)trackToLoad] = 0.0;
    pendingAudioWarpStates[(size_t)trackToLoad] = {};
    audioEngine.setTrackStartSeconds(trackToLoad, dropStartSeconds);
    audioEngine.setPlaying(false);
    selectedTrack = trackToLoad;
    isPlaying = false;
    rebuildWaveformCache(trackToLoad);
    repaint();
}

int MainComponent::getAudioTrackAtPosition(juce::Point<int> position) const
{
    const int logicalRow = getArrangeTrackAtY(position.y);
    return logicalRow >= 0 && logicalRow < audioEngine.getAudioTrackCount() ? logicalRow : -1;
}

bool MainComponent::isPointInsideAudioClip(int trackIndex, juce::Point<int> position) const
{
    if (trackIndex < 0 || trackIndex >= audioEngine.getAudioTrackCount()
        || !audioEngine.hasAudioFile(trackIndex)) return false;
    const int rowY = getArrangeTrackTop(trackIndex);
    const int rowH = getArrangeTrackHeight(trackIndex);
    const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
    const int x = trackHeaderWidth + static_cast<int>(std::round(audioEngine.getTrackStartSeconds(trackIndex) * pixelsPerSecond));
    const int width = juce::jmax(1, static_cast<int>(std::round(audioEngine.getAudioFileLengthSeconds(trackIndex) * pixelsPerSecond)));
    return juce::Rectangle<int>(x, rowY + 4, width, juce::jmax(1,rowH - 8)).contains(position);
}

bool MainComponent::resetDockMixerFaderOnDoubleClick(const juce::MouseEvent& event)
{
    if (dockCollapsed || !dockMixerMode || isLibertyMixConsoleVisible(this)
        || event.mods.isPopupMenu()) return false;

    const auto click = event.getEventRelativeTo(this).getPosition();
    const int mixerTop = getMixerTop();
    if (click.y < mixerTop || click.y >= getHeight()) return false;

    const int audioTracks = getAudioTrackCount();
    const int channelCount = audioTracks + getInstrumentTrackCount();
    for (int channel = 0; channel <= channelCount; ++channel)
    {
        const auto c = juce::Rectangle<int>(
            220 + channel * 125 - mixerHorizontalOffset, mixerTop + 12,
            116, juce::jmax(1, getHeight() - mixerTop - 22));
        if (!c.contains(click)) continue;

        const int faderTop = c.getY() + 58;
        const int faderBottom = c.getBottom() - 45;
        // Reset only the actual fader rail, thumb and its dB scale.
        // Never reset mute, solo, track selection or pan by accident.
        if (faderBottom <= faderTop || click.y < faderTop
            || click.y > faderBottom || click.x < c.getCentreX() - 13
            || click.x > c.getRight() - 4) return false;

        if (channel == channelCount)
            audioEngine.setMasterGain(1.0f); // 0 dB, unity gain
        else
        {
            const int logical = getArrangeMixerLogicalTrack(channel);
            if (logical < 0) return false;
            if (logical < audioTracks)
                audioEngine.setTrackGain(logical, 1.0f);
            else
                audioEngine.setInstrumentTrackGain(
                    logical - audioTracks - getMidiTrackCount(), 1.0f);
        }
        repaint();
        return true;
    }
    return false;
}

bool MainComponent::handleMixerMouse(const juce::MouseEvent& event)
{
    const int mixerTop = getMixerTop();
    if (event.position.y < mixerTop || event.position.y >= getHeight()) return false;
    const int audioTracks = getAudioTrackCount();
    const int instrumentTracks = getInstrumentTrackCount();
    const int channelCount = audioTracks + instrumentTracks;

    for (int channel = 0; channel < channelCount + 1; ++channel)
    {
        auto c = juce::Rectangle<int>(220 + channel * 125 - mixerHorizontalOffset, mixerTop + 12, 116, juce::jmax(1, getHeight() - mixerTop - 22));
        if (!c.contains(event.getPosition())) continue;

        const bool master = channel == channelCount;
        const int logical = master ? -1 : getArrangeMixerLogicalTrack(channel);
        const bool isAudio = !master && logical < audioTracks;
        const int sourceIndex = isAudio ? logical : logical - audioTracks - getMidiTrackCount();
        if (!master)
        {
            if (selectedTrack != logical) { dockStepSequencerMode = false; dockMixerMode = true; }
            selectedTrack = logical;
            repaint(); // Selection focus must update even on a plain strip click.
        }

        if (!master)
        {
            auto mute = juce::Rectangle<int>(c.getX() + 8, c.getY() + 32, 44, 20);
            auto solo = juce::Rectangle<int>(c.getX() + 58, c.getY() + 32, 44, 20);
            if (mute.contains(event.getPosition())) { if (isAudio) audioEngine.setTrackMuted(sourceIndex,!audioEngine.isTrackMuted(sourceIndex)); else audioEngine.setInstrumentTrackMuted(sourceIndex,!audioEngine.isInstrumentTrackMuted(sourceIndex)); repaint(); return true; }
            if (solo.contains(event.getPosition())) { if (isAudio) audioEngine.setTrackSolo(sourceIndex,!audioEngine.isTrackSolo(sourceIndex)); else audioEngine.setInstrumentTrackSolo(sourceIndex,!audioEngine.isInstrumentTrackSolo(sourceIndex)); repaint(); return true; }
        }

        const int faderTop = c.getY() + 58, faderBottom = c.getBottom() - 45;
        if (faderBottom > faderTop &&
            event.position.y >= faderTop && event.position.y <= faderBottom)
        {
            const float n = juce::jlimit(0.0f, 1.0f,
                (float)(faderBottom - event.position.y) /
                (float)(faderBottom - faderTop));
            // The click and the visible ticks use the same logarithmic dB law.
            const float gain = LibertyDockMixerDbScale::positionToGain(n);
            if (master) audioEngine.setMasterGain(gain); else if (isAudio) audioEngine.setTrackGain(sourceIndex, gain); else audioEngine.setInstrumentTrackGain(sourceIndex, gain);
            repaint();
            return true;
        }

        if (!master && event.position.y >= c.getBottom() - 28)
        {
            const float pan = juce::jlimit(-1.0f, 1.0f, ((float)event.position.x - (float)c.getCentreX()) / 45.0f);
            if (isAudio) audioEngine.setTrackPan(sourceIndex, pan); else audioEngine.setInstrumentTrackPan(sourceIndex, pan);
            repaint();
            return true;
        }

        // Consume clicks within any mixer strip so they never trigger editor shortcuts.
        return true;
    }
    return false;
}

void MainComponent::mouseMove(const juce::MouseEvent& event)
{
    const auto p = event.getEventRelativeTo(this).getPosition();
    if (!dockCollapsed && !dockMixerMode && !dockStepSequencerMode
        && selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
        && audioEngine.hasAudioFile(selectedTrack))
    {
        const auto wave = getAudioDockWaveBounds();
        if (wave.contains(p))
        {
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            const auto revision = audioEngine.getAudioContentRevision(selectedTrack);
            const auto it = audioDockClipBoundsByContent.find({selectedTrack, revision});
            const bool live = audioClipBoundaryTrack == selectedTrack
                && audioClipBoundaryRevision == revision;
            const double start = live ? audioClipStartFraction
                : (it != audioDockClipBoundsByContent.end() ? it->second.start : 0.0);
            const double end = live ? audioClipEndFraction
                : (it != audioDockClipBoundsByContent.end() ? it->second.end : 1.0);
            const int startX = wave.getX() + (int) std::lround(
                (start - offset) / visible * wave.getWidth());
            const int endX = wave.getX() + (int) std::lround(
                (end - offset) / visible * wave.getWidth());
            if (std::abs(p.x - startX) <= 7 || std::abs(p.x - endX) <= 7)
            {
                setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
        }
    }
    if (!dockCollapsed && !dockMixerMode && !dockStepSequencerMode
        && audioSelectionActive && audioSelectionTrack == selectedTrack
        && selectedTrack >= 0 && selectedTrack < getAudioTrackCount())
    {
        const auto wave = getAudioDockWaveBounds();
        if (wave.contains(p))
        {
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            const double left = juce::jmin(audioSelectionStart, audioSelectionEnd);
            const double right = juce::jmax(audioSelectionStart, audioSelectionEnd);
            const int leftX = wave.getX() + (int) std::lround((left - offset) / visible * wave.getWidth());
            const int rightX = wave.getX() + (int) std::lround((right - offset) / visible * wave.getWidth());
            if (std::abs(p.x - leftX) <= 7 || std::abs(p.x - rightX) <= 7)
            {
                setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
        }
    }
    if (draggingDockHeight || std::abs(p.y - getMixerTop()) <= 9)
    {
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        return;
    }
    bool overPatternClip = false;
    if (p.x >= trackHeaderWidth && p.y >= getArrangeTop() && p.y < getMixerTop())
    {
        const int row = getArrangeTrackAtY(p.y);
        const int instrumentIndex = row - getAudioTrackCount() - getMidiTrackCount();
        if (instrumentIndex >= 0 && instrumentIndex < (int) instrumentStepSequencers.size())
        {
            const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
            for (const auto& clip : instrumentStepSequencers[(size_t) instrumentIndex].timelineClips)
            {
                const int left = trackHeaderWidth + (int) std::round(clip.startSeconds * pixelsPerSecond);
                const int width = juce::jmax(1, (int) std::round(clip.lengthSeconds * pixelsPerSecond));
                if (clip.lengthSeconds > 0.0 && p.x >= left && p.x < left + width)
                {
                    overPatternClip = true;
                    break;
                }
            }
        }
    }
    setMouseCursor(overPatternClip ? juce::MouseCursor::DraggingHandCursor
                                   : juce::MouseCursor::NormalCursor);
}

void MainComponent::mouseExit(const juce::MouseEvent&)
{
    setMouseCursor(juce::MouseCursor::NormalCursor);
}

juce::Rectangle<int> MainComponent::getAudioDockWaveBounds() const
{
    const auto editor = juce::Rectangle<int>(310, getMixerTop() + 36,
        juce::jmax(0, getWidth() - 310),
        juce::jmax(0, getHeight() - getMixerTop() - 36));
    const auto inner = editor.reduced(14, 12);
    const int rulerTop = inner.getWidth() < 600 ? 94 : 70;
    return inner.withTrimmedTop(rulerTop + 28).reduced(0, 8);
}

double MainComponent::snapAudioDockWarpTime(double seconds, int track) const
{
    if (!audioDockSnapEnabled || !std::isfinite(seconds)) return seconds;
    const double beat = 60.0 / juce::jmax(1.0, tempoBpm)
        * (4.0 / (double)juce::jmax(1, timeSignatureDenominator));
    const double step = audioDockSnapDivision < 0
        ? beat * (double)juce::jmax(1, timeSignatureNumerator) * (double)(-audioDockSnapDivision)
        : beat / (double)juce::jmax(1, audioDockSnapDivision);
    const double start = audioEngine.getTrackStartSeconds(track);
    return juce::jlimit(0.0, juce::jmax(0.0, audioEngine.getAudioFileLengthSeconds(track)),
        std::round((start + seconds) / step) * step - start);
}

void MainComponent::showAudioDockTimeFormatDialog()
{
    class FormatDialog final : public juce::Component
    {
    public:
        explicit FormatDialog(MainComponent& parent) : owner(parent)
        {
            setSize(420, 320);
            const char* labels[] = { "SECONDES", "MINUTES : SECONDES",
                                     "ECHANTILLONS", "MESURES / TEMPS" };
            for (int i = 0; i < 4; ++i)
            {
                auto* button = choices.add(new juce::TextButton(labels[i]));
                button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff20394f));
                button->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffe0edf6));
                button->onClick = [this, i]
                {
                    owner.audioDockTimeFormat = i;
                    owner.repaint();
                    repaint();
                };
                addAndMakeVisible(button);
            }
        }
        void paint(juce::Graphics& g) override
        {
            g.fillAll(juce::Colour(0xff101e2d));
            g.setColour(juce::Colour(0xffffcf85));
            g.setFont(juce::Font(20.0f, juce::Font::bold));
            g.drawText("AFFICHAGE TEMPOREL", 24, 18, getWidth() - 48, 32,
                juce::Justification::centredLeft);
            g.setColour(juce::Colour(0xff9ebbd0));
            g.setFont(juce::Font(12.0f));
            g.drawText("Choisir l'unite de la regle du dock audio",
                26, 56, getWidth() - 52, 20, juce::Justification::centredLeft);
            if (owner.audioDockTimeFormat >= 0 && owner.audioDockTimeFormat < choices.size())
            {
                g.setColour(juce::Colour(0xffffc857));
                g.drawRoundedRectangle(choices[owner.audioDockTimeFormat]->getBounds()
                    .expanded(3).toFloat(), 6.0f, 2.0f);
            }
        }
        void resized() override
        {
            for (int i = 0; i < choices.size(); ++i)
                choices[i]->setBounds(28, 95 + i * 52, getWidth() - 56, 38);
        }
    private:
        MainComponent& owner;
        juce::OwnedArray<juce::TextButton> choices;
    };
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Liberty  |  Affichage temporel";
    options.dialogBackgroundColour = juce::Colour(0xff101e2d);
    options.content.setOwned(new FormatDialog(*this));
    options.componentToCentreAround = this;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = true;
    options.launchAsync();
}

void MainComponent::refreshAudioDockTransientMarkers(int track)
{
            const auto buffer = audioEngine.getAudioBufferSnapshot(track);
            const double sampleRate = audioEngine.getAudioBufferSampleRate(track);
            if (buffer != nullptr && sampleRate > 0.0 && buffer->getNumSamples() > 1024)
            {
                const int hop = juce::jmax(64, (int)std::round(sampleRate * 0.005));
                const int minimumGap = juce::jmax(1, (int)std::round(0.055 * sampleRate / hop));
                const int frames = buffer->getNumSamples() / hop;
                std::vector<double> energy((size_t)frames, 0.0);
                for (int frame = 0; frame < frames; ++frame)
                {
                    double total = 0.0;
                    for (int channel = 0; channel < buffer->getNumChannels(); ++channel)
                    {
                        const float* data = buffer->getReadPointer(channel, frame * hop);
                        for (int sample = 0; sample < hop; ++sample)
                            total += (double)data[sample] * data[sample];
                    }
                    energy[(size_t)frame] = std::sqrt(total /
                        (double)(hop * juce::jmax(1, buffer->getNumChannels())));
                }
                // Rank attacks by relative onset strength rather than a fixed
                // absolute amplitude threshold. Sensitivity therefore controls
                // the number of displayed markers even for quiet recordings.
                std::vector<std::pair<double, int>> candidates;
                double background = 0.0;
                for (int frame = 2; frame + 1 < frames; ++frame)
                {
                    const double rise = juce::jmax(0.0,
                        energy[(size_t)frame] - energy[(size_t)(frame - 2)]);
                    background = 0.985 * background + 0.015 * rise;
                    if (rise > 0.000001 && rise > background * 1.25
                        && energy[(size_t)frame] > energy[(size_t)(frame - 1)])
                        candidates.emplace_back(rise, frame);
                }
                std::sort(candidates.begin(), candidates.end(),
                    [](const auto& a, const auto& b) { return a.first > b.first; });
                // More sensitivity = more transients, not just a lower threshold.
                const double sensitivity = juce::jlimit(0.0, 100.0, audioDockTransientSensitivity);
                const int available = juce::jmax(0, AudioEngine::maxWarpMarkers - 2
                    - (audioEngine.getTrackWarpMarkerCount(track) - 2
                       - (int)audioDockAutomaticMarkers[track].size()));
                const int targetCount = juce::jlimit(0, available,
                    (int)std::round((sensitivity / 100.0) * available));
                std::vector<int> chosen;
                for (const auto& candidate : candidates)
                {
                    if ((int)chosen.size() >= targetCount) break;
                    bool separated = true;
                    for (const int previous : chosen)
                        if (std::abs(previous - candidate.second) < minimumGap)
                        { separated = false; break; }
                    if (separated) chosen.push_back(candidate.second);
                }
                std::sort(chosen.begin(), chosen.end());
                // Remove only markers created by the previous automatic pass.
                auto& automatic = audioDockAutomaticMarkers[track];
                for (const double previous : automatic)
                {
                    const int count = audioEngine.getTrackWarpMarkerCount(track);
                    for (int i = count - 2; i > 0; --i)
                    {
                        if (std::abs(audioEngine.getTrackWarpMarkerSourceSeconds(track, i)
                                     - previous) < 0.0005)
                        {
                            audioEngine.removeTrackWarpMarker(track, i);
                            break;
                        }
                    }
                }
                automatic.clear();
                if (audioDockTransientEnabled)
                {
                    for (const int frame : chosen)
                    {
                        const double seconds = (double)frame * hop / sampleRate;
                        if (audioEngine.addTrackWarpMarker(track, seconds, seconds))
                            automatic.push_back(seconds);
                    }
                }
                // Show detected markers immediately; keep the warp engine enabled.
                audioEngine.setTrackWarpEnabled(track, true);
                repaint();
            }

}

void MainComponent::showAudioDockSnapDialog()
{
    // A dedicated, resizable Liberty-style panel instead of a PopupMenu.
    class SnapDialog final : public juce::Component
    {
    public:
        explicit SnapDialog(MainComponent& parent) : owner(parent)
        {
            setSize(450, 410);
            enabled.setButtonText("ACTIVER L'AIMANTATION");
            enabled.setToggleState(owner.audioDockSnapEnabled, juce::dontSendNotification);
            enabled.onClick = [this]
            {
                owner.audioDockSnapEnabled = enabled.getToggleState();
                owner.repaint();
                repaint();
            };
            addAndMakeVisible(enabled);
            const char* labels[] = {
                "1/4  |  Noire", "1/8  |  Croche", "1/16  |  Double croche",
                "1/32  |  Triple croche", "1/64  |  Quadruple croche",
                "1 MESURE", "2 MESURES", "4 MESURES"
            };
            const int values[] = { 1, 2, 4, 8, 16, -1, -2, -4 };
            for (int i = 0; i < 8; ++i)
            {
                auto* button = choices.add(new juce::TextButton(labels[i]));
                button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21394f));
                button->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff356282));
                button->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffd9e8f3));
                button->onClick = [this, i, values]
                {
                    owner.audioDockSnapDivision = values[i];
                    owner.audioDockSnapEnabled = true;
                    enabled.setToggleState(true, juce::dontSendNotification);
                    owner.repaint();
                    repaint();
                };
                addAndMakeVisible(button);
            }
        }
        void paint(juce::Graphics& g) override
        {
            g.fillAll(juce::Colour(0xff101e2d));
            g.setColour(juce::Colour(0xffffcf85));
            g.setFont(juce::Font(21.0f, juce::Font::bold));
            g.drawText("GRILLE ET SNAP AUDIO", 24, 16, getWidth() - 48, 34,
                juce::Justification::centredLeft);
            g.setColour(juce::Colour(0xff96b6ce));
            g.setFont(juce::Font(12.0f));
            g.drawText("RESOLUTION MUSICALE", 26, 105, getWidth() - 52, 22,
                juce::Justification::centredLeft);
            const int values[] = { 1, 2, 4, 8, 16, -1, -2, -4 };
            for (int i = 0; i < choices.size(); ++i)
                if (owner.audioDockSnapDivision == values[i])
                {
                    g.setColour(juce::Colour(0xffffc857));
                    g.fillRoundedRectangle(choices[i]->getBounds().expanded(3).toFloat(), 5.0f);
                }
            g.setColour(juce::Colour(0xff7e9fb6));
            g.drawText("Maj + glisser : deplacement libre des marqueurs Warp",
                26, getHeight() - 39, getWidth() - 52, 19, juce::Justification::centredLeft);
        }
        void resized() override
        {
            enabled.setBounds(26, 65, getWidth() - 52, 30);
            const int width = (getWidth() - 70) / 2;
            for (int i = 0; i < choices.size(); ++i)
                choices[i]->setBounds(26 + (i % 2) * (width + 18),
                    135 + (i / 2) * 52, width, 37);
        }
    private:
        MainComponent& owner;
        juce::ToggleButton enabled;
        juce::OwnedArray<juce::TextButton> choices;
    };
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Liberty  |  Grille et Snap";
    options.dialogBackgroundColour = juce::Colour(0xff101e2d);
    options.content.setOwned(new SnapDialog(*this));
    options.componentToCentreAround = this;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = true;
    options.launchAsync();
}

double MainComponent::snapAudioDockFraction(double fraction) const
{
    const auto snapshot = audioEngine.getAudioBufferSnapshot(selectedTrack);
    const int samples = snapshot != nullptr ? snapshot->getNumSamples() : 0;
    const double clamped = juce::jlimit(0.0, 1.0, fraction);
    if (audioDockSnapEnabled)
    {
        const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
        if (duration > 0.0 && std::isfinite(duration))
        {
            const double beat = 60.0 / juce::jmax(1.0, tempoBpm)
                * (4.0 / (double)juce::jmax(1, timeSignatureDenominator));
            const double step = audioDockSnapDivision < 0
                ? beat * (double)juce::jmax(1, timeSignatureNumerator) * (double)(-audioDockSnapDivision)
                : beat / (double)juce::jmax(1, audioDockSnapDivision);
            if (step > 0.0 && std::isfinite(step))
            {
                const double clipStart = audioEngine.getTrackStartSeconds(selectedTrack);
                const double time = clipStart + clamped * duration;
                return juce::jlimit(0.0, 1.0,
                    (std::round(time / step) * step - clipStart) / duration);
            }
        }
    }
    return samples > 0 ? std::round(clamped * samples) / (double) samples : clamped;
}

double MainComponent::audioDockFractionAt(int x) const
{
    const auto wave = getAudioDockWaveBounds();
    const double relative = juce::jlimit(0.0, 1.0,
        (double) (x - wave.getX()) / (double) juce::jmax(1, wave.getWidth()));
    return juce::jlimit(0.0, 1.0, audioDockScroll + relative / audioDockZoom);
}

void MainComponent::mouseWheelMove(const juce::MouseEvent& event,
                                   const juce::MouseWheelDetails& wheel)
{
    const auto p = event.getEventRelativeTo(this).getPosition();
    const bool audioEditor = !dockCollapsed && !dockMixerMode && !dockStepSequencerMode
        && selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
        && audioEngine.hasAudioFile(selectedTrack);
    const auto area = juce::Rectangle<int>(310, getMixerTop() + 36,
        juce::jmax(0, getWidth() - 310), juce::jmax(0, getHeight() - getMixerTop() - 36));
    if (audioEditor && area.contains(p))
    {
        if (event.mods.isShiftDown())
        {
            const double visible = 1.0 / audioDockZoom;
            audioDockScroll = juce::jlimit(0.0, 1.0 - visible,
                audioDockScroll - (double) wheel.deltaY * visible * 0.22);
        }
        else
        {
            const double previousZoom = audioDockZoom;
            // Anchor zoom to the waveform's real drawing bounds, not the
            // surrounding dock (which also contains the toolbar and margins).
            const auto waveBounds = getAudioDockWaveBounds();
            const double relativeX = juce::jlimit(0.0, 1.0,
                (double) (p.x - waveBounds.getX())
                    / (double) juce::jmax(1, waveBounds.getWidth()));
            const double cursorPosition = audioDockScroll + relativeX / previousZoom;
            audioDockZoom = juce::jlimit(1.0, 100000000.0,
                previousZoom * std::pow(1.35, (double) wheel.deltaY));
            audioDockScroll = juce::jlimit(0.0, 1.0 - 1.0 / audioDockZoom,
                cursorPosition - relativeX / audioDockZoom);
        }
        repaint();
        return;
    }
    juce::Component::mouseWheelMove(event, wheel);
}

juce::ValueTree MainComponent::exportAudioDockClipBounds() const
{
    juce::ValueTree root("AudioDockClipBounds");
    for (const auto& entry : audioDockClipBoundsByContent)
    {
        juce::ValueTree marker("ClipBounds");
        marker.setProperty("track", entry.first.first, nullptr);
        marker.setProperty("revision", juce::String(entry.first.second), nullptr);
        marker.setProperty("start", entry.second.start, nullptr);
        marker.setProperty("end", entry.second.end, nullptr);
        root.addChild(marker, -1, nullptr);
    }
    // Include the currently edited clip even if no track switch occurred.
    if (audioClipBoundaryTrack >= 0)
    {
        for (int i = root.getNumChildren() - 1; i >= 0; --i)
        {
            const auto child = root.getChild(i);
            if ((int) child.getProperty("track") == audioClipBoundaryTrack
                && child.getProperty("revision").toString()
                    == juce::String(audioClipBoundaryRevision))
                root.removeChild(i, nullptr);
        }
        juce::ValueTree current("ClipBounds");
        current.setProperty("track", audioClipBoundaryTrack, nullptr);
        current.setProperty("revision", juce::String(audioClipBoundaryRevision), nullptr);
        current.setProperty("start", audioClipStartFraction, nullptr);
        current.setProperty("end", audioClipEndFraction, nullptr);
        root.addChild(current, -1, nullptr);
    }
    return root;
}

void MainComponent::importAudioDockClipBounds(const juce::ValueTree& tree)
{
    if (!tree.hasType("AudioDockClipBounds"))
        return;
    audioDockClipBoundsByContent.clear();
    audioClipBoundaryTrack = -1;
    audioClipBoundaryRevision = 0;
    audioClipStartFraction = 0.0;
    audioClipEndFraction = 1.0;
    for (const auto& child : tree)
    {
        if (!child.hasType("ClipBounds"))
            continue;
        const int track = (int) child.getProperty("track", -1);
        const auto revision = child.getProperty("revision", "0")
            .toString().getLargeIntValue();
        const double start = (double) child.getProperty("start", 0.0);
        const double end = (double) child.getProperty("end", 1.0);
        if (track < 0 || revision < 0 || !std::isfinite(start)
            || !std::isfinite(end) || start < 0.0 || end > 1.0 || start > end)
            continue;
        audioDockClipBoundsByContent[{track, (std::uint64_t) revision}] = {start, end};
    }
}

void MainComponent::saveAudioDockClipBounds()
{
    if (audioClipBoundaryTrack >= 0)
        audioDockClipBoundsByContent[{audioClipBoundaryTrack, audioClipBoundaryRevision}] =
            { audioClipStartFraction, audioClipEndFraction };
}

void MainComponent::restoreAudioDockClipBounds(int track)
{
    const auto revision = audioEngine.getAudioContentRevision(track);
    if (audioClipBoundaryTrack == track && audioClipBoundaryRevision == revision)
        return;
    saveAudioDockClipBounds();
    audioClipBoundaryTrack = track;
    audioClipBoundaryRevision = revision;
    const auto it = audioDockClipBoundsByContent.find({track, revision});
    audioClipStartFraction = it != audioDockClipBoundsByContent.end() ? it->second.start : 0.0;
    audioClipEndFraction = it != audioDockClipBoundsByContent.end() ? it->second.end : 1.0;
}

bool MainComponent::openAudioClipInDockAt(juce::Point<int> p)
{
    if(isLibertyClipNameAt(*this,p))return false;
    if (p.x < trackHeaderWidth || p.y < getArrangeTop() || p.y >= getMixerTop())
        return false;
    const int track = getAudioTrackAtPosition(p);
    if(track<0)return false;
    const double px=getLibertyTimelinePixelsPerSecond();
    const double time=(p.x-trackHeaderWidth)/px;
    const auto clips=audioEngine.getArrangementAudioClips(track);
    const auto found=std::find_if(clips.rbegin(),clips.rend(),[&](const auto& c){return time>=c.startSeconds && time<c.startSeconds+c.lengthSeconds;});
    if(found==clips.rend() || !audioEngine.promoteAudioClip(track,found->id))return false;
    rebuildWaveformCache(track);
    selectedExtraAudioClipTrack=-1;selectedExtraAudioClipId.clear();
    selectedTrack = track;
    restoreAudioDockClipBounds(track);
    dockMixerMode = false;
    dockStepSequencerMode = false;
    drumSamplerDockSelected = false;
    if (dockCollapsed) dockCollapsed = false;
    resized();
    repaint();
    return true;
}

void MainComponent::mouseDoubleClick(const juce::MouseEvent& event)
{
    const auto click = event.getEventRelativeTo(this).getPosition();
    if (resetDockMixerFaderOnDoubleClick(event)) return;
    if (dockStepSequencerMode && !dockMixerMode && !dockCollapsed
        && beginPolyGridPointer(click, polyGridDockArea(), event.mods, 2))
    {
        endPolyGridPointer();
        return;
    }
    if(handleLibertyClipNameDoubleClick(*this,click))return;
    // The real audio dock is painted by MainComponent, not AudioClipWarpView.
    // Insert markers here so double-clicks reach the waveform users actually see.
    if (click.y >= getMixerTop())
    {
        if (!dockCollapsed && !dockMixerMode && !dockStepSequencerMode
            && selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
            && audioEngine.hasAudioFile(selectedTrack)
            && !event.mods.isRightButtonDown() && !event.mods.isAltDown()
            && getAudioDockWaveBounds().contains(click))
        {
            const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
            if (duration > 0.0 && std::isfinite(duration))
            {
                const double visible = 1.0 / audioDockZoom;
                const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
                const int count = audioEngine.getTrackWarpMarkerCount(selectedTrack);
                for (int i = 1; i < count - 1; ++i)
                {
                    const double markerTime = audioEngine.getTrackWarpMarkerTargetSeconds(selectedTrack, i);
                    if (!std::isfinite(markerTime)) continue;
                    const int markerX = getAudioDockWaveBounds().getX() + (int)std::lround(
                        (markerTime / duration - offset) / visible * getAudioDockWaveBounds().getWidth());
                    if (std::abs(click.x - markerX) <= 8)
                    {
                        audioEngine.removeTrackWarpMarker(selectedTrack, i);
                        draggingDockWarpMarker = -1;
                        repaint();
                        return;
                    }
                }
                audioSelectionActive = false;
                draggingAudioSelection = false;
                const double raw = audioDockFractionAt(click.x) * duration;
                const double target = event.mods.isShiftDown() ? raw : snapAudioDockWarpTime(raw, selectedTrack);
                if (std::isfinite(target) && audioEngine.addTrackWarpMarker(selectedTrack, target, target))
                {
                    audioEngine.setTrackWarpEnabled(selectedTrack, true);
                    repaint();
                }
            }
        }
        return;
    }
    if (click.x >= 12 && click.x < trackHeaderWidth && click.y >= getArrangeTop() && click.y < getMixerTop())
    {
        const int row = getArrangeTrackAtY(click.y);
        const int total = getAudioTrackCount() + getMidiTrackCount() + getInstrumentTrackCount();
        if (row >= 0 && row < total)
        {
            const int y = getArrangeTrackTop(row);
            const bool audio = row < getAudioTrackCount();
            const bool instrument = row >= getAudioTrackCount() + getMidiTrackCount();
            if (click.y >= y + 5 && click.y < y + 34 && click.x < 106)
            {
                auto* dialog = new juce::AlertWindow("Renommer la piste", "Nouveau nom :", juce::AlertWindow::NoIcon);
                dialog->addTextEditor("name", getTrackDisplayName(row), "Nom");
                dialog->addButton("Annuler", 0);
                dialog->addButton("Renommer", 1);
                juce::Component::SafePointer<MainComponent> safe(this);
                dialog->enterModalState(true, juce::ModalCallbackFunction::create([safe, row, dialog](int result)
                {
                    if (result != 1 || safe == nullptr) return;
                    auto name = dialog->getTextEditorContents("name").trim();
                    if (name.isNotEmpty()) { safe->customTrackNames[row] = name.substring(0, 64); safe->repaint(); }
                }), true);
                return;
            }
        }
    }
    const auto p = event.getPosition();
    // Handle instrument MIDI creation even when other arrangement overlays intercept clicks.
    if (handleLibertyInstrumentGridDoubleClick(*this, p)) return;
    // Restore the original audio-clip gesture: double-click the actual clip
    // body to open its waveform in the lower dock.
    if (openAudioClipInDockAt(p)) return;
    if (p.x < trackHeaderWidth || p.y < getArrangeTop() || p.y >= getMixerTop()) return;
    const int rowH = getLibertyTrackRowHeight();
    const int logicalRow = getArrangeTrackAtY(p.y);
    const int instrumentIndex = logicalRow - getAudioTrackCount() - getMidiTrackCount();
    if (instrumentIndex < 0 || instrumentIndex >= (int) instrumentStepSequencers.size()) return;
    auto& clips = instrumentStepSequencers[(size_t) instrumentIndex].timelineClips;
    const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
    for (int i = (int) clips.size() - 1; i >= 0; --i)
    {
        auto& clip = clips[(size_t) i];
        const int left = trackHeaderWidth + (int) std::round(clip.startSeconds * pixelsPerSecond);
        const int width = juce::jmax(1, (int) std::round(clip.lengthSeconds * pixelsPerSecond));
        if (p.x < left || p.x >= left + width) continue;
        auto* renameDialog = new juce::AlertWindow("Rename Pattern Clip", "Enter a name for this clip:",
                                                     juce::AlertWindow::NoIcon);
        renameDialog->addTextEditor("name", clip.name, "Clip name:");
        renameDialog->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        renameDialog->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
        juce::Component::SafePointer<MainComponent> safeThis(this);
        renameDialog->enterModalState(true, juce::ModalCallbackFunction::create(
            [safeThis, instrumentIndex, i, renameDialog](int result)
            {
                if (result != 1 || safeThis == nullptr) return;
                if (instrumentIndex < 0 || instrumentIndex >= (int) safeThis->instrumentStepSequencers.size()) return;
                auto& savedClips = safeThis->instrumentStepSequencers[(size_t) instrumentIndex].timelineClips;
                if (i < 0 || i >= (int) savedClips.size()) return;
                const auto name = renameDialog->getTextEditorContents("name").trim();
                if (name.isNotEmpty())
                {
                    savedClips[(size_t) i].name = name.substring(0, 64);
                    setLibertyClipManualName(*safeThis,"pattern:"+savedClips[(size_t)i].namingId,name);
                    safeThis->repaint();
                }
            }), true);
        return;
    }
}

void MainComponent::activateDockTab(int index)
{
    const int instrumentFirst = getAudioTrackCount() + getMidiTrackCount();
    const bool editorTrack = selectedTrack >= getAudioTrackCount()
        && selectedTrack < instrumentFirst + getInstrumentTrackCount();
    const bool instrumentTrack = selectedTrack >= instrumentFirst
        && selectedTrack < instrumentFirst + getInstrumentTrackCount();
    switch (index)
    {
        case 0:
            dockFxMode = false;
            dockMixerMode = true;
            dockStepSequencerMode = false;
            drumSamplerDockSelected = false;
            break;
        case 1:
            dockFxMode = false;
            // Audio tracks have their own waveform editor in this same dock tab.
            if (!editorTrack && !(selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
                                  && audioEngine.hasAudioFile(selectedTrack))) return;
            dockCollapsed = false;
            dockVisibilityButton.setButtonText(juce::String::fromUTF8("▾"));
            dockVisibilityButton.setTooltip(juce::String::fromUTF8("Masquer le dock"));
            dockMixerMode = false;
            dockStepSequencerMode = false;
            drumSamplerDockSelected = false;
            break;
        case 2:
            if (selectedTrack >= 0 && selectedTrack < getAudioTrackCount())
            {
                dockFxMode = true;
                dockMixerMode = false;
                dockStepSequencerMode = false;
            }
            else
            {
                if (!editorTrack) return;
                dockFxMode = false;
                dockMixerMode = false;
                dockStepSequencerMode = true;
            }
            drumSamplerDockSelected = false;
            break;
        case 3:
            if (!instrumentTrack) return;
            dockFxMode = false;
            dockMixerMode = true;
            dockStepSequencerMode = false;
            drumSamplerDockSelected = true;
            showFloatingDrumSamplerWindow(audioEngine,*this,getSelectedPianoInstrumentLane());
            break;
        default: return;
    }
    repaint();
}

void MainComponent::mouseDown(const juce::MouseEvent& event)
{
    // A listener attached recursively receives the original child event.
    // Always convert to MainComponent coordinates before dock hit-testing.
    const auto p = event.getEventRelativeTo(this).getPosition();
    if(!isLibertyMixConsoleVisible(this)&&!isLibertyPerformVisible(this))
    {
        const auto folderId=getArrangeFolderAtY(p.y);
        if(folderId.isNotEmpty())
        {
            if(p.x>=0&&p.x<trackHeaderWidth)
            {
                if(event.mods.isPopupMenu())showTrackFolderMenu(folderId,event.getScreenPosition());
                else if(event.mods.isLeftButtonDown())
                {
                    const int r=getArrangeVisualAtY(p.y);
                    const int arrowX=17+juce::jmin(getArrangeVisualRows()[(size_t)r].depth,8)*12;
                    if(p.x>=arrowX-2&&p.x<arrowX+14)
                    {if(const auto* f=trackFolders.find(folderId)){trackFolders.setCollapsed(folderId,!f->collapsed);refreshTrackFolderLayout();}}
                    else
                    {
                        selectTrackFolder(folderId);
                        if(p.x<14&&!trackFolders.isLocked(folderId))draggingTrackFolder=folderId;
                    }
                }
            }
            return;
        }
    }
    if(p.x>=0&&p.x<trackHeaderWidth&&getArrangeTrackAtY(p.y)>=0)selectedTrackFolder.clear();
    if (dockStepSequencerMode && !dockMixerMode && !dockCollapsed
        && beginPolyGridPointer(p, polyGridDockArea(), event.mods, event.getNumberOfClicks()))
        return;
    // Route a second left mouse press on the instrument arrangement grid
    // directly to the clip manager, even when the event originates in a child.
    if (event.getNumberOfClicks() >= 2 && event.mods.isLeftButtonDown()
        && !event.mods.isPopupMenu() && p.x >= trackHeaderWidth
        && p.y >= getArrangeTop() && p.y < getMixerTop())
    {
        if (handleLibertyInstrumentGridDoubleClick(*this, p))
            return;
    }
    // Select metadata clips independently without invoking the legacy audio
    // move/split tools, which currently operate on the primary track buffer.
    if (event.mods.isLeftButtonDown() && !event.mods.isPopupMenu()
        && p.x >= trackHeaderWidth && p.y >= getArrangeTop() && p.y < getMixerTop())
    {
        const int track = getAudioTrackAtPosition(p);
        if (track >= 0)
        {
            const int rowH = getLibertyTrackRowHeight();
            const int rowY = getArrangeTrackTop(track);
            const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
            const auto clips = audioEngine.getAudioClips(track);
            for (auto it = clips.rbegin(); it != clips.rend(); ++it)
            {
                const int x = trackHeaderWidth
                    + (int) std::round(it->startSeconds * pixelsPerSecond);
                const int width = juce::jmax(1,
                    (int) std::round(it->lengthSeconds * pixelsPerSecond));
                if (juce::Rectangle<int>(x, rowY + 4, width, rowH - 8).contains(p))
                {
                    selectedTrack = track;
                    selectedExtraAudioClipTrack = track;
                    selectedExtraAudioClipId = it->id;
                    repaint();
                    return;
                }
            }
            selectedExtraAudioClipTrack = -1;
            selectedExtraAudioClipId.clear();
        }
    }
    // Route the second press of an audio-clip double-click before any
    // arrange editing tool can move, split or erase the clip.
    if (event.getNumberOfClicks() >= 2 && event.mods.isLeftButtonDown()
        && openAudioClipInDockAt(p)) return;
    if (!dockCollapsed && !dockMixerMode && !dockStepSequencerMode
        && selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
        && audioEngine.hasAudioFile(selectedTrack) && !event.mods.isPopupMenu())
    {
        const auto dockEditor = juce::Rectangle<int>(310, getMixerTop() + 36,
            juce::jmax(0, getWidth() - 310),
            juce::jmax(0, getHeight() - getMixerTop() - 36));
        const auto dockInner = dockEditor.reduced(14, 12);
        const bool compact = dockInner.getWidth() < 600;
        const int barWidth = juce::jmin(280, juce::jmax(0, dockInner.getWidth()));
        const auto selectionBar = juce::Rectangle<int>(dockInner.getRight() - barWidth,
            dockInner.getY() + (compact ? 44 : 22), barWidth, 21);
        const auto formatButton = juce::Rectangle<int>(dockInner.getX(),
            dockInner.getY() + (compact ? 70 : 46),
            juce::jmin(126, juce::jmax(0, dockInner.getWidth())), 20);
        const auto focusButton = juce::Rectangle<int>(
            formatButton.getRight() + 6, formatButton.getY(),
            juce::jmin(116, juce::jmax(0, dockInner.getRight() - formatButton.getRight() - 6)), 20);
        const auto warpButton = juce::Rectangle<int>(
            focusButton.getRight() + 6, formatButton.getY(),
            juce::jmin(112, juce::jmax(0, dockInner.getRight() - focusButton.getRight() - 6)), 20);
        const auto snapButton = juce::Rectangle<int>(
            warpButton.getRight() + 6, formatButton.getY(),
            juce::jmin(110, juce::jmax(0, dockInner.getRight() - warpButton.getRight() - 6)), 20);
        const auto loopButton = juce::Rectangle<int>(
            snapButton.getRight() + 6, formatButton.getY(),
            juce::jmin(100, juce::jmax(0, dockInner.getRight() - snapButton.getRight() - 6)), 20);
        const auto transientButton = juce::Rectangle<int>(
            loopButton.getRight() + 6, formatButton.getY(),
            juce::jmin(98, juce::jmax(0, dockInner.getRight() - loopButton.getRight() - 6)), 20);
        // Dedicated visible button; Ctrl+click on WARP remains a shortcut.
        const auto gainPitchButton = juce::Rectangle<int>(
            transientButton.getRight() + 6, formatButton.getY(),
            juce::jmin(114, juce::jmax(0, dockInner.getRight() - transientButton.getRight() - 6)), 20);
        const auto reverseButton = juce::Rectangle<int>(
            gainPitchButton.getRight() + 6, formatButton.getY(),
            juce::jmin(84, juce::jmax(0, dockInner.getRight() - gainPitchButton.getRight() - 6)), 20);
        if (reverseButton.getWidth() >= 55 && reverseButton.contains(p))
        {
            audioEngine.setTrackClipReverse(selectedTrack,
                !audioEngine.isTrackClipReversed(selectedTrack));
            repaint();
            return;
        }
        if ((gainPitchButton.getWidth() >= 65 && gainPitchButton.contains(p))
            || (warpButton.contains(p) && event.mods.isCtrlDown()))
        {
            class AudioPropertiesDialog final : public juce::Component
            {
            public:
                AudioPropertiesDialog(MainComponent& parent, int index) : owner(parent), track(index)
                {
                    setSize(560, 420);
                    setupKnob(gain, " dB", -48.0, 12.0, 0.1,
                        20.0 * std::log10(juce::jmax(0.00001f, owner.audioEngine.getTrackClipGain(track))));
                    setupKnob(pitch, " demi-tons", -24.0, 24.0, 0.01,
                        owner.audioEngine.getTrackClipPitch(track));
                    sensitivity.setSliderStyle(juce::Slider::LinearHorizontal);
                    sensitivity.setTextBoxStyle(juce::Slider::TextBoxRight, false, 72, 24);
                    sensitivity.setRange(0.0, 100.0, 1.0);
                    sensitivity.setValue(owner.audioDockTransientSensitivity, juce::dontSendNotification);
                    sensitivity.setColour(juce::Slider::trackColourId, juce::Colour(0xff45b7df));
                    sensitivity.setColour(juce::Slider::thumbColourId, juce::Colour(0xffb1eaff));
                    sensitivity.onValueChange = [this]
                    {
                        owner.audioDockTransientSensitivity = sensitivity.getValue();
                        if (owner.audioDockTransientEnabled)
                            owner.refreshAudioDockTransientMarkers(track);
                        owner.repaint();
                    };
                    gain.onValueChange = [this]
                    {
                        owner.audioEngine.setTrackClipGain(track,
                            (float)std::pow(10.0, gain.getValue() / 20.0));
                        owner.repaint();
                    };
                    pitch.onValueChange = [this]
                    {
                        owner.audioEngine.setTrackClipPitch(track, pitch.getValue());
                        owner.repaint();
                    };
                    reverse.setButtonText("LECTURE INVERSEE (REVERSE)");
                    reverse.setToggleState(owner.audioEngine.isTrackClipReversed(track),
                        juce::dontSendNotification);
                    reverse.onClick = [this]
                    {
                        owner.audioEngine.setTrackClipReverse(track, reverse.getToggleState());
                        owner.repaint();
                    };
                    reset.setButtonText("REINITIALISER GAIN ET PITCH");
                    reset.onClick = [this]
                    {
                        gain.setValue(0.0);
                        pitch.setValue(0.0);
                    };
                    addAndMakeVisible(gain);
                    addAndMakeVisible(pitch);
                    addAndMakeVisible(sensitivity);
                    addAndMakeVisible(reverse);
                    addAndMakeVisible(reset);
                }
                void paint(juce::Graphics& g) override
                {
                    g.fillAll(juce::Colour(0xff101e2d));
                    g.setColour(juce::Colour(0xff172d42));
                    g.fillRoundedRectangle(getLocalBounds().reduced(14).toFloat(), 12.0f);
                    g.setColour(juce::Colour(0xff7fd4f5));
                    g.setFont(juce::Font(22.0f, juce::Font::bold));
                    g.drawText("PROPRIETES AUDIO", 28, 22, getWidth()-56, 38,
                        juce::Justification::centredLeft);
                    g.setColour(juce::Colour(0xffa5c5d9));
                    g.setFont(juce::Font(13.0f, juce::Font::bold));
                    g.drawText("GAIN DU FICHIER", 40, 85, 210, 24, juce::Justification::centred);
                    g.drawText("PITCH DU FICHIER", 300, 85, 210, 24, juce::Justification::centred);
                    g.drawText("SENSIBILITE DES TRANSITOIRES", 35, 270,
                        getWidth()-70, 23, juce::Justification::centredLeft);
                }
                void resized() override
                {
                    gain.setBounds(65, 112, 170, 142);
                    pitch.setBounds(325, 112, 170, 142);
                    sensitivity.setBounds(35, 297, getWidth()-70, 34);
                    reverse.setBounds(35, 344, 260, 32);
                    reset.setBounds(305, 344, 220, 32);
                }
            private:
                static void setupKnob(juce::Slider& slider, const juce::String& suffix,
                                      double low, double high, double step, double value)
                {
                    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
                    slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 120, 24);
                    slider.setRange(low, high, step);
                    slider.setTextValueSuffix(suffix);
                    slider.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xff44b8e6));
                    slider.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0xff243d55));
                    slider.setColour(juce::Slider::thumbColourId, juce::Colour(0xffb8edff));
                    slider.setValue(value, juce::dontSendNotification);
                }
                MainComponent& owner;
                int track;
                juce::Slider gain, pitch, sensitivity;
                juce::ToggleButton reverse;
                juce::TextButton reset;
            };
            juce::DialogWindow::LaunchOptions options;
            options.dialogTitle = "Liberty | Proprietes audio";
            options.dialogBackgroundColour = juce::Colour(0xff101e2d);
            options.content.setOwned(new AudioPropertiesDialog(*this, selectedTrack));
            options.componentToCentreAround = this;
            options.escapeKeyTriggersCloseButton = true;
            options.useNativeTitleBar = true;
            options.resizable = false;
            options.launchAsync();
            return;
        }
        // Automatic transient detection is available via Shift+click on WARP.
        // Analysis is performed on the UI thread, never in the audio callback.
        if ((warpButton.getWidth() >= 55 && warpButton.contains(p)
             && event.mods.isShiftDown() && event.mods.isLeftButtonDown())
            || (transientButton.getWidth() >= 65 && transientButton.contains(p)))
        {
            audioDockTransientEnabled = !audioDockTransientEnabled;
            refreshAudioDockTransientMarkers(selectedTrack);
            return;
        }
        if (loopButton.getWidth() >= 48 && loopButton.contains(p))
        {
            audioDockLoopEnabled = !audioDockLoopEnabled;
            if (audioSelectionActive && audioSelectionTrack == selectedTrack)
            {
                audioDockLoopStartFraction = juce::jmin(audioSelectionStart, audioSelectionEnd);
                audioDockLoopEndFraction = juce::jmax(audioSelectionStart, audioSelectionEnd);
            }
            repaint();
            return;
        }
        if (snapButton.getWidth() >= 50 && snapButton.contains(p))
        {
            if (event.mods.isAltDown())
            {
                audioDockSnapEnabled = !audioDockSnapEnabled;
                repaint();
                return;
            }
            showAudioDockSnapDialog();
            return;
        }
        if (warpButton.getWidth() >= 55 && warpButton.contains(p))
        {
            if (event.mods.isAltDown())
            {
                audioEngine.setTrackWarpEnabled(selectedTrack,
                    !audioEngine.isTrackWarpEnabled(selectedTrack));
                repaint();
                return;
            }
            // Obsidian Warp inspector: a real resizable window rather than
            // a cascading menu. Track operations stay on the existing engine.
            class WarpInspector final : public juce::Component
            {
            public:
                WarpInspector(AudioEngine& engine, int index) : audio(engine), track(index)
                {
                    setSize(470, 365);
                    originalDuration = audio.getAudioFileLengthSeconds(track);
                    enable.setButtonText("ACTIVER LE WARP");
                    enable.setToggleState(audio.isTrackWarpEnabled(track), juce::dontSendNotification);
                    enable.onClick = [this] { audio.setTrackWarpEnabled(track, enable.getToggleState()); };
                    addAndMakeVisible(enable);
                    const char* names[] = { "Warp Ultra Best", "Warp Drums", "Warp Vocal", "Warp Granulaire", "Warp Pitch", "Warp Texture" };
                    for (int i = 0; i < 6; ++i) mode.addItem(names[i], i + 1);
                    mode.setSelectedId(audio.getTrackWarpMode(track) + 1, juce::dontSendNotification);
                    mode.onChange = [this] { audio.setTrackWarpMode(track, mode.getSelectedId() - 1); };
                    addAndMakeVisible(mode);
                    formant.setSliderStyle(juce::Slider::LinearHorizontal);
                    formant.setTextBoxStyle(juce::Slider::TextBoxRight, false, 75, 24);
                    formant.setRange(-12.0, 12.0, 0.1);
                    formant.setTextValueSuffix(" demi-tons");
                    formant.setValue(audio.getTrackWarpFormant(track), juce::dontSendNotification);
                    formant.onValueChange = [this] { audio.setTrackWarpFormant(track, formant.getValue()); };
                    addAndMakeVisible(formant);
                    const char* ratios[] = { "50 %", "75 %", "100 %", "125 %", "150 %", "200 %" };
                    for (int i = 0; i < 6; ++i) ratio.addItem(ratios[i], i + 1);
                    ratio.setSelectedId(3, juce::dontSendNotification);
                    addAndMakeVisible(ratio);
                    apply.setButtonText("APPLIQUER LA DUREE RELATIVE");
                    apply.onClick = [this]
                    {
                        const double factors[] = { 0.5, 0.75, 1.0, 1.25, 1.5, 2.0 };
                        const int id = ratio.getSelectedId();
                        if (id < 1 || id > 6 || originalDuration <= 0.0) return;
                        audio.setAudioFileLengthSeconds(track, originalDuration * factors[id - 1]);
                        audio.setTrackWarpEnabled(track, true);
                        enable.setToggleState(true, juce::dontSendNotification);
                        repaint();
                    };
                    addAndMakeVisible(apply);
                }
                void paint(juce::Graphics& g) override
                {
                    g.fillAll(juce::Colour(0xff101e2d));
                    g.setColour(juce::Colour(0xffffd18a));
                    g.setFont(juce::Font(20.0f, juce::Font::bold));
                    g.drawText("WARP  |  ETIREMENT AUDIO", 24, 18, getWidth() - 48, 34,
                        juce::Justification::centredLeft);
                    g.setColour(juce::Colour(0xffb6cbdb));
                    g.setFont(juce::Font(13.0f));
                    g.drawText("Algorithme", 28, 112, 145, 24, juce::Justification::centredLeft);
                    g.drawText("Duree relative", 28, 162, 145, 24, juce::Justification::centredLeft);
                    g.drawText("Formants vocaux (reserve au moteur spectral)", 28, 264, getWidth()-56, 22, juce::Justification::centredLeft);
                    g.drawText("Duree actuelle : " + juce::String(audio.getAudioFileLengthSeconds(track), 3) + " s",
                        28, 328, getWidth() - 56, 20, juce::Justification::centredLeft);
                }
                void resized() override
                {
                    enable.setBounds(28, 70, getWidth() - 56, 28);
                    mode.setBounds(175, 110, getWidth() - 205, 28);
                    ratio.setBounds(175, 160, getWidth() - 205, 28);
                    apply.setBounds(28, 211, getWidth() - 56, 36);
                    formant.setBounds(28, 287, getWidth() - 56, 30);
                }
            private:
                AudioEngine& audio;
                int track;
                double originalDuration = 0.0;
                juce::ToggleButton enable;
                juce::ComboBox mode, ratio;
                juce::Slider formant;
                juce::TextButton apply;
            };
            juce::DialogWindow::LaunchOptions options;
            options.dialogTitle = "Liberty  |  Warp Audio";
            options.dialogBackgroundColour = juce::Colour(0xff101e2d);
            options.content.setOwned(new WarpInspector(audioEngine, selectedTrack));
            options.componentToCentreAround = this;
            options.escapeKeyTriggersCloseButton = true;
            options.useNativeTitleBar = true;
            options.resizable = true;
            options.launchAsync();
            return;
        }
        if (false) // Legacy popup retained temporarily for safe rollback.
        {
            juce::PopupMenu menu;
            const bool enabled = audioEngine.isTrackWarpEnabled(selectedTrack);
            menu.addItem(1, enabled ? "Desactiver Warp" : "Activer Warp");
            menu.addSeparator();
            // Existing engine interpolation modes, not Ableton algorithms.
            const char* modes[] = { "Brut (sans interpolation)", "Fluide (lineaire)", "Doux (filtre)", "Precise (cubique)", "Riche (interpolation avancee)" };
            const int currentMode = audioEngine.getTrackWarpMode(selectedTrack);
            for (int mode = 0; mode < 5; ++mode)
                menu.addItem(10 + mode, modes[mode], true, mode == currentMode);
            menu.addSeparator();
            juce::PopupMenu stretchMenu;
            stretchMenu.addItem(30, "50 % (duree x 0,5)");
            stretchMenu.addItem(31, "75 % (duree x 0,75)");
            stretchMenu.addItem(32, "125 % (duree x 1,25)");
            stretchMenu.addItem(33, "150 % (duree x 1,5)");
            stretchMenu.addItem(34, "200 % (duree x 2)");
            menu.addSubMenu("Etirement temporel (hauteur variable)", stretchMenu);
            menu.addItem(40, "Reinitialiser le Warp et la duree");
            menu.addItem(41, "Duree personnalisee...");
            menu.addItem(42, "Adapter au tempo (BPM source)...");
            juce::Component::SafePointer<MainComponent> safeThis(this);
            const int trackIndex = selectedTrack;
            menu.showMenuAsync(juce::PopupMenu::Options(),
                [safeThis, trackIndex](int result)
                {
                    if (safeThis == nullptr || trackIndex < 0
                        || trackIndex >= safeThis->getAudioTrackCount())
                        return;
                    if (result == 1)
                        safeThis->audioEngine.setTrackWarpEnabled(trackIndex,
                            !safeThis->audioEngine.isTrackWarpEnabled(trackIndex));
                    else if (result >= 10 && result < 15)
                        safeThis->audioEngine.setTrackWarpMode(trackIndex, result - 10);
                    else if (result >= 30 && result <= 34)
                    {
                        const double factors[] = { 0.5, 0.75, 1.25, 1.5, 2.0 };
                        const double currentLength = safeThis->audioEngine.getAudioFileLengthSeconds(trackIndex);
                        if (currentLength > 0.0)
                        {
                            safeThis->audioEngine.setAudioFileLengthSeconds(trackIndex,
                                currentLength * factors[result - 30]);
                            safeThis->audioEngine.setTrackWarpEnabled(trackIndex, true);
                            safeThis->audioEngine.resetTrackWarpMarkers(trackIndex);
                        }
                    }
                    else if (result == 41 || result == 42)
                    {
                        const double oldLength = safeThis->audioEngine.getAudioFileLengthSeconds(trackIndex);
                        const auto sourceBuffer = safeThis->audioEngine.getAudioBufferSnapshot(trackIndex);
                        const double sourceRate = safeThis->audioEngine.getAudioBufferSampleRate(trackIndex);
                        const double sourceDuration = sourceBuffer != nullptr && sourceRate > 0.0
                            ? (double) sourceBuffer->getNumSamples() / sourceRate : 0.0;
                        if (oldLength <= 0.0 || (result == 42 && sourceDuration <= 0.0))
                            return;
                        auto prompt = std::make_unique<juce::AlertWindow>(
                            result == 41 ? "Duree du clip audio" : "Synchronisation au tempo",
                            result == 41
                                ? "Saisissez la nouvelle duree du clip en secondes."
                                : "Saisissez le BPM d'origine du fichier audio.",
                            juce::MessageBoxIconType::QuestionIcon);
                        prompt->addTextEditor("valeur",
                            juce::String(result == 41 ? oldLength : 120.0, 2),
                            result == 41 ? "Secondes" : "BPM source");
                        prompt->addButton("Appliquer", 1);
                        prompt->addButton("Annuler", 0);
                        auto* dialog = prompt.release();
                        const bool tempoMode = result == 42;
                        juce::Component::SafePointer<MainComponent> editor(safeThis.getComponent());
                        dialog->enterModalState(true,
                            juce::ModalCallbackFunction::create(
                                [editor, trackIndex, sourceDuration, tempoMode, dialog](int answer)
                                {
                                    if (answer == 1 && editor != nullptr)
                                    {
                                        const auto input = dialog->getTextEditorContents("valeur").trim();
                                        const double value = input.getDoubleValue();
                                        if (input.isNotEmpty() && std::isfinite(value) && value > 0.0
                                            && value <= (tempoMode ? 999.0 : 86400.0))
                                        {
                                            const double targetLength = tempoMode
                                                ? sourceDuration * value / juce::jmax(1.0, editor->getTempoBpm())
                                                : value;
                                            editor->audioEngine.setAudioFileLengthSeconds(trackIndex, targetLength);
                                            editor->audioEngine.setTrackWarpEnabled(trackIndex, true);
                                            editor->audioEngine.resetTrackWarpMarkers(trackIndex);
                                            editor->repaint();
                                        }
                                    }
                                    delete dialog;
                                }), false);
                    }
                    else if (result == 40)
                    {
                        const auto buffer = safeThis->audioEngine.getAudioBufferSnapshot(trackIndex);
                        const double sourceRate = safeThis->audioEngine.getAudioBufferSampleRate(trackIndex);
                        if (buffer != nullptr && sourceRate > 0.0)
                        {
                            safeThis->audioEngine.setAudioFileLengthSeconds(trackIndex,
                                (double) buffer->getNumSamples() / sourceRate);
                            safeThis->audioEngine.resetTrackWarpMarkers(trackIndex);
                        }
                    }
                    safeThis->repaint();
                });
            return;
        }
        if (focusButton.getWidth() >= 45 && focusButton.contains(p))
        {
            if (audioSelectionActive && audioSelectionTrack == selectedTrack)
            {
                const double start = juce::jlimit(0.0, 1.0,
                    juce::jmin(audioSelectionStart, audioSelectionEnd));
                const double end = juce::jlimit(0.0, 1.0,
                    juce::jmax(audioSelectionStart, audioSelectionEnd));
                const double span = end - start;
                if (span > 0.0)
                {
                    audioDockZoom = juce::jlimit(1.0, 100000000.0, 1.0 / span);
                    audioDockScroll = juce::jlimit(0.0, 1.0 - 1.0 / audioDockZoom, start);
                }
            }
            repaint();
            return;
        }
        if (formatButton.contains(p))
        {
            showAudioDockTimeFormatDialog();
            return;
        }
        if (selectionBar.contains(p))
        {
            const int slotWidth = juce::jmax(1, selectionBar.getWidth() / 4);
            const int command = juce::jlimit(0, 3, (p.x - selectionBar.getX()) / slotWidth);
            if (command == 0)
            {
                audioSelectionTrack = selectedTrack;
                audioSelectionStart = 0.0;
                audioSelectionEnd = 1.0;
                audioSelectionActive = true;
            }
            else if (command == 1)
                audioSelectionActive = false;
            else if (command == 2 || command == 3)
            {
                const double visibleStart = snapAudioDockFraction(audioDockScroll);
                const double visibleEnd = snapAudioDockFraction(
                    juce::jmin(1.0, audioDockScroll + 1.0 / audioDockZoom));
                if (!audioSelectionActive || audioSelectionTrack != selectedTrack)
                {
                    audioSelectionStart = visibleStart;
                    audioSelectionEnd = visibleEnd;
                }
                audioSelectionTrack = selectedTrack;
                audioSelectionActive = true;
                if (command == 2) audioSelectionStart = visibleStart;
                else audioSelectionEnd = visibleEnd;
                if (audioSelectionStart > audioSelectionEnd)
                    std::swap(audioSelectionStart, audioSelectionEnd);
            }
            repaint();
            return;
        }
    }
    if (!dockCollapsed && !dockMixerMode && !dockStepSequencerMode
        && selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
        && audioEngine.hasAudioFile(selectedTrack) && !event.mods.isPopupMenu()
        && getAudioDockWaveBounds().contains(p))
    {
        const auto wave = getAudioDockWaveBounds();
        const auto navigationRail = juce::Rectangle<int>(wave.getX(), wave.getBottom() - 13,
            wave.getWidth(), 13);
        if (navigationRail.contains(p) && wave.getWidth() > 24)
        {
            const double visible = 1.0 / audioDockZoom;
            audioDockScroll = juce::jlimit(0.0, 1.0 - visible,
                (double)(p.x - wave.getX()) / wave.getWidth() - visible * 0.5);
            draggingAudioDockNavigator = true;
            repaint();
            return;
        }
        const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
        if (duration > 0.0 && std::isfinite(duration))
        {
            const double visible = 1.0 / audioDockZoom;
            const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
            // Capture dedicated dock-loop handles before Warp or audio selection.
            // Loop handles use the same zoomed waveform coordinates as paint().
            if (audioDockLoopEnabled && event.mods.isLeftButtonDown()
                && !event.mods.isAltDown())
            {
                const auto markerX = [&](double fraction)
                {
                    return wave.getX() + (int)std::lround(
                        (fraction - offset) / visible * wave.getWidth());
                };
                const int startDistance = std::abs(p.x - markerX(audioDockLoopStartFraction));
                const int endDistance = std::abs(p.x - markerX(audioDockLoopEndFraction));
                if (startDistance <= 9 || endDistance <= 9)
                {
                    draggingAudioDockLoopMarker = startDistance <= endDistance ? 1 : 2;
                    draggingAudioSelection = false;
                    draggingDockWarpMarker = -1;
                    setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                    return;
                }
            }
            const int count = audioEngine.getTrackWarpMarkerCount(selectedTrack);
            int nearest = -1, distance = 9;
            for (int i = 1; i < count - 1; ++i)
            {
                const double target = audioEngine.getTrackWarpMarkerTargetSeconds(selectedTrack, i);
                if (!std::isfinite(target)) continue;
                const int x = wave.getX() + (int)std::lround(
                    (target / duration - offset) / visible * wave.getWidth());
                const int d = std::abs(p.x - x);
                if (d < distance) { distance = d; nearest = i; }
            }
            if (nearest > 0 && event.mods.isLeftButtonDown() && !event.mods.isAltDown())
            {
                draggingDockWarpMarker = nearest;
                draggingDockWarpTrack = selectedTrack;
                setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
        }
        // Alt+left click sets the clip start; Alt+Shift+left click sets its end.
        // These markers are independent of the transient audio selection.
        if (event.mods.isAltDown() && event.mods.isLeftButtonDown())
        {
            restoreAudioDockClipBounds(selectedTrack);
            const double position = snapAudioDockFraction(audioDockFractionAt(p.x));
            if (event.mods.isShiftDown())
                audioClipEndFraction = juce::jmax(audioClipStartFraction, position);
            else
                audioClipStartFraction = juce::jmin(position, audioClipEndFraction);
            saveAudioDockClipBounds();
            repaint();
            return;
        }
        const double visible = 1.0 / audioDockZoom;
        const double offset = juce::jlimit(0.0, 1.0 - visible, audioDockScroll);
        restoreAudioDockClipBounds(selectedTrack);
        if (audioClipBoundaryTrack == selectedTrack && event.mods.isLeftButtonDown())
        {
            const int startX = wave.getX() + (int) std::lround(
                (audioClipStartFraction - offset) / visible * wave.getWidth());
            const int endX = wave.getX() + (int) std::lround(
                (audioClipEndFraction - offset) / visible * wave.getWidth());
            // At very small zoom levels both handles may overlap. Choose the
            // closest handle, rather than always capturing the start marker.
            const int startDistance = std::abs(p.x - startX);
            const int endDistance = std::abs(p.x - endX);
            if (startDistance <= 7 || endDistance <= 7)
                draggingAudioClipBoundary = startDistance <= endDistance ? 1 : 2;
            if (draggingAudioClipBoundary != 0)
            {
                setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
        }
        // Preserve boundary dragging even when Warp is enabled.
        // Ordinary clicks edit Warp; Cmd/Ctrl+drag selects audio.
        if (audioEngine.isTrackWarpEnabled(selectedTrack)
            && !event.mods.isCtrlDown() && !event.mods.isCommandDown())
        {
            audioSelectionActive = false;
            draggingAudioSelection = false;
            repaint();
            return;
        }
        audioSelectionDragHandle = 0;
        if (audioSelectionActive && audioSelectionTrack == selectedTrack)
        {
            const double left = juce::jmin(audioSelectionStart, audioSelectionEnd);
            const double right = juce::jmax(audioSelectionStart, audioSelectionEnd);
            const int leftX = wave.getX() + (int) std::lround((left - offset) / visible * wave.getWidth());
            const int rightX = wave.getX() + (int) std::lround((right - offset) / visible * wave.getWidth());
            if (std::abs(p.x - leftX) <= 7) audioSelectionDragHandle = 1;
            else if (std::abs(p.x - rightX) <= 7) audioSelectionDragHandle = 2;
            if (audioSelectionDragHandle != 0)
            {
                audioSelectionStart = left;
                audioSelectionEnd = right;
            }
        }
        audioSelectionTrack = selectedTrack;
        if (audioSelectionDragHandle == 0)
            audioSelectionStart = audioSelectionEnd = snapAudioDockFraction(audioDockFractionAt(p.x));
        audioSelectionActive = true;
        draggingAudioSelection = true;
        repaint();
        return;
    }
    if (!dockCollapsed && !event.mods.isPopupMenu()
        && !isLibertyMixConsoleVisible(this) && !isLibertyPerformVisible(this)
        && p.x >= 8 && p.x < 156)
    {
        const int relativeY = p.y - getMixerTop();
        for (int tab = 0; tab < 4; ++tab)
        {
            if (relativeY >= 12 + tab * 32 && relativeY < 40 + tab * 32)
            {
                activateDockTab(tab);
                return;
            }
        }
    }
    if (!dockCollapsed && !event.mods.isPopupMenu() && std::abs(p.y - getMixerTop()) <= 6)
    {
        draggingDockHeight = true;
        dockDragStartY = p.y;
        dockDragStartHeight = mixerHeight;
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        return;
    }
    // Dedicated draggable loop and punch handles on the ruler.
    if (!event.mods.isPopupMenu() && p.y >= transportHeight
        && p.y < getArrangeTop() && p.x >= trackHeaderWidth)
    {
        const auto markerX = [this](double t)
        {
            return trackHeaderWidth + (int)std::lround(t * getLibertyTimelinePixelsPerSecond());
        };
        const bool lowerRow = p.y >= transportHeight + 17;
        if (lowerRow)
        {
            if (punchInEnabled && std::abs(p.x - markerX(punchInSeconds)) <= 10)
                draggingRangeMarker = 3;
            else if (punchOutEnabled && std::abs(p.x - markerX(punchOutSeconds)) <= 10)
                draggingRangeMarker = 4;
        }
        else if (std::abs(p.x - markerX(loopStartSeconds)) <= 10)
            draggingRangeMarker = 1;
        else if (std::abs(p.x - markerX(loopEndSeconds)) <= 10)
            draggingRangeMarker = 2;
        else if (!lowerRow && loopEnabled && loopEndSeconds > loopStartSeconds
                 && p.x > markerX(loopStartSeconds) + 10
                 && p.x < markerX(loopEndSeconds) - 10)
        {
            // Grab the interior of the loop band to move both handles together.
            draggingRangeMarker = 5;
            loopDragAnchorSeconds = (double)(p.x - trackHeaderWidth)
                                    / getLibertyTimelinePixelsPerSecond();
            loopDragInitialStartSeconds = loopStartSeconds;
            loopDragInitialEndSeconds = loopEndSeconds;
        }
        if (draggingRangeMarker != 0) return;
    }
    // A generous hit target around the ruler locator starts a playhead drag.
    // Do not let clip selection or the generic ruler seek steal this gesture.
    if (!event.mods.isPopupMenu() && p.y >= transportHeight
        && p.y < getArrangeTop() && p.x >= trackHeaderWidth)
    {
        const double px = getLibertyTimelinePixelsPerSecond();
        const double markerX = trackHeaderWidth + playheadSeconds * px;
        if (std::abs((double)p.x - markerX) <= 15.0)
        {
            draggingPlayheadMarker = true;
            return;
        }
    }

    // Dedicated 14 px reorder grip: never steals REC, MON, pan or volume.
    if (!event.mods.isPopupMenu() && event.mods.isLeftButtonDown()
        && p.x >= 0 && p.x < 14 && p.y >= getArrangeTop() && p.y < getMixerTop())
    {
        const int logical = getArrangeTrackAtY(p.y);
        if (logical >= 0 && !isFolderTrackLocked(logical))
        {
            reconcileArrangeTrackOrder();
            draggingArrangeTrack = logical;
            arrangeDropDisplayRow = getDisplayRowForLogicalTrack(logical);
            selectedTrack = logical;
            repaint();
            return;
        }
    }

    // Handle the popup at the owning component, before clip/transport routing.
    // Child overlays may swallow the event, so TrackHeaderMixControls also
    // forwards right-clicks to this same menu entry point.
    if (event.mods.isPopupMenu() && p.x >= 0 && p.x < trackHeaderWidth
        && p.y >= getArrangeTop() && p.y < getMixerTop())
    {
        const int row = getArrangeTrackAtY(p.y);
        if (row >= 0 && row < getTotalArrangeTrackCount())
            showLibertyTrackHeaderColourMenu(*this, event.getScreenPosition(), row);
        return;
    }

    // Pattern clips take priority over timeline creation and editor shortcuts.
    // A second click is handled by mouseDoubleClick (rename), never by clip creation.
    if (p.x >= trackHeaderWidth && p.y >= getArrangeTop() && p.y < getMixerTop())
    {
        const int row = getArrangeTrackAtY(p.y);
        const int instrumentFirst = getAudioTrackCount() + getMidiTrackCount();
        const int instrumentIndex = row - instrumentFirst;
        if (instrumentIndex >= 0 && instrumentIndex < (int) instrumentStepSequencers.size())
        {
            auto& clips = instrumentStepSequencers[(size_t) instrumentIndex].timelineClips;
            const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
            for (int clipIndex = (int) clips.size() - 1; clipIndex >= 0; --clipIndex)
            {
                const auto& clip = clips[(size_t) clipIndex];
                const int left = trackHeaderWidth + (int) std::round(clip.startSeconds * pixelsPerSecond);
                const int width = juce::jmax(1, (int) std::round(clip.lengthSeconds * pixelsPerSecond));
                if (p.x < left || p.x >= left + width) continue;
                selectedTrack = row;
                if (event.getNumberOfClicks() == 1)
                {
                    draggedPatternInstrument = instrumentIndex;
                    draggedPatternClip = clipIndex;
                    dragStartMouseX = (float) p.x;
                    dragStartSeconds = clip.startSeconds;
                }
                else
                {
                    draggedPatternInstrument = -1;
                    draggedPatternClip = -1;
                }
                repaint();
                return;
            }
        }
    }
    // Four stable dock choices: Mixer, Piano Roll, Step Seq, Drum Sampler.
    const int dockTop = getMixerTop();
    const int instrumentFirst = getAudioTrackCount() + getMidiTrackCount();
    const bool selectedEditorTrack = selectedTrack >= getAudioTrackCount()
        && selectedTrack < instrumentFirst + getInstrumentTrackCount();
    const bool selectedInstrument = selectedTrack >= instrumentFirst
        && selectedTrack < instrumentFirst + getInstrumentTrackCount();
    if (juce::Rectangle<int>(174, dockTop + 44, 28, 28).contains(p))
    {
        openLibertyMidiEditor(*this);
        return;
    }
    if (selectedEditorTrack && juce::Rectangle<int>(174, dockTop + 76, 28, 28).contains(p))
    {
        showFloatingStepSequencer();
        return;
    }
    if (selectedInstrument && juce::Rectangle<int>(8, dockTop + 108, 148, 28).contains(p))
    {
        if (selectedInstrument)
        {
            floatingDrumSamplerSourceTrack = selectedTrack;
            // The Drum Sampler opens separately; keep the dock on the full mixer.
            dockMixerMode = true;
            dockStepSequencerMode = false;
            drumSamplerDockSelected = true;
            showFloatingDrumSamplerWindow(audioEngine,*this,getSelectedPianoInstrumentLane());
            repaint();
        }
        return;
    }
    if (selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
        && juce::Rectangle<int>(8,dockTop+76,148,28).contains(p))
    {
        dockFxMode=true;
        dockMixerMode=false;
        dockStepSequencerMode=false;
        repaint();
        return;
    }
    if (dockFxMode && selectedTrack >= 0 && selectedTrack < getAudioTrackCount())
    {
        const int cardWidth = 168, gap = 12;
        const int cardStartX = 254;
        const int cardY = dockTop + 68;
        const int dx = p.x - cardStartX;
        const int slot = dx >= 0 ? dx / (cardWidth + gap) : -1;
        if (slot >= 0 && slot < LibertyPluginHost::effectSlotsPerTrack
            && dx % (cardWidth + gap) < cardWidth
            && p.y >= cardY && p.y < cardY + 94
            && LibertyPluginHost::instance().hasEffectForTrackSlot(selectedTrack,slot))
        {
            LibertyPluginHost::instance().toggleEditorForTrackSlot(selectedTrack,slot);
            repaint();
            return;
        }
    }
    if (juce::Rectangle<int>(8, dockTop + 12, 148, 28).contains(p))
    {
        dockMixerMode = true;
        dockFxMode = false;
        dockStepSequencerMode = false;
        drumSamplerDockSelected = false;
        repaint();
        return;
    }
    if (juce::Rectangle<int>(8, dockTop + 44, 148, 28).contains(p))
    {
        if (selectedEditorTrack || (selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
                                    && audioEngine.hasAudioFile(selectedTrack)))
        {
            dockFxMode = false;
            dockMixerMode = false;
            dockStepSequencerMode = false;
            drumSamplerDockSelected = false;
            repaint();
        }
        return;
    }
    if (selectedEditorTrack && juce::Rectangle<int>(8, dockTop + 76, 148, 28).contains(p))
    {
        if (selectedEditorTrack)
        {
            dockMixerMode = false;
            dockStepSequencerMode = true;
            drumSamplerDockSelected = false;
            repaint();
        }
        return;
    }

    const int lowerDockInstrumentFirst = getAudioTrackCount() + getMidiTrackCount();
    const bool stepSequencerDockActive = selectedTrack >= lowerDockInstrumentFirst
                                      && selectedTrack < lowerDockInstrumentFirst + getInstrumentTrackCount();
    // Audio FX nameplates open the native editor of the corresponding slot.
    if (!dockCollapsed && selectedTrack >= 0 && selectedTrack < getAudioTrackCount()
        && p.x >= 8 && p.x < 202 && p.y >= getMixerTop() + 88)
    {
        const int slot = (p.y - getMixerTop() - 88) / 31;
        const int slotTop = getMixerTop() + 88 + slot * 31;
        if (slot >= 0 && slot < LibertyPluginHost::effectSlotsPerTrack
            && p.y < slotTop + 27 && p.y + 1 < getHeight() - 8
            && LibertyPluginHost::instance().hasEffectForTrackSlot(selectedTrack, slot))
        {
            LibertyPluginHost::instance().showEditorForTrackSlot(selectedTrack, slot);
            repaint();
            return;
        }
    }
    // Mixer strips take their own mouse events regardless of the selected track.
    // In particular, never let an audio strip click fall through to an editor.
    if (p.y >= getMixerTop() && dockMixerMode
        && event.getNumberOfClicks() >= 2
        && resetDockMixerFaderOnDoubleClick(event)) return;
    if (p.y >= getMixerTop() && dockMixerMode
        && handleMixerMouse(event)) return;

    const auto rewindButton = juce::Rectangle<int>(215, 38, 56, 28);
    const auto previousButton = juce::Rectangle<int>(277, 38, 56, 28);
    const auto playButton = juce::Rectangle<int>(339, 38, 56, 28);
    const auto nextButton = juce::Rectangle<int>(401, 38, 56, 28);
    const auto forwardButton = juce::Rectangle<int>(463, 38, 56, 28);

    const double secondsPerBeat = 60.0 / juce::jmax(1.0, tempoBpm) * (4.0 / (double) juce::jmax(1, timeSignatureDenominator));
    const double secondsPerMeasure = secondsPerBeat * (double) juce::jmax(1, timeSignatureNumerator);

    if (rewindButton.contains(p))
    {
        audioEngine.resetTransport();
        audioEngine.setPlaying(false);
        playheadSeconds = 0.0;
        isPlaying = false;
        repaint();
        return;
    }

    if (previousButton.contains(p))
    {
        const double currentTime = juce::jmax(0.0, audioEngine.getCurrentTimeSeconds());
        const double snapStep = getLibertySnapStepSeconds(tempoBpm);
        const double step = snapStep > 0.0 ? snapStep : secondsPerMeasure;
        const double newTime = juce::jmax(0.0, (std::ceil(currentTime / step - 1.0e-9) - 1.0) * step);
        audioEngine.setCurrentTimeSeconds(newTime);
        playheadSeconds = newTime;
        repaint();
        return;
    }

    if (playButton.contains(p))
    {
        isPlaying = !isPlaying;
        audioEngine.setPlaying(isPlaying);
        repaint();
        return;
    }

    if (nextButton.contains(p))
    {
        const double currentTime = juce::jmax(0.0, audioEngine.getCurrentTimeSeconds());
        const double snapStep = getLibertySnapStepSeconds(tempoBpm);
        const double step = snapStep > 0.0 ? snapStep : secondsPerMeasure;
        const double nextMeasure = (std::floor(currentTime / step + 1.0e-9) + 1.0) * step;
        audioEngine.setCurrentTimeSeconds(nextMeasure);
        playheadSeconds = nextMeasure;
        repaint();
        return;
    }

    if (forwardButton.contains(p))
    {
        double projectEnd = 0.0;
        for (int i = 0; i < audioEngine.getAudioTrackCount(); ++i)
            if (audioEngine.hasAudioFile(i))
                projectEnd = juce::jmax(projectEnd, audioEngine.getTrackStartSeconds(i) + audioEngine.getAudioFileLengthSeconds(i));
        const double snappedEnd = std::ceil(projectEnd / secondsPerMeasure - 1.0e-9) * secondsPerMeasure;
        audioEngine.setCurrentTimeSeconds(snappedEnd);
        playheadSeconds = snappedEnd;
        audioEngine.setPlaying(false);
        isPlaying = false;
        repaint();
        return;
    }

    if (juce::Rectangle<int>(925, 10, 120, 24).contains(p)) { openAudioSettings(); return; }

    constexpr int headerW = trackHeaderWidth, rulerH = 32;
    const int audioTrackCount = audioEngine.getAudioTrackCount();
    const int midiTrackCount = getMidiTrackCount();
    const int instrumentTrackCount = getInstrumentTrackCount();
    const int rowH = getLibertyTrackRowHeight();
    const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
    if (p.y >= 76 && p.y < 76 + rulerH && p.x >= headerW)
    {
        const double rawTime = juce::jmax(0.0, (double)(p.x - headerW) / pixelsPerSecond);
        const double snappedTime = snapLibertyTimelineTime(rawTime, tempoBpm);
        audioEngine.setCurrentTimeSeconds(snappedTime);
        playheadSeconds = snappedTime;
        repaint();
        return;
    }

    const bool instrumentDockSelected = selectedTrack >= getAudioTrackCount() + getMidiTrackCount()
        && selectedTrack < getAudioTrackCount() + getMidiTrackCount() + getInstrumentTrackCount();
    if (p.x >= 310 && p.y >= getMixerTop() + 44 && dockStepSequencerMode && instrumentDockSelected)
    {
        handleStepSequencerClick(p, juce::Rectangle<int>(310, getMixerTop() + 44, juce::jmax(0, getWidth() - 310), mixerHeight - 44));
        return;
    }
    const bool midiDockSelected = selectedTrack >= getAudioTrackCount()
        && selectedTrack < getAudioTrackCount() + getMidiTrackCount();
    if (p.x >= 310 && p.y >= getMixerTop() + 44 && dockStepSequencerMode && midiDockSelected)
    {
        clickMidiStepSequencer(p, juce::Rectangle<int>(310, getMixerTop() + 44, juce::jmax(0, getWidth() - 310), mixerHeight - 36));
        return;
    }

    // Native hit testing is the fallback for all track strips. Coordinates must
    // match TrackHeaderMixControls exactly; never use the obsolete +36 row.
    if (p.x < trackHeaderWidth && p.y >= getArrangeTop() && p.y < getMixerTop())
    {
        const int logicalRow = getArrangeTrackAtY(p.y);
        const int instrumentFirst = audioTrackCount + midiTrackCount;
        if (logicalRow >= 0 && (logicalRow < audioTrackCount ||
                                (logicalRow >= instrumentFirst && logicalRow < instrumentFirst + instrumentTrackCount)))
        {
            const bool audioLane = logicalRow < audioTrackCount;
            const int channel = audioLane ? logicalRow : logicalRow - instrumentFirst;
            const int rowY = getArrangeTrackTop(logicalRow);
            const int stripY = rowY + rowH - 30;
            if (!audioLane && juce::Rectangle<int>(108,rowY+7,46,24).contains(p))
            {
                armedInstrumentTrack = armedInstrumentTrack == channel ? -1 : channel;
                selectedTrack = logicalRow; repaint(); return;
            }
            if (!audioLane && juce::Rectangle<int>(158,rowY+7,48,24).contains(p))
            {
                monitoredInstrumentTrack = monitoredInstrumentTrack == channel ? -1 : channel;
                audioEngine.setMonitoredInstrumentTrack(monitoredInstrumentTrack);
                selectedTrack = logicalRow; repaint(); return;
            }
            // The JUCE TrackHeaderMixControls own Mute, Solo, Volume and Pan.
            // Legacy rectangles overlapped empty header space and changed gain
            // when selecting an instrument near SOLO.
            if (selectedTrack != logicalRow)
            {
                dockStepSequencerMode = false;
                dockMixerMode = true;
                drumSamplerDockSelected = false;
            }
            selectedTrack = logicalRow;
            repaint();
            return;
        }
    }

    const int track = getAudioTrackAtPosition(p);
    if (track >= 0)
    {
        if (selectedTrack != track) { dockStepSequencerMode = false; dockMixerMode = true; }
        selectedTrack = track;
        if (isPointInsideAudioClip(track, p))
        {
            const int tool = getLibertyActiveTool();
            const double clickTime = juce::jmax(0.0, (double)(p.x - headerW) / pixelsPerSecond);

            if (tool == 2) // SPLIT / COUPER
            {
                const auto id=audioEngine.getAudioClipId(track);
                if(audioEngine.splitArrangementAudioClip(track,id,clickTime))rebuildWaveformCache(track);
                repaint();
                return;
            }

            if (tool == 3) // ERASE / EFFACER
            {
                clearLibertyAudioClipResizeSource(audioEngine, track);
                audioEngine.clearAudioTrack(track);
                isPlaying = false;
                playheadSeconds = 0.0;
                trackSourceFiles[(size_t)track] = juce::File{};
                pendingAudioFileNames[(size_t)track].clear();
                pendingAudioLengths[(size_t)track] = 0.0;
                pendingAudioStartSeconds[(size_t)track] = 0.0;
                pendingAudioWarpStates[(size_t)track] = {};
                waveformMin[(size_t)track].clear();
                waveformMax[(size_t)track].clear();
                draggingClip = false;
                draggedTrack = -1;
                repaint();
                return;
            }

            if (tool == 8) // MUTE / MUET
            {
                audioEngine.setTrackMuted(track, !audioEngine.isTrackMuted(track));
                repaint();
                return;
            }

            // RESIZE and STRETCH are handled by the dedicated edge handles.
            if (tool == 4 || tool == 5)
            {
                draggingClip = false;
                draggedTrack = -1;
                repaint();
                return;
            }

            // SELECT keeps the validated clip move workflow unchanged.
            draggingClip = true;
            draggedTrack = track;
            dragStartMouseX = (float)p.x;
            dragStartSeconds = audioEngine.getTrackStartSeconds(track);
        }
        repaint();
        return;
    }

    // Select every dynamic MIDI and Instrument row, including after vertical scrolling.
    const int rowOffset = p.y - getArrangeTop();
    if (rowOffset >= 0 && p.y < getMixerTop())
    {
        const int logicalRow = getArrangeTrackAtY(p.y);
        const int midiFirst = audioTrackCount;
        const int instrumentFirst = midiFirst + midiTrackCount;
        const int totalRows = instrumentFirst + instrumentTrackCount;

        if (logicalRow >= midiFirst && logicalRow < totalRows)
        {
            if (selectedTrack != logicalRow) { dockStepSequencerMode = false; dockMixerMode = true; }
            selectedTrack = logicalRow;
            if (logicalRow >= instrumentFirst && p.x >= headerW)
            {
                const int instrumentIndex = logicalRow - instrumentFirst;
                if (instrumentIndex >= 0 && instrumentIndex < (int) instrumentStepSequencers.size())
                {
                    auto& clips = instrumentStepSequencers[(size_t) instrumentIndex].timelineClips;
                    for (int clipIndex = (int) clips.size() - 1; clipIndex >= 0; --clipIndex)
                    {
                        const auto& clip = clips[(size_t) clipIndex];
                        const int left = headerW + (int) std::round(clip.startSeconds * pixelsPerSecond);
                        const int width = juce::jmax(1, (int) std::round(clip.lengthSeconds * pixelsPerSecond));
                        if (p.x >= left && p.x < left + width)
                        {
                            draggedPatternInstrument = instrumentIndex;
                            draggedPatternClip = clipIndex;
                            dragStartMouseX = (float) p.x;
                            dragStartSeconds = clip.startSeconds;
                            repaint();
                            return;
                        }
                    }
                }
            }
            repaint();
            return;
        }
    }

    if (p.y >= 76 && p.y < getHeight() - 210 && p.x >= headerW)
    {
        const double rawTime = juce::jmax(0.0, (double)(p.x - headerW) / pixelsPerSecond);
        const double snappedTime = std::round(rawTime / secondsPerMeasure) * secondsPerMeasure;
        audioEngine.setCurrentTimeSeconds(snappedTime);
        playheadSeconds = snappedTime;
        repaint();
    }
}

void MainComponent::mouseDrag(const juce::MouseEvent& event)
{
    if(draggingTrackFolder.isNotEmpty())
    {
        const auto p=event.getEventRelativeTo(this).getPosition();
        dropTrackFolder={};folderDropZone=0;
        if(p.x>=0&&p.x<trackHeaderWidth)
        {
            const int r=getArrangeVisualAtY(p.y);
            if(r>=0)
            {
                const auto id=getArrangeVisualRows()[(size_t)r].folder;
                if(id.isNotEmpty()&&!trackFolders.isDescendant(id,draggingTrackFolder)&&!trackFolders.isLocked(id))
                {dropTrackFolder=id;const int y=p.y-getArrangeVisualTop(r);folderDropZone=y<9?-1:y>folderRowHeight-9?1:0;}
            }
        }
        repaint();return;
    }
    if (dragPolyGridPointer(event.getEventRelativeTo(this).getPosition()))
        return;
    if (draggingArrangeTrack >= 0)
    {
        const auto p = event.getEventRelativeTo(this).getPosition();
        const int hovered = getArrangeTrackAtY(juce::jlimit(getArrangeTop(), getMixerTop()-1, p.y));
        if (hovered >= 0)
            arrangeDropDisplayRow = getDisplayRowForLogicalTrack(hovered);
        repaint();
        return;
    }

    if (draggingAudioDockNavigator)
    {
        const auto wave = getAudioDockWaveBounds();
        if (wave.getWidth() > 24)
        {
            const double visible = 1.0 / audioDockZoom;
            const auto p = event.getEventRelativeTo(this).getPosition();
            audioDockScroll = juce::jlimit(0.0, 1.0 - visible,
                (double)(p.x - wave.getX()) / wave.getWidth() - visible * 0.5);
            repaint();
        }
        return;
    }

    if (draggingAudioDockLoopMarker != 0)
    {
        const double fraction = event.mods.isShiftDown()
            ? audioDockFractionAt(event.getEventRelativeTo(this).getPosition().x)
            : snapAudioDockFraction(audioDockFractionAt(event.getEventRelativeTo(this).getPosition().x));
        const double duration = audioEngine.getAudioFileLengthSeconds(selectedTrack);
        const double minimum = duration > 0.0 ? juce::jmin(0.5, 0.001 / duration) : 0.0;
        if (draggingAudioDockLoopMarker == 1)
            audioDockLoopStartFraction = juce::jlimit(0.0,
                juce::jmax(0.0, audioDockLoopEndFraction - minimum), fraction);
        else
            audioDockLoopEndFraction = juce::jlimit(
                juce::jmin(1.0, audioDockLoopStartFraction + minimum), 1.0, fraction);
        repaint();
        return;
    }
    if (draggingDockWarpMarker > 0 && draggingDockWarpTrack >= 0)
    {
        const double duration = audioEngine.getAudioFileLengthSeconds(draggingDockWarpTrack);
        const double raw = audioDockFractionAt(event.getEventRelativeTo(this).getPosition().x) * duration;
        const double target = event.mods.isShiftDown() ? raw : snapAudioDockWarpTime(raw, draggingDockWarpTrack);
        if (std::isfinite(target))
            audioEngine.moveTrackWarpMarker(draggingDockWarpTrack, draggingDockWarpMarker, target);
        repaint();
        return;
    }

    if (draggingAudioClipBoundary != 0)
    {
        const double fraction = snapAudioDockFraction(
            audioDockFractionAt(event.getEventRelativeTo(this).getPosition().x));
        if (draggingAudioClipBoundary == 1)
            audioClipStartFraction = juce::jmin(fraction, audioClipEndFraction);
        else
            audioClipEndFraction = juce::jmax(fraction, audioClipStartFraction);
        saveAudioDockClipBounds();
        repaint();
        return;
    }

    if (draggingAudioSelection)
    {
        const double fraction = snapAudioDockFraction(
            audioDockFractionAt(event.getEventRelativeTo(this).getPosition().x));
        if (audioSelectionDragHandle == 1) audioSelectionStart = juce::jmin(fraction, audioSelectionEnd);
        else if (audioSelectionDragHandle == 2) audioSelectionEnd = juce::jmax(fraction, audioSelectionStart);
        else audioSelectionEnd = fraction;
        repaint();
        return;
    }
    if (draggingDockHeight)
    {
        const int maximumHeight = juce::jmax(246, getHeight() - getArrangeTop() - 110);
        mixerHeight = juce::jlimit(180, maximumHeight,
            dockDragStartHeight + dockDragStartY - event.getPosition().y);
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        resized();
        repaint();
        return;
    }
    if (draggingRangeMarker != 0)
    {
        const double seconds = snapLibertyTimelineTime(
            juce::jmax(0.0, ((double)event.position.x - trackHeaderWidth)
                              / getLibertyTimelinePixelsPerSecond()), tempoBpm);
        const double minimum = 0.01;
        if (draggingRangeMarker == 5)
        {
            // Snap the translated start only; preserve the original duration.
            const double delta = ((double)event.position.x - trackHeaderWidth)
                                 / getLibertyTimelinePixelsPerSecond() - loopDragAnchorSeconds;
            const double nextStart = snapLibertyTimelineTime(
                juce::jmax(0.0, loopDragInitialStartSeconds + delta), tempoBpm);
            loopStartSeconds = nextStart;
            loopEndSeconds = nextStart + (loopDragInitialEndSeconds - loopDragInitialStartSeconds);
            repaint();
            return;
        }
        switch (draggingRangeMarker)
        {
            case 1: loopStartSeconds = juce::jmin(seconds, loopEndSeconds - minimum); break;
            case 2: loopEndSeconds = juce::jmax(seconds, loopStartSeconds + minimum); break;
            case 3: punchInSeconds = juce::jmin(seconds, punchOutSeconds - minimum); break;
            case 4: punchOutSeconds = juce::jmax(seconds, punchInSeconds + minimum); break;
            default: break;
        }
        repaint();
        return;
    }
    if (draggingPlayheadMarker)
    {
        const double rawTime = juce::jmax(0.0, ((double)event.position.x - trackHeaderWidth)
                                              / getLibertyTimelinePixelsPerSecond());
        const double nextTime = snapLibertyTimelineTime(rawTime, tempoBpm);
        audioEngine.setCurrentTimeSeconds(nextTime);
        playheadSeconds = nextTime;
        repaint();
        return;
    }

    if (headerGainDragTrack >= 0)
    {
        const int audioCount = getAudioTrackCount();
        const int firstInstrument = audioCount + getMidiTrackCount();
        const bool audio = headerGainDragTrack < audioCount;
        const int channel = audio ? headerGainDragTrack : headerGainDragTrack - firstInstrument;
        const float gain = 2.0f * juce::jlimit(0.0f,1.0f,(float)(event.position.x-94)/98.0f);
        if (audio && channel >= 0 && channel < audioCount) audioEngine.setTrackGain(channel,gain);
        else if (!audio && channel >= 0 && channel < getInstrumentTrackCount()) audioEngine.setInstrumentTrackGain(channel,gain);
        repaint(); return;
    }
    if (draggingStepSequencerPattern)
    {
        repaint();
        return;
    }
    if (draggedPatternInstrument >= 0 && draggedPatternClip >= 0)
    {
        if (draggedPatternInstrument < (int) instrumentStepSequencers.size())
        {
            auto& clips = instrumentStepSequencers[(size_t) draggedPatternInstrument].timelineClips;
            if (draggedPatternClip < (int) clips.size())
            {
                const double deltaSeconds = ((double) event.position.x - (double) dragStartMouseX)
                                            / getLibertyTimelinePixelsPerSecond();
                const double target = juce::jmax(0.0, dragStartSeconds + deltaSeconds);
                // Snap by integer MIDI ticks so dragging and tempo changes share
                // the same musical coordinate system (1/16 = 240 ticks).
                constexpr auto sixteenthTicks = MidiEngine::ticksPerQuarterNote / 4;
                const auto targetTick = juce::jmax<std::int64_t>(
                    0, MidiEngine::secondsToTick(target, tempoBpm));
                const auto snappedTick = ((targetTick + sixteenthTicks / 2) / sixteenthTicks)
                                         * sixteenthTicks;
                clips[(size_t) draggedPatternClip].startSeconds =
                    MidiEngine::tickToSeconds(snappedTick, tempoBpm);
                repaint();
            }
        }
        return;
    }
    if (draggingClip && draggedTrack >= 0)
    {
        const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
        const double deltaSeconds = ((double)event.position.x - (double)dragStartMouseX) / pixelsPerSecond;
        audioEngine.setTrackStartSeconds(draggedTrack, juce::jmax(0.0, dragStartSeconds + deltaSeconds)); repaint(); return;
    }
    handleMixerMouse(event);
}

void MainComponent::mouseUp(const juce::MouseEvent& event)
{
    if(draggingTrackFolder.isNotEmpty())
    {
        const auto source=draggingTrackFolder,target=dropTrackFolder;const int zone=folderDropZone;
        draggingTrackFolder={};dropTrackFolder={};folderDropZone=0;
        if(event.getDistanceFromDragStart()>=5&&target.isNotEmpty())trackFolders.dropFolder(source,target,zone);
        refreshTrackFolderLayout();return;
    }
    if (endPolyGridPointer()) return;
    if (draggingArrangeTrack >= 0)
    {
        const int movedTrack = draggingArrangeTrack;
        const int target = arrangeDropDisplayRow;
        draggingArrangeTrack = -1;
        arrangeDropDisplayRow = -1;
        const auto dropPoint=event.getEventRelativeTo(this).getPosition();
        const auto folderId=dropPoint.x>=0&&dropPoint.x<trackHeaderWidth?getArrangeFolderAtY(dropPoint.y):juce::String();
        if(event.getDistanceFromDragStart()>=5&&folderId.isNotEmpty())
        {
            const auto key=LibertyTrackFolders::fromLogical(movedTrack,getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());
            trackFolders.assign(folderId,key,getAudioTrackCount(),getMidiTrackCount(),getInstrumentTrackCount());
            refreshTrackFolderLayout();
            return;
        }
        if (event.getDistanceFromDragStart() >= 5 && moveArrangeTrackToDisplayRow(movedTrack,target))
        {
            // ARRANGEMENT is authoritative when it reorders a lane directly.
            // The next mixer refresh follows it; no audio or plug-in indices move.
            mixerStripOrder.clear();
            refreshLibertyRecordingTrackLayout(this);
            refreshLibertyTrackHeaderMixLayout(this);
            refreshLibertyMixConsole(this);
        }
        repaint();
        return;
    }

    if (draggingAudioDockNavigator)
    {
        draggingAudioDockNavigator = false;
        repaint();
        return;
    }

    if (draggingAudioDockLoopMarker != 0)
    {
        draggingAudioDockLoopMarker = 0;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
        return;
    }
    if (draggingDockWarpMarker > 0)
    {
        draggingDockWarpMarker = -1;
        draggingDockWarpTrack = -1;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
        return;
    }

    if (draggingAudioClipBoundary != 0)
    {
        const double fraction = snapAudioDockFraction(
            audioDockFractionAt(event.getEventRelativeTo(this).getPosition().x));
        if (draggingAudioClipBoundary == 1)
            audioClipStartFraction = juce::jmin(fraction, audioClipEndFraction);
        else
            audioClipEndFraction = juce::jmax(fraction, audioClipStartFraction);
        saveAudioDockClipBounds();
        draggingAudioClipBoundary = 0;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
        return;
    }

    if (draggingAudioSelection)
    {
        const double fraction = snapAudioDockFraction(
            audioDockFractionAt(event.getEventRelativeTo(this).getPosition().x));
        if (audioSelectionDragHandle == 1) audioSelectionStart = juce::jmin(fraction, audioSelectionEnd);
        else if (audioSelectionDragHandle == 2) audioSelectionEnd = juce::jmax(fraction, audioSelectionStart);
        else audioSelectionEnd = fraction;
        draggingAudioSelection = false;
        repaint();
        return;
    }
    if (draggingDockHeight)
    {
        draggingDockHeight = false;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        return;
    }
    if (draggingRangeMarker != 0)
    {
        draggingRangeMarker = 0;
        return;
    }
    if (draggingPlayheadMarker)
    {
        draggingPlayheadMarker = false;
        return;
    }

    if (headerGainDragTrack >= 0) { headerGainDragTrack = -1; return; }
    if (draggingStepSequencerPattern)
    {
        const auto p = event.getPosition();
        // A pattern drop must originate from an actual drag. A plain click,
        // including either click of a double-click, must not create a clip.
        if (event.getDistanceFromDragStart() < 5)
        {
            draggingStepSequencerPattern = false;
            draggedStepSequencerInstrument = -1;
            repaint();
            return;
        }
        const int rowH = getLibertyTrackRowHeight();
        const int rowOffset = p.y - getArrangeTop();
        if (rowOffset >= 0 && p.y < getMixerTop() && p.x >= trackHeaderWidth)
        {
            const int logicalRow = getArrangeTrackAtY(p.y);
            const int midiLane = logicalRow - getAudioTrackCount();
            const int instrumentLane = midiLane - getMidiTrackCount();
            if ((midiLane >= 0 && midiLane < getMidiTrackCount())
                || (instrumentLane >= 0 && instrumentLane < getInstrumentTrackCount()))
            {
                const double dropTime = juce::jmax(0.0, (double)(p.x - trackHeaderWidth) / getLibertyTimelinePixelsPerSecond());
                const double oldPlayhead = playheadSeconds;
                playheadSeconds = dropTime;
                if (midiLane >= 0 && midiLane < getMidiTrackCount())
                    commitInstrumentStepSequencerToMidiClip(draggedStepSequencerInstrument, midiLane);
                else if (instrumentLane == draggedStepSequencerInstrument)
                    createInstrumentPatternClip(instrumentLane);
                playheadSeconds = oldPlayhead;
            }
        }
        draggingStepSequencerPattern = false;
        draggedStepSequencerInstrument = -1;
        repaint();
        return;
    }
    if (draggedPatternInstrument >= 0 && draggedPatternClip >= 0
        && event.getDistanceFromDragStart() >= 3)
        publishInstrumentArrangementClips(draggedPatternInstrument);
    draggedPatternInstrument = -1;
    draggedPatternClip = -1;
    draggingClip = false;
    draggedTrack = -1;
}
