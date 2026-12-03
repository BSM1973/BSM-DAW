#pragma once
#include "LibertyMusesVoiceEngine.h"
namespace liberty::muses {
class VoiceControls final:public juce::Component{
public:
    VoiceControls(){
        speak.setButtonText(utf8("Écouter la MUSE"));stopButton.setButtonText("Stop voix");
        speak.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff22303d));
        for(auto* b:{&speak,&stopButton})addAndMakeVisible(*b);
        recognize.setButtonText("Microphone");addChildComponent(recognize);
        dialogue.setButtonText("Dialoguer");addChildComponent(dialogue);
        volume.setRange(0,100,1);volume.setValue(70,juce::dontSendNotification);
        speed.setRange(70,130,5);speed.setValue(100,juce::dontSendNotification);
        for(auto* s:{&volume,&speed}){s->setSliderStyle(juce::Slider::LinearHorizontal);s->setTextBoxStyle(juce::Slider::TextBoxRight,false,44,22);s->setTextValueSuffix(" %");addAndMakeVisible(*s);}
        volLabel.setText("Voix",juce::dontSendNotification);rateLabel.setText(utf8("Débit"),juce::dontSendNotification);
        for(auto* l:{&volLabel,&rateLabel,&status}){l->setFont(juce::Font(11.f));l->setColour(juce::Label::textColourId,juce::Colour(0xffb7cad6));addAndMakeVisible(*l);}
        volume.setTooltip(utf8("Volume de la voix"));speed.setTooltip(utf8("Débit de la prochaine intervention"));
        status.setText(utf8("Présentation vocale locale"),juce::dontSendNotification);
    }
    void resized()override{
        auto area=getLocalBounds();auto a=area.removeFromTop(26);
        speak.setBounds(a.removeFromLeft((a.getWidth()-6)/2));a.removeFromLeft(6);stopButton.setBounds(a);
        area.removeFromTop(2);auto row=area.removeFromTop(25);auto left=row.removeFromLeft((row.getWidth()-6)/2);row.removeFromLeft(6);
        volLabel.setBounds(left.removeFromLeft(32));volume.setBounds(left);
        rateLabel.setBounds(row.removeFromLeft(36));speed.setBounds(row);
        auto bottom=area.removeFromTop(22);if(recognize.isVisible()){recognize.setBounds(bottom.removeFromLeft(92));bottom.removeFromLeft(5);}if(dialogue.isVisible()){dialogue.setBounds(bottom.removeFromLeft(80));bottom.removeFromLeft(5);}status.setBounds(bottom);
    }
    void update(VoiceStatus s,bool transportPlaying){
        speak.setEnabled(!transportPlaying&&!s.preparing&&!s.playing);
        stopButton.setEnabled(s.preparing||s.playing);
        auto message=s.message.isNotEmpty()?s.message:utf8("Présentation vocale locale");
        if(status.getText()!=message)status.setText(message,juce::dontSendNotification);
    }
    juce::TextButton speak,stopButton,recognize,dialogue;juce::Slider volume,speed;juce::Label volLabel,rateLabel,status;
};
}
