#pragma once
#include "LibertyMusesPhrasePreview.h"
#include "LibertyMusesDialogue.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace liberty::muses {
class SpecialistPanel final:public juce::Component,private juce::Timer {
public:
    SpecialistPanel(Muse m,ProjectFacts facts,juce::AudioDeviceManager& d,std::function<bool()> safe)
        :muse(m),project(std::move(facts)),preview(d),safeToPlay(std::move(safe)){
        setOpaque(true);
        if(muse==Muse::Luma){
            topic.addItem("Rythme et placement",1);topic.addItem(utf8("Harmonie et mélodie"),2);topic.addItem("Organisation et mixage",3);
        }else{
            for(size_t i=0;i<nexusPatches.size();++i)topic.addItem(utf8(nexusPatches[i].name),int(i+1));
            brightness.setSliderStyle(juce::Slider::LinearHorizontal);brightness.setRange(0,100,1);brightness.setValue(60,juce::dontSendNotification);brightness.setTextBoxStyle(juce::Slider::TextBoxRight,false,48,24);
            brightness.setTooltip(utf8("Brillance : nombre d’harmoniques dans la préécoute."));
            brightness.onValueChange=[this]{preview.stop();playing=false;refresh();};
            listen.setButtonText(utf8("Écouter le patch"));stop.setButtonText(utf8("Arrêter"));
            listen.onClick=[this]{if(!safeToPlay||!safeToPlay())return;playing=preview.playPatch(topic.getSelectedId()-1,int(brightness.getValue()));refresh();if(!playing)status.setText(utf8("Préécoute indisponible."),juce::dontSendNotification);};
            stop.onClick=[this]{preview.stop();playing=false;refresh();};
            addAndMakeVisible(brightness);addAndMakeVisible(listen);addAndMakeVisible(stop);addAndMakeVisible(status);
            startTimerHz(15);
        }
        topic.setSelectedId(1,juce::dontSendNotification);addAndMakeVisible(topic);
        topic.onChange=[this]{preview.stop();playing=false;refresh();};
        explanation.setMultiLine(true);explanation.setReadOnly(true);explanation.setScrollbarsShown(true);
        explanation.setFont(juce::Font(15.f));addAndMakeVisible(explanation);
        refresh();setSize(550,340);
    }
    ~SpecialistPanel()override{stopTimer();preview.stop();}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xffb7cad6));g.setFont(13.f);
        g.drawText(muse==Muse::Luma?utf8("Leçons locales • analyse MIDI en lecture seule"):utf8("Synthèse locale • patch de préécoute"),12,8,getWidth()-24,24,juce::Justification::centredLeft);
        if(muse==Muse::Nexus)g.drawText("Brillance",12,72,80,24,juce::Justification::centredLeft);
    }
    void resized()override{
        auto a=getLocalBounds().reduced(12);a.removeFromTop(24);topic.setBounds(a.removeFromTop(28));a.removeFromTop(8);
        if(muse==Muse::Nexus){
            auto row=a.removeFromTop(28);row.removeFromLeft(80);brightness.setBounds(row);a.removeFromTop(6);
            row=a.removeFromTop(28);listen.setBounds(row.removeFromLeft((row.getWidth()-6)/2));row.removeFromLeft(6);stop.setBounds(row);
            status.setBounds(a.removeFromTop(24));a.removeFromTop(4);
        }
        explanation.setBounds(a);
    }
private:
    void refresh(){
        const int id=topic.getSelectedId();
        if(muse==Muse::Luma)explanation.setText(lumaLesson(project,id),false);
        else if(id>=1&&id<=int(nexusPatches.size())){
            const auto& p=nexusPatches[size_t(id-1)];
            explanation.setText(utf8(p.description)+utf8("\n\nFréquence de test : ")+juce::String(p.hz,1)+" Hz"+utf8("\nAttaque : ")+juce::String(int(p.attack*1000))+" ms"+utf8("\nRelâchement : ")+juce::String(int(p.release*1000))+" ms"+utf8("\n\nLa brillance modifie les harmoniques de la synthèse. Aucun plugin ni projet n’est modifié."),false);
            listen.setEnabled(!playing&&safeToPlay&&safeToPlay());stop.setEnabled(playing);
            status.setText(playing?utf8("Préécoute en cours"):utf8("Patch prêt"),juce::dontSendNotification);
        }
    }
    void timerCallback()override{
        if(muse!=Muse::Nexus)return;
        if(!safeToPlay||!safeToPlay()){preview.stop();if(playing){playing=false;refresh();}listen.setEnabled(false);return;}
        if(playing&&!preview.poll()){playing=false;refresh();}
        listen.setEnabled(!playing);
    }
    Muse muse;ProjectFacts project;PhrasePreview preview;std::function<bool()> safeToPlay;bool playing=false;
    juce::ComboBox topic;juce::Slider brightness;juce::TextEditor explanation;juce::TextButton listen,stop;juce::Label status;
};
// Owned by the main MUSES window. Destroy content before returning to the
// main panel, so audition or callbacks cannot outlive their host.
class SpecialistWindow final:public juce::DocumentWindow {
public:
    SpecialistWindow(juce::String title,juce::Component* content,std::function<void()> closed)
        :juce::DocumentWindow(std::move(title),juce::Colour(0xff101821),juce::DocumentWindow::closeButton),onClose(std::move(closed)){
        setUsingNativeTitleBar(true);setContentOwned(content,true);setResizable(false,false);centreWithSize(getWidth(),getHeight());
    }
    ~SpecialistWindow()override{clearContentComponent();}
    void dismiss(){setVisible(false);clearContentComponent();}
    void closeButtonPressed()override{dismiss();if(onClose)onClose();}
private:std::function<void()> onClose;
};
}
