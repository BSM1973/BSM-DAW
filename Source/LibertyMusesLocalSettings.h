#pragma once
#include "LibertyMusesSpeechSynth.h"
#include <juce_gui_basics/juce_gui_basics.h>
namespace liberty::muses {
class LocalSettingsPanel final:public juce::Component{
public:
    explicit LocalSettingsPanel(LocalPreferences prefs=LocalPreferences::load()){
        setOpaque(true);
        for(size_t i=0;i<5;++i){
            names[i].setText(juce::String::fromUTF8(identities[i].name.data(),int(identities[i].name.size())),juce::dontSendNotification);
            addAndMakeVisible(names[i]);addAndMakeVisible(voices[i]);voices[i].setInputRestrictions(200);
            voices[i].setText(prefs.voices[i],false);
            voices[i].setTextToShowWhenEmpty(utf8("Automatique"),juce::Colour(0xff91a8b7));
        }
        exe.setText(prefs.whisperExe,false);model.setText(prefs.whisperModel,false);
        exe.setInputRestrictions(4096);model.setInputRestrictions(4096);
        exe.setTextToShowWhenEmpty("whisper-cli / whisper-cli.exe",juce::Colour(0xff91a8b7));
        model.setTextToShowWhenEmpty(utf8("Modèle Whisper multilingue .bin"),juce::Colour(0xff91a8b7));
        addAndMakeVisible(exe);addAndMakeVisible(model);addAndMakeVisible(save);addAndMakeVisible(status);
        save.setButtonText("Enregistrer");
        save.onClick=[this]{
            LocalPreferences p;
            for(size_t i=0;i<5;++i)p.voices[i]=voices[i].getText().trim();
            p.whisperExe=exe.getText().trim();p.whisperModel=model.getText().trim();
            for(const auto& path:{p.whisperExe,p.whisperModel})if(path.isNotEmpty()&&!juce::File::isAbsolutePath(path)){
                status.setText(utf8("Utilisez des chemins absolus."),juce::dontSendNotification);return;
            }
            status.setText(p.save()?utf8("Réglages enregistrés. Rouvrez le microphone."):utf8("Échec de l’enregistrement."),juce::dontSendNotification);
        };
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xff53cddd));g.setFont(18.f);
        g.drawText(utf8("MUSES — RÉGLAGES LOCAUX"),12,8,getWidth()-24,28,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(12.f);
        g.drawFittedText(utf8("Voix française installée (nom exact), ou vide : priorité aux voix Premium / Améliorées. macOS : Réglages système > Accessibilité > Contenu énoncé."),12,40,getWidth()-24,42,juce::Justification::centredLeft,3);
        g.drawFittedText(utf8("Reconnaissance : chemins locaux Whisper. Conversation : llama-server sur 127.0.0.1:8080, modèle GGUF à installer séparément."),12,260,getWidth()-24,50,juce::Justification::centredLeft,3);
    }
    void resized()override{
        auto a=getLocalBounds().reduced(12);a.removeFromTop(78);
        for(size_t i=0;i<5;++i){auto row=a.removeFromTop(28);names[i].setBounds(row.removeFromLeft(80));voices[i].setBounds(row);a.removeFromTop(5);}
        a.removeFromTop(58);exe.setBounds(a.removeFromTop(28));a.removeFromTop(6);model.setBounds(a.removeFromTop(28));
        a.removeFromTop(8);save.setBounds(a.removeFromTop(30));status.setBounds(a.removeFromTop(26));
    }
private:
    std::array<juce::Label,5> names;std::array<juce::TextEditor,5> voices;juce::TextEditor exe,model;juce::TextButton save;juce::Label status;
};
}
