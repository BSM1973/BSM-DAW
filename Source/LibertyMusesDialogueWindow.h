#pragma once
#include "LibertyMusesDialogue.h"
#include "LibertyMusesVoiceEngine.h"
#include "LibertyMusesAvatar.h"
#include <ctime>
#include <juce_gui_basics/juce_gui_basics.h>
namespace liberty::muses {
// Modal workflow in a separate native window; microphone capture and main
// MUSES controls are hidden before this window becomes active.
class DialoguePanel final:public juce::Component,private juce::Timer{
public:
    DialoguePanel(VoiceEngine& engine,std::function<DialogueContext()> context,std::function<bool()> safe,std::function<bool()> reduced={})
        :voice(engine),getContext(std::move(context)),safeToSpeak(std::move(safe)),reducedMotion(std::move(reduced)){
        setOpaque(true);
        historyView.setMultiLine(true);historyView.setReadOnly(true);historyView.setScrollbarsShown(true);addAndMakeVisible(historyView);
        question.setMultiLine(true);question.setInputRestrictions(800);question.setTextToShowWhenEmpty(utf8("Votre question musicale…"),juce::Colour(0xff91a8b7));addAndMakeVisible(question);
        send.setButtonText("Dialoguer");cancel.setButtonText("Annuler");clear.setButtonText("Effacer la conversation");speak.setButtonText(utf8("Lire la réponse"));stop.setButtonText("Stop voix");
        for(auto* b:{&send,&cancel,&clear,&speak,&stop})addAndMakeVisible(*b);
        status.setColour(juce::Label::textColourId,juce::Colour(0xffd5e8f4));addAndMakeVisible(status);
        send.onClick=[this]{submit();};cancel.onClick=[this]{cancelWork();setStatus(utf8("Demande annulée."));refresh();};
        clear.onClick=[this]{cancelWork();history.clear(muse);lastAnswer.clear();renderHistory();refresh();};
        speak.onClick=[this]{if(!lastAnswer.isEmpty()&&safeToSpeak&&safeToSpeak()){voice.start(muse,speed,lastAnswer);voiceStatus=voice.poll();refresh();}};
        stop.onClick=[this]{voice.stop();voiceStatus={};refresh();repaint();};
        question.onTextChange=[this]{refresh();};refresh();
    }
    ~DialoguePanel()override{deactivate();if(future.valid())future.wait();}
    void configure(Muse selected,int newSpeed,const juce::String& initial){
        cancelWork();muse=selected;speed=std::clamp(newSpeed,70,130);lastActivity=Activity::Idle;
        displayed=facePose(muse,Activity::Idle,{},true);transitionFrom=displayed;transitionAt=juce::Time::getMillisecondCounterHiRes();
        question.setText(initial.substring(0,800),false);
        const auto& turns=history.get(muse);lastAnswer=turns.empty()?juce::String():turns.back().answer;
        renderHistory();setStatus(utf8("Moteur local : 127.0.0.1:8080"));refresh();repaint();
    }
    void activate(){startTimerHz(30);refresh();}
    void deactivate(){stopTimer();cancelWork();}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));
        const auto& id=identities[std::min(size_t(muse),identities.size()-1)];
        const auto colour=juce::Colour(0xff000000u|id.colour);
        const auto now=juce::Time::getMillisecondCounterHiRes();
        const bool reduced=reducedMotion&&reducedMotion();
        const bool speaking=voiceStatus.playing&&voiceStatus.speaker==muse;
        const bool thinking=(future.valid()&&flag&&!flag->load())||voiceStatus.preparing;
        const auto activity=speaking?Activity::Speaking:thinking?Activity::Thinking:
            lastAnswer.isNotEmpty()?Activity::Satisfied:Activity::Idle;
        const auto motion=characterMotion(activity,{},(now-avatarStart)/1000.,reduced);
        SpeechFrame speech{muse,speaking,voiceStatus.envelope,0.};
        const auto target=facePose(muse,activity,motion,reduced,speech);
        if(activity!=lastActivity){transitionFrom=displayed;transitionAt=now;lastActivity=activity;}
        displayed=reduced?target:mixFace(transitionFrom,target,smoothTransition((now-transitionAt)/1000.));
        displayed.mouth=target.mouth;
        drawMuseAvatar(g,{12.f,8.f,104.f,104.f},muse,motion,displayed,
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
    }
    void resized()override{
        auto a=getLocalBounds().reduced(12);a.removeFromTop(110);
        status.setBounds(a.removeFromTop(24));a.removeFromTop(5);
        auto bottom=a.removeFromBottom(30);const int third=(bottom.getWidth()-12)/3;
        clear.setBounds(bottom.removeFromLeft(third));bottom.removeFromLeft(6);speak.setBounds(bottom.removeFromLeft(third));bottom.removeFromLeft(6);stop.setBounds(bottom);
        a.removeFromBottom(6);auto actions=a.removeFromBottom(30);send.setBounds(actions.removeFromLeft((actions.getWidth()-6)/2));actions.removeFromLeft(6);cancel.setBounds(actions);
        a.removeFromBottom(6);question.setBounds(a.removeFromBottom(74));a.removeFromBottom(6);historyView.setBounds(a);
    }
private:
    void setStatus(juce::String text){status.setText(std::move(text),juce::dontSendNotification);}
    void renderHistory(){
        juce::String text;
        for(const auto& t:history.get(muse))text+=utf8("Vous : ")+t.question+"\n"+utf8("MUSE : ")+t.answer+"\n\n";
        historyView.setText(text,false);
    }
    void submit(){
        if(future.valid()||!getContext||!safeToSpeak||!safeToSpeak())return;
        const auto q=question.getText().trim().substring(0,800);if(q.isEmpty())return;
        voice.stop();voiceStatus={};
        auto context=getContext();context.muse=muse;
        const auto body=dialogueRequest(context,history.get(muse),q);
        pendingQuestion=q;lastAnswer.clear();
        try{
            flag=std::make_shared<std::atomic<bool>>(false);
            future=std::async(std::launch::async,[body,flag=flag]{return askLocalModel(body,*flag);});
            setStatus(utf8("Réflexion du modèle local…"));
        }catch(...){setStatus(utf8("Impossible de démarrer la conversation."));}
        refresh();
    }
    void cancelWork(){if(flag)flag->store(true);pendingQuestion.clear();voice.stop();voiceStatus={};repaint();}
    void timerCallback()override{
        if(!isShowing()){deactivate();return;}
        if(!safeToSpeak||!safeToSpeak()){voice.stop();voiceStatus={};}
        if(future.valid()&&future.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try{
                auto result=future.get();
                if(flag&&!flag->load()&&!result.cancelled){
                    if(result.error.isNotEmpty())setStatus(result.error);
                    else{
                        history.add(muse,pendingQuestion,result.answer);lastAnswer=result.answer;
                        question.clear();renderHistory();setStatus(utf8("Réponse locale disponible."));
                        if(safeToSpeak&&safeToSpeak())voice.start(muse,speed,lastAnswer);
                    }
                }
            }catch(...){setStatus(utf8("Erreur du modèle local."));}
            pendingQuestion.clear();
        }
        voiceStatus=voice.poll();
        refresh();repaint();
    }
    void refresh(){
        const bool busy=future.valid(),safe=safeToSpeak&&safeToSpeak();
        send.setEnabled(!busy&&safe&&!question.getText().trim().isEmpty());cancel.setEnabled(busy);
        question.setEnabled(!busy);clear.setEnabled(!busy);
        speak.setEnabled(!busy&&safe&&!lastAnswer.isEmpty()&&!voiceStatus.preparing&&!voiceStatus.playing);
        stop.setEnabled(voiceStatus.preparing||voiceStatus.playing);
        if(voiceStatus.message.isNotEmpty()&&!busy)status.setText(voiceStatus.message,juce::dontSendNotification);
    }
    VoiceEngine& voice;std::function<DialogueContext()> getContext;std::function<bool()> safeToSpeak,reducedMotion;
    FacePose displayed,transitionFrom;Activity lastActivity=Activity::Idle;double avatarStart=juce::Time::getMillisecondCounterHiRes(),transitionAt=avatarStart;
    Muse muse=Muse::Luma;int speed=100;DialogueHistory history;
    juce::TextEditor historyView,question;juce::Label status;juce::TextButton send,cancel,clear,speak,stop;
    std::future<DialogueResult> future;std::shared_ptr<std::atomic<bool>> flag;juce::String pendingQuestion,lastAnswer;VoiceStatus voiceStatus;
};
class DialogueWindow final:public juce::DocumentWindow{
public:
    DialogueWindow(VoiceEngine& voice,std::function<DialogueContext()> ctx,std::function<bool()> safe,std::function<void()> closed,std::function<bool()> reduced={})
        :juce::DocumentWindow(utf8("MUSES — CONVERSATION"),juce::Colour(0xff101821),juce::DocumentWindow::closeButton),onClose(std::move(closed)){
        setUsingNativeTitleBar(true);setContentOwned(new DialoguePanel(voice,std::move(ctx),std::move(safe),std::move(reduced)),true);
        setResizable(true,false);setResizeLimits(480,460,1000,900);centreWithSize(560,540);
    }
    ~DialogueWindow()override{clearContentComponent();}
    void configure(Muse m,int speed,const juce::String& initial){if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent()))p->configure(m,speed,initial);}
    void visibilityChanged()override{juce::DocumentWindow::visibilityChanged();if(auto* p=dynamic_cast<DialoguePanel*>(getContentComponent())){if(isShowing())p->activate();else p->deactivate();}}
    void closeButtonPressed()override{setVisible(false);if(onClose)onClose();}
private:std::function<void()> onClose;
};
}
