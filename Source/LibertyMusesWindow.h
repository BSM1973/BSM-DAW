#pragma once
#include "LibertyMusesPanel.h"
#include "LibertyMusesPreviewPlayer.h"
#include <memory>
namespace liberty::muses {
// Owned by the host menu model, destroyed before host shutdown.
class Window final : public juce::DocumentWindow {
public:
    Window(std::function<TransportSnapshot()> transport,
           std::function<bool()> animations,juce::AudioDeviceManager& device,std::function<std::shared_ptr<LibertyDrumSampler>()> kitProvider,Panel::InsertRequest insertRequest)
        : juce::DocumentWindow("LIBERTY MUSES",juce::Colour(0xff101821),juce::DocumentWindow::closeButton),preview(device),voice(device) {
        auto panel=std::make_unique<Panel>();
        panel->setTransportProvider(std::move(transport));
        panel->setAnimationPreference(std::move(animations));
        panel->setPreviewCallbacks([this](const Groove& g,double bpm){return preview.play(g,bpm);},[this]{preview.stop();},[this]{return preview.isPlaying();});
        panel->setKitPreviewCallbacks([this,kitProvider](const Groove& g,double bpm){auto kit=kitProvider?kitProvider():nullptr;if(!kit)return juce::String::fromUTF8("Sélectionnez une piste Drum Sampler.");return preview.playKit(*kit,g,bpm);},[this](float gain){preview.setGain(gain);},[this]{return preview.fraction();});
        panel->setInsertRequest(std::move(insertRequest));
        panel->setPreviewStatusCallbacks([this]{return preview.isPreparing();},[this]{return preview.takeError();});
        panel->setVoiceCallbacks([this](Muse m,int speed){voice.start(m,speed);},[this]{voice.stop();},[this]{return voice.poll();},[this](float gain){voice.setGain(gain);});
        setUsingNativeTitleBar(true);
        setContentOwned(panel.release(),true);
        setResizable(true,false);
        setResizeLimits(330,730,1000,1200);
        centreWithSize(440,760);
    }
    ~Window() override {clearContentComponent();preview.stop();voice.stop();}
    void visibilityChanged() override {
        juce::DocumentWindow::visibilityChanged();
        if(auto* panel=dynamic_cast<Panel*>(getContentComponent()))panel->setWindowActive(isShowing());
    }
    void closeButtonPressed() override { setVisible(false); }
private:
    PreviewPlayer preview;
    VoiceEngine voice;
};
}
