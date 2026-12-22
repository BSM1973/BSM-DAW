#pragma once
#include "LibertyMusesDialogue.h"
#include "LibertyMusesTeam.h"
#include "LibertyMusesVoiceEngine.h"
#include "LibertyMusesAvatar.h"
#include "LibertyMusesPhraseWorkshop.h"
#include "LibertyMusesLocalSettings.h"
#include "LibertyMusesAudioAwarenessPanel.h"
#include "LibertyMusesPrePostPanel.h"
#include <ctime>
#include <juce_gui_basics/juce_gui_basics.h>
namespace liberty::muses {
// Modal workflow in a separate native window; microphone capture and main
// MUSES controls are hidden before this window becomes active.
class DialoguePanel final:public juce::Component,private juce::Timer{
public:
    DialoguePanel(VoiceEngine& engine,std::function<DialogueContext()> context,std::function<bool()> safe,std::function<bool()> reduced={},juce::AudioDeviceManager* previewDevice=nullptr,PhraseWorkshop::InsertPhrase insertPhrase={},PhraseWorkshop::InsertEnsemble ensembleInsert={},PhraseWorkshop::InsertSong songInsert={},AudioSourceProvider audioSources={},PrePostControls prePost={})
        :voice(engine),getContext(std::move(context)),safeToSpeak(std::move(safe)),reducedMotion(std::move(reduced)),phraseDevice(previewDevice),phraseInsert(std::move(insertPhrase)),insertAll(std::move(ensembleInsert)),insertSong(std::move(songInsert)),audioProvider(std::move(audioSources)),prePostControls(std::move(prePost)){
        setOpaque(true);
        historyView.setMultiLine(true);historyView.setReadOnly(true);historyView.setScrollbarsShown(true);addAndMakeVisible(historyView);
        question.setMultiLine(true);question.setInputRestrictions(800);question.setTextToShowWhenEmpty(utf8("Votre question musicale…"),juce::Colour(0xff91a8b7));addAndMakeVisible(question);
        send.setButtonText("Dialoguer");microphone.setButtonText("Micro");addAndMakeVisible(microphone);microphone.onClick=[this]{if(micRequest)micRequest();};cancel.setButtonText("Annuler");clear.setButtonText("Effacer la conversation");speak.setButtonText(utf8("Lire la réponse"));stop.setButtonText("Stop voix");
        for(auto* b:{&send,&cancel,&clear,&speak,&stop})addAndMakeVisible(*b);
        collective.setButtonText(utf8("Collectif (3 MUSES max.)"));addAndMakeVisible(collective);
        collective.onClick=[this]{cancelWork();lastAnswer.clear();renderHistory();resized();refresh();repaint();};
        workshop.setButtonText("Atelier MIDI");addAndMakeVisible(workshop);
        audioAnalysis.setButtonText("Audio");addAndMakeVisible(audioAnalysis);
        audioAnalysis.onClick=[this]{
            if(!audioProvider||future.valid()||!safeToSpeak||!safeToSpeak())return;
            cancelWork();juce::DialogWindow::LaunchOptions options;options.dialogTitle="MUSES - AUDIO AWARENESS";
            options.dialogBackgroundColour=juce::Colour(0xff101821);
            options.content.setOwned(new AudioAwarenessPanel(audioProvider));options.componentToCentreAround=this;
            options.escapeKeyTriggersCloseButton=true;options.useNativeTitleBar=true;options.resizable=false;options.launchAsync();
        };
        prePostButton.setButtonText("PRE/POST");addAndMakeVisible(prePostButton);
        prePostButton.onClick=[this]{
            if(!prePostControls||future.valid())return;
            cancelWork();
            if(!prePostWindow)prePostWindow=std::make_unique<PrePostWindow>(prePostControls);
            prePostWindow->setVisible(true);prePostWindow->toFront(true);
        };
        collective.setButtonText("Collectif");collective.setTooltip(utf8("Collectif : 3 MUSES maximum"));
        settings.setButtonText(utf8("Réglages"));addAndMakeVisible(settings);
        settings.onClick=[this]{cancelWork();juce::DialogWindow::LaunchOptions options;options.dialogTitle=utf8("MUSES — Réglages locaux");options.dialogBackgroundColour=juce::Colour(0xff101821);auto* p=new LocalSettingsPanel();p->setSize(700,490);options.content.setOwned(p);options.componentToCentreAround=this;options.escapeKeyTriggersCloseButton=true;options.useNativeTitleBar=true;options.resizable=false;options.launchAsync();refresh();};
        workshop.onClick=[this]{if(!getContext||future.valid())return;cancelWork();auto ctx=getContext();juce::DialogWindow::LaunchOptions options;options.dialogTitle="LIBERTY MUSES - ATELIER MIDI";options.dialogBackgroundColour=juce::Colour(0xff101821);auto* content=new PhraseWorkshop(std::move(ctx),phraseDevice,safeToSpeak,phraseInsert,insertAll,insertSong);content->setSize(620,554);options.content.setOwned(content);options.componentToCentreAround=this;options.escapeKeyTriggersCloseButton=true;options.useNativeTitleBar=true;options.resizable=false;options.launchAsync();refresh();};
        status.setColour(juce::Label::textColourId,juce::Colour(0xffd5e8f4));addAndMakeVisible(status);
        send.onClick=[this]{submit();};cancel.onClick=[this]{cancelWork();setStatus(utf8("Demande annulée."));refresh();};
        clear.onClick=[this]{cancelWork();if(collective.getToggleState())shared.clear(Muse::Luma);else history.clear(muse);lastAnswer.clear();renderHistory();refresh();};
        speak.onClick=[this]{if(!lastAnswer.isEmpty()&&safeToSpeak&&safeToSpeak()){voice.start(lastSpeaker,speed,lastAnswer);voiceStatus=voice.poll();refresh();}};
        stop.onClick=[this]{speechQueue.clear();voice.stop();voiceStatus={};refresh();repaint();};
        question.onTextChange=[this]{refresh();};refresh();
    }
    ~DialoguePanel()override{deactivate();if(future.valid())future.wait();}
    void configure(Muse selected,int newSpeed,const juce::String& initial){
        cancelWork();muse=selected;speed=std::clamp(newSpeed,70,130);lastActivity=Activity::Idle;
        displayed=facePose(muse,Activity::Idle,{},true);transitionFrom=displayed;transitionAt=juce::Time::getMillisecondCounterHiRes();
        question.setText(initial.substring(0,800),false);
        collective.setToggleState(false,juce::dontSendNotification);lastSpeaker=muse;
        const auto& turns=history.get(muse);lastAnswer=turns.empty()?juce::String():turns.back().answer;
        resized();
        renderHistory();setStatus(bundledDialogueReady()?utf8("Moteur conversationnel intégré — hors ligne"):utf8("Moteur conversationnel absent."));refresh();repaint();
    }
    void setMicRequest(std::function<void()> request){micRequest=std::move(request);refresh();}
    void submitRecognized(){submit();}
    void activate(){startTimerHz(30);refresh();}
    void deactivate(){stopTimer();cancelWork();if(prePostWindow)prePostWindow->closeButtonPressed();}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));
        const auto visibleMuse=voiceStatus.playing||voiceStatus.preparing?voiceStatus.speaker:muse;
        const auto& id=identities[std::min(size_t(visibleMuse),identities.size()-1)];
        const auto colour=juce::Colour(0xff000000u|id.colour);
        const auto now=juce::Time::getMillisecondCounterHiRes();
        const bool reduced=reducedMotion&&reducedMotion();
        const bool speaking=voiceStatus.playing&&voiceStatus.speaker==visibleMuse;
        const bool thinking=(future.valid()&&flag&&!flag->load())||voiceStatus.preparing;
        const auto activity=speaking?Activity::Speaking:thinking?Activity::Thinking:
            lastAnswer.isNotEmpty()?Activity::Satisfied:Activity::Idle;
        const auto motion=characterMotion(activity,{},(now-avatarStart)/1000.,reduced);
        SpeechFrame speech{visibleMuse,speaking,voiceStatus.envelope,0.};
        const auto target=facePose(visibleMuse,activity,motion,reduced,speech);
        if(activity!=lastActivity){transitionFrom=displayed;transitionAt=now;lastActivity=activity;}
        displayed=reduced?target:mixFace(transitionFrom,target,smoothTransition((now-transitionAt)/1000.));
        displayed.mouth=target.mouth;
        drawMuseAvatar(g,{12.f,8.f,104.f,104.f},visibleMuse,motion,displayed,
            freshMouth({float(voiceStatus.envelope),voiceStatus.viseme},speaking,0.,reduced));
        g.setColour(colour);g.setFont(19.f);
        g.drawText(utf8("CONVERSATION — ")+juce::String::fromUTF8(id.name.data(),int(id.name.size())),128,10,getWidth()-140,27,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(12.f);
        g.drawFittedText(utf8("Historique local · 8 échanges · aucune action automatique"),128,39,getWidth()-140,30,juce::Justification::centredLeft,2);
        g.setColour(colour);g.setFont(13.f);
        const auto activityLabel=speaking?utf8("Parole en cours"):thinking?utf8("Réflexion / préparation"):lastAnswer.isNotEmpty()?utf8("Réponse disponible"):utf8("Prêt à dialoguer");
        g.drawText(activityLabel,128,73,getWidth()-140,20,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff22303d));g.fillRoundedRectangle(128.f,100.f,float(std::max(0,getWidth()-140)),5.f,2.f);
        if(speaking){g.setColour(colour);g.fillRoundedRectangle(128.f,100.f,float(std::max(0,getWidth()-140))*float(std::clamp(voiceStatus.envelope,0.,1.)),5.f,2.f);}
        if(collective.getToggleState()){
            const float slot=float(getWidth()-24)/5.f;
            for(size_t i=0;i<identities.size();++i){
                const auto& member=identities[i];const bool active=speaking&&voiceStatus.speaker==member.id;
                const auto state=active?Activity::Speaking:speaking?Activity::Listening:Activity::Idle;
                const auto f=facePose(member.id,state,motion,reduced,{member.id,active,active?voiceStatus.envelope:0.,0.});
                {juce::Graphics::ScopedSaveState save(g);g.addTransform(juce::AffineTransform::scale(.42f).translated(12.f+slot*float(i)+(slot-44.f)*.5f,112.f));
                drawMuseAvatar(g,{0,0,104,104},member.id,motion,f,active?freshMouth({float(voiceStatus.envelope),voiceStatus.viseme},true,0.,reduced):MouthCue{});}
                g.setColour(juce::Colour(0xff000000u|member.colour));g.setFont(10.f);
                g.drawText(museName(member.id),int(12+slot*float(i)),156,int(slot),16,juce::Justification::centred);
            }
        }
    }
    void resized()override{
        auto a=getLocalBounds().reduced(12);a.removeFromTop(collective.getToggleState()?174:110);
        auto modeRow=a.removeFromTop(24);settings.setBounds(modeRow.removeFromRight(82));modeRow.removeFromRight(6);workshop.setBounds(modeRow.removeFromRight(95));modeRow.removeFromRight(6);audioAnalysis.setBounds(modeRow.removeFromRight(64));modeRow.removeFromRight(6);prePostButton.setBounds(modeRow.removeFromRight(82));modeRow.removeFromRight(6);collective.setBounds(modeRow);
        status.setBounds(a.removeFromTop(24));a.removeFromTop(5);
        auto bottom=a.removeFromBottom(30);const int third=(bottom.getWidth()-12)/3;
        clear.setBounds(bottom.removeFromLeft(third));bottom.removeFromLeft(6);speak.setBounds(bottom.removeFromLeft(third));bottom.removeFromLeft(6);stop.setBounds(bottom);
        a.removeFromBottom(6);auto actions=a.removeFromBottom(30);const int actionWidth=(actions.getWidth()-12)/3;microphone.setBounds(actions.removeFromLeft(actionWidth));actions.removeFromLeft(6);send.setBounds(actions.removeFromLeft(actionWidth));actions.removeFromLeft(6);cancel.setBounds(actions);
        a.removeFromBottom(6);question.setBounds(a.removeFromBottom(74));a.removeFromBottom(6);historyView.setBounds(a);
    }
private:
    void setStatus(juce::String text){status.setText(std::move(text),juce::dontSendNotification);}
    void renderHistory(){
        juce::String text;
        for(const auto& t:(collective.getToggleState()?shared.get(Muse::Luma):history.get(muse)))text+=utf8("Vous : ")+t.question+"\n"+(collective.getToggleState()?juce::String():utf8("MUSE : "))+t.answer+"\n\n";
        historyView.setText(text,false);
    }
    void submit(){
        if(future.valid()||!getContext||!safeToSpeak||!safeToSpeak())return;
        const auto q=question.getText().trim().substring(0,800);if(q.isEmpty())return;
        voice.stop();voiceStatus={};
        auto context=getContext();context.muse=muse;
        const bool group=collective.getToggleState();
        TeamPlan plan;if(group)plan=planTeam(muse,q);else{plan.members[0]=muse;plan.size=1;}
        auto memory=group?shared.get(Muse::Luma):history.get(muse);
        pendingQuestion=q;lastAnswer.clear();speechQueue.clear();requestGroup=group;
        try{
            flag=std::make_shared<std::atomic<bool>>(false);
            future=std::async(std::launch::async,[context,plan,memory=std::move(memory),q,flag=flag]()mutable{return runTeam(context,plan,std::move(memory),q,*flag,askLocalModel);});
            setStatus(utf8("Réflexion du modèle local…"));
        }catch(...){setStatus(utf8("Impossible de démarrer la conversation."));}
        refresh();
    }
    void cancelWork(){if(flag)flag->store(true);pendingQuestion.clear();speechQueue.clear();voice.stop();voiceStatus={};repaint();}
    void startNextVoice(){
        if(!safeToSpeak||!safeToSpeak()){speechQueue.clear();return;}
        if(auto turn=speechQueue.next()){
            voice.start(turn->speaker,speed,turn->answer);voiceStatus=voice.poll();
            if(!voiceStatus.preparing&&!voiceStatus.playing)speechQueue.clear();
        }
    }
    void timerCallback()override{
        if(!isShowing()){deactivate();return;}
        if(!safeToSpeak||!safeToSpeak()){speechQueue.clear();voice.stop();voiceStatus={};}
        if(future.valid()&&future.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try{
                auto result=future.get();
                if(flag&&!flag->load()&&!result.cancelled){
                    if(result.turns.empty())setStatus(result.error);
                    else{
                        for(const auto& turn:result.turns){
                            history.add(turn.speaker,pendingQuestion,turn.answer);
                            if(requestGroup)shared.add(Muse::Luma,pendingQuestion,museName(turn.speaker)+" : "+turn.answer);
                        }
                        lastSpeaker=result.turns.back().speaker;lastAnswer=result.turns.back().answer;
                        question.clear();renderHistory();setStatus(result.error.isEmpty()?utf8("Réponses locales disponibles."):result.error);
                        speechQueue.assign(result.turns);startNextVoice();
                    }
                }
            }catch(...){setStatus(utf8("Erreur du modèle local."));}
            pendingQuestion.clear();
        }
        const bool wasBusy=voiceStatus.preparing||voiceStatus.playing;
        voiceStatus=voice.poll();
        if(wasBusy&&!voiceStatus.preparing&&!voiceStatus.playing&&!speechQueue.empty())startNextVoice();
        refresh();repaint();
    }
    void refresh(){
        const bool busy=future.valid(),safe=safeToSpeak&&safeToSpeak();
        send.setEnabled(!busy&&safe&&!question.getText().trim().isEmpty());microphone.setEnabled(bool(micRequest)&&!busy&&safe&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());cancel.setEnabled(busy);
        settings.setEnabled(!busy&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        workshop.setEnabled(!busy&&safe&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        audioAnalysis.setEnabled(bool(audioProvider)&&!busy&&safe&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        prePostButton.setEnabled(bool(prePostControls)&&!busy&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        question.setEnabled(!busy);clear.setEnabled(!busy);collective.setEnabled(!busy&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        speak.setEnabled(!busy&&safe&&!lastAnswer.isEmpty()&&!voiceStatus.preparing&&!voiceStatus.playing);
        stop.setEnabled(voiceStatus.preparing||voiceStatus.playing);
        if(voiceStatus.message.isNotEmpty()&&!busy)status.setText(voiceStatus.message,juce::dontSendNotification);
    }
    VoiceEngine& voice;std::function<DialogueContext()> getContext;std::function<bool()> safeToSpeak,reducedMotion;juce::AudioDeviceManager* phraseDevice=nullptr;PhraseWorkshop::InsertPhrase phraseInsert;PhraseWorkshop::InsertEnsemble insertAll;PhraseWorkshop::InsertSong insertSong;AudioSourceProvider audioProvider;PrePostControls prePostControls;std::unique_ptr<PrePostWindow> prePostWindow;
    FacePose displayed,transitionFrom;Activity lastActivity=Activity::Idle;double avatarStart=juce::Time::getMillisecondCounterHiRes(),transitionAt=avatarStart;
    Muse muse=Muse::Luma,lastSpeaker=Muse::Luma;int speed=100;DialogueHistory history,shared;
    TeamSpeechQueue speechQueue;bool requestGroup=false;juce::ToggleButton collective;
    juce::TextEditor historyView,question;juce::Label status;juce::TextButton send,cancel,clear,speak,stop,workshop,settings,audioAnalysis,prePostButton,microphone;std::function<void()> micRequest;
    std::future<TeamResult> future;std::shared_ptr<std::atomic<bool>> flag;juce::String pendingQuestion,lastAnswer;VoiceStatus voiceStatus;
};
class DialogueWindow final:public juce::DocumentWindow{
public:
    DialogueWindow(VoiceEngine& voice,std::function<DialogueContext()> ctx,std::function<bool()> safe,std::function<void()> closed,std::function<bool()> reduced={},juce::AudioDeviceManager* previewDevice=nullptr,PhraseWorkshop::InsertPhrase insertPhrase={},PhraseWorkshop::InsertEnsemble ensembleInsert={},PhraseWorkshop::InsertSong songInsert={},AudioSourceProvider audioSources={},PrePostControls prePost={})
        :juce::DocumentWindow(utf8("MUSES — CONVERSATION"),juce::Colour(0xff101821),juce::DocumentWindow::closeButton),onClose(std::move(closed)){
        setUsingNativeTitleBar(true);setContentOwned(new DialoguePanel(voice,std::move(ctx),std::move(safe),std::move(reduced),previewDevice,std::move(insertPhrase),std::move(ensembleInsert),std::move(songInsert),std::move(audioSources),std::move(prePost)),true);
        setResizable(true,false);setResizeLimits(480,460,1000,900);centreWithSize(560,540);
    }
    ~DialogueWindow()override{clearContentComponent();}
    void configure(Muse m,int speed,const juce::String& initial){if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent()))p->configure(m,speed,initial);}
    void setMicRequest(std::function<void()> request){if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent()))p->setMicRequest(std::move(request));}
    void submitRecognized(){if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent()))p->submitRecognized();}
    void visibilityChanged()override{juce::DocumentWindow::visibilityChanged();if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent())){if(isShowing())p->activate();else p->deactivate();}}
    void closeButtonPressed()override{setVisible(false);if(onClose)onClose();}
private:std::function<void()> onClose;
};
}
