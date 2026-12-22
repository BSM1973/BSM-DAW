#pragma once
#include "LibertyMusesPanel.h"
#include "LibertyMusesPreviewPlayer.h"
#include "LibertyMusesRecognitionWindow.h"
#include "LibertyMusesDialogueWindow.h"
#include "LibertyMusesSpecialistPanel.h"
#include <memory>
namespace liberty::muses {
// Owned by the host menu model, destroyed before host shutdown.
class Window final : public juce::DocumentWindow {
public:
    Window(std::function<TransportSnapshot()> transport,
           std::function<bool()> animations,juce::AudioDeviceManager& device,std::function<std::shared_ptr<LibertyDrumSampler>()> kitProvider,Panel::InsertRequest insertRequest,std::function<bool()> canListen,std::function<ProjectFacts()> facts={},PhraseWorkshop::InsertPhrase insertPhrase={},PhraseWorkshop::InsertEnsemble ensembleInsert={},PhraseWorkshop::InsertSong songInsert={},AudioSourceProvider audioSources={},PrePostControls prePost={})
        : juce::DocumentWindow("LIBERTY MUSES",juce::Colour(0xff101821),juce::DocumentWindow::closeButton),preview(device),voice(device),audioDevice(device),safeToListen(std::move(canListen)),selectedKit(kitProvider),projectFacts(std::move(facts)),phraseInsert(std::move(insertPhrase)),insertAll(std::move(ensembleInsert)),insertSong(std::move(songInsert)),audioProvider(std::move(audioSources)),prePostControls(std::move(prePost)) {
        auto panel=std::make_unique<Panel>();
        panel->setTransportProvider(std::move(transport));
        panel->setAnimationPreference(std::move(animations));
        panel->setPreviewCallbacks([this](const Groove& g,double bpm){return preview.play(g,bpm);},[this]{preview.stop();},[this]{return preview.isPlaying();});
        panel->setKitPreviewCallbacks([this,kitProvider](const Groove& g,double bpm){auto kit=kitProvider?kitProvider():nullptr;if(!kit)return juce::String::fromUTF8("Sélectionnez une piste Drum Sampler.");return preview.playKit(*kit,g,bpm);},[this](float gain){preview.setGain(gain);},[this]{return preview.fraction();});
        panel->setInsertRequest(std::move(insertRequest));
        panel->setPreviewStatusCallbacks([this]{return preview.isPreparing();},[this]{return preview.takeError();});
        panel->setVoiceCallbacks([this](Muse m,int speed){voice.start(m,speed);},[this]{voice.stop();},[this]{return voice.poll();},[this](float gain){voice.setGain(gain);});
        panel->setRecognitionRequest([this]{showRecognition(false);});
        panel->setDialogueRequest([this]{showDialogue({},true);});
        panel->setSpecialistRequest([this](Muse m){showSpecialist(m);});
        setUsingNativeTitleBar(true);
        setContentOwned(panel.release(),true);
        setResizable(true,false);
        setResizeLimits(330,730,1000,1200);
        centreWithSize(440,760);
    }
    ~Window() override {specialist.reset();conversation.reset();recognition.reset();clearContentComponent();preview.stop();voice.stop();}
    void visibilityChanged() override {
        juce::DocumentWindow::visibilityChanged();
        if(isShowing()){if(specialist)specialist->dismiss();if(conversation&&conversation->isVisible())conversation->setVisible(false);if(recognition&&recognition->isVisible())recognition->setVisible(false);}
        if(auto* panel=dynamic_cast<Panel*>(getContentComponent()))panel->setWindowActive(isShowing());
    }
    void closeButtonPressed() override { setVisible(false); }
private:
    void showSpecialist(Muse m){
        auto* panel=dynamic_cast<Panel*>(getContentComponent());if(!panel||m==Muse::Pulse)return;
        auto ctx=panel->dialogueContext(bool(selectedKit&&selectedKit()));if(ctx.playing)return;
        ctx.muse=m;if(projectFacts)ctx.project=projectFacts();
        std::unique_ptr<juce::Component> content;
        if(m==Muse::Aria||m==Muse::Atlas){
            content=std::make_unique<PhraseWorkshop>(ctx,&audioDevice,safeToListen,phraseInsert,insertAll,insertSong);
            content->setSize(620,554);
        }else content=std::make_unique<SpecialistPanel>(m,std::move(ctx.project),audioDevice,safeToListen);
        setVisible(false);specialist.reset();
        specialist=std::make_unique<SpecialistWindow>(museName(m)+" - "+specialistAction(m),content.release(),[this]{setVisible(true);toFront(true);});
        specialist->setVisible(true);specialist->toFront(true);
    }
    void showDialogue(juce::String question,bool startVoice=false){
        const bool spoken=question.isNotEmpty();
        auto* panel=dynamic_cast<Panel*>(getContentComponent());if(!panel)return;
        const auto ctx=panel->dialogueContext(bool(selectedKit&&selectedKit()));
        const auto speed=panel->dialogueSpeed();
        if(recognition)recognition->setVisible(false);
        setVisible(false);
        if(!conversation)conversation=std::make_unique<DialogueWindow>(voice,
            [this]{if(auto* p=dynamic_cast<Panel*>(getContentComponent())){auto ctx=p->dialogueContext(bool(selectedKit&&selectedKit()));if(projectFacts)ctx.project=projectFacts();return ctx;}return DialogueContext{};},
            safeToListen,[this]{setVisible(true);toFront(true);},[this]{if(auto* p=dynamic_cast<Panel*>(getContentComponent()))return p->dialogueReducedMotion();return true;},&audioDevice,phraseInsert,insertAll,insertSong,audioProvider,prePostControls);
        conversation->configure(ctx.muse,speed,question);
        conversation->setVisible(true);conversation->toFront(true);if(spoken)conversation->submitRecognized();else if(startVoice)conversation->startNatural();
    }
    void showRecognition(bool fromDialogue){
        if(!safeToListen||!safeToListen()){
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon,"MUSES",utf8("Arrêtez le transport, le Step Sequencer et le monitoring d’entrée."),"OK");return;
        }
        if(!recognition)recognition=std::make_unique<RecognitionWindow>(audioDevice,safeToListen,
            [this](SpokenCommand c){if(auto* p=dynamic_cast<Panel*>(getContentComponent()))p->applySpokenCommand(c);recognition->closeButtonPressed();},
            [this]{if(recognitionFromDialogue&&conversation){conversation->setVisible(true);conversation->toFront(true);}else{setVisible(true);toFront(true);}},[this](juce::String q){showDialogue(std::move(q));});
        recognitionFromDialogue=fromDialogue;if(conversation)conversation->setVisible(false);setVisible(false);recognition->setVisible(true);recognition->toFront(true);
    }
    PreviewPlayer preview;
    VoiceEngine voice;
    std::unique_ptr<SpecialistWindow> specialist;
    juce::AudioDeviceManager& audioDevice;std::function<bool()> safeToListen;std::unique_ptr<RecognitionWindow> recognition;bool recognitionFromDialogue=false;
    std::function<std::shared_ptr<LibertyDrumSampler>()> selectedKit;std::unique_ptr<DialogueWindow> conversation;std::function<ProjectFacts()> projectFacts;PhraseWorkshop::InsertPhrase phraseInsert;PhraseWorkshop::InsertEnsemble insertAll;PhraseWorkshop::InsertSong insertSong;AudioSourceProvider audioProvider;PrePostControls prePostControls;
};
}
