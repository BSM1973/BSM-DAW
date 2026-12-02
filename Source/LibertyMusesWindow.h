#pragma once
#include "LibertyMusesPanel.h"
#include "LibertyMusesPreviewPlayer.h"
#include <memory>
namespace liberty::muses {
// Owned by the host menu model, destroyed before host shutdown.
class Window final : public juce::DocumentWindow {
public:
    Window(std::function<TransportSnapshot()> transport,
           std::function<bool()> animations,juce::AudioDeviceManager& device)
        : juce::DocumentWindow("LIBERTY MUSES",juce::Colour(0xff101821),juce::DocumentWindow::closeButton),preview(device) {
        auto panel=std::make_unique<Panel>();
        panel->setTransportProvider(std::move(transport));
        panel->setAnimationPreference(std::move(animations));
        panel->setPreviewCallbacks([this](const Groove& g,double bpm){return preview.play(g,bpm);},[this]{preview.stop();},[this]{return preview.isPlaying();});
        setUsingNativeTitleBar(true);
        setContentOwned(panel.release(),true);
        setResizable(true,false);
        setResizeLimits(330,565,1000,1200);
        centreWithSize(440,640);
    }
    ~Window() override {clearContentComponent();preview.stop();}
    void visibilityChanged() override {
        juce::DocumentWindow::visibilityChanged();
        if(auto* panel=dynamic_cast<Panel*>(getContentComponent()))panel->setWindowActive(isShowing());
    }
    void closeButtonPressed() override { setVisible(false); }
private:
    PreviewPlayer preview;
};
}
