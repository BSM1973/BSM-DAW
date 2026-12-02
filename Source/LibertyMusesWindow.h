#pragma once
#include "LibertyMusesPanel.h"
#include <memory>
namespace liberty::muses {
// Owned by the host menu model, destroyed before host shutdown.
class Window final : public juce::DocumentWindow {
public:
    Window(std::function<TransportSnapshot()> transport,
           std::function<bool()> animations)
        : juce::DocumentWindow("LIBERTY MUSES",juce::Colour(0xff101821),juce::DocumentWindow::closeButton) {
        auto panel=std::make_unique<Panel>();
        panel->setTransportProvider(std::move(transport));
        panel->setAnimationPreference(std::move(animations));
        setUsingNativeTitleBar(true);
        setContentOwned(panel.release(),true);
        setResizable(true,false);
        setResizeLimits(330,565,1000,1200);
        centreWithSize(440,640);
    }
    void visibilityChanged() override {
        juce::DocumentWindow::visibilityChanged();
        if(auto* panel=dynamic_cast<Panel*>(getContentComponent()))panel->setWindowActive(isShowing());
    }
    void closeButtonPressed() override { setVisible(false); }
};
}
