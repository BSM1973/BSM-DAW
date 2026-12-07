#pragma once
#include "LibertyMusesSpeechSynth.h"
#include "LibertyMusesProjectFacts.h"
#include <future>
#include <chrono>
namespace liberty::muses {
// Only read-only musical facts are supplied to the language model. Model
// output is text, never an action, shell command, or project mutation.
struct DialogueContext{
    Muse muse=Muse::Luma;double bpm=120.;bool playing=false,kit=false;
    int notes=0;juce::String style;ProjectFacts project;
};
struct DialogueTurn{juce::String question,answer;};
inline juce::String museName(Muse m){const auto& id=identities[std::min(size_t(m),identities.size()-1)];return juce::String::fromUTF8(id.name.data(),int(id.name.size()));}
class DialogueHistory{
public:
    const std::vector<DialogueTurn>& get(Muse m)const noexcept{return history[index(m)];}
    void clear(Muse m){history[index(m)].clear();}
    void add(Muse m,juce::String question,juce::String answer){
        auto& turns=history[index(m)];
        question=question.trim().substring(0,800);answer=answer.trim().substring(0,300);
        if(question.isEmpty()||answer.isEmpty())return;
        if(turns.size()>=8)turns.erase(turns.begin());
        turns.push_back({std::move(question),std::move(answer)});
    }
private:
    static size_t index(Muse m)noexcept{return std::min(size_t(m),size_t(4));}
    std::array<std::vector<DialogueTurn>,5> history;
};
inline juce::var dialogueMessage(const juce::String& role,const juce::String& content){
    auto* object=new juce::DynamicObject();
    object->setProperty("role",role);object->setProperty("content",content);return juce::var(object);
}
inline juce::String dialogueRequest(const DialogueContext& ctx,const std::vector<DialogueTurn>& history,juce::String question){
    const auto& id=identities[std::min(size_t(ctx.muse),identities.size()-1)];
    const auto bpm=std::isfinite(ctx.bpm)&&ctx.bpm>=20.&&ctx.bpm<=400.?juce::String(ctx.bpm,2):juce::String("inconnu");
    auto system=utf8("Tu es un partenaire musical de Liberty DAW. Réponds uniquement en français, en deux phrases courtes, sans balisage, avec des conseils concrets. Tu ne peux ni modifier le projet ni exécuter des actions. Ne prétends jamais avoir effectué une action. Si une information manque, dis-le. Les données suivantes sont en lecture seule. Identité : ")
        +juce::String::fromUTF8(id.name.data(),int(id.name.size()))+"; "+juce::String::fromUTF8(id.role.data(),int(id.role.size()))
        +"; BPM : "+bpm+"; transport : "+juce::String(ctx.playing?"lecture":"arrêt")
        +"; kit Drum Sampler sur la piste sélectionnée : "+juce::String(ctx.kit?"oui":"non")
        +"; notes de la proposition PULSE visible : "+juce::String(std::clamp(ctx.notes,0,512))
        +"; style PULSE : "+ctx.style.substring(0,40);
    const auto& p=ctx.project;
    if(p.available){
        system+=utf8("; signature : ")+juce::String(p.numerator)+"/"+juce::String(p.denominator)
            +utf8("; pistes audio/MIDI/instruments : ")+juce::String(p.audio)+"/"+juce::String(p.midi)+"/"+juce::String(p.instruments)
            +utf8("; piste sélectionnée (type 1 audio, 2 MIDI, 3 instrument) : ")+juce::String(p.selectedKind)+" #"+juce::String(p.selectedNumber);
        if(p.inventoryAvailable){
            system+=utf8("; inventaire borné de clips MIDI natifs enregistrés (pas une analyse audio ni des clips Step Seq) : ");
            system+=p.inventoryLimited?utf8("partiel. "):utf8("dans la limite du périmètre. ");
            size_t count=0;
            for(const auto& t:p.tracks){
                if(count++>=maxMusesProjectTracks)break;
                if(!validProjectTrackFacts(t))continue;
                system+=juce::String(t.instrument?"Instrument #":"MIDI #")+juce::String(t.lane+1)+
                    utf8(" clips=")+juce::String(t.clips)+utf8(" notes=")+juce::String(t.notes)+
                    utf8(" densité par noire de clip=")+juce::String(t.density(),2);
                if(t.melodicNotes)system+=utf8(" registre=")+juce::String(t.lowPitch)+"-"+juce::String(t.highPitch);
                system+=utf8(" percussion=")+juce::String(t.percussionNotes)+
                    utf8(" source=")+juce::String(t.sound==ProjectTrackSound::DrumKit?"Drum Sampler":t.sound==ProjectTrackSound::Plugin?"plugin instrument identifié":"inconnue")+
                    utf8(" verrou=")+juce::String(t.locked?"oui":"non")+(t.limited?utf8(" partiel; "):juce::String("; "));
            }
            system+=utf8("Densité calculée sur la somme des longueurs de clips, pas sur le temps global. Les registres peuvent se recouvrir sans conflit audible. Ne déduis pas le timbre ni la tonalité globale; ne recommande pas un plugin précis sans preuve.");
        }
        const auto& f=p.clip;
        if(f.available){
            system+=utf8("; clip MIDI actif seulement, notes jouables : ")+juce::String(f.notes)
                +utf8("; notes hors grille 1/16 : ")+juce::String(f.offGrid)+utf8("; densité par noire : ")+juce::String(f.density,2)
                +utf8("; notes supplémentaires aux mêmes instants : ")+juce::String(f.simultaneous)
                +utf8("; vélocité moyenne : ")+juce::String(f.meanVelocity,1)+utf8("; durée moyenne en noires : ")+juce::String(f.meanDurationBeats,2);
            if(!f.percussion){
                system+=utf8("; histogramme des classes de hauteur C C# D D# E F F# G G# A A# B : ");
                for(int n:f.pitchClasses)system+=juce::String(n)+" ";
                system+=utf8("; étendue MIDI : ")+juce::String(f.lowPitch)+"-"+juce::String(f.highPitch)+utf8("; fractions des durées cumulées par classe : ");
                for(double weight:f.durationWeights)system+=juce::String(weight,3)+" ";
                system+=utf8("Ces données ne déterminent pas la tonalité ni les accords du morceau entier.");
            }else system+=utf8("; percussion : aucune analyse harmonique.");
        }else system+=utf8("; aucun clip MIDI actif analysable.");
    }
    juce::Array<juce::var> messages;messages.add(dialogueMessage("system",system));
    const auto first=history.size()>8?history.size()-8:0;
    for(size_t i=first;i<history.size();++i){
        messages.add(dialogueMessage("user",history[i].question.substring(0,800)));
        messages.add(dialogueMessage("assistant",history[i].answer.substring(0,300)));
    }
    messages.add(dialogueMessage("user",question.trim().substring(0,800)));
    auto* body=new juce::DynamicObject();
    body->setProperty("messages",juce::var(messages));body->setProperty("stream",false);
    body->setProperty("max_tokens",100);body->setProperty("temperature",0.5);
    return juce::JSON::toString(juce::var(body),true);
}
struct DialogueResult{juce::String answer,error;bool cancelled=false;};
inline DialogueResult parseDialogueResponse(const juce::String& json){
    DialogueResult result;
    juce::var root;
    if(json.isEmpty()||json.getNumBytesAsUTF8()>65536||juce::JSON::parse(json,root).failed()){
        result.error=utf8("Réponse locale JSON invalide.");return result;
    }
    const auto choices=root.getProperty("choices",juce::var());
    const auto* array=choices.getArray();
    if(!array||array->isEmpty()){result.error=utf8("Le modèle local n’a pas répondu.");return result;}
    const auto message=array->getReference(0).getProperty("message",juce::var());
    const auto content=message.getProperty("content",juce::var());
    if(!content.isString()){result.error=utf8("Réponse textuelle absente.");return result;}
    auto answer=content.toString().trim();
    if(answer.length()>300){
        const auto first=answer.substring(0,297);const auto space=first.lastIndexOfChar(' ');
        answer=(space>220?first.substring(0,space):first)+utf8("…");
    }
    if(answer.isEmpty()){result.error=utf8("Réponse vide du modèle local.");return result;}
    result.answer=answer;return result;
}
inline DialogueResult askLocalModel(const juce::String& body,const std::atomic<bool>& cancel){
    DialogueResult result;
    if(cancel.load()){result.cancelled=true;return result;}
    if(body.isEmpty()||body.getNumBytesAsUTF8()>65536){result.error=utf8("Requête trop longue.");return result;}
#if JUCE_MAC
    const juce::File curl("/usr/bin/curl");
#elif JUCE_WINDOWS
    const juce::File curl=juce::File(juce::SystemStats::getEnvironmentVariable("SystemRoot","C:\\Windows")).getChildFile("System32/curl.exe");
#else
    const juce::File curl("/usr/bin/curl");
#endif
    if(!curl.existsAsFile()){result.error=utf8("curl système indisponible.");return result;}
    const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Liberty-Muses-Dialogue-"+juce::Uuid().toString());
    struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
    if(dir.createDirectory().failed()){result.error=utf8("Dossier temporaire indisponible.");return result;}
    const auto request=dir.getChildFile("request.json"),response=dir.getChildFile("response.json");
    if(!request.replaceWithText(body)){result.error=utf8("Requête locale indisponible.");return result;}
    // No remote URL, proxy, redirects, shell, curl config file or tool calling.
    juce::ChildProcess child;
    if(!child.start(juce::StringArray{curl.getFullPathName(),"-q","--noproxy","*","--proto","=http","--connect-timeout","3","--max-time","45","--max-filesize","65536","--fail","--silent","--output",response.getFullPathName(),"--header","Content-Type: application/json","--data-binary","@"+request.getFullPathName(),"http://127.0.0.1:8080/v1/chat/completions"},0)){
        result.error=utf8("Impossible de joindre le moteur local.");return result;
    }
    if(!waitSpeechProcess(child,cancel,47000)||cancel.load()){
        result.cancelled=cancel.load();if(!result.cancelled)result.error=utf8("Le moteur local ne répond pas à temps.");return result;
    }
    if(child.getExitCode()!=0||!response.existsAsFile()||response.getSize()>65536){
        result.error=utf8("Démarrez llama-server sur 127.0.0.1:8080 avec un modèle conversationnel.");return result;
    }
    return parseDialogueResponse(response.loadFileAsString());
}
}
