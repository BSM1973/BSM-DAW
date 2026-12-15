#pragma once
#include "LibertyMusesMixAdvisorPanel.h"
#include "LibertyInsertPresence.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <chrono>
#include <future>
#include <functional>
#include <memory>
namespace liberty::muses {
// Message-thread callbacks resolve the host through a safe pointer. The worker
// owns only a copied one-shot snapshot, never a project or plugin pointer.
struct PrePostControls{
    std::function<int()> laneCount;
    std::function<bool(int)> arm;
    std::function<bool(PrePostSnapshot&)> take;
    std::function<void()> cancel;
    // Structural generation only, not a complete mix/plugin revision.
    std::function<std::optional<std::uint64_t>()> topologyRevision={};
    std::function<bool(const PrePostSnapshot*,size_t,bool,bool)> monitor={};
    std::function<std::function<bool(double)>(int)> bindFader={};
    std::function<int(bool)> historyLane={};
    std::function<bool(bool,int)> restoreFader={};
    explicit operator bool()const{return bool(laneCount)&&bool(arm)&&bool(take)&&bool(cancel);}
};
// Single owned window; historical evidence expires with its capture owner.
class CapturedMixAdvisorWindow final:public juce::DocumentWindow{
public:
    explicit CapturedMixAdvisorWindow(const CapturedMixAdvice& evidence,std::function<bool(double)> apply)
        :juce::DocumentWindow("MUSES - MIX ADVISOR",juce::Colour(0xff101821),juce::DocumentWindow::closeButton){
        setUsingNativeTitleBar(true);
        setContentOwned(new MixAdvisorPanel(evidence,std::move(apply)),true);
        setResizable(false,false);centreWithSize(720,460);
    }
    ~CapturedMixAdvisorWindow()override{clearContentComponent();}
    void closeButtonPressed()override{
        if(auto* p=dynamic_cast<MixAdvisorPanel*>(getContentComponent()))p->cancelReview();
        setVisible(false);
    }
};
class PrePostPanel final:public juce::Component,private juce::Timer{
public:
    explicit PrePostPanel(PrePostControls c):controls(std::move(c)){
        setOpaque(true);
        for(auto* item:std::array<juce::Component*,9>{{&lane,&capture,&cancelButton,&matched,&status,&advice,&delayLabel,&delaySamples,&advisorButton}})addAndMakeVisible(*item);
        lane.setComponentID("muses-prepost-lane");capture.setComponentID("muses-prepost-capture");
        cancelButton.setComponentID("muses-prepost-cancel");matched.setComponentID("muses-prepost-match");
        status.setComponentID("muses-prepost-status");advice.setComponentID("muses-prepost-advice");
        capture.setButtonText("Capturer");cancelButton.setButtonText("Annuler");
        for(auto* b:{&playA,&playB,&stopAudio})addAndMakeVisible(*b);
        playA.setButtonText("A - PRE");playB.setButtonText("B - POST");stopAudio.setButtonText("Stop");
        playA.setComponentID("muses-preview-a");playB.setComponentID("muses-preview-b");
        stopAudio.setComponentID("muses-preview-stop");
        playA.onClick=[this]{listen(false);};playB.onClick=[this]{listen(true);};
        stopAudio.onClick=[this]{stopMonitor();setStatus(juce::String::fromUTF8("Préécoute arrêtée."));};
        addAndMakeVisible(undoGain);addAndMakeVisible(redoGain);
        undoGain.setComponentID("muses-fader-undo");redoGain.setComponentID("muses-fader-redo");
        undoGain.onClick=[this]{restoreGain(false);};
        redoGain.onClick=[this]{restoreGain(true);};
        advisorButton.setButtonText("Mix Advisor");
        advisorButton.setComponentID("muses-prepost-mix-advisor");
        advisorButton.onClick=[this]{
            if(!hasResult()||busy())return;
            if(!captureTopologyCurrent()){invalidateTopology();return;}
            if(!advisorWindow){
                std::function<bool(double)> action;
                if(boundFader&&requestedTopology)action=[this](double db){
                    if(!hasResult()||busy()||!boundFader||!captureTopologyCurrent()||
                       requestedLane!=lane.getSelectedId()-1||requestedLane!=capturedAdvice.lane)return false;
                    auto commit=std::move(boundFader);
                    boundFader={};
                    return commit(db);
                };
                advisorWindow=std::make_unique<CapturedMixAdvisorWindow>(capturedAdvice,std::move(action));
            }
            advisorWindow->setVisible(true);advisorWindow->toFront(true);
        };
        matched.setButtonText(juce::String::fromUTF8("Comparer à RMS égal"));
        matched.setToggleState(true,juce::dontSendNotification);
        delayLabel.setText("Retard POST (samples)",juce::dontSendNotification);
        delaySamples.setRange(0,4096,1);delaySamples.setSliderStyle(juce::Slider::LinearHorizontal);
        delaySamples.setTextBoxStyle(juce::Slider::TextBoxRight,false,56,22);
        delaySamples.setComponentID("muses-prepost-delay");
        delaySamples.setTooltip(juce::String::fromUTF8("Retard manuel connu, appliqué aux mesures et à la préécoute de la prochaine capture."));
        lane.onChange=[this]{if(busy())cancelCapture();else clearSelectionResult();};
        delaySamples.onValueChange=[this]{if(busy())cancelCapture();else clearSelectionResult();};
        matched.onClick=[this]{stopMonitor();refresh();};
        capture.onClick=[this]{begin();};cancelButton.onClick=[this]{cancelCapture();};
        advice.setMultiLine(true);advice.setReadOnly(true);advice.setScrollbarsShown(true);
        setSize(660,500);refreshLanes();setStatus("Lancez la lecture du projet, puis capturez.");refresh();startTimerHz(15);
    }
    ~PrePostPanel()override{stopTimer();cancelCapture();if(worker.valid())worker.wait();}
    void cancelCapture(){
        if(waiting&&controls.cancel)controls.cancel();
        waiting=false;
        clearResult();
        if(worker.valid())discard=true;
        setStatus(juce::String::fromUTF8("Capture annulée."));refresh();
    }
    bool selectLane(int index){
        if(busy()||!controls||index<0||index>=controls.laneCount()||index>=512)return false;
        refreshLanes();
        if(lane.getSelectedId()!=index+1){lane.setSelectedId(index+1,juce::dontSendNotification);clearSelectionResult();}
        return lane.getSelectedId()==index+1;
    }
    void pollCapture(){timerCallback();}
    bool hasResult()const{return report.available;}
    const CapturedMixAdvice& historicalAdvice()const noexcept{return capturedAdvice;}
    bool hasAdvisorWindow()const noexcept{return bool(advisorWindow);}
    bool busy()const{return waiting||worker.valid();}
    bool keyPressed(const juce::KeyPress& key)override{
        const auto mods=key.getModifiers();
        if(!mods.isCommandDown()||mods.isAltDown()||
           (key.getKeyCode()!='Z'&&key.getKeyCode()!='Y'))return false;
        if(dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()))return false;
        const bool redo=mods.isShiftDown()||key.getKeyCode()=='Y';
        if(!(redo?redoGain:undoGain).isEnabled())return false;
        restoreGain(redo);return true;
    }
    void resized()override{
        playA.setBounds(206,8,92,28);playB.setBounds(304,8,96,28);stopAudio.setBounds(406,8,80,28);
        advisorButton.setBounds(492,8,156,28);
        lane.setBounds(12,48,180,28);capture.setBounds(200,48,100,28);cancelButton.setBounds(308,48,90,28);
        matched.setBounds(406,48,242,28);status.setBounds(12,82,636,26);delayLabel.setBounds(12,110,164,24);delaySamples.setBounds(180,110,468,24);advice.setBounds(12,332,636,120);
        undoGain.setBounds(12,460,314,28);redoGain.setBounds(334,460,314,28);
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xff769aff));g.setFont(18.f);
        g.drawText("NEXUS - PRE/POST FX",12,8,190,28,juce::Justification::centredLeft);
        constexpr const char* labels[]={"0-60","60-120","120-250","250-500","500-2k","2-6k","6-12k","12k+"};
        const bool match=matched.getToggleState();
        for(size_t k=0;k<8;++k){
            const float x=12.f+float(k)*79.5f;
            g.setColour(juce::Colour(0xff263544));g.fillRect(x+3,138.f,73.f,129.f);
            if(report.available){
                // RMS-scaled bars show absolute energy proxy; matched bars
                // show normalized spectral power, independent of gain.
                const auto height=[&](const AudioAwarenessFacts& f){
                    const double v=f.bands[k]*(match?1.:std::pow(10.,f.rmsDb/10.));
                    return 129.f*float(std::clamp(v,0.,1.));
                };
                const float a=height(report.pre),b=height(report.post);
                g.setColour(juce::Colour(0xff72d7a3));g.fillRect(x+5,267.f-a,31.f,a);
                g.setColour(juce::Colour(0xffbf88ed));g.fillRect(x+41,267.f-b,31.f,b);
            }
            g.setColour(juce::Colour(0xffb7cad6));g.setFont(11.f);g.drawText(labels[k],int(x),270,79,20,juce::Justification::centred);
        }
        g.setColour(juce::Colour(0xff72d7a3));g.drawText("PRE",12,297,60,24,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffbf88ed));g.drawText("POST",72,297,60,24,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.drawText(match?"Puissance relative (RMS normalise)":"Puissance ponderee par le RMS",140,297,508,24,juce::Justification::centredLeft);
    }
private:
    void setStatus(const juce::String& s){status.setText(s,juce::dontSendNotification);}
    void stopMonitor(){
        if(controls.monitor)controls.monitor(nullptr,0,false,false);
    }
    void listen(bool post){
        if(!captureTopologyCurrent()){invalidateTopology();return;}
        if(!controls.monitor||!requestedTopology||!pcm||!hasResult()||busy())return;
        if(!controls.monitor(pcm.get(),requestedDelay,matched.getToggleState(),post)){
            setStatus(juce::String::fromUTF8("Écoute indisponible. Arrêtez la lecture et vérifiez le niveau et la fréquence audio."));
            return;
        }
        setStatus(juce::String::fromUTF8(post?"B — POST · extrait en boucle, 5 s max.":"A — PRE · extrait en boucle, 5 s max."));
    }
    void clearResult(){
        stopMonitor();pendingCapture.reset();pcm.reset();boundFader={};
        advisorWindow.reset();
        report={};capturedAdvice={};
        requestedTrackCount=-1;requestedTopology.reset();
    }
    bool captureTopologyCurrent()const{
        if(requestedTrackCount<0)return true;
        if(!controls||controls.laneCount()!=requestedTrackCount||
           requestedInserts!=LibertyAudioInsertRevision::read(requestedLane))return false;
        return !controls.topologyRevision||
            (requestedTopology.has_value()&&controls.topologyRevision()==requestedTopology);
    }
    void invalidateTopology(){
        cancelCapture();
        setStatus(juce::String::fromUTF8("Projet ou effets modifiés. Relancez la capture."));
    }
    void clearSelectionResult(){
        if(hasResult()){
            clearResult();
            setStatus(juce::String::fromUTF8("Nouvelle capture nécessaire."));
        }
        refresh();
    }
    void refreshLanes(){
        if(busy()||!controls)return;
        const int count=std::clamp(controls.laneCount(),0,512);
        if(lane.getNumItems()==count)return;
        const int previous=lane.getSelectedId();lane.clear(juce::dontSendNotification);
        for(int i=0;i<count;++i)lane.addItem("Audio "+juce::String(i+1),i+1);
        if(count)lane.setSelectedId(std::clamp(previous,1,count),juce::dontSendNotification);
        if(hasResult())clearSelectionResult();
    }
    void begin(){
        if(busy()||!controls)return;
        refreshLanes();const int selected=lane.getSelectedId()-1;
        // A failed new request must never leave the previous result visible.
        clearResult();
        const int count=controls.laneCount();
        requestedInserts=LibertyAudioInsertRevision::read(selected);
        const auto topology=controls.topologyRevision?controls.topologyRevision():std::optional<std::uint64_t>{};
        if(controls.bindFader&&topology&&selected>=0&&selected<count)
            boundFader=controls.bindFader(selected);
        if(selected<0||selected>=count||(controls.topologyRevision&&!topology)){
            setStatus(juce::String::fromUTF8("Piste indisponible. Vérifiez le projet."));refresh();return;
        }
        if(LibertyAudioInsertRevision::editing(selected)){
            boundFader={};setStatus(juce::String::fromUTF8("Réglage d’effet en cours. Terminez le réglage avant de capturer."));refresh();return;
        }
        // Reuse a single destination for all polls of this request.
        auto destination=std::make_shared<PrePostSnapshot>();
        if(!controls.arm(selected)){
            boundFader={};setStatus(juce::String::fromUTF8("Capture indisponible. Vérifiez la lecture et la piste."));refresh();return;
        }
        pendingCapture=std::move(destination);
        requestedTrackCount=count;requestedTopology=topology;
        discard=false;waiting=true;requestedLane=selected;requestedDelay=size_t(delaySamples.getValue());deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        setStatus(juce::String::fromUTF8("Capture de 8 192 échantillons en cours…"));refresh();
    }
    void timerCallback()override{
        if(!captureTopologyCurrent()){invalidateTopology();return;}
        if(waiting){
            if(controls.take(*pendingCapture)){
                auto snapshot=std::move(pendingCapture);
                waiting=false;
                if(snapshot->lane!=requestedLane){setStatus("Capture incompatible.");refresh();return;}
                const size_t delay=requestedDelay;
                pcm=snapshot;
                try{worker=std::async(std::launch::async,[s=std::move(snapshot),delay]{return analyzeCapturedMixAdvice(*s,4096,delay);});}
                catch(...){setStatus("Analyse indisponible.");refresh();return;}
                setStatus("Analyse spectrale en cours.");
            }else if(std::chrono::steady_clock::now()>=deadline){
                cancelCapture();setStatus(juce::String::fromUTF8("Délai dépassé : lecture, mute ou solo à vérifier."));
            }
        }
        if(worker.valid()&&worker.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try{auto r=worker.get();capturedAdvice=discard?CapturedMixAdvice{}:std::move(r);report=capturedAdvice.report;}
            catch(...){capturedAdvice={};report={};}
            if(!discard)setStatus(report.available?juce::String::fromUTF8("Capture terminée. Arrêtez le transport pour écouter A/B — Audio ")+juce::String(requestedLane+1):juce::String::fromUTF8("Aucun résultat exploitable."));
        }
        refreshLanes();refresh();
    }
    void restoreGain(bool redo){
        const int index=redo?redoLane:undoLane;
        if(busy()||index<0||!controls.restoreFader)return;
        if(!controls.restoreFader(redo,index)){
            setStatus(juce::String::fromUTF8("Action refusée. Arrêtez la lecture et la préécoute, puis vérifiez la piste."));
        }else{
            clearResult();
            setStatus(juce::String::fromUTF8(redo?"Gain rétabli sur Audio ":"Gain restauré sur Audio ")+juce::String(index+1));
        }
        refresh();
    }
    void refresh(){
        auto historyButton=[this](juce::TextButton& button,int& index,bool redo){
            index=controls.historyLane&&controls.restoreFader?controls.historyLane(redo):-1;
            auto label=juce::String::fromUTF8(redo?"Rétablir le gain":"Annuler la correction");
            if(index>=0)label+=" · Audio "+juce::String(index+1);
            if(button.getButtonText()!=label)button.setButtonText(label);
            button.setEnabled(index>=0&&!busy());
        };
        historyButton(undoGain,undoLane,false);historyButton(redoGain,redoLane,true);
        const bool playable=controls.monitor&&requestedTopology&&pcm&&report.levelComparable&&hasResult()&&!busy();
        playA.setEnabled(playable);playB.setEnabled(playable);stopAudio.setEnabled(playable);
        advisorButton.setEnabled(report.available&&!busy());
        capture.setEnabled(bool(controls)&&!busy()&&lane.getSelectedId()>0);lane.setEnabled(!busy());delaySamples.setEnabled(!busy());cancelButton.setEnabled(busy()||hasResult());
        auto message=juce::String::fromUTF8("NEXUS : la comparaison concerne toute la chaîne de traitement, avec alignement analytique manuel, sans modification du mix.");
        if(report.available){
            const auto review=suggestPrePostReview(report);
            message+=juce::String::fromUTF8("\nRetard appliqué : ")+juce::String(int(report.alignmentSamples))+" samples | "+juce::String(int(report.comparedFrames))+" samples comparables.";
            if(report.levelComparable){
                message+="\nDelta RMS "+juce::String(report.rmsDeltaDb,2)+" dB | Peak "+juce::String(report.peakDeltaDb,2)+" dB | Crest "+juce::String(report.crestDeltaDb,2)+" dB.";
                if(matched.getToggleState())message+=juce::String::fromUTF8("\nNormalisation analytique POST : ")+juce::String(report.rmsMatchGainDb,2)+" dB | Peak relatif "+juce::String(report.matchedPeakDeltaDb,2)+" dB.";
            }else message+=juce::String::fromUTF8("\nNiveaux non comparables (silence).");
            if(review.signalLost)message+=juce::String::fromUTF8("\nSignal POST silencieux : vérifier la chaîne.");
            if(review.checkLevel)message+=juce::String::fromUTF8("\nVérifier la différence de niveau à volume égal.");
            if(review.checkDynamics)message+=juce::String::fromUTF8("\nVérifier les attaques et la dynamique.");
            if(review.checkSpectrum&&review.changedBand>=0){
                const auto k=size_t(review.changedBand);
                message+=juce::String::fromUTF8("\nVérifier la bande ")+juce::String(audioBandEdges[k],0)+"-"+juce::String(std::min(audioBandEdges[k+1],report.pre.rate/2.),0)+" Hz.";
            }
        }
        if(advice.getText()!=message)advice.setText(message,false);repaint();
    }
    std::function<bool(double)> boundFader;
    std::shared_ptr<PrePostSnapshot> pendingCapture;
    std::shared_ptr<const PrePostSnapshot> pcm;
    int undoLane=-1,redoLane=-1;
    juce::TextButton playA,playB,stopAudio,undoGain,redoGain;
    PrePostControls controls;PrePostReport report;CapturedMixAdvice capturedAdvice;std::future<CapturedMixAdvice> worker;
    std::unique_ptr<CapturedMixAdvisorWindow> advisorWindow;
    std::optional<std::uint64_t> requestedTopology;
    std::uint64_t requestedInserts=0;
    int requestedTrackCount=-1;
    bool waiting=false,discard=false;int requestedLane=-1;size_t requestedDelay=0;std::chrono::steady_clock::time_point deadline{};
    juce::ComboBox lane;juce::TextButton capture,cancelButton,advisorButton;juce::ToggleButton matched;juce::Label status,delayLabel;juce::Slider delaySamples;juce::TextEditor advice;
};
class PrePostWindow final:public juce::DocumentWindow{
public:
    explicit PrePostWindow(PrePostControls controls):juce::DocumentWindow("MUSES - PRE/POST FX",juce::Colour(0xff101821),juce::DocumentWindow::closeButton){
        setUsingNativeTitleBar(true);setContentOwned(new PrePostPanel(std::move(controls)),true);setResizable(false,false);centreWithSize(660,500);
    }
    ~PrePostWindow()override{clearContentComponent();}
    void openForLane(int index){
        // Do not retarget a capture already in progress.
        if(auto* p=dynamic_cast<PrePostPanel*>(getContentComponent()))p->selectLane(index);
        setVisible(true);toFront(true);
    }
    void closeButtonPressed()override{if(auto* p=dynamic_cast<PrePostPanel*>(getContentComponent()))p->cancelCapture();setVisible(false);}
};
}
