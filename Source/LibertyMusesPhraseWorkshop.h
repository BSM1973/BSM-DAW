#pragma once
#include "LibertyMusesPhraseBank.h"
#include "LibertyMusesSong.h"
#include "LibertyMusesSongEditor.h"
#include "LibertyMusesPhrasePreview.h"
#include "LibertyMusesDialogue.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>
namespace liberty::muses {
inline bool writeMusesPhraseMidi(const Phrase& phrase,double bpm,juce::OutputStream& out){
    if(!validPhrase(phrase)||!std::isfinite(bpm)||bpm<20.||bpm>400.)return false;
    juce::MidiMessageSequence track;
    auto tempo=juce::MidiMessage::tempoMetaEvent(int(std::lround(60000000./bpm)));tempo.setTimeStamp(0.);track.addEvent(tempo);
    auto meter=juce::MidiMessage::timeSignatureMetaEvent(4,4);meter.setTimeStamp(0.);track.addEvent(meter);
    for(const auto& n:phrase.notes){
        auto on=juce::MidiMessage::noteOn(1,n.pitch,juce::uint8(n.velocity));on.setTimeStamp(n.tick);track.addEvent(on);
        auto off=juce::MidiMessage::noteOff(1,n.pitch);off.setTimeStamp(n.tick+n.duration);track.addEvent(off);
    }
    auto end=juce::MidiMessage::endOfTrack();end.setTimeStamp(Phrase::length);track.addEvent(end);
    track.updateMatchedPairs();juce::MidiFile file;file.setTicksPerQuarterNote(Phrase::ppq);file.addTrack(track);
    return file.writeTo(out,0);
}
inline bool writeMusesEnsembleMidi(const std::array<Phrase,3>& parts,double bpm,juce::OutputStream& out){
    if(!std::isfinite(bpm)||bpm<20.||bpm>400.)return false;
    for(const auto& part:parts)if(!validPhrase(part))return false;
    juce::MidiFile file;file.setTicksPerQuarterNote(Phrase::ppq);
    juce::MidiMessageSequence conductor;
    auto tempo=juce::MidiMessage::tempoMetaEvent(int(std::lround(60000000./bpm)));tempo.setTimeStamp(0.);conductor.addEvent(tempo);
    auto meter=juce::MidiMessage::timeSignatureMetaEvent(4,4);meter.setTimeStamp(0.);conductor.addEvent(meter);
    auto end=juce::MidiMessage::endOfTrack();end.setTimeStamp(Phrase::length);conductor.addEvent(end);file.addTrack(conductor);
    constexpr const char* names[]={"ARIA Melody","ARIA Harmony","ATLAS Bass"};
    for(size_t k=0;k<parts.size();++k){
        juce::MidiMessageSequence track;
        auto name=juce::MidiMessage::textMetaEvent(3,names[k]);name.setTimeStamp(0.);track.addEvent(name);
        for(const auto& n:parts[k].notes){
            auto on=juce::MidiMessage::noteOn(int(k)+1,n.pitch,juce::uint8(n.velocity));on.setTimeStamp(n.tick);track.addEvent(on);
            auto off=juce::MidiMessage::noteOff(int(k)+1,n.pitch);off.setTimeStamp(n.tick+n.duration);track.addEvent(off);
        }
        track.addEvent(end);track.updateMatchedPairs();file.addTrack(track);
    }
    return file.writeTo(out,1);
}
inline bool writeMusesSongMidi(const MusesSong& song,double bpm,juce::OutputStream& out){
    if(!validMusesSong(song)||!std::isfinite(bpm)||bpm<20.||bpm>400.)return false;
    juce::MidiFile file;file.setTicksPerQuarterNote(Phrase::ppq);
    juce::MidiMessageSequence conductor;
    auto tempo=juce::MidiMessage::tempoMetaEvent(int(std::lround(60000000./bpm)));tempo.setTimeStamp(0.);conductor.addEvent(tempo);
    auto meter=juce::MidiMessage::timeSignatureMetaEvent(4,4);meter.setTimeStamp(0.);conductor.addEvent(meter);
    auto end=juce::MidiMessage::endOfTrack();end.setTimeStamp(song.bars*3840);conductor.addEvent(end);
    constexpr const char* sections[]={"Intro","Couplet","Refrain","Pont","Outro"};
    for(int i=0;i<song.bars/4;++i){
        auto marker=juce::MidiMessage::textMetaEvent(6,sections[song.bars==16&&i==3?4:i]);marker.setTimeStamp(i*Phrase::length);conductor.addEvent(marker);
    }
    file.addTrack(conductor);
    constexpr const char* names[]={"ARIA Melody","ARIA Harmony","ATLAS Bass","ARIA Counterpoint"};
    for(size_t k=0;k<song.tracks.size();++k){
        juce::MidiMessageSequence track;
        auto name=juce::MidiMessage::textMetaEvent(3,names[k]);name.setTimeStamp(0.);track.addEvent(name);
        for(const auto& n:song.tracks[k]){
            auto on=juce::MidiMessage::noteOn(int(k)+1,n.pitch,juce::uint8(n.velocity));on.setTimeStamp(n.tick);track.addEvent(on);
            auto off=juce::MidiMessage::noteOff(int(k)+1,n.pitch);off.setTimeStamp(n.tick+n.duration);track.addEvent(off);
        }
        track.addEvent(end);track.updateMatchedPairs();file.addTrack(track);
    }
    return file.writeTo(out,1);
}
inline bool writeMusesCustomSongMidi(const CustomSong& song,const SongMix& mix,double bpm,juce::OutputStream& out){
    if(!validCustomSong(song)||!validSongMix(mix)||!std::isfinite(bpm)||bpm<20.||bpm>400.)return false;
    const auto parts=renderSongMixMidi(song,mix);
    juce::MidiFile file;file.setTicksPerQuarterNote(Phrase::ppq);juce::MidiMessageSequence conductor;
    auto tempo=juce::MidiMessage::tempoMetaEvent(int(std::lround(60000000./bpm)));tempo.setTimeStamp(0.);conductor.addEvent(tempo);
    auto meter=juce::MidiMessage::timeSignatureMetaEvent(4,4);meter.setTimeStamp(0.);conductor.addEvent(meter);
    int offset=0;for(const auto& section:song.sections){
        auto marker=juce::MidiMessage::textMetaEvent(6,songRoleName(section.role));marker.setTimeStamp(offset);conductor.addEvent(marker);offset+=section.bars*3840;
    }
    auto end=juce::MidiMessage::endOfTrack();end.setTimeStamp(song.bars*3840);conductor.addEvent(end);file.addTrack(conductor);
    constexpr const char* names[]={"ARIA Melody","ARIA Harmony","ATLAS Bass","ARIA Counterpoint"};
    for(size_t k=0;k<parts.size();++k){
        juce::MidiMessageSequence track;
        auto name=juce::MidiMessage::textMetaEvent(3,names[k]);name.setTimeStamp(0.);track.addEvent(name);
        for(const auto& n:parts[k]){
            auto on=juce::MidiMessage::noteOn(int(k)+1,n.pitch,juce::uint8(n.velocity));on.setTimeStamp(n.tick);track.addEvent(on);
            auto off=juce::MidiMessage::noteOff(int(k)+1,n.pitch);off.setTimeStamp(n.tick+n.duration);track.addEvent(off);
        }
        track.addEvent(end);track.updateMatchedPairs();file.addTrack(track);
    }
    return file.writeTo(out,1);
}
class PhraseWorkshop final:public juce::Component,private juce::Timer{
public:
    using InsertPhrase=std::function<void(Phrase,double,juce::Component&)>;
    using InsertEnsemble=std::function<void(std::vector<Phrase>,double,juce::Component&)>;
    using InsertSong=std::function<void(CustomSong,SongMix,double,int,std::uint64_t,juce::Component&)>;
    explicit PhraseWorkshop(DialogueContext ctx,juce::AudioDeviceManager* device=nullptr,std::function<bool()> safe={},InsertPhrase insert={},InsertEnsemble all={},InsertSong song={}):context(std::move(ctx)),safeToPreview(std::move(safe)),insertPhrase(std::move(insert)),insertEnsemble(std::move(all)),insertSong(std::move(song)){
        if(device)preview=std::make_unique<PhrasePreview>(*device);
        setOpaque(true);
        const juce::StringArray roots{"Do","Do#",utf8("Ré"),utf8("Ré#"),"Mi","Fa","Fa#","Sol","Sol#","La","La#","Si"};
        for(int i=0;i<roots.size();++i)root.addItem(roots[i],i+1);
        mode.addItem("Majeur",1);mode.addItem("Mineur naturel",2);
        kind.addItem(utf8("Mélodie"),1);kind.addItem("Accords",2);kind.addItem("Basse",3);kind.addItem("Contrechant",4);
        for(int i=0;i<3;++i)variant.addItem(juce::String("Variante ")+juce::String(i+1),i+1);
        for(auto* box:{&root,&mode,&kind,&variant}){addAndMakeVisible(*box);box->setSelectedId(1,juce::dontSendNotification);}
        root.onChange=mode.onChange=[this]{invalidateBank();};
        kind.onChange=variant.onChange=[this]{selectBankPart();};
        energy.setRange(0,100,1);energy.setValue(65,juce::dontSendNotification);
        energy.setSliderStyle(juce::Slider::LinearHorizontal);energy.setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);
        energy.setTooltip(utf8("Intensité des vélocités MIDI"));
        energyLabel.setText(utf8("Intensité"),juce::dontSendNotification);addAndMakeVisible(energyLabel);addAndMakeVisible(energy);
        energy.onValueChange=[this]{invalidateBank();};
        family.addItem("Progressions classiques",1);family.addItem("Progressions cadentielles",2);family.addItem("Progressions modales",3);family.addItem("Adaptation au clip",4);family.addItem(utf8("Écriture intelligente"),5);family.addItem("Pop",6);family.addItem("Soul",7);family.addItem("Ambient",8);family.addItem("Composition",9);
        articulation.addItem("Articulation originale",1);articulation.addItem("Staccato",2);articulation.addItem("Tenuto",3);
        for(auto* box:{&family,&articulation}){addAndMakeVisible(*box);box->setSelectedId(1,juce::dontSendNotification);box->onChange=[this]{invalidateBank();};}
        family.setTooltip(utf8("Adaptation au clip, écriture intelligente ou profils Pop, Soul, Ambient et Composition. Les styles modifient accords, phrasé et accents."));
        articulation.setTooltip(utf8("Modifie la durée et les accents, sans modifier la tonalité."));
        family.setItemEnabled(4,hasWeightedMusesContext(context.project.clip));
        candidates=suggestPhraseKeys(context.project.clip);
        keySuggestions.setTextWhenNothingSelected(utf8("Gammes compatibles avec le clip"));
        // Include all ties, with the exact membership count; no invented confidence.
        for(size_t i=0;i<candidates.size();++i){
            const auto& c=candidates[i];
            keySuggestions.addItem(roots[c.root]+(c.minor?utf8(" mineur naturel"):utf8(" majeur"))+" ("+juce::String(c.covered)+"/"+juce::String(c.total)+")",int(i+1));
        }
        addAndMakeVisible(keySuggestions);
        keySuggestions.setEnabled(!candidates.empty());
        keySuggestions.setTooltip(utf8("Nombre de notes appartenant à la gamme. En cas d’égalité, priorité aux notes tenues plus longtemps. Pas une détection certaine de tonalité."));
        keySuggestions.onChange=[this]{
            const int index=keySuggestions.getSelectedId()-1;
            if(index<0||index>=int(candidates.size()))return;
            const auto& c=candidates[size_t(index)];root.setSelectedId(c.root+1,juce::dontSendNotification);mode.setSelectedId(c.minor?2:1,juce::dontSendNotification);
            invalidateBank();
        };
        generate.setButtonText(utf8("Générer"));save.setButtonText("Exporter MIDI");
        addAndMakeVisible(generate);addAndMakeVisible(save);addAndMakeVisible(status);
        status.setColour(juce::Label::textColourId,juce::Colour(0xffd5e8f4));
        generate.onClick=[this]{generateNow();};save.onClick=[this]{exportMidi();};
        listen.setButtonText(utf8("Écouter"));halt.setButtonText("Stop");addAndMakeVisible(listen);addAndMakeVisible(halt);
        listen.onClick=[this]{if(!preview||!safeToPreview||!safeToPreview()||!validPhrase(phrase))return;playing=preview->play(phrase,context.bpm);refresh();if(!playing)status.setText(utf8("Préécoute indisponible."),juce::dontSendNotification);};
        halt.onClick=[this]{stopPreview();refresh();};
        ensemble.setButtonText(utf8("Écouter le mix"));addAndMakeVisible(ensemble);
        ensemble.onClick=[this]{if(!preview||!bank.available||!safeToPreview||!safeToPreview())return;playing=preview->playEnsemble(selectedParts(),auditionMask(),context.bpm,auditionLevels());refresh();if(!playing)status.setText(utf8("Préécoute collective indisponible."),juce::dontSendNotification);};
        exportAll.setButtonText("Exporter 3 pistes MIDI");addAndMakeVisible(exportAll);exportAll.onClick=[this]{exportMidi(true);};
        this->insert.setButtonText(utf8("Insérer dans l’ARRANGER"));addAndMakeVisible(this->insert);
        this->insert.onClick=[this]{if(!insertPhrase||!validPhrase(phrase)||!compatible()||!safeToPreview||!safeToPreview())return;stopPreview();refresh();insertPhrase(phrase,context.bpm,*this);};
        insertAll.setButtonText(utf8("Insérer les 3 parties"));addAndMakeVisible(insertAll);
        insertAll.onClick=[this]{if(!insertEnsemble||!bank.available||!compatible()||!safeToPreview||!safeToPreview())return;stopPreview();refresh();const auto parts=selectedParts();insertEnsemble(std::vector<Phrase>(parts.begin(),parts.end()),context.bpm,*this);};
        constexpr const char* labels[]={"Mel.","Acc.","Basse"};
        for(size_t k=0;k<3;++k){
            partEnabled[k].setButtonText(labels[k]);partEnabled[k].setToggleState(true,juce::dontSendNotification);addAndMakeVisible(partEnabled[k]);
            partEnabled[k].onClick=[this]{stopPreview();refresh();};
            levels[k].setRange(0,100,1);levels[k].setValue(100,juce::dontSendNotification);levels[k].setSliderStyle(juce::Slider::LinearHorizontal);
            levels[k].setTextBoxStyle(juce::Slider::TextBoxRight,false,40,20);levels[k].setTooltip(utf8("Niveau de préécoute uniquement"));
            levels[k].onValueChange=[this]{stopPreview();refresh();};addAndMakeVisible(levels[k]);
        }
        songStructure.addItem("16 mesures : Intro / Couplet / Refrain / Outro",1);
        songStructure.addItem("20 mesures : avec pont",2);
        songStructure.setSelectedId(1,juce::dontSendNotification);addAndMakeVisible(songStructure);
        songExport.setButtonText(context.muse==Muse::Atlas?utf8("Éditer l’arrangement"):utf8("Éditer le morceau"));addAndMakeVisible(songExport);
        songExport.onClick=[this]{openSongEditor();};
        if(context.muse==Muse::Atlas)kind.setSelectedId(3,juce::dontSendNotification);
        startTimerHz(20);refresh();
    }
    ~PhraseWorkshop()override{stopTimer();stopPreview();}
    void generateNow(){
        stopPreview();
        if(!compatible())return;
        const int tonic=root.getSelectedId()-1;const bool minor=mode.getSelectedId()==2;
        const int profile=family.getSelectedId();
        const int selectedFamily=profile==4?suggestProgressionFamily(tonic,minor,context.project.clip):profile>=5?(profile==7?1:profile==8?2:0):profile-1;
        const auto style=profile==9?MusesStyle::Soul:profile>=6?MusesStyle(profile-5):MusesStyle::Original;
        bank=makePhraseBank(tonic,minor,int(energy.getValue()),selectedFamily,articulation.getSelectedId()-1,profile>=4,style,profile==9);
        counterpoints={};
        if(bank.available)for(int v=0;v<3;++v)counterpoints[size_t(v)]=makeMusesCounterpoint(*bank.get(0,v),tonic,minor,selectedFamily,v);
        selectBankPart();
    }
    const Phrase& currentPhrase()const noexcept{return phrase;}
    bool hasBank()const noexcept{return bank.available;}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xffbf88ed));g.setFont(19.f);
        g.drawText(context.muse==Muse::Atlas?"ATLAS - ARRANGEMENT":context.muse==Muse::Aria?"ARIA - COMPOSITION":"ARIA / ATLAS - ATELIER MIDI",12,8,getWidth()-24,28,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(12.f);
        g.drawFittedText(utf8("4 mesures · 3 parties coordonnées · écoute collective · export MIDI séparé ou multipiste"),12,40,getWidth()-24,36,juce::Justification::centredLeft,2);
        const auto area=juce::Rectangle<float>(12.f,358.f,float(getWidth()-24),float(std::max(0,getHeight()-464)));
        g.setColour(juce::Colour(0xff0a131c));g.fillRoundedRectangle(area,4.f);
        if(!validPhrase(phrase)||area.isEmpty())return;
        int low=127,high=0;for(auto n:phrase.notes){low=std::min(low,n.pitch);high=std::max(high,n.pitch);}
        const float row=area.getHeight()/float(std::max(1,high-low+1));
        for(int beat=0;beat<=16;++beat){g.setColour(juce::Colour(beat%4==0?0xff526575:0xff24323e));const float x=area.getX()+area.getWidth()*beat/16.f;g.drawVerticalLine(int(x),area.getY(),area.getBottom());}
        g.setColour(juce::Colour(0xffbf88ed));
        for(const auto& n:phrase.notes){
            const float x=area.getX()+area.getWidth()*float(n.tick)/Phrase::length;
            const float width=area.getWidth()*float(n.duration)/Phrase::length;
            g.fillRoundedRectangle(x,area.getY()+row*float(high-n.pitch)+1.f,std::max(1.f,width-1.f),std::max(1.f,row-2.f),2.f);
        }
    }
    void resized()override{
        auto a=getLocalBounds().reduced(12);a.removeFromTop(68);
        auto top=a.removeFromTop(28);const int half=(top.getWidth()-6)/2;root.setBounds(top.removeFromLeft(half));top.removeFromLeft(6);mode.setBounds(top);
        a.removeFromTop(6);auto second=a.removeFromTop(28);kind.setBounds(second.removeFromLeft(half));second.removeFromLeft(6);variant.setBounds(second);
        a.removeFromTop(6);keySuggestions.setBounds(a.removeFromTop(28));
        a.removeFromTop(6);auto intensity=a.removeFromTop(26);energyLabel.setBounds(intensity.removeFromLeft(76));energy.setBounds(intensity);
        a.removeFromTop(6);auto creative=a.removeFromTop(28);family.setBounds(creative.removeFromLeft(half));creative.removeFromLeft(6);articulation.setBounds(creative);
        a.removeFromTop(6);auto collective=a.removeFromTop(26);ensemble.setBounds(collective.removeFromLeft(half));collective.removeFromLeft(6);exportAll.setBounds(collective);
        a.removeFromTop(6);auto mix=a.removeFromTop(28);
        for(size_t k=0;k<3;++k){
            auto item=mix.removeFromLeft(k==2?mix.getWidth():(getWidth()-36)/3);
            partEnabled[k].setBounds(item.removeFromLeft(60));levels[k].setBounds(item.reduced(2,0));if(k<2)mix.removeFromLeft(6);
        }
        a.removeFromTop(6);auto songRow=a.removeFromTop(28);songExport.setBounds(songRow.removeFromRight(190));songRow.removeFromRight(6);songStructure.setBounds(songRow);
        auto bottom=a.removeFromBottom(30);const int quarter=(bottom.getWidth()-18)/4;
        generate.setBounds(bottom.removeFromLeft(quarter));bottom.removeFromLeft(6);listen.setBounds(bottom.removeFromLeft(quarter));bottom.removeFromLeft(6);halt.setBounds(bottom.removeFromLeft(quarter));bottom.removeFromLeft(6);save.setBounds(bottom);
        status.setBounds(12,getHeight()-106,getWidth()-24,24);this->insert.setBounds(12,getHeight()-78,half,30);insertAll.setBounds(18+half,getHeight()-78,half,30);
    }
private:
    unsigned auditionMask()const{unsigned mask=0;for(size_t k=0;k<3;++k)if(partEnabled[k].getToggleState()&&levels[k].getValue()>0.)mask|=1u<<k;return mask;}
    std::array<float,3> auditionLevels()const{std::array<float,3> result{};for(size_t k=0;k<3;++k)result[k]=float(levels[k].getValue()/100.);return result;}
    std::array<Phrase,3> selectedParts()const{
        std::array<Phrase,3> parts;for(int k=0;k<3;++k)if(const auto* p=bank.get(k,variant.getSelectedId()-1))parts[size_t(k)]=*p;return parts;
    }
    void invalidateBank(){stopPreview();bank={};counterpoints={};phrase={};refresh();repaint();}
    void selectBankPart(){stopPreview();const int v=variant.getSelectedId()-1;const auto* selected=kind.getSelectedId()==4&&bank.available&&v>=0&&v<3?&counterpoints[size_t(v)]:bank.get(kind.getSelectedId()-1,v);phrase=selected?*selected:Phrase{};refresh();repaint();}
    void stopPreview(){if(preview)preview->stop();playing=false;}
    void timerCallback()override{const bool was=playing;const bool safe=isShowing()&&safeToPreview&&safeToPreview();if(!safe){if(playing)stopPreview();}else if(preview&&playing)playing=preview->poll();if(was!=playing||safe!=lastSafe){lastSafe=safe;refresh();}}
    bool compatible()const{return context.project.available&&context.project.numerator==4&&context.project.denominator==4&&std::isfinite(context.bpm)&&context.bpm>=20.&&context.bpm<=400.;}
    void refresh(){
        generate.setEnabled(compatible());songExport.setEnabled(compatible());save.setEnabled(compatible()&&validPhrase(phrase));
        ensemble.setEnabled(bool(preview)&&safeToPreview&&safeToPreview()&&bank.available&&auditionMask()!=0&&!playing);exportAll.setEnabled(compatible()&&bank.available);
        listen.setEnabled(bool(preview)&&safeToPreview&&safeToPreview()&&validPhrase(phrase)&&!playing);halt.setEnabled(playing);insert.setEnabled(bool(insertPhrase)&&compatible()&&validPhrase(phrase)&&safeToPreview&&safeToPreview()&&!playing);
        insertAll.setEnabled(bool(insertEnsemble)&&compatible()&&bank.available&&safeToPreview&&safeToPreview()&&!playing);
        status.setText(!compatible()?utf8("Projet 4/4 et tempo valide requis."):validPhrase(phrase)?utf8("Propositions · ")+juce::String(int(phrase.notes.size()))+utf8(" notes · ")+juce::String(context.bpm,2)+" BPM":utf8("Choisissez une tonalité et générez une proposition."),juce::dontSendNotification);
    }
    void openSongEditor(){
        if(!compatible())return;
        stopPreview();refresh();
        juce::Component::SafePointer<PhraseWorkshop> safe(this);
        juce::DialogWindow::LaunchOptions options;
        options.dialogTitle=utf8("MUSES — Structure du morceau");
        options.dialogBackgroundColour=juce::Colour(0xff101821);
        options.escapeKeyTriggersCloseButton=true;options.useNativeTitleBar=true;options.resizable=false;
        options.componentToCentreAround=this;
        options.content.setOwned(new MusesSongEditor(int(energy.getValue()),songStructure.getSelectedId()==2,[safe](SongSections sections,SongMix mix,SongCollaborationOptions choice){
            if(auto* p=safe.getComponent())p->exportCustomSongMidi(std::move(sections),mix,choice);
        },[safe](SongSections sections,SongMix mix,SongCollaborationOptions choice){
            if(auto* p=safe.getComponent())return p->previewCustomSong(std::move(sections),mix,choice);
            return false;
        },[safe]{if(auto* p=safe.getComponent()){p->stopPreview();p->refresh();}},
        [safe]{if(auto* p=safe.getComponent())return p->playing;return false;},insertSong?MusesSongEditor::Insert([safe](SongSections sections,SongMix mix,SongCollaborationOptions choice,juce::Component& anchor){if(auto* p=safe.getComponent())p->insertCustomSong(std::move(sections),mix,choice,anchor);}):MusesSongEditor::Insert{},[safe](SongSections sections,SongCollaborationOptions choice){
            if(auto* p=safe.getComponent()){
                choice.collaboration.adaptContext=false;
                return suggestProjectSongDestination(p->selectedCustomSong(sections,choice),p->context.project);
            }
            return ContextualSongProposal{};
        }));
        options.launchAsync();
    }
    CustomSong selectedCustomSong(const SongSections& sections,SongCollaborationOptions choice,int* first=nullptr)const{
        if(!compatible()||!validSongCollaborationOptions(choice))return {};
        const int tonic=root.getSelectedId()-1;const bool minor=mode.getSelectedId()==2;
        const int profile=family.getSelectedId();
        const int selectedFamily=profile==4?suggestProgressionFamily(tonic,minor,context.project.clip):profile==7?1:profile==8?2:profile>=5?0:profile-1;
        return applyContextualSong(applySongCollaboration(makeCustomSong(tonic,minor,selectedFamily,articulation.getSelectedId()-1,sections),tonic,minor,choice),context.project,choice.collaboration.adaptContext,first);
    }
    void insertCustomSong(SongSections sections,SongMix mix,SongCollaborationOptions choice,juce::Component& anchor){
        if(!compatible()||!insertSong||!safeToPreview||!safeToPreview())return;
        stopPreview();refresh();
        int first=-1;auto song=selectedCustomSong(sections,choice,&first);
        if(validCustomSong(song)&&validSongMix(mix))insertSong(std::move(song),mix,context.bpm,first,context.project.destinationRevision,anchor);
        else juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"MUSES",utf8("Orchestration indisponible."),"OK");
    }
    bool previewCustomSong(SongSections sections,SongMix mix,SongCollaborationOptions choice){
        if(!compatible()||!preview||!safeToPreview||!safeToPreview())return false;
        stopPreview();
        auto song=selectedCustomSong(sections,choice);
        playing=preview->playSong(std::move(song),mix,context.bpm);refresh();return playing;
    }
    void exportCustomSongMidi(SongSections sections,SongMix mix,SongCollaborationOptions choice){
        if(!compatible())return;
        stopPreview();refresh();
        const auto song=selectedCustomSong(sections,choice);
        if(!validCustomSong(song)||!validSongMix(mix)){status.setText(utf8("Morceau indisponible."),juce::dontSendNotification);return;}
        const auto bpm=context.bpm;
        chooser=std::make_unique<juce::FileChooser>(utf8("Exporter le morceau MIDI"),juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Liberty-MUSES-Song.mid"),"*.mid");
        juce::Component::SafePointer<PhraseWorkshop> safe(this);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting,[safe,song,mix,bpm](const juce::FileChooser& f){
            auto* p=safe.getComponent();if(!p)return;
            auto file=f.getResult();if(file==juce::File{})return;
            if(!file.hasFileExtension("mid")&&!file.hasFileExtension("midi")){p->status.setText(utf8("Extension .mid ou .midi requise."),juce::dontSendNotification);return;}
            juce::MemoryOutputStream bytes;
            const bool ok=writeMusesCustomSongMidi(song,mix,bpm,bytes)&&file.replaceWithData(bytes.getData(),bytes.getDataSize());
            p->status.setText(ok?utf8("Morceau MIDI exporté : 4 pistes."):utf8("Échec de l’export MIDI."),juce::dontSendNotification);
        });
    }
    void exportMidi(bool all=false){
        if(!compatible()||(all?!bank.available:!validPhrase(phrase)))return;
        const auto snapshot=phrase;const auto parts=selectedParts();const auto bpm=context.bpm;
        chooser=std::make_unique<juce::FileChooser>(utf8("Exporter la proposition MIDI"),juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(all?"Liberty-MUSES-Ensemble.mid":"Liberty-MUSES.mid"),"*.mid");
        juce::Component::SafePointer<PhraseWorkshop> safe(this);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting,[safe,snapshot,parts,bpm,all](const juce::FileChooser& f){
            auto* p=safe.getComponent();if(!p)return;
            auto file=f.getResult();if(file==juce::File{})return;
            if(!file.hasFileExtension("mid")&&!file.hasFileExtension("midi")){p->status.setText(utf8("Extension .mid ou .midi requise."),juce::dontSendNotification);return;}
            juce::MemoryOutputStream bytes;
            const bool ok=(all?writeMusesEnsembleMidi(parts,bpm,bytes):writeMusesPhraseMidi(snapshot,bpm,bytes))&&file.replaceWithData(bytes.getData(),bytes.getDataSize());
            p->status.setText(ok?utf8("MIDI exporté. Importez-le dans votre projet."):utf8("Échec de l’export MIDI."),juce::dontSendNotification);
        });
    }
    DialogueContext context;Phrase phrase;PhraseBank bank;std::array<Phrase,3> counterpoints;juce::ComboBox songStructure;juce::TextButton songExport;std::vector<KeyCandidate> candidates;juce::ComboBox keySuggestions;juce::Slider energy;juce::Label energyLabel;bool lastSafe=false;
    juce::ComboBox root,mode,kind,variant,family,articulation;juce::TextButton generate,save,listen,halt,insert,ensemble,exportAll;InsertPhrase insertPhrase;InsertEnsemble insertEnsemble;InsertSong insertSong;juce::TextButton insertAll;std::array<juce::ToggleButton,3> partEnabled;std::array<juce::Slider,3> levels;std::unique_ptr<PhrasePreview> preview;std::function<bool()> safeToPreview;bool playing=false;juce::Label status;std::unique_ptr<juce::FileChooser> chooser;
};
}
