#include "LibertyDeferredUi.h"
#define private public
#include "MainComponent.h"
#undef private

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>

bool commitLibertyAudioClipResize(MainComponent& owner,
                                  int trackIndex,
                                  double requestedStartSeconds,
                                  double requestedLengthSeconds,
                                  bool preservePitchStretch,
                                  bool resizeLeft,
                                  juce::String& error);

double getLibertyTimelinePixelsPerSecond() noexcept;
int getLibertyTrackRowHeight() noexcept;
bool isLibertySnapEnabled() noexcept;
double getLibertySnapSeconds(double tempoBpm) noexcept;
int getLibertyActiveTool();
bool hasLibertyArrangementTools(const MainComponent&);

namespace
{
constexpr int headerWidth = MainComponent::trackHeaderWidth;
constexpr int rulerHeight = 32;
constexpr int handleWidth = 16;

class AudioClipResizeController final : public juce::Component,
                                        private juce::Timer
{
public:
    enum class Side { left, right };

    class Handle final : public juce::Component
    {
    public:
        Handle(AudioClipResizeController& c, int t, Side s)
            : controller(c), track(t), side(s)
        {
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
            setInterceptsMouseClicks(true, false);
        }

        bool hitTest(int x, int y) override
        {
            if(hasLibertyArrangementTools(controller.owner))return false;
            // Never intercept track-header clicks, even if a stale clip handle
            // is temporarily positioned over a different track.
            const auto ownerPoint = localPointToGlobal(juce::Point<int>(x, y));
            const auto p = controller.owner.getLocalPoint(nullptr, ownerPoint);
            return p.x >= MainComponent::trackHeaderWidth
                && p.y >= controller.owner.getArrangeTop()
                && p.y < controller.owner.getMixerTop()
                && controller.owner.getArrangeTrackAtY(p.y) == track;
        }

        void paint(juce::Graphics& g) override
        {
            const bool active = controller.dragTrack == track && controller.dragSide == side;
            g.setColour(active ? juce::Colour(0x9955e6ff) : juce::Colour(0x5539a9d9));
            g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2.0f, 3.0f), 4.0f);
            g.setColour(active ? juce::Colour(0xffffcf69) : juce::Colour(0xffa8ecff));
            const float x = (float)getWidth() * 0.5f - 2.0f;
            g.fillRoundedRectangle(x, 5.0f, 4.0f, (float)juce::jmax(1, getHeight() - 10), 2.0f);
        }

        void mouseDown(const juce::MouseEvent& e) override
        {
            controller.beginResize(track, side, e.mods.isCommandDown());
        }

        void mouseDrag(const juce::MouseEvent& e) override
        {
            const auto relative = e.getEventRelativeTo(&controller);
            controller.updateResize(relative.position.x, e.mods.isShiftDown());
        }

        void mouseUp(const juce::MouseEvent&) override
        {
            controller.finishResize();
        }

    private:
        AudioClipResizeController& controller;
        int track = -1;
        Side side = Side::right;
    };

    explicit AudioClipResizeController(MainComponent& o) : owner(o)
    {
        setInterceptsMouseClicks(false, true);
        owner.addAndMakeVisible(this);

        syncHandles();
        startTimerHz(30);
    }

    ~AudioClipResizeController() override { shutdown(); }

    void shutdown()
    {
        if (stopped.exchange(true)) return;
        stopTimer();
        setVisible(false);
    }

    void paint(juce::Graphics& g) override
    {
        if (dragTrack < 0 || previewLength <= 0.0) return;

        syncHandles();
        const double pps = getLibertyTimelinePixelsPerSecond();
        const int rowH = owner.getArrangeTrackHeight(dragTrack);
        const int x = headerWidth + (int)std::llround(previewStart * pps);
        const int y = owner.getArrangeTrackTop(dragTrack) + 4;
        const int w = juce::jmax(2, (int)std::llround(previewLength * pps));
        const auto r = juce::Rectangle<int>(x, y, w, rowH - 8);

        g.setColour(stretchMode ? juce::Colour(0x5539d98a) : juce::Colour(0x5545a6df));
        g.fillRoundedRectangle(r.toFloat(), 5.0f);
        g.setColour(stretchMode ? juce::Colour(0xff55e6a5) : juce::Colour(0xff78d8f5));
        g.drawRoundedRectangle(r.toFloat(), 5.0f, 2.0f);
        // Distinct edge guides make the edited boundary readable at any zoom.
        g.setColour(juce::Colour(0xffffd47a));
        const float leftEdge = (float)r.getX() + 1.0f;
        const float rightEdge = (float)r.getRight() - 1.0f;
        const float edgeX = dragSide == Side::left ? leftEdge : rightEdge;
        g.drawLine(edgeX, (float)r.getY() + 3.0f, edgeX,
                   (float)r.getBottom() - 3.0f, 2.5f);

        const double secondsPerBeat = 60.0 / juce::jmax(1.0, owner.tempoBpm)
            * (4.0 / (double)juce::jmax(1, owner.timeSignatureDenominator));
        const double secondsPerMeasure = secondsPerBeat * (double)juce::jmax(1, owner.timeSignatureNumerator);
        const double measures = previewLength / juce::jmax(0.000001, secondsPerMeasure);
        const juce::String label = stretchMode
            ? "CMD TIME STRETCH  " + juce::String(measures, 2) + juce::String::fromUTF8(" mesures  •  hauteur conservée")
            : "RESIZE  " + juce::String(measures, 2) + " mesures";

        auto labelBounds = juce::Rectangle<int>(juce::jmax(headerWidth, r.getX()), juce::jmax(76, r.getY() - 22),
                                                juce::jmin(330, juce::jmax(150, getWidth() - juce::jmax(headerWidth, r.getX()) - 8)), 20);
        g.setColour(juce::Colour(0xdd11161c));
        g.fillRoundedRectangle(labelBounds.toFloat(), 4.0f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(10.0f, juce::Font::bold));
        g.drawText(label, labelBounds.reduced(6, 0), juce::Justification::centredLeft, true);
    }

private:
    void beginResize(int track, Side side, bool commandDown)
    {
        if (stopped.load() || !owner.audioEngine.hasAudioFile(track)) return;
        owner.selectedTrack = track;
        owner.draggingClip = false;
        owner.draggedTrack = -1;
        dragTrack = track;
        dragSide = side;
        stretchMode = commandDown || getLibertyActiveTool() == 5;
        dragStartMouseX = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().x;
        dragStart = owner.audioEngine.getTrackStartSeconds(track);
        dragLength = owner.audioEngine.getAudioFileLengthSeconds(track);
        previewStart = dragStart;
        previewLength = dragLength;
        repaint();
        owner.repaint();
    }

    double snapSeconds(double seconds) const
    {
        seconds = juce::jmax(0.0, seconds);
        if (!isLibertySnapEnabled()) return seconds;
        const double step = getLibertySnapSeconds(owner.tempoBpm);
        return step > 0.0 ? std::round(seconds / step) * step : seconds;
    }

    void updateResize(float localMouseX, bool fineAdjustment)
    {
        if (dragTrack < 0) return;
        const double pps = getLibertyTimelinePixelsPerSecond();
        if (pps <= 0.0) return;

        const double mouseSeconds = juce::jmax(0.0, ((double)localMouseX - headerWidth) / pps);
        const double minLength = 0.01;
        const double originalRight = dragStart + dragLength;

        if (dragSide == Side::left)
        {
            double newStart = fineAdjustment ? mouseSeconds : snapSeconds(mouseSeconds);
            newStart = juce::jlimit(0.0, originalRight - minLength, newStart);
            previewStart = newStart;
            previewLength = originalRight - newStart;
        }
        else
        {
            double newRight = fineAdjustment ? mouseSeconds : snapSeconds(mouseSeconds);
            newRight = juce::jmax(dragStart + minLength, newRight);
            previewStart = dragStart;
            previewLength = newRight - dragStart;
        }

        repaint();
    }

    void finishResize()
    {
        if (dragTrack < 0) return;
        const int track = dragTrack;
        const bool left = dragSide == Side::left;
        juce::String error;
        const bool ok = commitLibertyAudioClipResize(owner, track, previewStart, previewLength,
                                                      stretchMode, left, error);
        dragTrack = -1;
        previewLength = 0.0;
        repaint();
        if (!ok)
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                                   "Liberty - Audio Resize",
                                                   error,
                                                   "OK");
    }

    void timerCallback() override
    {
        if (stopped.load()) return;
        const auto wanted = owner.getLocalBounds();
        if (getBounds() != wanted) setBounds(wanted);

        // The audio-track count can grow at runtime. Grow the handle arrays
        // before indexing them; otherwise the first +AUDIO tick reads past
        // the old four-track vectors and JUCE receives a dangling Component.
        syncHandles();

        const double pps = getLibertyTimelinePixelsPerSecond();
        const int arrangeTop = owner.getArrangeTop();
        const int arrangeBottom = owner.getMixerTop();
        for (int t = 0; t < owner.getAudioTrackCount(); ++t)
        {
            const int tool = getLibertyActiveTool();
            const int rowY = owner.getArrangeTrackTop(t);
            const int rowH = owner.getArrangeTrackHeight(t);
            const bool rowVisible = rowY >= arrangeTop && rowY + rowH <= arrangeBottom;
            const bool show = rowVisible && owner.audioEngine.hasAudioFile(t) && owner.selectedTrack == t
                              && dragTrack < 0 && (tool == 4 || tool == 5);
            auto& left = *leftHandles[(size_t)t];
            auto& right = *rightHandles[(size_t)t];
            left.setVisible(show);
            right.setVisible(show);
            if (!show) continue;

            const int clipX = headerWidth + (int)std::llround(owner.audioEngine.getTrackStartSeconds(t) * pps);
            const int clipW = juce::jmax(2, (int)std::llround(owner.audioEngine.getAudioFileLengthSeconds(t) * pps));
            const int y = rowY + 4;
            const int h = rowH - 8;
            left.setBounds(juce::jmax(headerWidth, clipX - handleWidth / 2), y,
                           juce::jmax(0, clipX + handleWidth / 2 - juce::jmax(headerWidth, clipX - handleWidth / 2)), h);
            right.setBounds(clipX + clipW - handleWidth / 2, y, handleWidth, h);
        }
        toFront(false);
    }

    void syncHandles()
    {
        while((int)leftHandles.size()<owner.getAudioTrackCount()){
            const int t=(int)leftHandles.size();
            auto l=std::make_unique<Handle>(*this,t,Side::left); auto r=std::make_unique<Handle>(*this,t,Side::right);
            addAndMakeVisible(*l); addAndMakeVisible(*r); leftHandles.push_back(std::move(l)); rightHandles.push_back(std::move(r));
        }
    }
    MainComponent& owner;
    std::vector<std::unique_ptr<Handle>> leftHandles;
    std::vector<std::unique_ptr<Handle>> rightHandles;
    std::atomic<bool> stopped { false };
    int dragTrack = -1;
    Side dragSide = Side::right;
    bool stretchMode = false;
    float dragStartMouseX = 0.0f;
    double dragStart = 0.0;
    double dragLength = 0.0;
    double previewStart = 0.0;
    double previewLength = 0.0;
};

std::map<MainComponent*, std::unique_ptr<AudioClipResizeController>> controllers;

class Bootstrap final : private juce::Timer
{
public:
    Bootstrap() { startTimerHz(10); }
    ~Bootstrap() override { shutdown(); }

    void shutdown()
    {
        stopTimer();
        for (auto& item : controllers)
            if (item.second) item.second->shutdown();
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
                        controllers.emplace(main, std::make_unique<AudioClipResizeController>(*main));
                        stopTimer();
                        return;
                    }
    }
};

LibertyDeferredUi::Deferred<Bootstrap> bootstrap{true};
}

void shutdownLibertyAudioClipResizeInteraction()
{
    if (bootstrap.operator->() != nullptr) bootstrap->shutdown();
}
