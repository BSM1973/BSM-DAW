#pragma once
#include "LibertyMusesDialogue.h"
#include "LibertyMusesRecognition.h"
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
        question.setMultiLine(true);question.setInputRestrictions(2400);question.setTextToShowWhenEmpty(utf8("Votre question musicale…"),juce::Colour(0xff91a8b7));addAndMakeVisible(question);
        send.setButtonText("Dialoguer");microphone.setButtonText(utf8("Démarrer la conversation"));addAndMakeVisible(microphone);
        microphone.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff174b59));microphone.onClick=[this]{toggleNatural();};
        inputChoice.setTextWhenNothingSelected(utf8("Entrée micro inactive"));addAndMakeVisible(inputChoice);
        for(int seconds:{30,60,90,120})durationChoice.addItem(juce::String(seconds)+" s",seconds);
        durationChoice.setSelectedId(defaultListenSeconds,juce::dontSendNotification);durationChoice.setTooltip(utf8("Durée maximale d’un tour de parole"));addAndMakeVisible(durationChoice);
        profileChoice.addItem(utf8("Rapide · 1,2 s"),1);profileChoice.addItem(utf8("Naturel · 2 s"),2);profileChoice.addItem(utf8("Réfléchi · 3,2 s"),3);
        profileChoice.setSelectedId(2,juce::dontSendNotification);profileChoice.setTooltip(utf8("Pause avant envoi automatique de la parole"));addAndMakeVisible(profileChoice);
        inputChoice.setTooltip(utf8("Entrée microphone active dans les réglages audio de Liberty"));cancel.setButtonText("Annuler");clear.setButtonText("Effacer la conversation");speak.setButtonText(utf8("Lire la réponse"));stop.setButtonText("Stop voix");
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
        send.onClick=[this]{if(naturalActive&&micAttached&&naturalCapture.heardSpeech())completeNatural();else if(!naturalActive)submit();};cancel.onClick=[this]{cancelWork();setStatus(utf8("Demande annulée."));refresh();};
        clear.onClick=[this]{cancelWork();if(collective.getToggleState())shared.clear(Muse::Luma);else history.clear(muse);lastAnswer.clear();renderHistory();refresh();};
        speak.onClick=[this]{if(!lastAnswer.isEmpty()&&safeToSpeak&&safeToSpeak()){voice.start(lastSpeaker,speed,lastAnswer);voiceStatus=voice.poll();refresh();}};
        stop.onClick=[this]{interruptVoice();refresh();repaint();};
        question.onTextChange=[this]{refresh();};refresh();
    }
    ~DialoguePanel()override{deactivate();if(asrFuture.valid())asrFuture.wait();if(future.valid())future.wait();}
    void configure(Muse selected,int newSpeed,const juce::String& initial){
        cancelWork();muse=selected;speed=std::clamp(newSpeed,70,130);lastActivity=Activity::Idle;
        displayed=facePose(muse,Activity::Idle,{},true);transitionFrom=displayed;transitionAt=juce::Time::getMillisecondCounterHiRes();
        question.setText(initial.substring(0,2400),false);
        collective.setToggleState(false,juce::dontSendNotification);lastSpeaker=muse;
        const auto& turns=history.get(muse);lastAnswer=turns.empty()?juce::String():turns.back().answer;
        resized();
        renderHistory();setStatus(bundledDialogueReady()?utf8("Moteur conversationnel intégré — hors ligne"):utf8("Moteur conversationnel absent."));refresh();repaint();
    }
    void startNatural(){if(!naturalActive)toggleNatural();}
    void submitRecognized(){submit();}
    void activate(){reloadNaturalInputs();startTimerHz(30);refresh();}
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
        const auto activity=micAttached?Activity::Listening:speaking?Activity::Speaking:(thinking||asrFuture.valid())?Activity::Thinking:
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
        g.drawFittedText(utf8("MUSES INTELLIGENCE v0.2.9 · traitement local · aucune action automatique"),128,39,getWidth()-140,30,juce::Justification::centredLeft,2);
        g.setColour(colour);g.setFont(13.f);
        const auto activityLabel=micAttached?(naturalCapture.heardSpeech()?utf8("Parole détectée — je vous écoute"):utf8("En attente de votre voix")):asrFuture.valid()?utf8("Transcription française"):speaking?utf8("Parole en cours"):thinking?utf8("Réflexion / préparation"):lastAnswer.isNotEmpty()?utf8("Réponse disponible"):utf8("Prêt à dialoguer");
        g.drawText(activityLabel,128,73,getWidth()-140,20,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff22303d));g.fillRoundedRectangle(128.f,100.f,float(std::max(0,getWidth()-140)),5.f,2.f);
        if(speaking||micAttached){g.setColour(colour);g.fillRoundedRectangle(128.f,100.f,float(std::max(0,getWidth()-140))*float(micAttached?std::clamp(naturalCapture.inputLevel()*8.f,0.f,1.f):std::clamp(voiceStatus.envelope,0.,1.)),5.f,2.f);}
        if(collective.getToggleState()&&getHeight()>=550){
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
        auto a=getLocalBounds().reduced(12);a.removeFromTop(collective.getToggleState()&&getHeight()>=550?174:110);
        auto modeRow=a.removeFromTop(24);settings.setBounds(modeRow.removeFromRight(82));modeRow.removeFromRight(6);workshop.setBounds(modeRow.removeFromRight(95));modeRow.removeFromRight(6);audioAnalysis.setBounds(modeRow.removeFromRight(64));modeRow.removeFromRight(6);prePostButton.setBounds(modeRow.removeFromRight(82));modeRow.removeFromRight(6);collective.setBounds(modeRow);
        status.setBounds(a.removeFromTop(30));a.removeFromTop(5);
        auto inputRow=a.removeFromTop(28);durationChoice.setBounds(inputRow.removeFromRight(76));inputRow.removeFromRight(6);profileChoice.setBounds(inputRow.removeFromRight(132));inputRow.removeFromRight(6);inputChoice.setBounds(inputRow);a.removeFromTop(6);
        microphone.setBounds(a.removeFromTop(38));a.removeFromTop(6);
        auto bottom=a.removeFromBottom(30);const int third=(bottom.getWidth()-12)/3;
        clear.setBounds(bottom.removeFromLeft(third));bottom.removeFromLeft(6);speak.setBounds(bottom.removeFromLeft(third));bottom.removeFromLeft(6);stop.setBounds(bottom);
        a.removeFromBottom(6);auto actions=a.removeFromBottom(30);const int actionWidth=(actions.getWidth()-6)/2;send.setBounds(actions.removeFromLeft(actionWidth));actions.removeFromLeft(6);cancel.setBounds(actions);
        a.removeFromBottom(6);question.setBounds(a.removeFromBottom(74));a.removeFromBottom(6);historyView.setBounds(a);
    }
private:
    void reloadNaturalInputs(){
        const auto previous=inputChoice.getText();inputChoice.clear(juce::dontSendNotification);naturalInputs.clear();
        if(phraseDevice)if(auto* d=phraseDevice->getCurrentAudioDevice()){
            const auto names=d->getInputChannelNames();const auto active=d->getActiveInputChannels();int rank=0;
            for(int i=0;i<names.size();++i)if(active[i]){
                naturalInputs.push_back({i,rank++,names.size(),active.countNumberOfSetBits()});
                inputChoice.addItem(d->getName()+" / "+names[i],int(naturalInputs.size()));
            }
        }
        if(!naturalInputs.empty()){int chosen=1;for(int i=0;i<inputChoice.getNumItems();++i)if(inputChoice.getItemText(i)==previous)chosen=i+1;inputChoice.setSelectedId(chosen,juce::dontSendNotification);}
    }
    void detachNatural(){
        if(micAttached&&phraseDevice){naturalCapture.disarm();phraseDevice->removeAudioCallback(&naturalCapture);micAttached=false;}
        naturalDevice=nullptr;
    }
    void endNatural(){
        turnTiming.reset();naturalActive=false;++permissionEpoch;permissionPending=false;detachNatural();naturalCapture.discard();
        if(asrCancel)asrCancel->store(true);
    }
    void interruptVoice(){
        speechQueue.clear();voice.stop();voiceStatus={};
        if(naturalActive){turnTiming.reset();++turnNumber;resumeAt=juce::Time::getMillisecondCounterHiRes()+900.;setStatus(utf8("Voix interrompue. Reprise de l’écoute…"));}
    }
    void toggleNatural(){
        if(naturalActive){
            if(voiceStatus.preparing||voiceStatus.playing||!speechQueue.empty())interruptVoice();
            else if(future.valid()&&flag&&!flag->exchange(true)){
                pendingQuestion.clear();turnTiming.reset();++turnNumber;
                resumeAt=juce::Time::getMillisecondCounterHiRes()+900.;
                setStatus(utf8("Réflexion interrompue. Reprise après annulation…"));
            }else{cancelWork();setStatus(utf8("Conversation arrêtée. Micro désactivé."));}
            refresh();return;
        }
        if(!phraseDevice||!safeToSpeak||!safeToSpeak()||future.valid()||asrFuture.valid()||
           voiceStatus.preparing||voiceStatus.playing||!bundledRecognitionReady()||!bundledDialogueReady())return;
        naturalActive=true;retryBudget.reset();turnNumber=1;resumeAt=juce::Time::getMillisecondCounterHiRes();reloadNaturalInputs();
        if(!juce::RuntimePermissions::isGranted(juce::RuntimePermissions::recordAudio)){
            permissionPending=true;const auto epoch=++permissionEpoch;
            const auto self=juce::Component::SafePointer<DialoguePanel>(this);
            juce::RuntimePermissions::request(juce::RuntimePermissions::recordAudio,[self,epoch](bool granted){
                if(auto* p=self.getComponent()){
                    if(!p->naturalActive||p->permissionEpoch!=epoch)return;
                    p->permissionPending=false;p->reloadNaturalInputs();
                    if(!granted){p->endNatural();p->setStatus(utf8("Accès micro refusé : vérifiez la confidentialité du système."));}
                    p->refresh();
                }
            });
        }
        refresh();
    }
    void beginNatural(){
        if(!naturalActive||permissionPending||!phraseDevice||!safeToSpeak||!safeToSpeak())return;
        auto* current=phraseDevice->getCurrentAudioDevice();const int index=inputChoice.getSelectedId()-1;
        if(!current||!current->isOpen()||index<0||index>=int(naturalInputs.size())){
            endNatural();setStatus(utf8("Activez votre micro dans les réglages audio de Liberty, puis relancez."));return;
        }
        const auto selected=naturalInputs[size_t(index)];const auto mask=current->getActiveInputChannels();int rank=0;for(int i=0;i<selected.physical;++i)if(mask[i])++rank;
        if(current->getInputChannelNames().size()!=selected.total||mask.countNumberOfSetBits()!=selected.active||!mask[selected.physical]||rank!=selected.compact||
            !naturalCapture.prepare(selected,current->getCurrentSampleRate(),durationChoice.getSelectedId(),listenProfile(profileChoice.getSelectedId()))){
            endNatural();setStatus(utf8("Entrée modifiée ou incompatible. Relancez la conversation."));return;
        }
        turnTiming.reset();naturalDevice=current;captureDeadline=juce::Time::getMillisecondCounterHiRes()+1000.*boundedListenSeconds(durationChoice.getSelectedId())+1000.;
        phraseDevice->addAudioCallback(&naturalCapture);micAttached=true;
        setStatus(utf8("Micro actif — parlez maintenant."));
    }
    void retrySilence(){
        if(!naturalActive)return;
        if(!retryBudget.retry()){endNatural();setStatus(utf8("Veille terminée : aucune parole. Micro désactivé."));return;}
        resumeAt=juce::Time::getMillisecondCounterHiRes()+350.;
        setStatus(utf8("Toujours à l’écoute — reprise automatique."));refresh();
    }
    void completeNatural(){
        if(!micAttached)return;
        detachNatural();
        if(naturalCapture.failed()){endNatural();setStatus(utf8("Entrée audio interrompue."));return;}
        if(!naturalCapture.heardSpeech()){naturalCapture.discard();retrySilence();return;}
        turnTiming.begin(juce::Time::getMillisecondCounterHiRes());
        auto audio=naturalCapture.takeVoice();
        try{
            asrCancel=std::make_shared<std::atomic<bool>>(false);const auto root=bundledInteractionRoot();
            asrFuture=std::async(std::launch::async,[root,a=std::move(audio),flag=asrCancel]()mutable{
                return recognizeFrench(interactionExecutable(root,"whisper-cli"),bundledWhisperModel(root),std::move(a),*flag);
            });
            setStatus(utf8("Transcription française en cours…"));
        }catch(...){endNatural();setStatus(utf8("Impossible de démarrer la transcription."));}
    }
    void tickNatural(){
        const auto now=juce::Time::getMillisecondCounterHiRes();
        if(micAttached){
            if(!naturalActive||!phraseDevice||phraseDevice->getCurrentAudioDevice()!=naturalDevice||naturalCapture.failed()){
                endNatural();setStatus(utf8("Micro interrompu : périphérique modifié."));
            }else if(naturalCapture.endOfSpeech()||naturalCapture.full()||now>=captureDeadline)completeNatural();
            else setStatus(utf8("Tour ")+juce::String(turnNumber)+(naturalCapture.heardSpeech()?(naturalCapture.reflectiveCadence()?utf8(" · Pause adaptée · "):utf8(" · Parole · ")):utf8(" · Écoute · "))+juce::String(naturalCapture.seconds(),1)+" / "+juce::String(boundedListenSeconds(durationChoice.getSelectedId()))+" s");
        }
        if(asrFuture.valid()&&asrFuture.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try{
                auto result=asrFuture.get();
                if(naturalActive&&asrCancel&&!asrCancel->load()&&!result.cancelled){
                    if(result.noSpeech){retrySilence();}
                    else if(result.error.isNotEmpty()||result.text.trim().isEmpty()){
                        endNatural();setStatus(result.error.isNotEmpty()?result.error:utf8("Aucune parole reconnue."));
                    }else{turnTiming.markTranscribed(now);retryBudget.reset();question.setText(result.text,false);submit();}
                }
            }catch(...){endNatural();setStatus(utf8("Erreur de transcription locale."));}
        }
        if(!naturalActive||permissionPending||micAttached||asrFuture.valid())return;
        // Never attach the microphone while audio synthesis/playback or model
        // inference is in progress. Give the hardware/acoustic tail time to die.
        if(future.valid()||voiceStatus.preparing||voiceStatus.playing||!speechQueue.empty()){
            resumeAt=now+900.;return;
        }
        if(now>=resumeAt)beginNatural();
    }
    void setStatus(juce::String text){status.setText(std::move(text),juce::dontSendNotification);}
    void renderHistory(){
        juce::String text;
        for(const auto& t:(collective.getToggleState()?shared.get(Muse::Luma):history.get(muse)))text+=utf8("Vous : ")+t.question+"\n"+(collective.getToggleState()?juce::String():utf8("MUSE : "))+t.answer+"\n\n";
        historyView.setText(text,false);
    }
    void submit(){
        if(future.valid()||micAttached||asrFuture.valid()||!getContext||!safeToSpeak||!safeToSpeak())return;
        const auto q=question.getText().trim().substring(0,2400);if(q.isEmpty())return;
        voice.stop();voiceStatus={};
        auto context=getContext();context.muse=muse;context.spokenMode=naturalActive;
        const bool group=collective.getToggleState();
        TeamPlan plan;if(group)plan=planTeam(muse,q);else{plan.members[0]=muse;plan.size=1;}
        auto memory=group?shared.get(Muse::Luma):history.get(muse);
        pendingQuestion=q;lastAnswer.clear();speechQueue.clear();requestGroup=group;activeTeam=group?teamNames(plan):juce::String();
        try{
            flag=std::make_shared<std::atomic<bool>>(false);
            future=std::async(std::launch::async,[context,plan,memory=std::move(memory),q,flag=flag]()mutable{return runTeam(context,plan,std::move(memory),q,*flag,askLocalModel);});
            setStatus(activeTeam.isNotEmpty()?utf8("Réflexion · ")+activeTeam:utf8("Réflexion du modèle local…"));
        }catch(...){endNatural();setStatus(utf8("Impossible de démarrer la conversation."));}
        refresh();
    }
    void cancelWork(){endNatural();if(flag)flag->store(true);pendingQuestion.clear();activeTeam.clear();speechQueue.clear();voice.stop();voiceStatus={};repaint();}
    void startNextVoice(){
        if(!safeToSpeak||!safeToSpeak()){speechQueue.clear();return;}
        if(auto turn=speechQueue.next()){
            voice.start(turn->speaker,speed,turn->answer);voiceStatus=voice.poll();replyPlaybackObserved=voiceStatus.playing;
            if(!voiceStatus.preparing&&!voiceStatus.playing){speechQueue.clear();endNatural();setStatus(voiceStatus.message.isNotEmpty()?voiceStatus.message:utf8("Réponse écrite disponible, voix indisponible."));}
        }
    }
    void timerCallback()override{
        if(!isShowing()){deactivate();return;}
        if(!safeToSpeak||!safeToSpeak()){if(naturalActive){cancelWork();setStatus(utf8("Conversation interrompue : transport ou monitoring actif."));}else{speechQueue.clear();voice.stop();voiceStatus={};}}
        if(future.valid()&&future.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try{
                auto result=future.get();
                if(flag&&!flag->load()&&!result.cancelled){
                    if(result.turns.empty()){endNatural();setStatus(result.error.isNotEmpty()?result.error:utf8("Aucune réponse locale exploitable."));}
                    else{
                        for(const auto& turn:result.turns){
                            history.add(turn.speaker,pendingQuestion,turn.answer);
                        }
                        if(requestGroup)shared.add(Muse::Luma,pendingQuestion,collectiveSummary(result.turns));
                        if(naturalActive)turnTiming.markGenerated(juce::Time::getMillisecondCounterHiRes());
                        lastSpeaker=result.turns.back().speaker;lastAnswer=result.turns.back().answer;
                        question.clear();renderHistory();setStatus(result.error.isEmpty()?utf8("Réponses locales disponibles."):result.error);
                        speechQueue.assign(result.turns);startNextVoice();
                    }
                }
            }catch(...){endNatural();setStatus(utf8("Erreur du modèle local."));}
            pendingQuestion.clear();
        }
        const bool wasBusy=voiceStatus.preparing||voiceStatus.playing;
        voiceStatus=voice.poll();
        if(voiceStatus.playing)replyPlaybackObserved=true;
        if(naturalActive&&wasBusy&&!voiceStatus.preparing&&!voiceStatus.playing&&!replyPlaybackObserved){
            speechQueue.clear();endNatural();setStatus(voiceStatus.message.isNotEmpty()?voiceStatus.message:utf8("Réponse écrite disponible, voix indisponible."));
        }
        if(wasBusy&&!voiceStatus.preparing&&!voiceStatus.playing&&!speechQueue.empty())startNextVoice();
        if(wasBusy&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty()){resumeAt=juce::Time::getMillisecondCounterHiRes()+900.;if(naturalActive)++turnNumber;}
        tickNatural();
        if(naturalActive&&turnTiming.submitted>=0.&&!micAttached){
            const auto now=juce::Time::getMillisecondCounterHiRes();
            if(voiceStatus.playing){turnTiming.markFirstAudio(now);setStatus(utf8("Réponse vocale · délai ")+juce::String(turnTiming.firstAudioSeconds(),1)+" s");}
            else if(asrFuture.valid()&&asrCancel&&!asrCancel->load())setStatus(utf8("Transcription française · ")+juce::String(turnTiming.elapsedSeconds(now),1)+" s");
            else if(future.valid()&&flag&&!flag->load())setStatus(utf8("Réflexion · ")+(activeTeam.isNotEmpty()?activeTeam+" · ":juce::String())+juce::String(turnTiming.elapsedSeconds(now),1)+" s");
            else if(voiceStatus.preparing)setStatus(utf8("Préparation vocale · ")+juce::String(turnTiming.elapsedSeconds(now),1)+" s");
        }
        refresh();repaint();
    }
    void refresh(){
        const bool busy=future.valid()||asrFuture.valid()||micAttached||permissionPending,safe=safeToSpeak&&safeToSpeak();
        const bool voiceBusy=voiceStatus.preparing||voiceStatus.playing||!speechQueue.empty();
        send.setEnabled(safe&&(naturalActive?(micAttached&&naturalCapture.heardSpeech()):(!busy&&!question.getText().trim().isEmpty())));
        send.setButtonText(naturalActive?utf8("Envoyer maintenant"):juce::String("Dialoguer"));
        // Avoid filesystem probing on every 30 Hz UI refresh. Starting a
        // session still checks the assets again in toggleNatural().
        const auto now=juce::Time::getMillisecondCounterHiRes();
        if(!naturalActive&&!busy&&!voiceBusy&&now>=nextAvailabilityCheck){
            interactionReady=bundledDialogueReady()&&bundledRecognitionReady();nextAvailabilityCheck=now+2000.;
        }
        microphone.setEnabled(naturalActive||(!busy&&safe&&phraseDevice&&!voiceBusy&&interactionReady));
        microphone.setButtonText(!naturalActive?utf8("Démarrer la conversation"):voiceBusy?utf8("Interrompre la voix et reprendre"):(future.valid()&&flag&&!flag->load())?utf8("Interrompre la réflexion"):utf8("Arrêter la conversation"));
        inputChoice.setEnabled(!naturalActive&&!busy);durationChoice.setEnabled(!naturalActive&&!busy);profileChoice.setEnabled(!naturalActive&&!busy);cancel.setEnabled(busy||naturalActive);
        settings.setEnabled(!naturalActive&&!busy&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        workshop.setEnabled(!naturalActive&&!busy&&safe&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        audioAnalysis.setEnabled(!naturalActive&&bool(audioProvider)&&!busy&&safe&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        prePostButton.setEnabled(!naturalActive&&bool(prePostControls)&&!busy&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        question.setEnabled(!naturalActive&&!busy);clear.setEnabled(!naturalActive&&!busy);collective.setEnabled(!naturalActive&&!busy&&!voiceStatus.preparing&&!voiceStatus.playing&&speechQueue.empty());
        speak.setEnabled(!naturalActive&&!busy&&safe&&!lastAnswer.isEmpty()&&!voiceStatus.preparing&&!voiceStatus.playing);
        stop.setEnabled(voiceStatus.preparing||voiceStatus.playing);
        if(!naturalActive&&voiceBusy&&voiceStatus.message.isNotEmpty()&&!busy)status.setText(voiceStatus.message,juce::dontSendNotification);
    }
    VoiceEngine& voice;std::function<DialogueContext()> getContext;std::function<bool()> safeToSpeak,reducedMotion;juce::AudioDeviceManager* phraseDevice=nullptr;PhraseWorkshop::InsertPhrase phraseInsert;PhraseWorkshop::InsertEnsemble insertAll;PhraseWorkshop::InsertSong insertSong;AudioSourceProvider audioProvider;PrePostControls prePostControls;std::unique_ptr<PrePostWindow> prePostWindow;
    FacePose displayed,transitionFrom;Activity lastActivity=Activity::Idle;double avatarStart=juce::Time::getMillisecondCounterHiRes(),transitionAt=avatarStart;
    Muse muse=Muse::Luma,lastSpeaker=Muse::Luma;int speed=100;DialogueHistory history,shared;
    TeamSpeechQueue speechQueue;bool requestGroup=false;juce::ToggleButton collective;
    juce::TextEditor historyView,question;juce::Label status;juce::TextButton send,cancel,clear,speak,stop,workshop,settings,audioAnalysis,prePostButton,microphone;juce::ComboBox inputChoice,durationChoice,profileChoice;ListeningRetryBudget retryBudget;unsigned turnNumber=1;
    std::vector<MicSelection> naturalInputs;MicCapture naturalCapture;juce::AudioIODevice* naturalDevice=nullptr;
    std::future<RecognitionResult> asrFuture;std::shared_ptr<std::atomic<bool>> asrCancel;
    ConversationTiming turnTiming;bool replyPlaybackObserved=false,interactionReady=false;double nextAvailabilityCheck=0.;
    bool naturalActive=false,micAttached=false,permissionPending=false;unsigned permissionEpoch=0;double resumeAt=0.,captureDeadline=0.;
    std::future<TeamResult> future;std::shared_ptr<std::atomic<bool>> flag;juce::String pendingQuestion,lastAnswer,activeTeam;VoiceStatus voiceStatus;
};
class DialogueWindow final:public juce::DocumentWindow{
public:
    DialogueWindow(VoiceEngine& voice,std::function<DialogueContext()> ctx,std::function<bool()> safe,std::function<void()> closed,std::function<bool()> reduced={},juce::AudioDeviceManager* previewDevice=nullptr,PhraseWorkshop::InsertPhrase insertPhrase={},PhraseWorkshop::InsertEnsemble ensembleInsert={},PhraseWorkshop::InsertSong songInsert={},AudioSourceProvider audioSources={},PrePostControls prePost={})
        :juce::DocumentWindow(utf8("MUSES — CONVERSATION"),juce::Colour(0xff101821),juce::DocumentWindow::closeButton),onClose(std::move(closed)){
        setUsingNativeTitleBar(true);setContentOwned(new DialoguePanel(voice,std::move(ctx),std::move(safe),std::move(reduced),previewDevice,std::move(insertPhrase),std::move(ensembleInsert),std::move(songInsert),std::move(audioSources),std::move(prePost)),true);
        setResizable(true,false);setResizeLimits(480,460,1000,1000);centreWithSize(680,660);
    }
    ~DialogueWindow()override{clearContentComponent();}
    void configure(Muse m,int speed,const juce::String& initial){if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent()))p->configure(m,speed,initial);}
    void startNatural(){if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent()))p->startNatural();}
    void submitRecognized(){if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent()))p->submitRecognized();}
    void visibilityChanged()override{juce::DocumentWindow::visibilityChanged();if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent())){if(isShowing())p->activate();else p->deactivate();}}
    void closeButtonPressed()override{setVisible(false);if(onClose)onClose();}
private:std::function<void()> onClose;
};
}
