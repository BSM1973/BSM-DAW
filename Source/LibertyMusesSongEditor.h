#pragma once
#include "LibertyMusesCustomSong.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
namespace liberty::muses {
inline const char* songRoleName(SongRole role) noexcept{
    constexpr const char* names[]={"Intro","Couplet","Refrain","Pont","Outro"};
    return unsigned(role)<5?names[unsigned(role)]:"?";
}
// Dedicated window keeps the established phrase-workshop geometry unchanged.
class MusesSongEditor final:public juce::Component{
public:
    using Export=std::function<void(SongSections,SongMix)>;
    MusesSongEditor(int energy,bool bridge,Export callback):plan(defaultCustomSongSections(energy,bridge)),onExport(std::move(callback)){
        setOpaque(true);
        for(size_t i=0;i<plan.size();++i){
            auto& row=rows[i];row.label.setText(songRoleName(plan[i].role),juce::dontSendNotification);
            for(auto* c:std::array<juce::Component*,4>{{&row.label,&row.length,&row.variant,&row.energy}})addAndMakeVisible(*c);
            for(int n:{2,4,8})row.length.addItem(juce::String(n)+" mes.",n);
            row.length.setSelectedId(plan[i].bars,juce::dontSendNotification);
            for(int v=0;v<3;++v)row.variant.addItem("Variante "+juce::String(v+1),v+1);
            row.variant.setSelectedId(plan[i].variant+1,juce::dontSendNotification);
            row.energy.setRange(0,100,1);row.energy.setSliderStyle(juce::Slider::LinearHorizontal);
            row.energy.setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);row.energy.setValue(plan[i].energy,juce::dontSendNotification);
            row.energy.setTooltip(juce::String::fromUTF8("Intensité de la section (0-100)"));
            row.length.onChange=row.variant.onChange=[this]{refresh();};row.energy.onValueChange=[this]{refresh();};
        }
        constexpr const char* names[]={"Melodie","Harmonie","Basse","Contrechant"};
        for(size_t k=0;k<4;++k){
            enable[k].setButtonText(k==0?juce::String::fromUTF8("Mélodie"):juce::String(names[k]));enable[k].setToggleState(true,juce::dontSendNotification);
            gain[k].setRange(0,100,1);gain[k].setValue(100,juce::dontSendNotification);gain[k].setSliderStyle(juce::Slider::LinearHorizontal);
            gain[k].setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);gain[k].setTooltip(juce::String::fromUTF8("Vélocité MIDI (%)"));
            addAndMakeVisible(enable[k]);addAndMakeVisible(gain[k]);
            enable[k].onClick=[this]{refresh();};gain[k].onValueChange=[this]{refresh();};
        }
        addAndMakeVisible(status);addAndMakeVisible(exportButton);exportButton.setButtonText("Exporter MIDI");
        exportButton.onClick=[this]{const auto s=sections();const auto m=mix();if(customSongBars(s)&&validSongMix(m)&&onExport)onExport(s,m);};
        setSize(600,432);refresh();
    }
    SongSections sections()const{
        auto result=plan;
        for(size_t i=0;i<result.size();++i){result[i].bars=rows[i].length.getSelectedId();result[i].variant=rows[i].variant.getSelectedId()-1;result[i].energy=int(rows[i].energy.getValue());}
        return result;
    }
    SongMix mix()const{
        SongMix result;
        for(size_t i=0;i<4;++i){result.enabled[i]=enable[i].getToggleState();result.gain[i]=int(gain[i].getValue());}
        return result;
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xffbf88ed));g.setFont(18.f);
        g.drawText("MUSES - SONG CREATOR",12,8,getWidth()-24,26,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(13.f);
        g.drawText(juce::String::fromUTF8("Section / longueur / variante / intensité"),12,40,getWidth()-24,20,juce::Justification::centredLeft);
        g.drawText(juce::String::fromUTF8("Mix MIDI : activation et niveau de vélocité"),12,234,getWidth()-24,22,juce::Justification::centredLeft);
    }
    void resized()override{
        for(size_t i=0;i<plan.size();++i){
            auto r=juce::Rectangle<int>(12,64+int(i)*33,getWidth()-24,28);auto& row=rows[i];
            row.label.setBounds(r.removeFromLeft(100));row.length.setBounds(r.removeFromLeft(88));r.removeFromLeft(6);
            row.variant.setBounds(r.removeFromLeft(116));r.removeFromLeft(6);row.energy.setBounds(r);
        }
        for(size_t k=0;k<4;++k){
            auto r=juce::Rectangle<int>(12,262+int(k)*32,getWidth()-24,27);
            enable[k].setBounds(r.removeFromLeft(145));gain[k].setBounds(r);
        }
        auto bottom=juce::Rectangle<int>(12,getHeight()-38,getWidth()-24,28);
        exportButton.setBounds(bottom.removeFromRight(150));bottom.removeFromRight(6);status.setBounds(bottom);
    }
private:
    struct Row{juce::Label label;juce::ComboBox length,variant;juce::Slider energy;};
    void refresh(){
        const int bars=customSongBars(sections());const bool ok=bars>0&&validSongMix(mix());
        status.setText(bars?juce::String(bars)+" mesures / 4 pistes":"Structure invalide (40 mes. max.)",juce::dontSendNotification);
        exportButton.setEnabled(ok&&bool(onExport));
    }
    SongSections plan;Export onExport;std::array<Row,5> rows;std::array<juce::ToggleButton,4> enable;std::array<juce::Slider,4> gain;
    juce::Label status;juce::TextButton exportButton;
};
}
