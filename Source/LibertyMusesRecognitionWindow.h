#pragma once
#include "LibertyMusesRecognition.h"
#include <juce_gui_basics/juce_gui_basics.h>
namespace liberty::muses {
class RecognitionPanel final:public juce::Component,private juce::Timer{
public:
    RecognitionPanel(juce::AudioDeviceManager& d,std::function<bool()> safe,std::function<void(SpokenCommand)> action,std::function<void(juce::String)> dialogue)
        :device(d),canListen(std::move(safe)),applyCommand(std::move(action)),openDialogue(std::move(dialogue)){
        setOpaque(true);
        chooseExe.setButtonText(juce::String::fromUTF8("Whisper CLI…"));chooseModel.setButtonText(utf8("Modèle .bin…"));
        reload.setButtonText("Actualiser");listen.setButtonText(utf8("Démarrer l’écoute"));
        finish.setButtonText("Transcrire");cancelButton.setButtonText("Annuler");
        apply.setButtonText("Appliquer la commande");dialogueButton.setButtonText("Dialoguer");
        for(auto* button:{&chooseExe,&chooseModel,&reload,&listen,&finish,&cancelButton,&apply,&dialogueButton})addAndMakeVisible(*button);
        for(auto* label:{&exeLabel,&modelLabel,&micLabel,&status,&command}){
            label->setColour(juce::Label::textColourId,juce::Colour(0xffe6f4fb));addAndMakeVisible(*label);
        }
        addAndMakeVisible(microphone);transcript.setMultiLine(true);transcript.setReadOnly(true);transcript.setScrollbarsShown(true);addAndMakeVisible(transcript);
        exeLabel.setText(utf8("Non configuré"),juce::dontSendNotification);modelLabel.setText(utf8("Non configuré"),juce::dontSendNotification);
        micLabel.setText(utf8("Entrée audio active de Liberty"),juce::dontSendNotification);
        chooseExe.onClick=[this]{choose(true);};chooseModel.onClick=[this]{choose(false);};
        reload.onClick=[this]{reloadInputs();};listen.onClick=[this]{begin();};finish.onClick=[this]{complete();};
        cancelButton.onClick=[this]{cancel();setStatus(utf8("Écoute annulée."));refresh();};
        apply.onClick=[this]{const auto c=pendingCommand;if(c==SpokenCommand::None||!canListen||!canListen())return;pendingCommand=SpokenCommand::None;refresh();if(applyCommand)applyCommand(c);};
        dialogueButton.onClick=[this]{const auto q=transcript.getText().trim();if(!attached&&!future.valid()&&q.isNotEmpty()&&openDialogue)openDialogue(q);};
        reloadInputs();setStatus(utf8("Reconnaissance française locale. Aucun envoi réseau."));refresh();
    }
    ~RecognitionPanel()override{stopTimer();cancel();chooser.reset();if(future.valid())future.wait();}
    void activate(){
        const auto p=LocalPreferences::load();exe=juce::File();model=juce::File();
        const auto root=bundledInteractionRoot();
        if(bundledRecognitionReady(root)){exe=interactionExecutable(root,"whisper-cli");model=bundledWhisperModel(root);}
        else{
            if(juce::File::isAbsolutePath(p.whisperExe))exe=juce::File(p.whisperExe);
            if(juce::File::isAbsolutePath(p.whisperModel))model=juce::File(p.whisperModel);
        }
        setStatus(validWhisperFiles(exe,model)?utf8("Whisper français prêt. Sélectionnez votre entrée."):utf8("Moteur de reconnaissance absent : réinstallez le DAW complet."));
        exeLabel.setText(exe.existsAsFile()?exe.getFileName():utf8("Non configuré"),juce::dontSendNotification);
        modelLabel.setText(model.existsAsFile()?model.getFileName():utf8("Non configuré"),juce::dontSendNotification);
        reloadInputs();startTimerHz(20);refresh();
    }
    void deactivate(){stopTimer();cancel();chooser.reset();refresh();}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xff53cddd));g.setFont(18.f);
        g.drawText(juce::String::fromUTF8("MUSES — RECONNAISSANCE VOCALE"),12,8,getWidth()-24,28,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(12.f);
        g.drawFittedText(utf8("60 secondes maximum. Coupez le monitoring. Whisper est intégré. Les commandes nécessitent une confirmation."),12,40,getWidth()-24,45,juce::Justification::centredLeft,3);
    }
    void resized()override{
        auto a=getLocalBounds().reduced(12);a.removeFromTop(78);
        auto pair=[&](juce::Component& left,juce::Component& right){auto row=a.removeFromTop(30);left.setBounds(row.removeFromLeft(135));row.removeFromLeft(6);right.setBounds(row);a.removeFromTop(5);};
        pair(chooseExe,exeLabel);pair(chooseModel,modelLabel);
        micLabel.setBounds(a.removeFromTop(22));pair(reload,microphone);
        auto row=a.removeFromTop(30);const int third=(row.getWidth()-12)/3;
        listen.setBounds(row.removeFromLeft(third));row.removeFromLeft(6);finish.setBounds(row.removeFromLeft(third));row.removeFromLeft(6);cancelButton.setBounds(row);
        a.removeFromTop(5);status.setBounds(a.removeFromTop(28));command.setBounds(a.removeFromBottom(24));auto actions=a.removeFromBottom(30);apply.setBounds(actions.removeFromLeft((actions.getWidth()-6)/2));actions.removeFromLeft(6);dialogueButton.setBounds(actions);a.removeFromBottom(5);transcript.setBounds(a);
    }
private:
    void setStatus(juce::String s){status.setText(std::move(s),juce::dontSendNotification);}
    void reloadInputs(){
        const auto previous=microphone.getText();microphone.clear(juce::dontSendNotification);channels.clear();
        if(auto* d=device.getCurrentAudioDevice()){
            const auto names=d->getInputChannelNames();const auto active=d->getActiveInputChannels();int rank=0;
            for(int i=0;i<names.size();++i)if(active[i]){
                channels.push_back({i,rank++,names.size(),active.countNumberOfSetBits()});
                microphone.addItem(d->getName()+" / "+names[i],int(channels.size()));
            }
        }
        if(!channels.empty()){int selected=1;for(int i=0;i<microphone.getNumItems();++i)if(microphone.getItemText(i)==previous)selected=i+1;microphone.setSelectedId(selected,juce::dontSendNotification);}
    }
    void choose(bool executable){
        chooser=std::make_unique<juce::FileChooser>(executable?utf8("Sélectionner whisper-cli"):utf8("Sélectionner un modèle Whisper multilingue"),juce::File{},executable?"*":"*.bin");
        juce::Component::SafePointer<RecognitionPanel> safe(this);
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,[safe,executable](const juce::FileChooser& f){
            if(auto* p=safe.getComponent()){
                const auto file=f.getResult();
                if(file.existsAsFile()){
                    if(executable){p->exe=file;p->exeLabel.setText(file.getFileName(),juce::dontSendNotification);}
                    else{p->model=file;p->modelLabel.setText(file.getFileName(),juce::dontSendNotification);}
                    auto prefs=LocalPreferences::load();if(executable)prefs.whisperExe=file.getFullPathName();else prefs.whisperModel=file.getFullPathName();if(!prefs.save())p->setStatus(utf8("Chemin choisi, mais enregistrement impossible."));p->pendingCommand=SpokenCommand::None;p->refresh();
                }
            }
        });
    }
    void begin(){
        if(attached||future.valid()||!canListen||!canListen()||!validWhisperFiles(exe,model))return;
        if(!juce::RuntimePermissions::isGranted(juce::RuntimePermissions::recordAudio)){
            juce::Component::SafePointer<RecognitionPanel> safe(this);
            juce::RuntimePermissions::request(juce::RuntimePermissions::recordAudio,[safe](bool granted){
                if(auto* p=safe.getComponent()){p->reloadInputs();p->setStatus(granted?utf8("Micro autorisé. Sélectionnez l’entrée puis relancez l’écoute."):utf8("Accès microphone refusé : vérifiez les réglages de confidentialité."));p->refresh();}
            });return;
        }
        auto* current=device.getCurrentAudioDevice();const int index=microphone.getSelectedId()-1;
        if(!current||!current->isOpen()||index<0||index>=int(channels.size())){setStatus(utf8("Aucune entrée active. Activez votre micro dans les réglages audio de Liberty, puis Actualiser."));return;}
        const auto selected=channels[size_t(index)];const auto mask=current->getActiveInputChannels();
        if(current->getInputChannelNames().size()!=selected.total||mask.countNumberOfSetBits()!=selected.active||!mask[selected.physical]){reloadInputs();setStatus(utf8("Entrées modifiées. Sélectionnez à nouveau."));return;}
        int rank=0;for(int i=0;i<selected.physical;++i)if(mask[i])++rank;
        if(rank!=selected.compact||!capture.prepare(selected,current->getCurrentSampleRate())){setStatus(utf8("Entrée ou fréquence incompatible."));return;}
        pendingCommand=SpokenCommand::None;transcript.clear();recordingDevice=current;
        deadline=juce::Time::getMillisecondCounterHiRes()+61000.;
        device.addAudioCallback(&capture);attached=true;setStatus(utf8("● MICRO ACTIF — parlez maintenant"));refresh();
    }
    void detach(){if(attached){capture.disarm();device.removeAudioCallback(&capture);attached=false;}recordingDevice=nullptr;}
    void cancel(){
        detach();capture.discard();if(cancelFlag)cancelFlag->store(true);
        pendingCommand=SpokenCommand::None;transcript.clear();
    }
    void complete(){
        if(!attached)return;
        detach();auto audio=capture.take();
        if(capture.failed()||audio.samples.empty()){setStatus(utf8("Entrée interrompue ou vide."));refresh();return;}
        try{
            cancelFlag=std::make_shared<std::atomic<bool>>(false);
            future=std::async(std::launch::async,[x=exe,m=model,a=std::move(audio),flag=cancelFlag]()mutable{return recognizeFrench(x,m,std::move(a),*flag);});
            setStatus(utf8("Transcription locale en cours…"));
        }catch(...){setStatus(utf8("Impossible de démarrer la transcription."));}
        refresh();
    }
    void timerCallback()override{
        if(!isShowing()){deactivate();return;}
        if(attached){
            if(!canListen||!canListen()||device.getCurrentAudioDevice()!=recordingDevice||capture.failed()){
                cancel();setStatus(utf8("Écoute interrompue : transport, monitoring ou périphérique."));
            }else if(capture.full()||juce::Time::getMillisecondCounterHiRes()>=deadline)complete();
            else setStatus(utf8("● MICRO ACTIF — ")+juce::String(capture.seconds(),1)+" / 60 s");
        }
        if(future.valid()&&future.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try{
                auto result=future.get();
                if(!result.cancelled&&cancelFlag&&!cancelFlag->load()){
                    if(result.error.isNotEmpty())setStatus(result.error);
                    else{transcript.setText(result.text,false);pendingCommand=classifySpeech(result.text);setStatus(utf8("Transcription terminée. Vérifiez le texte."));}
                }
            }catch(...){setStatus(utf8("Erreur de transcription."));}
        }
        refresh();
    }
    void refresh(){
        const bool busy=attached||future.valid();const bool safe=canListen&&canListen();
        chooseExe.setEnabled(!busy);chooseModel.setEnabled(!busy);reload.setEnabled(!busy);microphone.setEnabled(!busy);
        listen.setEnabled(!busy&&safe&&validWhisperFiles(exe,model));finish.setEnabled(attached);cancelButton.setEnabled(busy);
        apply.setEnabled(!busy&&safe&&pendingCommand!=SpokenCommand::None);
        dialogueButton.setEnabled(!busy&&transcript.getText().trim().isNotEmpty()&&bool(openDialogue));
        const auto label=commandLabel(pendingCommand);if(command.getText()!=label)command.setText(label,juce::dontSendNotification);
    }
    juce::AudioDeviceManager& device;std::function<bool()> canListen;std::function<void(SpokenCommand)> applyCommand;std::function<void(juce::String)> openDialogue;
    juce::TextButton chooseExe,chooseModel,reload,listen,finish,cancelButton,apply,dialogueButton;juce::Label exeLabel,modelLabel,micLabel,status,command;
    juce::ComboBox microphone;juce::TextEditor transcript;std::unique_ptr<juce::FileChooser> chooser;
    juce::File exe,model;std::vector<MicSelection> channels;MicCapture capture;juce::AudioIODevice* recordingDevice=nullptr;
    std::future<RecognitionResult> future;std::shared_ptr<std::atomic<bool>> cancelFlag;
    SpokenCommand pendingCommand=SpokenCommand::None;bool attached=false;double deadline=0.;
};
class RecognitionWindow final:public juce::DocumentWindow{
public:
    RecognitionWindow(juce::AudioDeviceManager& d,std::function<bool()> safe,std::function<void(SpokenCommand)> command,std::function<void()> closed,std::function<void(juce::String)> dialogue)
        :juce::DocumentWindow(utf8("MUSES — MICROPHONE"),juce::Colour(0xff101821),juce::DocumentWindow::closeButton),onClose(std::move(closed)){
        setUsingNativeTitleBar(true);setContentOwned(new RecognitionPanel(d,std::move(safe),std::move(command),std::move(dialogue)),true);
        setResizable(true,false);setResizeLimits(460,480,1000,900);centreWithSize(560,500);
    }
    ~RecognitionWindow()override{clearContentComponent();}
    void visibilityChanged()override{
        juce::DocumentWindow::visibilityChanged();
        if(auto* p=dynamic_cast<RecognitionPanel*>(getContentComponent())){if(isShowing())p->activate();else p->deactivate();}
    }
    void closeButtonPressed()override{setVisible(false);if(onClose)onClose();}
private:std::function<void()> onClose;
};
}
