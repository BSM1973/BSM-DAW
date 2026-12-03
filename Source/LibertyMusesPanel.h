#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "LibertyMusesSession.h"
#include "LibertyMusesFace.h"
#include "LibertyMusesVoiceControls.h"
#include "LibertyMusesRecognition.h"
#include "LibertyMusesDialogue.h"
#include <array>
#include <functional>
#include <limits>

namespace liberty::muses {
// Standalone native JUCE component. Host must supply transport snapshots on UI thread.
// This panel does not touch the audio engine, project or transport; no fake playback.
class Panel final : public juce::Component, private juce::Timer {
public:
    Panel() {
        setOpaque(true);
        for (size_t i=0;i<tabs.size();++i) {
            auto& tab=tabs[i]; const auto id=identities[i];
            tab.setButtonText(from(id.name)); tab.setClickingTogglesState(false);
            tab.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff22303d));
            tab.setColour(juce::TextButton::textColourOffId,colour(id.id));
            tab.onClick=[this,id]{stopVoice();stopAudition();if(session.selected()!=id.id){previousMuse=session.selected();identityChangedAt=juce::Time::getMillisecondCounterHiRes();}session.select(id.id);refresh();}; addAndMakeVisible(tab);
        }
        const std::array<const char*,8> names={"Funk","Rock","Metal","Jazz","Hip-hop","House","Techno","Afro"};
        for(size_t i=0;i<names.size();++i)style.addItem(names[i],int(i+1));
        style.setSelectedId(1,juce::dontSendNotification);
        variant.addItem(juce::String::fromUTF8("A — Essentiel"),1);variant.addItem(juce::String::fromUTF8("B — Expressif"),2);variant.addItem(juce::String::fromUTF8("C — Alternatif"),3);variant.setSelectedId(1,juce::dontSendNotification);
        for(auto* c:{&style,&variant}) {c->setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff22303d));c->setColour(juce::ComboBox::textColourId,juce::Colours::white);c->onChange=[this]{configure();};addAndMakeVisible(*c);}
        variant.onChange=[this]{const bool resume=auditionActive;stopAudition();error.clear();const auto id=variant.getSelectedId();if(id>=1&&id<=3)session.switchVariation(Variation(id-1));refresh();if(resume&&session.proposal())startAudition();};
        energyLabel.setText(juce::String::fromUTF8("Énergie"),juce::dontSendNotification);humanLabel.setText("Humanisation",juce::dontSendNotification);
        for(auto* l:{&energyLabel,&humanLabel}){l->setColour(juce::Label::textColourId,juce::Colour(0xffcbdbe4));addAndMakeVisible(*l);}
        for(auto* slider:{&energy,&human}){slider->setRange(0,100,1);slider->setSliderStyle(juce::Slider::LinearHorizontal);slider->setTextBoxStyle(juce::Slider::TextBoxRight,false,46,22);slider->setTextValueSuffix(" %");slider->setColour(juce::Slider::trackColourId,colour(Muse::Pulse));slider->onValueChange=[this]{configure();};addAndMakeVisible(*slider);}
        energy.setValue(65,juce::dontSendNotification);human.setValue(20,juce::dontSendNotification);
        generate.setButtonText(juce::String::fromUTF8("Générer le groove MIDI"));generate.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff82531c));generate.onClick=[this]{stopAudition();try{session.generate(++seed);error.clear();}catch(...){error=juce::String::fromUTF8("Génération impossible.");}refresh();};addAndMakeVisible(generate);
        audition.setButtonText(juce::String::fromUTF8("Écouter"));audition.onClick=[this]{startAudition();};addChildComponent(audition);
        stopButton.setButtonText(juce::String::fromUTF8("Arrêter"));stopButton.onClick=[this]{stopAudition();refresh();};addChildComponent(stopButton);
        kitMode.setButtonText("Kit du projet");kitMode.onClick=[this]{stopAudition();error.clear();refresh();};addChildComponent(kitMode);
        level.setSliderStyle(juce::Slider::LinearHorizontal);level.setRange(0,100,1);level.setValue(100,juce::dontSendNotification);level.setTextBoxStyle(juce::Slider::TextBoxRight,false,45,22);level.setTextValueSuffix(" %");level.setTooltip(juce::String::fromUTF8("Niveau de préécoute (maximum -9,1 dB)"));level.onValueChange=[this]{if(previewGain)previewGain(float(level.getValue())*.0035f);};addChildComponent(level);
        insertButton.setButtonText(juce::String::fromUTF8("Insérer dans l’ARRANGER"));
        insertButton.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff82531c));
        insertButton.onClick=[this]{
            if(transportProvider)transport=transportProvider();
            if(transport.playing||!insertRequest||!session.proposal())return;
            stopVoice();stopAudition();error.clear();refresh();
            // The host receives a copy; changing the proposal cannot silently
            // change what the pending confirmation will insert.
            insertRequest(*session.proposal(),insertButton);
        };
        addChildComponent(insertButton);
        addChildComponent(voiceControls);
        voiceControls.speak.onClick=[this]{
            if(transportProvider)transport=transportProvider();
            if(transport.playing||!voiceStart)return;
            stopAudition();voiceStart(session.selected(),int(voiceControls.speed.getValue()));pollVoice();refresh();
        };
        voiceControls.stopButton.onClick=[this]{stopVoice();refresh();};
        voiceControls.recognize.onClick=[this]{if(transportProvider)transport=transportProvider();if(transport.playing||!recognitionRequest)return;stopVoice();stopAudition();recognitionRequest();};
        voiceControls.dialogue.onClick=[this]{if(!dialogueRequest)return;stopVoice();stopAudition();dialogueRequest();};
        voiceControls.volume.onValueChange=[this]{if(voiceGain)voiceGain(float(voiceControls.volume.getValue())*.005f);};
        reduced.setButtonText(juce::String::fromUTF8("Animations réduites"));reduced.onClick=[this]{repaint();};addAndMakeVisible(reduced);
        refresh();
    }
    ~Panel() override {stopTimer();stopVoice();stopAudition();}
    void setTransportSnapshot(TransportSnapshot snapshot) noexcept {transport=snapshot;}
    void setTransportProvider(std::function<TransportSnapshot()> provider) { transportProvider=std::move(provider); }
    void setAnimationPreference(std::function<bool()> provider) { animationPreference=std::move(provider); repaint(); }
    void setPreviewCallbacks(std::function<bool(const Groove&,double)> play,std::function<void()> stop,std::function<bool()> running){
        stopAudition();previewPlay=std::move(play);previewStop=std::move(stop);previewRunning=std::move(running);refresh();
    }
    void setKitPreviewCallbacks(std::function<juce::String(const Groove&,double)> kit,std::function<void(float)> gain,std::function<double()> position){
        stopAudition();kitPlay=std::move(kit);previewGain=std::move(gain);previewPosition=std::move(position);refresh();
    }
    using InsertRequest=std::function<void(Groove,juce::Component&)>;
    void setInsertRequest(InsertRequest callback){insertRequest=std::move(callback);refresh();}
    void setPreviewStatusCallbacks(std::function<bool()> preparing,std::function<juce::String()> takeError){previewPreparing=std::move(preparing);previewError=std::move(takeError);}
    void setDialogueRequest(std::function<void()> request){dialogueRequest=std::move(request);voiceControls.dialogue.setVisible(bool(dialogueRequest));refresh();}
    DialogueContext dialogueContext(bool kit)const{
        auto snapshot=transportProvider?transportProvider():transport;
        constexpr std::array<const char*,8> names{{"Funk","Rock","Metal","Jazz","Hip-hop","House","Techno","Afro"}};
        const auto* proposal=session.proposal();
        return {session.selected(),snapshot.bpm,snapshot.playing,kit,proposal?int(proposal->notes.size()):0,
            juce::String(names[static_cast<size_t>(session.style())])};
    }
    int dialogueSpeed()const{return int(voiceControls.speed.getValue());}
    void setRecognitionRequest(std::function<void()> request){recognitionRequest=std::move(request);voiceControls.recognize.setVisible(bool(recognitionRequest));refresh();}
    void applySpokenCommand(SpokenCommand command){
        const int n=int(command);
        if(n>=int(SpokenCommand::Luma)&&n<=int(SpokenCommand::Nexus)){tabs[size_t(n-1)].onClick();return;}
        if(command==SpokenCommand::Generate){tabs[size_t(Muse::Pulse)].onClick();generate.onClick();}
        else if(command==SpokenCommand::Stop){stopVoice();stopAudition();refresh();}
    }
    void setVoiceCallbacks(std::function<void(Muse,int)> start,std::function<void()> stop,
                           std::function<VoiceStatus()> poll,std::function<void(float)> gain){
        stopVoice();voiceStart=std::move(start);voiceStop=std::move(stop);voicePoll=std::move(poll);voiceGain=std::move(gain);
        if(voiceGain)voiceGain(float(voiceControls.volume.getValue())*.005f);refresh();
    }
    void setWindowActive(bool active) { if(active) { startTimerHz(30); repaint(); } else {stopTimer();stopVoice();stopAudition();refresh();} }
    void visibilityChanged() override { setWindowActive(isShowing()); }
    // Host sets only genuine activity events (e.g. actual playback or voice).
    void setActivity(Activity activity) noexcept {session.setActivity(activity);repaint();}
    // Future voice backend: UI-thread only, refreshed from real output
    // telemetry. Stale frames, a different speaker and invalid levels are ignored.
    void updateSpeechEnvelope(Muse speaker,bool playing,double level)noexcept{
        speechFrame={speaker,playing,level,0.};speechUpdatedAt=juce::Time::getMillisecondCounterHiRes();repaint();
    }
    const Groove* getCurrentProposal() const noexcept {return session.proposal();}
    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xff101821));
        if(getWidth()<300||getHeight()<minimumContentHeight()){g.setColour(juce::Colours::white);g.setFont(14.f);g.drawFittedText(juce::String::fromUTF8("Agrandissez le panneau MUSES."),getLocalBounds().reduced(12),juce::Justification::centred,3);return;}
        const auto id=identities[static_cast<size_t>(session.selected())];const auto accent=colour(id.id);
        g.setColour(juce::Colour(0xffedfaff));g.setFont(18.f);g.drawText("LIBERTY MUSES",12,6,getWidth()-24,24,juce::Justification::centredLeft);
        g.setFont(11.f);g.setColour(juce::Colour(0xff91a8b7));g.drawText("PARTENAIRES MUSICAUX",12,30,getWidth()-24,16,juce::Justification::centredLeft);
        const auto now=juce::Time::getMillisecondCounterHiRes();
        const bool reducedMotion=!animationEnabled();
        auto speech=currentSpeech(now);
        const auto activity=effectiveActivity(speech);
        auto a=characterMotion(activity,transport,(now-startTime)/1000.0,reducedMotion);
        const auto target=facePose(id.id,activity,a,reducedMotion,speech);
        // Transition from the last displayed face; fast state changes do
        // not restart from a discontinuous default pose.
        if(faceMuse!=id.id){faceMuse=id.id;lastActivity=activity;lastFace=target;faceFrom=target;faceChangedAt=now;}
        if(lastActivity!=activity){faceFrom=lastFace;lastActivity=activity;faceChangedAt=now;}
        lastFace=reducedMotion?target:mixFace(faceFrom,target,smoothTransition((now-faceChangedAt)/1000.));
        // Never blend stale mouth motion into a non-speaking face.
        lastFace.mouth=target.mouth;
        const auto rect=juce::Rectangle<float>(float(getWidth())/2.f-52.f,88.f,104.f,104.f);
        const float blend=reducedMotion?1.f:float(smoothTransition((now-identityChangedAt)/1000.));
        if(previousMuse!=id.id&&blend<1.f){
            g.beginTransparencyLayer(1.f-blend);
            drawAvatar(g,rect,previousMuse,a,facePose(previousMuse,Activity::Idle,a,reducedMotion));
            g.endTransparencyLayer();
            g.beginTransparencyLayer(blend);drawAvatar(g,rect,id.id,a,lastFace);g.endTransparencyLayer();
        }else drawAvatar(g,rect,id.id,a,lastFace);
        g.setColour(accent);g.setFont(22.f);g.drawText(from(id.name),12,192,getWidth()-24,26,juce::Justification::centred);
        g.setColour(juce::Colour(0xffcad9e2));g.setFont(13.f);g.drawText(from(id.role),12,219,getWidth()-24,18,juce::Justification::centred);
        g.setFont(12.f);g.setColour(accent);g.drawText(activityText(activity),12,239,getWidth()-24,18,juce::Justification::centred);
        if(id.id!=Muse::Pulse){g.setFont(13.f);g.setColour(juce::Colour(0xffa4b7c3));g.drawFittedText(juce::String::fromUTF8("Identité interactive disponible. Le moteur musical de cet assistant n'est pas encore intégré."),getLocalBounds().withTrimmedTop(272+voiceOffset()).withTrimmedBottom(44).reduced(16),juce::Justification::centred,4);return;}
        if(!error.isEmpty()){g.setColour(juce::Colours::salmon);g.drawFittedText(error,juce::Rectangle<int>(12,(insertRequest?514:kitPlay?482:previewPlay?452:419)+voiceOffset(),getWidth()-24,32),juce::Justification::centred,2);return;}
        const int top=(insertRequest?514:kitPlay?482:previewPlay?452:420)+voiceOffset();
        drawGroove(g,juce::Rectangle<int>(12,top,getWidth()-24,getHeight()-top-40));
    }
    void resized() override {
        const bool fits=getWidth()>=300&&getHeight()>=minimumContentHeight();
        auto row=juce::Rectangle<int>(12,52,std::max(0,getWidth()-24),30);
        for(size_t i=0;i<tabs.size();++i){const int width=row.getWidth()/int(tabs.size()-i);tabs[i].setBounds(row.removeFromLeft(width).reduced(2,0));tabs[i].setVisible(fits);}
        const int w=std::max(0,getWidth()-24),dy=voiceOffset();
        voiceControls.setBounds(12,260,w,75);voiceControls.setVisible(fits&&bool(voiceStart));
        voiceControls.update(voiceStatus,transport.playing);
        voiceControls.recognize.setEnabled(!transport.playing);
        style.setBounds(12,268+dy,w,26);variant.setBounds(12,300+dy,w,26);
        energyLabel.setBounds(12,331+dy,92,24);energy.setBounds(104,331+dy,std::max(0,w-92),24);
        humanLabel.setBounds(12,359+dy,92,24);human.setBounds(104,359+dy,std::max(0,w-92),24);
        generate.setBounds(12,388+dy,w,28);reduced.setBounds(12,std::max(0,getHeight()-34),w,26);reduced.setVisible(fits);
        const bool pulse=fits&&session.selected()==Muse::Pulse;
        setPulseVisibility(pulse);
        const int half=std::max(0,(w-6)/2);
        audition.setBounds(12,420+dy,half,26);stopButton.setBounds(18+half,420+dy,std::max(0,w-half-6),26);
        audition.setVisible(pulse&&bool(previewPlay));stopButton.setVisible(pulse&&bool(previewPlay));
        audition.setEnabled(bool(session.proposal())&&!transport.playing&&!auditionActive);
        stopButton.setEnabled(auditionActive);
        kitMode.setBounds(12,452+dy,half,26);level.setBounds(18+half,452+dy,std::max(0,w-half-6),26);
        kitMode.setVisible(pulse&&bool(kitPlay));level.setVisible(pulse&&bool(previewGain));
        insertButton.setBounds(12,482+dy,w,28);insertButton.setVisible(pulse&&bool(insertRequest));
        insertButton.setEnabled(bool(session.proposal())&&!transport.playing);
    }
private:
    int voiceOffset()const noexcept{return voiceStart?80:0;}
    int minimumContentHeight()const noexcept{return (insertRequest?600:kitPlay?570:520)+voiceOffset();}
    static juce::String from(std::string_view s){return juce::String::fromUTF8(s.data(),int(s.size()));}
    static juce::Colour colour(Muse m){return juce::Colour(0xff000000u|identities[static_cast<size_t>(m)].colour);}
    void configure(){stopAudition();session.configure(Style(style.getSelectedId()-1),Variation(variant.getSelectedId()-1),int(energy.getValue()),int(human.getValue()));error.clear();refresh();}
    void setPulseVisibility(bool v){for(juce::Component* c:std::array<juce::Component*,7>{&style,&variant,&energy,&human,&energyLabel,&humanLabel,&generate})c->setVisible(v);}
    void refresh(){for(size_t i=0;i<tabs.size();++i)tabs[i].setColour(juce::TextButton::buttonColourId,i==static_cast<size_t>(session.selected())?colour(session.selected()).withMultipliedBrightness(0.30f):juce::Colour(0xff22303d));resized();repaint();}
    void startAudition(){
        stopVoice();stopAudition();error.clear();
        if(transportProvider)transport=transportProvider();
        if(transport.playing){error=juce::String::fromUTF8("Arrêtez la lecture du projet pour écouter PULSE.");refresh();return;}
        if(auto* proposal=session.proposal();proposal){
            bool ok=false;
            if(kitMode.getToggleState()&&kitPlay){error=kitPlay(*proposal,transport.bpm);ok=error.isEmpty();}
            else if(previewPlay)ok=previewPlay(*proposal,transport.bpm);
            if(ok){auditionActive=true;session.setActivity(previewPreparing&&previewPreparing()?Activity::Thinking:Activity::Listening);}
        }
        if(!auditionActive&&error.isEmpty())error=juce::String::fromUTF8("Préécoute indisponible : vérifiez la sortie audio et le tempo (20–400 BPM).");
        refresh();
    }
    void stopAudition(){
        if(auditionActive){if(previewStop)previewStop();auditionActive=false;session.setActivity(session.proposal()?Activity::Satisfied:Activity::Idle);}
    }
    void stopVoice(){if(voiceStop)voiceStop();voiceStatus={};updateSpeechEnvelope(session.selected(),false,0.);voiceControls.update(voiceStatus,transport.playing);}
    void pollVoice(){if(!voicePoll)return;voiceStatus=voicePoll();updateSpeechEnvelope(voiceStatus.speaker,voiceStatus.playing,voiceStatus.envelope);voiceControls.update(voiceStatus,transport.playing);}
    bool animationEnabled() const { return !reduced.getToggleState()&&(!animationPreference||animationPreference()); }
    void timerCallback() override {
        if(!isShowing()){stopTimer();return;}
        const bool wasPlaying=transport.playing;
        if(transportProvider)transport=transportProvider();
        if(transport.playing&&(voiceStatus.preparing||voiceStatus.playing))stopVoice();
        pollVoice();
        if(auditionActive&&(transport.playing||(previewRunning&&!previewRunning()))){
            if(previewError){auto message=previewError();if(message.isNotEmpty())error=message;}
            stopAudition();refresh();
        }else if(auditionActive&&session.activity()==Activity::Thinking&&previewPreparing&&!previewPreparing()){session.setActivity(Activity::Listening);refresh();}
        else if(wasPlaying!=transport.playing)refresh();
        const bool enabled=animationEnabled();
        const bool speaking=validSpeech(session.selected(),currentSpeech(juce::Time::getMillisecondCounterHiRes()));
        if(enabled||enabled!=lastAnimationEnabled||auditionActive||speaking!=lastSpeechActive)repaint();
        lastSpeechActive=speaking;
        lastAnimationEnabled=enabled;
    }
    SpeechFrame currentSpeech(double now)const noexcept{auto frame=speechFrame;frame.ageSeconds=(now-speechUpdatedAt)/1000.;return frame;}
    Activity effectiveActivity(SpeechFrame speech)const noexcept{if(validSpeech(session.selected(),speech))return Activity::Speaking;return session.activity()==Activity::Speaking?Activity::Idle:session.activity();}
    juce::String activityText(Activity activity) const {switch(activity){case Activity::Idle:return "Disponible";case Activity::Listening:return juce::String::fromUTF8("Écoute");case Activity::Thinking:return juce::String::fromUTF8("Réflexion");case Activity::Speaking:return "Conversation";case Activity::Producing:return "Production";case Activity::Satisfied:return juce::String::fromUTF8("Proposition prête");}return {};}
    static void drawAvatar(juce::Graphics& g,juce::Rectangle<float> r,Muse id,Motion motion,FacePose pose){
        const auto c=colour(id);const auto center=r.getCentre();const float x=center.x,y=center.y;
        g.setColour(c.withAlpha(float(0.05+0.12*motion.glow)));g.fillEllipse(r);
        g.setColour(c.withAlpha(float(0.35+0.45*motion.glow)));g.drawEllipse(r.reduced(5),1.5f);
        juce::Path shell;
        switch(id){
            case Muse::Luma:shell.addRoundedRectangle(r.reduced(17),19.f);break;
            case Muse::Pulse:shell.startNewSubPath(x,y-38);shell.lineTo(x+33,y-19);shell.lineTo(x+33,y+19);shell.lineTo(x,y+38);shell.lineTo(x-33,y+19);shell.lineTo(x-33,y-19);shell.closeSubPath();break;
            case Muse::Aria:shell.startNewSubPath(x,y-38);shell.cubicTo(x+54,y-4,x+38,y+20,x,y+38);shell.cubicTo(x-38,y+20,x-54,y-4,x,y-38);shell.closeSubPath();break;
            case Muse::Atlas:shell.startNewSubPath(x,y-40);shell.lineTo(x+37,y);shell.lineTo(x,y+40);shell.lineTo(x-37,y);shell.closeSubPath();break;
            case Muse::Nexus:shell.startNewSubPath(x-23,y-33);shell.lineTo(x+23,y-33);shell.lineTo(x+38,y);shell.lineTo(x+23,y+33);shell.lineTo(x-23,y+33);shell.lineTo(x-38,y);shell.closeSubPath();break;
        }
        g.setColour(c.withAlpha(0.16f));g.fillPath(shell);g.setColour(c);g.strokePath(shell,juce::PathStrokeType(1.7f));
        auto face=juce::Rectangle<float>(x-24,y-12,48,30);g.setColour(juce::Colour(0xff0a131c));g.fillRoundedRectangle(face,8);g.setColour(c);g.drawRoundedRectangle(face,8,1);
        const float h=std::max(1.f,8.f*float(pose.eyes)),gaze=3.f*float(pose.gaze);
        const float eyeWidth=5.f+3.f*float(pose.width);
        g.fillRoundedRectangle(x-13+gaze,y-3-h*.5f,eyeWidth,h,2);
        g.fillRoundedRectangle(x+5+gaze,y-3-h*.5f,eyeWidth,h,2);
        const float brow=2.f*float(pose.brow);
        g.drawLine(x-15,y-9+brow,x-6,y-10-brow,1.1f);
        g.drawLine(x+5,y-10-brow,x+14,y-9+brow,1.1f);
        const float halfMouth=4.f+4.f*float(pose.width);
        if(pose.mouth>.04)g.fillEllipse(x-halfMouth,y+7,2*halfMouth,1.f+6.f*float(pose.mouth));
        else {juce::Path mouth;mouth.startNewSubPath(x-halfMouth,y+8);mouth.quadraticTo(x,y+8+5.f*float(pose.smile),x+halfMouth,y+8);g.strokePath(mouth,juce::PathStrokeType(1.4f));}
        for(int i=0;i<3;++i){g.setColour(c.withAlpha(0.35f+0.2f*float(i)));g.fillRoundedRectangle(x-10+8*i,y+26,5,2,1);}
    }
    void drawGroove(juce::Graphics& g,juce::Rectangle<int> r){
        g.setColour(juce::Colour(0xff0b121a));g.fillRoundedRectangle(r.toFloat(),5);auto inner=r.reduced(7);g.setColour(juce::Colour(0xffb7cad6));g.setFont(11.f);
        g.drawText((kitPlay?juce::String(kitMode.getToggleState()?"KIT · PADS 1/2/4/14":"SYNTHÈSE LOCALE"):juce::String::fromUTF8("APERÇU MIDI · 4 MESURES · 4/4")),inner.removeFromTop(16),juce::Justification::centredLeft);
        const auto* p=session.proposal();if(!p){g.drawFittedText(juce::String::fromUTF8("Générez une proposition pour afficher ses notes."),inner,juce::Justification::centred,2);return;}
        if(inner.getHeight()<20)return;
        const float width=float(inner.getWidth());const float height=float(inner.getHeight())/5.f;
        for(int i=0;i<=16;++i){g.setColour(juce::Colour(i%4==0?0xff455563:0xff24313d));float x=float(inner.getX())+width*float(i)/16.f;g.drawVerticalLine(int(x),float(inner.getY()),float(inner.getBottom()));}
        for(auto n:p->notes){const int lane=n.pitch==36?0:n.pitch==38?1:n.pitch==42?2:n.pitch==51?3:4;const float x=float(inner.getX())+width*float(n.tick)/Groove::length;const float noteWidth=std::min(float(inner.getRight())-x,std::max(1.f,width*float(n.duration)/Groove::length));g.setColour(colour(Muse::Pulse).withAlpha(0.35f+0.65f*float(n.velocity)/127.f));g.fillRect(x,float(inner.getY())+height*float(lane)+1.f,noteWidth,std::max(1.f,height-2.f));}
        if(auditionActive&&previewPosition){const int x=inner.getX()+juce::roundToInt(width*float(std::clamp(previewPosition(),0.,1.)));g.setColour(juce::Colours::white);g.drawVerticalLine(std::min(x,inner.getRight()-1),float(inner.getY()),float(inner.getBottom()));}
    }
    Muse previousMuse=Muse::Luma,faceMuse=Muse::Luma;Activity lastActivity=Activity::Idle;
    FacePose lastFace=facePose(Muse::Luma,Activity::Idle,{},true),faceFrom=lastFace;
    SpeechFrame speechFrame;double speechUpdatedAt=0.,identityChangedAt=0.,faceChangedAt=0.;
    VoiceControls voiceControls;VoiceStatus voiceStatus;std::function<void()> recognitionRequest,dialogueRequest;
    std::function<void(Muse,int)> voiceStart;std::function<void()> voiceStop;std::function<VoiceStatus()> voicePoll;std::function<void(float)> voiceGain;
    Session session;std::function<bool(const Groove&,double)> previewPlay;std::function<void()> previewStop;std::function<bool()> previewRunning,previewPreparing;std::function<juce::String()> previewError;bool auditionActive=false;TransportSnapshot transport;std::function<TransportSnapshot()> transportProvider;std::function<bool()> animationPreference;bool lastAnimationEnabled=true,lastSpeechActive=false;std::array<juce::TextButton,5> tabs;juce::ComboBox style,variant;juce::Slider energy,human;juce::Label energyLabel,humanLabel;juce::TextButton generate,audition,stopButton,insertButton;InsertRequest insertRequest;juce::ToggleButton reduced,kitMode;juce::Slider level;std::function<juce::String(const Groove&,double)> kitPlay;std::function<void(float)> previewGain;std::function<double()> previewPosition;juce::String error;std::uint32_t seed=0;double startTime=juce::Time::getMillisecondCounterHiRes();
};
} // namespace liberty::muses
