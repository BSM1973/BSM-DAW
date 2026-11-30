#include "LibertyDeferredUi.h"
#define private public
#include "MainComponent.h"
#undef private

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <vector>
#include <map>
#include <memory>

double getLibertyTimelinePixelsPerSecond() noexcept;
bool isLibertyMixConsoleVisible(MainComponent*);
int getLibertyTrackRowHeight() noexcept;

namespace
{
constexpr int colourDefault = 0;
constexpr int headerW = 210;
constexpr int rulerH = 32;
constexpr std::array<juce::uint32, 33> palette {
    0xff31506a, // Default
    0xff3b82f6, 0xff22c55e, 0xffeab308, 0xfff97316,
    0xffef4444, 0xffa855f7, 0xffec4899, 0xff14b8a6,
    0xff60a5fa, 0xff84cc16, 0xfffacc15, 0xfffb923c,
    0xfff87171, 0xffc084fc, 0xfff472b6, 0xff2dd4bf,
    0xff1d4ed8, 0xff15803d, 0xffa16207, 0xffc2410c,
    0xffb91c1c, 0xff7e22ce, 0xffbe185d, 0xff0f766e,
    0xff93c5fd, 0xffbbf7d0, 0xfffde68a, 0xfffed7aa,
    0xfffecaca, 0xffe9d5ff, 0xfffbcfe8, 0xff99f6e4
};

juce::String colourName(int id)
{
    if (id == 0) return juce::String::fromUTF8("Défaut");
    return juce::String::fromUTF8("Couleur ") + juce::String(id);
}

// A single JUCE component owns all 32 swatches: no overlapping child controls.
class ColourGridPalette final : public juce::Component
{
public:
    ColourGridPalette(int selected, std::function<void(int)> callback)
        : selectedId(juce::jlimit(0, 32, selected)), onSelect(std::move(callback))
    {
        setOpaque(true);
        setSize(346, 306);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff15232d));
        g.setColour(juce::Colour(0xff293e4b));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 9.0f, 1.0f);
        g.setColour(juce::Colour(0xff5ad6df));
        g.fillRoundedRectangle(16.0f, 15.0f, 4.0f, 25.0f, 2.0f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(16.0f, juce::Font::bold));
        g.drawText("COULEUR DE PISTE", 29, 14, 295, 26, juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff9eb6c4));
        g.setFont(juce::Font(12.0f));
        g.drawText("32 couleurs", 17, 47, 200, 18, juce::Justification::centredLeft);

        for (int i = 0; i < 32; ++i)
        {
            const auto rect = swatch(i);
            g.setColour(juce::Colour(palette[(size_t)i + 1]));
            g.fillRoundedRectangle(rect.toFloat(), 5.0f);
            if (selectedId == i + 1)
            {
                g.setColour(juce::Colours::white);
                g.drawRoundedRectangle(rect.expanded(2).toFloat(), 7.0f, 2.0f);
            }
        }
        g.setColour(juce::Colour(0xff293e4b));
        g.fillRoundedRectangle(17.0f, 264.0f, 312.0f, 29.0f, 5.0f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(12.0f));
        g.drawText(juce::String::fromUTF8("Couleur par défaut"),
                   17, 264, 312, 29, juce::Justification::centred);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        for (int i = 0; i < 32; ++i)
            if (swatch(i).contains(p))
            {
                onSelect(i + 1);
                return;
            }
        if (juce::Rectangle<int>(17, 264, 312, 29).contains(p))
            onSelect(0);
    }

private:
    static juce::Rectangle<int> swatch(int i)
    {
        return { 17 + (i % 8) * 40, 78 + (i / 8) * 43, 32, 32 };
    }
    int selectedId;
    std::function<void(int)> onSelect;
};

std::unique_ptr<ColourGridPalette> activeColourPalette;
void showColourGrid(juce::Point<int> screenPoint, int selectedId, std::function<void(int)> onSelect)
{
    if (activeColourPalette != nullptr)
    {
        activeColourPalette->setVisible(false);
        activeColourPalette.reset();
    }
    activeColourPalette = std::make_unique<ColourGridPalette>(selectedId,
        [onSelect = std::move(onSelect)](int id)
        {
            onSelect(id);
            juce::MessageManager::callAsync([]
            {
                if (activeColourPalette != nullptr)
                {
                    activeColourPalette->setVisible(false);
                    activeColourPalette.reset();
                }
            });
        });
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForPoint(screenPoint);
    if (display != nullptr)
    {
        const auto area = display->userArea;
        screenPoint.x = juce::jlimit(area.getX(), juce::jmax(area.getX(), area.getRight() - activeColourPalette->getWidth()), screenPoint.x);
        screenPoint.y = juce::jlimit(area.getY(), juce::jmax(area.getY(), area.getBottom() - activeColourPalette->getHeight()), screenPoint.y);
    }
    activeColourPalette->setTopLeftPosition(screenPoint);
    activeColourPalette->addToDesktop(juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowHasDropShadow);
    activeColourPalette->setAlwaysOnTop(true);
    activeColourPalette->setVisible(true);
    activeColourPalette->toFront(false);
}

std::vector<int> colourIds;
std::vector<juce::String> trackNames;
void ensureTrackMetadata(int count){if(count<0)count=0;if((int)colourIds.size()<count)colourIds.resize((size_t)count,0);if((int)trackNames.size()<count)trackNames.resize((size_t)count);}


juce::String defaultTrackName(const MainComponent& owner,int track)
{
    const int a=owner.getAudioTrackCount(),m=owner.getMidiTrackCount(),n=owner.getInstrumentTrackCount();
    if(track>=0&&track<a)return "Audio "+juce::String(track+1);
    if(track<a+m)return "MIDI "+juce::String(track-a+1);
    if(track<a+m+n)return "Instrument "+juce::String(track-a-m+1);
    return {};
}
juce::String effectiveTrackName(const MainComponent& owner,int track)
{
    const int total=owner.getTotalArrangeTrackCount();ensureTrackMetadata(total);
    if(track<0||track>=total)return {};
    return trackNames[(size_t)track].isNotEmpty()?trackNames[(size_t)track]:defaultTrackName(owner,track);
}

juce::Colour colourForId(int id)
{
    if (id <= 0 || id >= (int)palette.size()) return juce::Colour(palette[0]);
    return juce::Colour(palette[(size_t)id]);
}

class TrackColourController final : public juce::Component, private juce::Timer
{
public:
    explicit TrackColourController(MainComponent& ownerIn) : owner(ownerIn), listener(*this)
    {
        setInterceptsMouseClicks(false, true);
        owner.addAndMakeVisible(this);
        toFront(false);
        owner.addMouseListener(&listener, true);
        // Also receive clicks on overlay controls and other nested header components.

        renameEditor.setVisible(false);
        renameEditor.setSelectAllWhenFocused(true);
        renameEditor.setReturnKeyStartsNewLine(false);
        renameEditor.setEscapeAndReturnKeysConsumed(false);
        renameEditor.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff161a20));
        renameEditor.setColour(juce::TextEditor::textColourId, juce::Colours::white);
        renameEditor.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff63c7e8));
        renameEditor.onReturnKey = [this] { finishRename(true); };
        renameEditor.onEscapeKey = [this] { finishRename(false); };
        renameEditor.onFocusLost = [this] { if (editingTrack >= 0) finishRename(true); };
        addAndMakeVisible(renameEditor);
        renameEditor.setVisible(false);
        startTimerHz(8);
    }

    ~TrackColourController() override { shutdown(); }

    void shutdown()
    {
        if (shutDown) return;
        shutDown = true;
        stopTimer();
        renameEditor.onReturnKey = nullptr;
        renameEditor.onEscapeKey = nullptr;
        renameEditor.onFocusLost = nullptr;
        owner.removeMouseListener(&listener);
        setVisible(false);
    }

    void paint(juce::Graphics& g) override
    {
        // The arrangement colour/name overlay must never paint on top of
        // the full-screen mixer. This also fixes instrument name/color edits
        // which were visually hidden by its periodic toFront() calls.
        if(isLibertyMixConsoleVisible(&owner))return;
        // Track overlays belong strictly to the arranger viewport. Never allow
        // dynamic rows to paint over the fixed mixer at the bottom.
        g.reduceClipRegion(juce::Rectangle<int>(0, owner.getArrangeTop(), getWidth(),
                                                juce::jmax(0, owner.getMixerTop()-owner.getArrangeTop())));
        const double pixelsPerSecond = getLibertyTimelinePixelsPerSecond();
        const int totalTracks=owner.getTotalArrangeTrackCount(); ensureTrackMetadata(totalTracks);
        for (int i = 0; i < totalTracks; ++i)
        {
            const int id = colourIds[(size_t)i];
            const auto colour = colourForId(id);
            const int rowY=owner.getArrangeTrackTop(i),rowH=owner.getArrangeTrackHeight(i);
            if(rowY<owner.getArrangeTop()||rowY>=owner.getMixerTop())continue;
            const auto header = juce::Rectangle<int>(0, rowY, headerW, rowH);
            const int indent=juce::jmin(4,owner.getArrangeTrackDepth(i))*8;

            if (id != colourDefault)
            {
                g.setColour(colour.withAlpha(0.24f));
                g.fillRect(header);
                g.setColour(colour.withAlpha(0.95f));
                g.fillRect(header.getX(), header.getY(), 5, header.getHeight());
                g.fillRect(header.getX(), header.getY(), header.getWidth(), 3);

                if (i < owner.getAudioTrackCount() && owner.audioEngine.hasAudioFile(i))
                {
                    const int clipX = headerW + (int)std::round(owner.audioEngine.getTrackStartSeconds(i) * pixelsPerSecond);
                    const int clipW = juce::jmax(1, (int)std::round(owner.audioEngine.getAudioFileLengthSeconds(i) * pixelsPerSecond));
                    const auto clip = juce::Rectangle<int>(clipX, rowY + 4, clipW, rowH - 8);
                    g.setColour(colour.withAlpha(0.20f));
                    g.fillRoundedRectangle(clip.toFloat(), 5.0f);
                    g.setColour(colour.withAlpha(0.95f));
                    g.drawRoundedRectangle(clip.toFloat(), 5.0f, 2.0f);
                }
                if (i < owner.getAudioTrackCount())
                {
                    const int mixerTop = owner.getHeight() - 210;
                    const auto strip = juce::Rectangle<int>(220 + i * 125, mixerTop + 12, 116, 188);
                    g.setColour(colour.withAlpha(0.12f));
                    g.fillRoundedRectangle(strip.toFloat(), 5.0f);
                    g.setColour(colour.withAlpha(0.95f));
                    g.fillRoundedRectangle((float)strip.getX(), (float)strip.getY(), (float)strip.getWidth(), 5.0f, 2.0f);
                    g.drawRoundedRectangle(strip.toFloat(), 5.0f, 1.5f);
                }
            }

            if (editingTrack != i)
            {
                const auto titleArea = juce::Rectangle<int>(8, rowY + 6, 96, 24);
                if(indent>0){g.setColour(juce::Colour(0xff80a9b5));g.drawVerticalLine(9,(float)rowY+4,(float)rowY+30);}
                g.setColour(juce::Colour(0xff1e232a));
                g.fillRect(titleArea);
                if (id != colourDefault)
                {
                    g.setColour(colour.withAlpha(0.20f));
                    g.fillRect(titleArea);
                }
                g.setColour(juce::Colours::white);
                g.setFont(juce::Font(13.0f, juce::Font::bold));
                g.drawFittedText(effectiveTrackName(owner,i), titleArea.withTrimmedLeft(indent).reduced(4,0), juce::Justification::centredLeft,1);
            }

            if (i < owner.getAudioTrackCount())
            {
                const int mixerTop = owner.getHeight() - 210;
                const auto mixerTitle = juce::Rectangle<int>(224 + i * 125, mixerTop + 18, 108, 20);
                g.setColour(juce::Colour(0xff171b20));
                g.fillRect(mixerTitle);
                if (id != colourDefault)
                {
                    g.setColour(colour.withAlpha(0.16f));
                    g.fillRect(mixerTitle);
                }
                g.setColour(juce::Colours::white);
                g.setFont(juce::Font(11.0f, juce::Font::bold));
                g.drawText(effectiveTrackName(owner,i), mixerTitle, juce::Justification::centred, true);
            }
        }
    }

private:
    class OwnerMouseListener final : public juce::MouseListener
    {
    public:
        explicit OwnerMouseListener(TrackColourController& c) : controller(c) {}
        void mouseDown(const juce::MouseEvent& event) override
        {
            // The arrangement editor must never activate behind the mixer.
            if(isLibertyMixConsoleVisible(&controller.owner))return;
            const auto relative = event.getEventRelativeTo(&controller.owner);
            if (event.mods.isPopupMenu())
            {
                controller.showColourMenu(relative);
                return;
            }
            if (event.getNumberOfClicks() >= 2)
                controller.beginRename(relative.getPosition());
        }
    private:
        TrackColourController& controller;
    };

    void beginRename(juce::Point<int> point)
    {
        if (point.x < 8 || point.x > 104) return;
        const int track=owner.getArrangeTrackAtY(point.y);
        const int localY=point.y-owner.getArrangeTrackTop(track);
        const int totalTracks=owner.getTotalArrangeTrackCount(); ensureTrackMetadata(totalTracks);
        if (track < 0 || track >= totalTracks || localY < 4 || localY > 32) return;

        if (editingTrack >= 0) finishRename(true);
        editingTrack = track;
        renameEditor.setText(effectiveTrackName(owner,track), false);
        renameEditor.setBounds(8, owner.getArrangeTrackTop(track)+6, 96, 24);
        renameEditor.setVisible(true);
        renameEditor.toFront(true);
        renameEditor.grabKeyboardFocus();
        renameEditor.selectAll();
        repaint();
    }

    void finishRename(bool commit)
    {
        if (editingTrack < 0) return;
        const int track = editingTrack;
        editingTrack = -1;
        if (commit)
        {
            auto text = renameEditor.getText().trim();
            if (text.isEmpty()) text = defaultTrackName(owner,track);
            if (text.length() > 32) text = text.substring(0, 32);
            trackNames[(size_t)track] = text;
        }
        renameEditor.setVisible(false);
        owner.grabKeyboardFocus();
        repaint();
        owner.repaint();
    }

    void showColourMenu(const juce::MouseEvent& event)
    {
        const auto p = event.getPosition();
        if (p.x < 0 || p.x >= headerW || p.y >= owner.getMixerTop()) return;
        const int track=owner.getArrangeTrackAtY(p.y);
        const int totalTracks=owner.getTotalArrangeTrackCount(); ensureTrackMetadata(totalTracks);
        if (track < 0 || track >= totalTracks) return;

        owner.selectedTrack=track;
        owner.repaint();

        juce::Component::SafePointer<MainComponent> safeOwner(&owner);
        juce::Component::SafePointer<TrackColourController> safeController(this);
        showColourGrid(event.getScreenPosition(), colourIds[(size_t)track],
            [safeOwner, safeController, track](int id)
            {
                if (safeOwner == nullptr) return;
                ensureTrackMetadata(track + 1);
                colourIds[(size_t)track] = juce::jlimit(0, 32, id);
                // Repaint the overlay that actually draws track colours.
                if (safeController != nullptr)
                {
                    safeController->toFront(false);
                    safeController->repaint();
                }
                safeOwner->repaint();
            });
    }

    void resized() override
    {
        if (editingTrack >= 0)
        {
            const int y=owner.getArrangeTrackTop(editingTrack);
            if(y<owner.getArrangeTop()||y+30>owner.getMixerTop())finishRename(true);
            else renameEditor.setBounds(8,y+6,96,24);
        }
    }

    void timerCallback() override
    {
        if (shutDown) return;
        if(isLibertyMixConsoleVisible(&owner))
        {
            // Do not bring the Arrangement overlay above the mixer every 125ms.
            // Restore it automatically when the Arrangement becomes active.
            if(editingTrack>=0)finishRename(true);
            if(isVisible())setVisible(false);
            return;
        }
        if(!isVisible())setVisible(true);
        const auto wantedBounds = owner.getLocalBounds();
        if (getBounds() != wantedBounds)
            setBounds(wantedBounds);
        else
            resized();
        // Track header widgets are created/reordered after this overlay.
        // Keep the colour layer above them while leaving mouse input to controls.
        toFront(false);
        repaint();
        if (editingTrack >= 0)
            renameEditor.toFront(true);
    }

    MainComponent& owner;
    OwnerMouseListener listener;
    juce::TextEditor renameEditor;
    int editingTrack = -1;
    bool shutDown = false;
};

std::map<MainComponent*, std::unique_ptr<TrackColourController>> controllers;

class TrackColourBootstrap final : private juce::Timer
{
public:
    TrackColourBootstrap() { startTimerHz(10); }
    ~TrackColourBootstrap() override { shutdown(); }

    void shutdown()
    {
        stopTimer();
        for (auto& entry : controllers)
            if (entry.second != nullptr) entry.second->shutdown();
        controllers.clear();
    }

private:
    void timerCallback() override
    {
        auto& desktop = juce::Desktop::getInstance();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
            if (auto* window = dynamic_cast<juce::DocumentWindow*>(desktop.getComponent(i)))
                if (auto* main = dynamic_cast<MainComponent*>(window->getContentComponent()))
                    if (controllers.find(main) == controllers.end())
                    {
                        controllers.emplace(main, std::make_unique<TrackColourController>(*main));
                        stopTimer();
                        return;
                    }
    }
};

LibertyDeferredUi::Deferred<TrackColourBootstrap> trackColourBootstrap;
}

int getLibertyTrackColourId(int track)
{
    if (track < 0) return 0; ensureTrackMetadata(track+1);
    return colourIds[(size_t)track];
}

void setLibertyTrackColourId(int track, int colourId)
{
    if (track < 0) return; ensureTrackMetadata(track+1);
    colourIds[(size_t)track] = juce::jlimit(0, (int)palette.size() - 1, colourId);
}

void showLibertyTrackHeaderColourMenu(MainComponent& owner, juce::Point<int> screenPoint, int track)
{
    const int total = owner.getTotalArrangeTrackCount();
    if (track < 0 || track >= total) return;
    ensureTrackMetadata(total);
    owner.selectedTrack = track;
    owner.repaint();
    juce::Component::SafePointer<MainComponent> safeOwner(&owner);
    showColourGrid(screenPoint, colourIds[(size_t)track],
        [safeOwner, track](int id)
        {
            if (safeOwner == nullptr) return;
            ensureTrackMetadata(track + 1);
            colourIds[(size_t)track] = juce::jlimit(0, 32, id);
            auto controller = controllers.find(safeOwner.getComponent());
            if (controller != controllers.end() && controller->second != nullptr)
            {
                controller->second->toFront(false);
                controller->second->repaint();
            }
            safeOwner->repaint();
        });
}

// Prepare capacity before the audio graph changes. Final publication uses
// non-allocating swaps; MIDI/instrument metadata is shifted by stable lane.
void reserveLibertyNativeTrackMetadata(int total){ensureTrackMetadata(total);}
void publishLibertyNativeTrackMetadata(std::vector<int>& colours,std::vector<juce::String>& names) noexcept
{colourIds.swap(colours);trackNames.swap(names);}
void resetLibertyTrackColours() { std::fill(colourIds.begin(),colourIds.end(),0); }

juce::String getLibertyTrackName(int track) { if(track<0)return {};ensureTrackMetadata(track+1);return trackNames[(size_t)track]; }

void setLibertyTrackName(int track, const juce::String& name)
{
    if (track < 0) return; ensureTrackMetadata(track+1);
    auto clean = name.trim();
    if (clean.length() > 32) clean = clean.substring(0, 32);
    trackNames[(size_t)track] = clean;
}

void resetLibertyTrackNames()
{
    for (auto& name : trackNames) name.clear();
}

// The mixer calls the exact Arrangement palette: one set of 32 swatches,
 // with its existing monitor-edge clamping and single active popup.
juce::Colour libertySharedTrackColour(int colourId)
{
    return colourForId(juce::jlimit(0,32,colourId));
}
void showLibertyMixerColourPalette(juce::Point<int> screenPoint,int selectedId,
                                  std::function<void(int)> onSelect)
{
    showColourGrid(screenPoint,selectedId,std::move(onSelect));
}

void shutdownLibertyTrackColourInteraction()
{
    trackColourBootstrap->shutdown();
}
