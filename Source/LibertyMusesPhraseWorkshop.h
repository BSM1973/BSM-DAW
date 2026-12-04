#pragma once
#include "LibertyMusesPhraseBank.h"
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
class PhraseWorkshop final:public juce::Component,private juce::Timer{
public:
    using InsertPhrase=std::function<void(Phrase,double,juce::Component&)>;
    explicit PhraseWorkshop(DialogueContext ctx,juce::AudioDeviceManager* device=nullptr,std::function<bool()> safe={},InsertPhrase insert={}):context(std::move(ctx)),safeToPreview(std::move(safe)),insertPhrase(std::move(insert)){
        if(device)preview=std::make_unique<PhrasePreview>(*device);
        setOpaque(true);
        const juce::StringArray roots{"Do","Do#",utf8("Ré"),utf8("Ré#"),"Mi","Fa","Fa#","Sol","Sol#","La","La#","Si"};
        for(int i=0;i<roots.size();++i)root.addItem(roots[i],i+1);
        mode.addItem("Majeur",1);mode.addItem("Mineur naturel",2);
        kind.addItem(utf8("Mélodie"),1);kind.addItem("Accords",2);kind.addItem("Basse",3);
        for(int i=0;i<3;++i)variant.addItem(juce::String("Variante ")+juce::String(i+1),i+1);
        for(auto* box:{&root,&mode,&kind,&variant}){addAndMakeVisible(*box);box->setSelectedId(1,juce::dontSendNotification);}
        root.onChange=mode.onChange=[this]{invalidateBank();};
        kind.onChange=variant.onChange=[this]{selectBankPart();};
        energy.setRange(0,100,1);energy.setValue(65,juce::dontSendNotification);
        energy.setSliderStyle(juce::Slider::LinearHorizontal);energy.setTextBoxStyle(juce::Slider::TextBoxRight,false,48,22);
        energy.setTooltip(utf8("Intensité des vélocités MIDI"));
        energyLabel.setText(utf8("Intensité"),juce::dontSendNotification);addAndMakeVisible(energyLabel);addAndMakeVisible(energy);
        energy.onValueChange=[this]{invalidateBank();};
        candidates=suggestPhraseKeys(context.project.clip);
        keySuggestions.setTextWhenNothingSelected(utf8("Gammes compatibles avec le clip"));
        // Include all ties, with the exact membership count; no invented confidence.
        for(size_t i=0;i<candidates.size();++i){
            const auto& c=candidates[i];
            keySuggestions.addItem(roots[c.root]+(c.minor?utf8(" mineur naturel"):utf8(" majeur"))+" ("+juce::String(c.covered)+"/"+juce::String(c.total)+")",int(i+1));
        }
        addAndMakeVisible(keySuggestions);
        keySuggestions.setEnabled(!candidates.empty());
        keySuggestions.setTooltip(utf8("Nombre de notes appartenant à la gamme, pas une détection certaine de tonalité."));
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
        this->insert.setButtonText(utf8("Insérer dans l’ARRANGER"));addAndMakeVisible(this->insert);
        this->insert.onClick=[this]{if(!insertPhrase||!validPhrase(phrase)||!compatible()||!safeToPreview||!safeToPreview())return;stopPreview();refresh();insertPhrase(phrase,context.bpm,*this);};
        startTimerHz(20);refresh();
    }
    ~PhraseWorkshop()override{stopTimer();stopPreview();}
    void generateNow(){
        stopPreview();
        if(!compatible())return;
        bank=makePhraseBank(root.getSelectedId()-1,mode.getSelectedId()==2,int(energy.getValue()));
        selectBankPart();
    }
    const Phrase& currentPhrase()const noexcept{return phrase;}
    bool hasBank()const noexcept{return bank.available;}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xffbf88ed));g.setFont(19.f);
        g.drawText("ARIA / ATLAS - ATELIER MIDI",12,8,getWidth()-24,28,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffb7cad6));g.setFont(12.f);
        g.drawFittedText(utf8("4 mesures · 3 parties coordonnées · 3 variantes · gammes proposées sans tonalité imposée"),12,40,getWidth()-24,36,juce::Justification::centredLeft,2);
        const auto area=juce::Rectangle<float>(12.f,224.f,float(getWidth()-24),float(std::max(0,getHeight()-308)));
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
        auto bottom=a.removeFromBottom(30);const int quarter=(bottom.getWidth()-18)/4;
        generate.setBounds(bottom.removeFromLeft(quarter));bottom.removeFromLeft(6);listen.setBounds(bottom.removeFromLeft(quarter));bottom.removeFromLeft(6);halt.setBounds(bottom.removeFromLeft(quarter));bottom.removeFromLeft(6);save.setBounds(bottom);
        status.setBounds(12,getHeight()-106,getWidth()-24,24);this->insert.setBounds(12,getHeight()-78,getWidth()-24,30);
    }
private:
    void invalidateBank(){stopPreview();bank={};phrase={};refresh();repaint();}
    void selectBankPart(){stopPreview();const auto* selected=bank.get(kind.getSelectedId()-1,variant.getSelectedId()-1);phrase=selected?*selected:Phrase{};refresh();repaint();}
    void stopPreview(){if(preview)preview->stop();playing=false;}
    void timerCallback()override{const bool was=playing;const bool safe=isShowing()&&safeToPreview&&safeToPreview();if(!safe){if(playing)stopPreview();}else if(preview&&playing)playing=preview->poll();if(was!=playing||safe!=lastSafe){lastSafe=safe;refresh();}}
    bool compatible()const{return context.project.available&&context.project.numerator==4&&context.project.denominator==4&&std::isfinite(context.bpm)&&context.bpm>=20.&&context.bpm<=400.;}
    void refresh(){
        generate.setEnabled(compatible());save.setEnabled(compatible()&&validPhrase(phrase));
        listen.setEnabled(bool(preview)&&safeToPreview&&safeToPreview()&&validPhrase(phrase)&&!playing);halt.setEnabled(playing);insert.setEnabled(bool(insertPhrase)&&compatible()&&validPhrase(phrase)&&safeToPreview&&safeToPreview()&&!playing);
        status.setText(!compatible()?utf8("Projet 4/4 et tempo valide requis."):validPhrase(phrase)?utf8("9 propositions · ")+juce::String(int(phrase.notes.size()))+utf8(" notes · ")+juce::String(context.bpm,2)+" BPM":utf8("Choisissez une tonalité et générez une proposition."),juce::dontSendNotification);
    }
    void exportMidi(){
        if(!validPhrase(phrase)||!compatible())return;
        const auto snapshot=phrase;const auto bpm=context.bpm;
        chooser=std::make_unique<juce::FileChooser>(utf8("Exporter la proposition MIDI"),juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Liberty-MUSES.mid"),"*.mid");
        juce::Component::SafePointer<PhraseWorkshop> safe(this);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting,[safe,snapshot,bpm](const juce::FileChooser& f){
            auto* p=safe.getComponent();if(!p)return;
            auto file=f.getResult();if(file==juce::File{})return;
            if(!file.hasFileExtension("mid")&&!file.hasFileExtension("midi")){p->status.setText(utf8("Extension .mid ou .midi requise."),juce::dontSendNotification);return;}
            juce::MemoryOutputStream bytes;
            const bool ok=writeMusesPhraseMidi(snapshot,bpm,bytes)&&file.replaceWithData(bytes.getData(),bytes.getDataSize());
            p->status.setText(ok?utf8("MIDI exporté. Importez-le dans votre projet."):utf8("Échec de l’export MIDI."),juce::dontSendNotification);
        });
    }
    DialogueContext context;Phrase phrase;PhraseBank bank;std::vector<KeyCandidate> candidates;juce::ComboBox keySuggestions;juce::Slider energy;juce::Label energyLabel;bool lastSafe=false;
    juce::ComboBox root,mode,kind,variant;juce::TextButton generate,save,listen,halt,insert;InsertPhrase insertPhrase;std::unique_ptr<PhrasePreview> preview;std::function<bool()> safeToPreview;bool playing=false;juce::Label status;std::unique_ptr<juce::FileChooser> chooser;
};
}
