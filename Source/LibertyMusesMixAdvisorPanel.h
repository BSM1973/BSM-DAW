#pragma once
#include "LibertyMusesMixGainTrial.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <utility>

namespace liberty::muses {
// Detached message-thread view. The owner must supply current keys whenever
// the project changes. No playback, speech, host writes or live capture.
class MixAdvisorPanel final:public juce::Component {
public:
    MixAdvisorPanel(MixAdviceReport input,MixSnapshotKey now,
                    std::optional<MixGainTrial> audition={},
                    std::optional<MixSnapshotKey> peer={})
        :report(std::move(input)),currentKey(now),currentPeer(peer),trial(std::move(audition)){
        for(auto* c:std::array<juce::Component*,7>{{&heading,&language,&details,&side,&approve,&undo,&status}})
            addAndMakeVisible(*c);
        language.setComponentID("muses-mix-language");
        details.setComponentID("muses-mix-details");
        side.setComponentID("muses-mix-side");
        approve.setComponentID("muses-mix-approve");
        undo.setComponentID("muses-mix-undo");
        status.setComponentID("muses-mix-status");
        language.addItem(juce::String::fromUTF8(u8"Français"),1);language.addItem("English",2);
        language.setSelectedId(1,juce::dontSendNotification);
        language.onChange=[this]{refresh();};
        details.setMultiLine(true);details.setReadOnly(true);details.setScrollbarsShown(true);
        side.addItem("A",1);side.addItem("B",2);side.setSelectedId(1,juce::dontSendNotification);
        side.onChange=[this]{refresh();};
        approve.onClick=[this]{if(usable()&&trial)trial->approve(currentKey,true);refresh();};
        undo.onClick=[this]{if(usable()&&trial)trial->undoApproval(currentKey);refresh();};
        if(!usable())invalidate();
        if(trial&&!trial->current(currentKey))trial.reset();
        setSize(720,460);refresh();
    }
    void updateCurrentKeys(MixSnapshotKey now,std::optional<MixSnapshotKey> peer={}){
        currentKey=now;currentPeer=peer;
        if(!usable())invalidate();
        refresh();
    }
    std::optional<MixGainIntent> approvedIntent()const noexcept{
        if(!usable()||!trial)return std::nullopt;
        return trial->approvedIntent(currentKey);
    }
    void resized()override{
        auto area=getLocalBounds().reduced(12);
        auto top=area.removeFromTop(34);
        language.setBounds(top.removeFromRight(150));top.removeFromRight(8);heading.setBounds(top);
        area.removeFromTop(8);
        auto bottom=area.removeFromBottom(32);
        status.setBounds(bottom);
        area.removeFromBottom(8);
        auto buttons=area.removeFromBottom(32);
        side.setBounds(buttons.removeFromLeft(100));buttons.removeFromLeft(8);
        approve.setBounds(buttons.removeFromLeft(240));buttons.removeFromLeft(8);
        undo.setBounds(buttons);
        area.removeFromBottom(8);details.setBounds(area);
    }
    void paint(juce::Graphics& g)override{g.fillAll(juce::Colour(0xff101821));}
private:
    juce::String tr(const char* fr,const char* en)const{
        return juce::String::fromUTF8(language.getSelectedId()==2?en:fr);
    }
    bool usable()const noexcept{
        return !expired&&mixAdviceCurrent(report,currentKey,currentPeer?&*currentPeer:nullptr);
    }
    void invalidate(){expired=true;trial.reset();report.items.clear();}
    juce::String describe(const MixAdviceItem& item)const{
        if(!std::isfinite(item.observed)||!sameMixSnapshot(item.source,report.source))return {};
        juce::String line=item.evidence==MixAdviceEvidence::measured?
            tr(u8"Mesure : ","Measured: "):tr("Suggestion : ","Suggestion: ");
        juce::String unit,check;
        double value=item.observed;
        switch(item.kind){
            case MixAdviceKind::fullScale:
                line+=tr(u8"Échantillons à pleine échelle ou au-delà","Samples at or above full scale");
                unit=" dBFS";check=tr(u8"Vérifiez le niveau en amont ; une atténuation ne répare pas un signal déjà écrêté.",
                    "Check upstream gain; attenuation cannot restore already clipped audio.");break;
            case MixAdviceKind::headroom:
                line+=tr(u8"Marge de crête réduite","Low sample-peak headroom");
                unit=" dBFS";check=tr(u8"Essayez une atténuation et écoutez le résultat.","Try attenuation and listen to the result.");break;
            case MixAdviceKind::signalLost:
                line+=tr("Signal POST silencieux","Silent POST signal");unit=" dBFS";
                check=tr(u8"Vérifiez la chaîne de traitement.","Check the processing chain.");break;
            case MixAdviceKind::dynamicsReview:
                line+=tr(u8"Variation du facteur de crête","Crest-factor change");unit=" dB";
                check=tr(u8"Écoutez les attaques à niveau comparable.","Listen to transients at comparable levels.");break;
            case MixAdviceKind::spectralReview:
                line+=tr("Variation spectrale","Spectral change");
                unit=tr(" points de pourcentage"," percentage points");
                check=tr(u8"Comparez les timbres à niveau égal.","Compare tonal balance at matched levels.");break;
            case MixAdviceKind::monoReview:
                line+=tr("Perte lors du passage en mono","Mono fold-down loss");unit=" dB";
                check=tr(u8"Écoutez en mono ; vérifiez la phase.","Listen in mono and check phase.");break;
            case MixAdviceKind::overlapReview:
                if(!item.other||!report.other||!sameMixSnapshot(*item.other,*report.other))return {};
                line+=tr("Recouvrement spectral possible","Potential spectral overlap");value*=100.;unit=" %";
                check=tr(u8"Écoutez les deux pistes ensemble ; le masquage n'est pas prouvé.",
                    "Listen to both tracks together; masking is not proven.");break;
            default:return {};
        }
        line+=" | "+juce::String(value,2)+unit;
        if(item.band>=0&&item.band<8){
            const auto k=std::size_t(item.band);
            line+=" | "+juce::String(audioBandEdges[k],0)+" - "+
                juce::String(std::min(audioBandEdges[k+1],item.source.rate*.5),0)+" Hz";
        }
        if(item.other)line+=tr(" | Piste "," | Track ")+juce::String(item.other->lane+1);
        line+="\n"+check;
        if(item.gainRangeAvailable&&(item.kind==MixAdviceKind::fullScale||item.kind==MixAdviceKind::headroom)&&
           std::isfinite(item.gainMinDb)&&std::isfinite(item.gainMaxDb)&&
           item.gainMinDb>=-24.&&item.gainMinDb<=item.gainMaxDb&&item.gainMaxDb<0.)
            line+="\n"+tr("Atténuation d'essai : ","Trial attenuation: ")+
                juce::String(item.gainMinDb,2)+" ... "+juce::String(item.gainMaxDb,2)+" dB";
        return line;
    }
    void refresh(){
        heading.setText(tr("MUSES - Assistant de mixage","MUSES - Mix Advisor"),juce::dontSendNotification);
        language.setTitle(tr("Langue","Language"));details.setTitle(tr("Mesures et conseils","Measurements and advice"));
        side.setTitle(tr("Version A/B (sans lecture)","A/B version (no playback)"));
        approve.setButtonText(tr("Approuver la proposition","Approve proposal"));
        undo.setButtonText(tr("Annuler l'approbation","Undo approval"));
        const bool valid=usable(),hasTrial=valid&&trial&&trial->current(currentKey);
        const bool approved=hasTrial&&bool(trial->approvedIntent(currentKey));
        side.setEnabled(hasTrial);approve.setEnabled(hasTrial&&!approved);undo.setEnabled(approved);
        auto body=tr(u8"Analyse détachée : aucune modification du projet, aucune lecture audio.",
                     "Detached analysis: no project changes, no audio playback.");
        if(!valid)body+="\n"+tr(u8"Analyse périmée. Nouvelle capture nécessaire.","Stale analysis. New capture required.");
        else{
            body+="\n"+tr("Piste ","Track ")+juce::String(currentKey.lane+1)+" | "+
                juce::String(currentKey.rate,0)+" Hz\n";
            if(report.items.empty())body+="\n"+tr(u8"Aucune recommandation sur cet extrait.","No recommendation for this excerpt.");
            for(const auto& item:report.items){
                auto line=describe(item);if(line.isNotEmpty())body+="\n"+line+"\n";
            }
        }
        details.setText(body,false);
        auto state=valid?tr(u8"Analyse disponible (hors ligne).","Analysis available (offline)."):
                         tr(u8"Analyse périmée.","Stale analysis.");
        if(hasTrial){
            const auto* pcm=trial->samples(side.getSelectedId()==2?MixTrialSelection::proposed:MixTrialSelection::original,currentKey);
            double peak=0.;
            if(pcm)for(const auto& ch:*pcm)for(float v:ch)peak=std::max(peak,std::abs(double(v)));
            state=(side.getSelectedId()==2?"B | ":"A | ")+tr(u8"Crête : ","Peak: ")+juce::String(awarenessDb(peak),2)+" dBFS | "+
                (approved?tr(u8"Approbation enregistrée","Approval recorded"):tr("Non approuvé","Not approved"));
        }
        status.setText(state,juce::dontSendNotification);
    }
    MixAdviceReport report;
    MixSnapshotKey currentKey;
    std::optional<MixSnapshotKey> currentPeer;
    std::optional<MixGainTrial> trial;
    bool expired=false;
    juce::Label heading,status;
    juce::ComboBox language,side;
    juce::TextEditor details;
    juce::TextButton approve,undo;
};
}
