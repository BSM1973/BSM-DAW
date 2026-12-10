#pragma once
#include "LibertyMusesCustomSong.h"
#include "LibertyMusesSongStructure.h"
#include "LibertyMusesProjectAwareness.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
namespace liberty::muses {
inline const char* songRoleName(SongRole role) noexcept{
    constexpr const char* names[]={"Intro","Couplet","Refrain","Pont","Outro"};
    return unsigned(role)<5?names[unsigned(role)]:"?";
}
// Dedicated window keeps the established phrase-workshop geometry unchanged.
class MusesSongEditor final:public juce::Component,private juce::Timer{
public:
    using Export=std::function<void(SongSections,SongMix,SongCollaborationOptions)>;
    using Preview=std::function<bool(SongSections,SongMix,SongCollaborationOptions)>;
    using Insert=std::function<void(SongSections,SongMix,SongCollaborationOptions,juce::Component&)>;
    using Analyze=std::function<ContextualSongProposal(SongSections,SongCollaborationOptions)>;
    MusesSongEditor(int energy,bool bridge,Export callback,Preview listen={},std::function<void()> stop={},std::function<bool()> playing={},Insert insert={},Analyze analyze={}):plan(defaultCustomSongSections(energy,bridge)),onExport(std::move(callback)),onPreview(std::move(listen)),onStop(std::move(stop)),isPlaying(std::move(playing)),onInsert(std::move(insert)),onAnalyze(std::move(analyze)){
        setOpaque(true);
        for(size_t i=0;i<rows.size();++i){
            auto& row=rows[i];
            for(auto* c:std::array<juce::Component*,4>{{&row.label,&row.length,&row.variant,&row.energy}})addChildComponent(*c);
            for(int n:{2,4,8})row.length.addItem(juce::String(n)+" mes.",n);
            row.length.setSelectedId(4,juce::dontSendNotification);
            for(int v=0;v<3;++v)row.variant.addItem("Variante "+juce::String(v+1),v+1);
            row.variant.setSelectedId(1,juce::dontSendNotification);
            row.energy.setRange(0,100,1);row.energy.setSliderStyle(juce::Slider::LinearHorizontal);
            row.energy.setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);row.energy.setValue(65,juce::dontSendNotification);
            row.energy.setTooltip(juce::String::fromUTF8("Intensité de la section (0-100)"));
            row.length.onChange=row.variant.onChange=[this]{stopListening();refresh();};row.energy.onValueChange=[this]{stopListening();refresh();};
        }
        constexpr const char* names[]={"Melodie","Harmonie","Basse","Contrechant"};
        for(size_t k=0;k<4;++k){
            enable[k].setButtonText(k==0?juce::String::fromUTF8("Mélodie"):juce::String(names[k]));enable[k].setToggleState(true,juce::dontSendNotification);
            gain[k].setRange(0,100,1);gain[k].setValue(100,juce::dontSendNotification);gain[k].setSliderStyle(juce::Slider::LinearHorizontal);
            gain[k].setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);gain[k].setTooltip(juce::String::fromUTF8("Niveau audio de préécoute et vélocité MIDI (%)"));
            addAndMakeVisible(enable[k]);addAndMakeVisible(gain[k]);
            enable[k].onClick=[this]{stopListening();refresh();};gain[k].onValueChange=[this]{stopListening();refresh();};
        }
        addAndMakeVisible(status);addAndMakeVisible(exportButton);exportButton.setButtonText("Exporter MIDI");
        exportButton.onClick=[this]{const auto s=sections();const auto m=mix();if(customSongBars(s)&&validSongMix(m)&&onExport){stopListening();refresh();onExport(s,m,proposal());}};
        addAndMakeVisible(listenButton);addAndMakeVisible(stopButton);
        listenButton.setButtonText(juce::String::fromUTF8("Écouter"));stopButton.setButtonText("Stop");
        listenButton.onClick=[this]{if(onPreview){active=onPreview(sections(),mix(),proposal());refresh();if(!active)status.setText(juce::String::fromUTF8("Préécoute indisponible."),juce::dontSendNotification);}};
        stopButton.onClick=[this]{stopListening();refresh();};
        addAndMakeVisible(insertButton);insertButton.setButtonText(juce::String::fromUTF8("Insérer dans l’ARRANGER"));
        insertButton.onClick=[this]{if(onInsert&&customSongBars(sections())&&validSongMix(mix())){stopListening();refresh();onInsert(sections(),mix(),proposal(),*this);}};
        for(auto* c:std::array<juce::Component*,6>{{&selectedSection,&addedRole,&addSection,&removeSection,&moveUp,&moveDown}})addAndMakeVisible(*c);
        selectedSection.setComponentID("muses-song-section");addedRole.setComponentID("muses-song-role");
        addSection.setComponentID("muses-song-add");removeSection.setComponentID("muses-song-remove");
        moveUp.setComponentID("muses-song-up");moveDown.setComponentID("muses-song-down");
        addedRole.addItem("Couplet",1);addedRole.addItem("Refrain",2);addedRole.addItem("Pont",3);addedRole.setSelectedId(1,juce::dontSendNotification);
        addSection.setButtonText("Ajouter");removeSection.setButtonText("Supprimer");
        moveUp.setButtonText("Monter");moveDown.setButtonText("Descendre");
        selectedSection.onChange=[this]{refresh();};addedRole.onChange=[this]{refresh();};
        addSection.onClick=[this]{editStructure(0);};removeSection.onClick=[this]{editStructure(1);};
        moveUp.onClick=[this]{editStructure(2);};moveDown.onClick=[this]{editStructure(3);};
        for(auto* c:std::array<juce::Component*,3>{{&profileA,&profileB,&compareSlot}})addAndMakeVisible(*c);
        profileA.setComponentID("muses-song-profile-a");profileB.setComponentID("muses-song-profile-b");compareSlot.setComponentID("muses-song-ab");
        exportButton.setComponentID("muses-song-export");listenButton.setComponentID("muses-song-listen");insertButton.setComponentID("muses-song-insert");
        constexpr const char* profileNames[]={"Original","Balanced","Pop","Soul","Cinematic"};
        for(int i=0;i<5;++i){
            profileA.addItem("A : "+juce::String(profileNames[i]),i+1);
            profileB.addItem("B : "+juce::String(profileNames[i]),i+1);
        }
        profileA.setSelectedId(1,juce::dontSendNotification);profileB.setSelectedId(2,juce::dontSendNotification);
        compareSlot.addItem("Actif : A",1);compareSlot.addItem("Actif : B",2);compareSlot.setSelectedId(1,juce::dontSendNotification);
        profileA.onChange=profileB.onChange=[this]{stopListening();refresh();};
        compareSlot.onChange=[this]{stopListening();loadCollaborationControls();refresh();};
        addAndMakeVisible(pageButton);pageButton.setComponentID("muses-song-collaboration-page");
        pageButton.setButtonText("Collaboration");
        pageButton.onClick=[this]{contextPage=false;collaborationPage=!collaborationPage;refresh();};
        addAndMakeVisible(contextButton);contextButton.setComponentID("muses-song-context-page");
        contextButton.setButtonText("Project Awareness");contextButton.onClick=[this]{contextPage=!contextPage;collaborationPage=false;refresh();};
        addChildComponent(adaptContext);adaptContext.setComponentID("muses-song-adapt-context");
        adaptContext.setButtonText(juce::String::fromUTF8("Adapter les registres (profil actif A/B)"));
        adaptContext.onClick=[this]{
            const int slot=compareSlot.getSelectedId();if(slot<1||slot>2)return;
            stopListening();collaborationSlots[size_t(slot-1)].adaptContext=adaptContext.getToggleState();refresh();
        };
        addChildComponent(contextStatus);contextStatus.setComponentID("muses-song-context-status");
        for(size_t k=0;k<contextRows.size();++k){addChildComponent(contextRows[k]);contextRows[k].setComponentID("muses-song-context-row-"+juce::String(int(k)));contextRows[k].setFont(juce::Font(12.f));}
        for(auto* c:std::array<juce::Component*,6>{{&styleLabel,&rhythmLabel,&melodyLabel,&collaborationStyle,&rhythmStrength,&melodyStrength}})addChildComponent(*c);
        styleLabel.setText("Style de collaboration",juce::dontSendNotification);
        rhythmLabel.setText("PULSE - Rythme (%)",juce::dontSendNotification);
        melodyLabel.setText(juce::String::fromUTF8("ARIA - Mélodie (%)"),juce::dontSendNotification);
        collaborationStyle.setComponentID("muses-song-collaboration-style");
        collaborationStyle.addItem(juce::String::fromUTF8("Équilibré"),1);collaborationStyle.addItem("Pop",2);collaborationStyle.addItem("Soul",3);collaborationStyle.addItem(juce::String::fromUTF8("Cinématique"),4);
        rhythmStrength.setComponentID("muses-song-rhythm");melodyStrength.setComponentID("muses-song-melody");
        for(auto* slider:{&rhythmStrength,&melodyStrength}){
            slider->setRange(0,100,1);slider->setSliderStyle(juce::Slider::LinearHorizontal);
            slider->setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);
            slider->onValueChange=[this]{storeCollaborationControls();};
        }
        collaborationStyle.onChange=[this]{storeCollaborationControls();};
        for(size_t k=0;k<adviceLabels.size();++k){
            addChildComponent(adviceLabels[k]);adviceLabels[k].setComponentID("muses-song-advice-"+juce::String(int(k)));
            adviceLabels[k].setFont(juce::Font(13.f));
        }
        loadCollaborationControls();
        setSize(660,620);loadRows(1);refresh();startTimerHz(10);
    }
    ~MusesSongEditor()override{stopTimer();stopListening();}
    SongSections sections()const{
        auto result=plan;
        for(size_t i=0;i<result.size();++i){result[i].bars=rows[i].length.getSelectedId();result[i].variant=rows[i].variant.getSelectedId()-1;result[i].energy=int(rows[i].energy.getValue());}
        return result;
    }
    SongOrchestrationChoice orchestration()const noexcept{
        const int id=compareSlot.getSelectedId()==1?profileA.getSelectedId():compareSlot.getSelectedId()==2?profileB.getSelectedId():0;
        return SongOrchestrationChoice(id-1);
    }
    SongCollaborationOptions proposal()const noexcept{
        const int slot=compareSlot.getSelectedId();
        if(slot<1||slot>2)return {SongOrchestrationChoice(99),{}};
        return {orchestration(),collaborationSlots[size_t(slot-1)]};
    }
    SongMix mix()const{
        SongMix result;
        for(size_t i=0;i<4;++i){result.enabled[i]=enable[i].getToggleState();result.gain[i]=int(gain[i].getValue());}
        return result;
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xffbf88ed));g.setFont(18.f);
        g.drawText("MUSES - SONG CREATOR",12,8,290,26,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(13.f);
        if(contextPage){
            g.drawText(juce::String::fromUTF8("PROJECT AWARENESS - instantané à l’ouverture de l’atelier"),12,42,getWidth()-24,28,juce::Justification::centredLeft);
            if(contextReport.available){
                for(size_t k=0;k<4;++k){
                    const int y=192+int(k)*43;
                    g.setColour(juce::Colour(0xff263544));g.fillRoundedRectangle(12.f,float(y),float(getWidth()-24),12.f,2.f);
                    const auto drawRange=[&](ProjectRegister r,int top,juce::Colour colour){
                        if(!r.available)return;
                        const float unit=float(getWidth()-24)/128.f;
                        g.setColour(colour);g.fillRect(12.f+unit*float(r.low),float(top),unit*float(r.high-r.low+1),5.f);
                    };
                    drawRange(contextReport.observed[k],y,juce::Colour(0xff72d7a3));
                    drawRange(contextReport.proposed[k],y+7,juce::Colour(0xffbf88ed));
                }
            }
            g.drawText(juce::String::fromUTF8("Vert : registre observé / violet : proposition adaptée"),12,358,getWidth()-24,20,juce::Justification::centredLeft);
        }else if(collaborationPage){
            g.drawText(juce::String::fromUTF8("Collaboration : réglages du profil actif A/B"),12,42,getWidth()-24,28,juce::Justification::centredLeft);
            g.drawText("PULSE / ARIA / ATLAS",12,110,getWidth()-24,20,juce::Justification::centredLeft);
            g.drawText(juce::String::fromUTF8("NEXUS : instruments suggérés (principal / alternative)"),12,236,getWidth()-24,20,juce::Justification::centredLeft);
        }else g.drawText(juce::String::fromUTF8("Section / longueur / variante / intensité"),12,110,getWidth()-24,20,juce::Justification::centredLeft);
        g.drawText(juce::String::fromUTF8("Mix : niveau audio de préécoute et vélocité MIDI"),12,380,getWidth()-24,22,juce::Justification::centredLeft);
    }
    void resized()override{
        pageButton.setBounds(getWidth()-184,8,172,26);contextButton.setBounds(getWidth()-366,8,176,26);
        adaptContext.setBounds(12,110,getWidth()-24,28);contextStatus.setBounds(12,140,getWidth()-24,26);
        for(size_t k=0;k<contextRows.size();++k)contextRows[k].setBounds(12,168+int(k)*43,getWidth()-24,23);
        styleLabel.setBounds(12,134,182,28);collaborationStyle.setBounds(200,134,getWidth()-212,28);
        rhythmLabel.setBounds(12,168,182,28);rhythmStrength.setBounds(200,168,getWidth()-212,28);
        melodyLabel.setBounds(12,202,182,28);melodyStrength.setBounds(200,202,getWidth()-212,28);
        for(size_t k=0;k<adviceLabels.size();++k)adviceLabels[k].setBounds(12,258+int(k)*28,getWidth()-24,24);
        auto controls=juce::Rectangle<int>(12,42,getWidth()-24,28);
        selectedSection.setBounds(controls.removeFromLeft(135));controls.removeFromLeft(6);
        addedRole.setBounds(controls.removeFromLeft(100));controls.removeFromLeft(6);
        addSection.setBounds(controls.removeFromLeft(78));controls.removeFromLeft(6);
        removeSection.setBounds(controls.removeFromLeft(88));controls.removeFromLeft(6);
        moveUp.setBounds(controls.removeFromLeft(78));controls.removeFromLeft(6);moveDown.setBounds(controls);
        auto profileRow=juce::Rectangle<int>(12,76,getWidth()-24,28);
        profileA.setBounds(profileRow.removeFromLeft(230));profileRow.removeFromLeft(6);
        profileB.setBounds(profileRow.removeFromLeft(230));profileRow.removeFromLeft(6);compareSlot.setBounds(profileRow);
        for(size_t i=0;i<rows.size();++i){
            auto r=juce::Rectangle<int>(12,134+int(i)*30,getWidth()-24,26);auto& row=rows[i];
            row.label.setBounds(r.removeFromLeft(100));row.length.setBounds(r.removeFromLeft(88));r.removeFromLeft(6);
            row.variant.setBounds(r.removeFromLeft(116));r.removeFromLeft(6);row.energy.setBounds(r);
        }
        for(size_t k=0;k<4;++k){
            auto r=juce::Rectangle<int>(12,408+int(k)*32,getWidth()-24,27);
            enable[k].setBounds(r.removeFromLeft(145));gain[k].setBounds(r);
        }
        insertButton.setBounds(12,getHeight()-70,getWidth()-24,28);
        auto bottom=juce::Rectangle<int>(12,getHeight()-38,getWidth()-24,28);
        exportButton.setBounds(bottom.removeFromRight(150));bottom.removeFromRight(6);stopButton.setBounds(bottom.removeFromRight(60));bottom.removeFromRight(6);listenButton.setBounds(bottom.removeFromRight(90));bottom.removeFromRight(6);status.setBounds(bottom);
    }
private:
    struct Row{juce::Label label;juce::ComboBox length,variant;juce::Slider energy;};
    void loadCollaborationControls(){
        const int slot=compareSlot.getSelectedId();
        if(slot<1||slot>2)return;
        const auto& c=collaborationSlots[size_t(slot-1)];
        collaborationStyle.setSelectedId(int(c.style)+1,juce::dontSendNotification);
        rhythmStrength.setValue(c.rhythm,juce::dontSendNotification);melodyStrength.setValue(c.melody,juce::dontSendNotification);
        adaptContext.setToggleState(c.adaptContext,juce::dontSendNotification);
    }
    void storeCollaborationControls(){
        const int slot=compareSlot.getSelectedId(),style=collaborationStyle.getSelectedId();
        if(slot<1||slot>2||style<1||style>4)return;
        stopListening();auto& c=collaborationSlots[size_t(slot-1)];
        c.style=CollaborationStyle(style-1);c.rhythm=int(rhythmStrength.getValue());c.melody=int(melodyStrength.getValue());
        refresh();
    }
    void updateCollaborationPage(){
        pageButton.setButtonText(collaborationPage?"Structure":"Collaboration");
        contextButton.setButtonText(contextPage?"Structure":"Project Awareness");
        for(auto* c:std::array<juce::Component*,6>{{&selectedSection,&addedRole,&addSection,&removeSection,&moveUp,&moveDown}})c->setVisible(!collaborationPage&&!contextPage);
        for(size_t i=0;i<rows.size();++i){
            auto& row=rows[i];
            for(auto* c:std::array<juce::Component*,4>{{&row.label,&row.length,&row.variant,&row.energy}})c->setVisible(!collaborationPage&&!contextPage&&i<plan.size());
        }
        for(auto* c:std::array<juce::Component*,6>{{&styleLabel,&rhythmLabel,&melodyLabel,&collaborationStyle,&rhythmStrength,&melodyStrength}})c->setVisible(collaborationPage);
        const auto advice=suggestCollaborationInstruments(proposal().collaboration.style);
        constexpr const char* parts[]={"Mélodie","Harmonie","Basse","Contrechant"};
        for(size_t k=0;k<adviceLabels.size();++k){
            adviceLabels[k].setVisible(collaborationPage);
            adviceLabels[k].setText(juce::String::fromUTF8(parts[k])+" : "+juce::String::fromUTF8(collaborationInstrumentName(advice[k].primary))+" / "+juce::String::fromUTF8(collaborationInstrumentName(advice[k].alternate)),juce::dontSendNotification);
        }
        adaptContext.setVisible(contextPage);contextStatus.setVisible(contextPage);
        for(auto& row:contextRows)row.setVisible(contextPage);
        if(contextPage){
            contextReport=onAnalyze&&customSongBars(sections())?onAnalyze(sections(),proposal()):ContextualSongProposal{};
            adaptContext.setEnabled(contextReport.available||proposal().collaboration.adaptContext);
            contextStatus.setText(contextReport.available?juce::String::fromUTF8("Pistes suggérées : ")+juce::String(contextReport.firstLane+1)+"-"+juce::String(contextReport.firstLane+4)+
                juce::String::fromUTF8(" | Recouvrements : ")+juce::String(contextReport.overlappingRegisters)+(contextReport.partial?" | Partiel":""):
                juce::String::fromUTF8("Aucune destination compatible dans cet instantané."),juce::dontSendNotification);
            const auto format=[](ProjectRegister r){return r.available?juce::String(r.low)+"-"+juce::String(r.high):juce::String("n/d");};
            for(size_t k=0;k<4;++k){
                contextRows[k].setText(contextReport.available?"Instrument "+juce::String(contextReport.firstLane+int(k)+1)+" : "+format(contextReport.observed[k])+" > "+format(contextReport.proposed[k])+
                    juce::String::fromUTF8(" | densité ")+juce::String(contextReport.destinationDensity[k],2)+" n/noire | "+juce::String(contextReport.overlaps[k])+" recouv.":juce::String(),juce::dontSendNotification);
            }
        }
        repaint();
    }
    void loadRows(size_t selected){
        selectedSection.clear(juce::dontSendNotification);
        for(size_t i=0;i<rows.size();++i){
            auto& row=rows[i];const bool show=i<plan.size();
            for(auto* c:std::array<juce::Component*,4>{{&row.label,&row.length,&row.variant,&row.energy}})c->setVisible(show);
            if(!show)continue;
            row.label.setText(songRoleName(plan[i].role),juce::dontSendNotification);
            row.length.setSelectedId(plan[i].bars,juce::dontSendNotification);
            row.variant.setSelectedId(plan[i].variant+1,juce::dontSendNotification);
            row.energy.setValue(plan[i].energy,juce::dontSendNotification);
            selectedSection.addItem(juce::String(int(i+1))+" - "+songRoleName(plan[i].role),int(i+1));
        }
        selectedSection.setSelectedId(int(std::min(selected,plan.size()-1)+1),juce::dontSendNotification);
    }
    void editStructure(int operation){
        stopListening();auto next=sections();const int index=selectedSection.getSelectedId()-1;
        if(index<0||size_t(index)>=next.size())return;
        size_t selected=size_t(index);bool ok=false;
        if(operation==0){
            const auto before=std::min(selected+1,next.size()-1);
            const int role=addedRole.getSelectedId();
            if(role>=1&&role<=3)ok=addSongSection(next,before,{SongRole(role),4,role==2?2:1,65});
            if(ok)selected=before;
        }else if(operation==1){ok=removeSongSection(next,selected);if(ok)selected=std::min(selected,next.size()-1);}
        else if(operation==2&&selected>0){ok=moveSongSection(next,selected,selected-1);if(ok)--selected;}
        else if(operation==3){ok=moveSongSection(next,selected,selected+1);if(ok)++selected;}
        if(ok){plan.swap(next);loadRows(selected);}
        refresh();
        if(!ok)status.setText(juce::String::fromUTF8("Modification refusée."),juce::dontSendNotification);
    }
    void stopListening(){if(active&&onStop)onStop();active=false;}
    void timerCallback()override{
        if(active&&(!isShowing()||(isPlaying&&!isPlaying()))){stopListening();refresh();}
    }
    void refresh(){
        const int bars=customSongBars(sections());const bool ok=bars>0&&validSongMix(mix())&&validSongCollaborationOptions(proposal());
        updateCollaborationPage();
        status.setText(bars?juce::String(bars)+" mesures / 4 pistes":"Structure invalide (40 mes. max.)",juce::dontSendNotification);
        if(active)status.setText(juce::String::fromUTF8("Préécoute en cours"),juce::dontSendNotification);
        const int index=selectedSection.getSelectedId()-1,role=addedRole.getSelectedId();
        auto a=sections(),b=a,c=a,d=a;
        const bool selected=index>=0&&size_t(index)<a.size();
        const auto i=selected?size_t(index):size_t(0);
        addSection.setEnabled(selected&&role>=1&&role<=3&&!active&&addSongSection(a,std::min(i+1,a.size()-1),{SongRole(role),4,role==2?2:1,65}));
        removeSection.setEnabled(selected&&!active&&removeSongSection(b,i));
        moveUp.setEnabled(selected&&i>0&&!active&&moveSongSection(c,i,i-1));
        moveDown.setEnabled(selected&&!active&&moveSongSection(d,i,i+1));
        exportButton.setEnabled(ok&&bool(onExport)&&!active);listenButton.setEnabled(ok&&bool(onPreview)&&!active);stopButton.setEnabled(active);insertButton.setEnabled(ok&&bool(onInsert)&&!active);
    }
    SongSections plan;Export onExport;Preview onPreview;std::function<void()> onStop;std::function<bool()> isPlaying;Insert onInsert;bool active=false;std::array<Row,8> rows;juce::ComboBox selectedSection,addedRole,profileA,profileB,compareSlot;juce::TextButton addSection,removeSection,moveUp,moveDown;std::array<juce::ToggleButton,4> enable;std::array<juce::Slider,4> gain;
    std::array<SongCollaborationSlot,2> collaborationSlots{};bool collaborationPage=false,contextPage=false;
    Analyze onAnalyze;ContextualSongProposal contextReport;juce::TextButton contextButton;juce::ToggleButton adaptContext;juce::Label contextStatus;std::array<juce::Label,4> contextRows;
    juce::TextButton pageButton;juce::ComboBox collaborationStyle;juce::Slider rhythmStrength,melodyStrength;
    juce::Label styleLabel,rhythmLabel,melodyLabel;std::array<juce::Label,4> adviceLabels;
    juce::Label status;juce::TextButton exportButton,listenButton,stopButton,insertButton;
};
}
