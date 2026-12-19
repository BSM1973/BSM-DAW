#pragma once
#include "LibertyMusesSpeechSynth.h"
#include <juce_gui_basics/juce_gui_basics.h>
namespace liberty::muses {
class LocalSettingsPanel final:public juce::Component{
public:
    explicit LocalSettingsPanel(LocalPreferences prefs=LocalPreferences::load()){
        setOpaque(true);
        neural.setButtonText(utf8("Activer la synthèse neuronale locale (Piper)"));
        neural.setToggleState(prefs.neuralEnabled,juce::dontSendNotification);
        addAndMakeVisible(neural);
        importPack.setButtonText(utf8("Importer le pack"));addAndMakeVisible(importPack);
        importPack.onClick=[this]{choosePack();};
        piper.setText(prefs.piperExe,false);piper.setInputRestrictions(4096);
        piper.setTextToShowWhenEmpty(utf8("Exécutable Piper installé (piper / piper.exe)"),juce::Colour(0xff91a8b7));
        addAndMakeVisible(piper);piperBrowse.setButtonText("...");addAndMakeVisible(piperBrowse);
        piperBrowse.setTooltip(utf8("Choisir un exécutable Piper de confiance"));
#if JUCE_WINDOWS
        piperBrowse.onClick=[this]{chooseFile(piper,"*.exe");};
#else
        piperBrowse.onClick=[this]{chooseFile(piper,"*");};
#endif
        for(size_t i=0;i<5;++i){
            names[i].setText(juce::String::fromUTF8(identities[i].name.data(),int(identities[i].name.size())),juce::dontSendNotification);
            addAndMakeVisible(names[i]);addAndMakeVisible(voices[i]);voices[i].setInputRestrictions(200);
            voices[i].setText(prefs.voices[i],false);voices[i].setTextToShowWhenEmpty("Automatique",juce::Colour(0xff91a8b7));
            addAndMakeVisible(models[i]);models[i].setInputRestrictions(4096);
            models[i].setText(prefs.neuralModels[i],false);
            models[i].setTextToShowWhenEmpty(utf8("Modèle français .onnx"),juce::Colour(0xff91a8b7));
            addAndMakeVisible(speakers[i]);speakers[i].setInputRestrictions(4,"0123456789");
            speakers[i].setText(juce::String(prefs.neuralSpeakers[i]),false);
            speakers[i].setTooltip(utf8("Identifiant du locuteur dans le modèle (0 pour une voix unique)"));
            addAndMakeVisible(modelBrowse[i]);modelBrowse[i].setButtonText("...");
            modelBrowse[i].setTooltip(utf8("Choisir le modèle neuronal français"));
            modelBrowse[i].onClick=[this,i]{chooseFile(models[i],"*.onnx");};
        }
        exe.setText(prefs.whisperExe,false);model.setText(prefs.whisperModel,false);
        exe.setInputRestrictions(4096);model.setInputRestrictions(4096);
        exe.setTextToShowWhenEmpty("whisper-cli / whisper-cli.exe",juce::Colour(0xff91a8b7));
        model.setTextToShowWhenEmpty(utf8("Modèle Whisper multilingue .bin"),juce::Colour(0xff91a8b7));
        addAndMakeVisible(exe);addAndMakeVisible(model);addAndMakeVisible(save);addAndMakeVisible(status);
        save.setButtonText("Enregistrer");
        auto showState=[this]{
            const bool active=neural.getToggleState();piper.setEnabled(active);piperBrowse.setEnabled(active);
            for(size_t i=0;i<5;++i){models[i].setEnabled(active);modelBrowse[i].setEnabled(active);speakers[i].setEnabled(active);voices[i].setEnabled(!active);}
            status.setText(active?utf8("Piper : choisir l’exécutable et les cinq voix françaises."):utf8("Voix système : le nom exact est facultatif."),juce::dontSendNotification);
        };
        neural.onClick=showState;showState();
        save.onClick=[this]{
            LocalPreferences p;
            for(size_t i=0;i<5;++i){p.voices[i]=voices[i].getText().trim();p.neuralModels[i]=models[i].getText().trim();p.neuralSpeakers[i]=speakers[i].getText().isEmpty()?-1:speakers[i].getText().getIntValue();}
            p.neuralEnabled=neural.getToggleState();p.piperExe=piper.getText().trim();
            p.whisperExe=exe.getText().trim();p.whisperModel=model.getText().trim();
            for(const auto& path:{p.whisperExe,p.whisperModel,p.piperExe})if(path.isNotEmpty()&&!juce::File::isAbsolutePath(path)){
                status.setText(utf8("Utilisez des chemins absolus."),juce::dontSendNotification);return;
            }
            if(p.neuralEnabled){
                if(!neuralExecutableReady(p.piperExe)){status.setText(utf8("Sélectionnez un exécutable Piper installé."),juce::dontSendNotification);return;}
                for(size_t i=0;i<5;++i)if(!isNeuralVoiceReady(p.neuralModels[i],p.neuralSpeakers[i])){
                    status.setText(names[i].getText()+utf8(" : modèle français ou identifiant de voix invalide."),juce::dontSendNotification);return;
                }
            }
            if(!p.save()){status.setText(utf8("Échec de l’enregistrement."),juce::dontSendNotification);return;}
            status.setText(p.neuralEnabled?utf8("Piper configuré. Voix distinctes : ")+juce::String(distinctNeuralVoices(p))+utf8("/5. Relancez une voix."):utf8("Réglages enregistrés. Rouvrez le microphone."),juce::dontSendNotification);
        };
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xff53cddd));g.setFont(18.f);
        g.drawText(utf8("MUSES — RÉGLAGES LOCAUX"),12,8,getWidth()-24,28,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(12.f);
        g.drawFittedText(utf8("Importez le manifeste du pack français pour attribuer les cinq locuteurs. Piper doit être installé séparément. Sans Piper, les voix natives restent disponibles."),12,38,getWidth()-24,40,juce::Justification::centredLeft,3);
        auto h=getLocalBounds().reduced(12);h.removeFromTop(132);auto row=h.removeFromTop(18);
        row.removeFromLeft(76);auto col=row.removeFromLeft((row.getWidth()-96)/3);
        g.drawText(utf8("Voix système"),col,juce::Justification::centredLeft);row.removeFromLeft(6);
        g.drawText("ID",row.removeFromRight(45),juce::Justification::centredLeft);
        g.drawText(utf8("Modèle neuronal français"),row,juce::Justification::centredLeft);
        g.drawFittedText(utf8("Reconnaissance : Whisper local. Conversation : llama-server sur 127.0.0.1:8080."),12,338,getWidth()-24,26,juce::Justification::centredLeft,2);
    }
    void resized()override{
        auto a=getLocalBounds().reduced(12);a.removeFromTop(68);
        auto row=a.removeFromTop(28);importPack.setBounds(row.removeFromRight(152));row.removeFromRight(6);neural.setBounds(row);a.removeFromTop(4);
        row=a.removeFromTop(28);piperBrowse.setBounds(row.removeFromRight(36));row.removeFromRight(6);piper.setBounds(row);
        a.removeFromTop(28);
        for(size_t i=0;i<5;++i){
            row=a.removeFromTop(28);names[i].setBounds(row.removeFromLeft(76));
            const int native=(row.getWidth()-96)/3;voices[i].setBounds(row.removeFromLeft(native));row.removeFromLeft(6);
            speakers[i].setBounds(row.removeFromRight(45));row.removeFromRight(6);
            modelBrowse[i].setBounds(row.removeFromRight(36));row.removeFromRight(6);models[i].setBounds(row);a.removeFromTop(5);
        }
        a.removeFromTop(34);row=a.removeFromTop(28);exe.setBounds(row.removeFromLeft((row.getWidth()-6)/2));row.removeFromLeft(6);model.setBounds(row);
        a.removeFromTop(8);save.setBounds(a.removeFromTop(30));status.setBounds(a.removeFromTop(26));
    }
private:
    void choosePack(){
        chooser=std::make_unique<juce::FileChooser>(utf8("Choisir manifest.json du pack MUSES"),juce::File(),"*.json");
        auto safe=juce::Component::SafePointer<LocalSettingsPanel>(this);
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,[safe](const juce::FileChooser& f){
            if(safe==nullptr||!f.getResult().existsAsFile())return;
            LocalPreferences imported;
            if(!importNeuralPack(f.getResult(),imported)){
                safe->status.setText(utf8("Pack invalide ou incomplet. Vérifiez le manifeste, le modèle et les cinq ID."),juce::dontSendNotification);return;
            }
            for(size_t i=0;i<5;++i){
                safe->models[i].setText(imported.neuralModels[i],false);
                safe->speakers[i].setText(juce::String(imported.neuralSpeakers[i]),false);
            }
            safe->neural.setToggleState(true,juce::dontSendNotification);
            if(safe->neural.onClick)safe->neural.onClick();
            safe->status.setText(utf8("5 voix importées. Choisissez Piper puis enregistrez."),juce::dontSendNotification);
        });
    }
    void chooseFile(juce::TextEditor& editor,const juce::String& filter){
        juce::File start;
        if(juce::File::isAbsolutePath(editor.getText()))start=juce::File(editor.getText());
        chooser=std::make_unique<juce::FileChooser>(utf8("Choisir un fichier local"),start,filter);
        auto safe=juce::Component::SafePointer<LocalSettingsPanel>(this);
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,[safe,target=&editor](const juce::FileChooser& f){
            if(safe!=nullptr&&f.getResult().existsAsFile())target->setText(f.getResult().getFullPathName(),false);
        });
    }
    std::array<juce::Label,5> names;std::array<juce::TextEditor,5> voices,models,speakers;
    std::array<juce::TextButton,5> modelBrowse;
    juce::TextEditor exe,model,piper;juce::TextButton save,piperBrowse,importPack;juce::ToggleButton neural;juce::Label status;
    std::unique_ptr<juce::FileChooser> chooser;
};
}
