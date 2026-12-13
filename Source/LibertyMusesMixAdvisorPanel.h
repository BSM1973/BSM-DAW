#pragma once
#include "LibertyMusesMixGainTrial.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <utility>
#include <functional>

namespace liberty::muses {
// Detached message-thread view. The owner must supply current keys whenever
// the project changes. Only the bound capture constructor can commit a fader edit.
class MixAdvisorPanel final:public juce::Component {
public:
    MixAdvisorPanel(MixAdviceReport input,MixSnapshotKey now,
                    std::optional<MixGainTrial> audition={},
                    std::optional<MixSnapshotKey> peer={})
        :report(std::move(input)),currentKey(now),currentPeer(peer),trial(std::move(audition)){initialise();}
    explicit MixAdvisorPanel(CapturedMixAdvice capture,std::function<bool(double)> apply={})
        :historical(std::move(capture)){
        if(apply&&historical->report.available&&historical->lane>=0){
            for(const auto& item:historical->findings){
                if((item.kind==MixAdviceKind::headroom||item.kind==MixAdviceKind::fullScale)&&
                   item.evidence==MixAdviceEvidence::measured&&item.gainRangeAvailable&&
                   std::isfinite(item.observed)&&std::isfinite(item.gainMinDb)&&std::isfinite(item.gainMaxDb)&&
                   item.gainMinDb>=-24.&&item.gainMaxDb<=-1.&&item.gainMinDb<=item.gainMaxDb){
                    attenuation=item.gainMaxDb;commitGain=std::move(apply);break;
                }
            }
        }
        initialise();
    }
    void cancelReview(){if(reviewing){reviewing=false;refresh();}}
private:
    void initialise(){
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
        approve.onClick=[this]{
            if(commitGain&&!finished)reviewing=true;
            else if(usable()&&trial)trial->approve(currentKey,true);
            refresh();
        };
        undo.onClick=[this]{
            if(commitGain&&reviewing&&!finished){
                reviewing=false;finished=true;applied=commitGain(attenuation);
            }else if(usable()&&trial)trial->undoApproval(currentKey);
            refresh();
        };
        if(!usable())invalidate();
        if(trial&&!trial->current(currentKey))trial.reset();
        setSize(720,460);refresh();
    }
public:
    void updateCurrentKeys(MixSnapshotKey now,std::optional<MixSnapshotKey> peer={}){
        if(historical)return;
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
        if(historical)return historical->report.available;
        return !expired&&mixAdviceCurrent(report,currentKey,currentPeer?&*currentPeer:nullptr);
    }
    void invalidate(){expired=true;trial.reset();report.items.clear();}
    juce::String describe(const MixAdviceFinding& item,double rate,int peerLane=-1)const{
        if(!std::isfinite(item.observed))return {};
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
                if(peerLane<0)return {};
                line+=tr("Recouvrement spectral possible","Potential spectral overlap");value*=100.;unit=" %";
                check=tr(u8"Écoutez les deux pistes ensemble ; le masquage n'est pas prouvé.",
                    "Listen to both tracks together; masking is not proven.");break;
            default:return {};
        }
        line+=" | "+juce::String(value,2)+unit;
        if(item.band>=0&&item.band<8){
            const auto k=std::size_t(item.band);
            line+=" | "+juce::String(audioBandEdges[k],0)+" - "+
                juce::String(std::min(audioBandEdges[k+1],rate*.5),0)+" Hz";
        }
        if(peerLane>=0)line+=tr(" | Piste "," | Track ")+juce::String(peerLane+1);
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
        if(historical){
            if(commitGain)body.clear();
            else body+="\n"+tr(u8"Capture historique en lecture seule : révision du projet non vérifiée.",
                "Historical read-only capture: project revision not verified.");
            if(valid){
                body+="\n"+tr("Piste au moment de la capture ","Track at capture time ")+
                    juce::String(historical->lane+1)+" | "+juce::String(historical->report.pre.rate,0)+" Hz | "+
                    tr("Position (s) : ","Position (s): ")+
                    juce::String(double(historical->firstFrame)/historical->report.pre.rate,3)+"\n";
                if(historical->findings.empty())body+="\n"+tr(u8"Aucune recommandation sur cet extrait.","No recommendation for this excerpt.");
                for(const auto& finding:historical->findings){
                    auto line=describe(finding,historical->report.pre.rate);
                    if(line.isNotEmpty())body+="\n"+line+"\n";
                }
            }else body+="\n"+tr("Capture indisponible.","Capture unavailable.");
        }else if(!valid)body+="\n"+tr(u8"Analyse périmée. Nouvelle capture nécessaire.","Stale analysis. New capture required.");
        else{
            body+="\n"+tr("Piste ","Track ")+juce::String(currentKey.lane+1)+" | "+
                juce::String(currentKey.rate,0)+" Hz\n";
            if(report.items.empty())body+="\n"+tr(u8"Aucune recommandation sur cet extrait.","No recommendation for this excerpt.");
            for(const auto& item:report.items){
                if(!sameMixSnapshot(item.source,report.source))continue;
                int peerLane=-1;
                if(item.other&&report.other&&sameMixSnapshot(*item.other,*report.other))peerLane=item.other->lane;
                auto line=describe(item,item.source.rate,peerLane);if(line.isNotEmpty())body+="\n"+line+"\n";
            }
        }
        if(commitGain){
            approve.setButtonText(tr(u8"Examiner la baisse","Review reduction"));
            undo.setButtonText(tr(u8"Confirmer sur Audio ","Confirm on Audio ")+juce::String(historical->lane+1)
                +"  ("+juce::String(attenuation,2)+" dB)");
            approve.setEnabled(!reviewing&&!finished);undo.setEnabled(reviewing&&!finished);
            body=tr(u8"Fader avant effets de toute la piste Audio ","Pre-FX fader for the entire audio track ")+
                juce::String(historical->lane+1)+" | "+juce::String(attenuation,2)+" dB\n"+
                tr(u8"Arrêtez la lecture et la préécoute. Fermez pour annuler. Pas d’annulation native pour cette action.",
                   "Stop playback and preview. Close to cancel. No native undo for this action.")+
                "\n"+body;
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
        if(historical)state=tr(u8"Consultation uniquement — aucune application.", "Read-only — no application.");
        if(commitGain){
            if(finished)state=applied?tr(u8"Gain appliqué. Refaites une capture pour vérifier.","Gain applied. Capture again to verify."):
                tr(u8"Action refusée. Vérifiez la piste et refaites une capture.","Refused. Check the track and capture again.");
            else state=reviewing?tr(u8"Confirmez la baisse ou fermez cette fenêtre.","Confirm the reduction or close this window."):
                tr(u8"Aucune modification sans confirmation.","No change without confirmation.");
        }
        status.setText(state,juce::dontSendNotification);
    }
    std::optional<CapturedMixAdvice> historical;
    std::function<bool(double)> commitGain;
    double attenuation=0.;
    bool reviewing=false,finished=false,applied=false;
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
