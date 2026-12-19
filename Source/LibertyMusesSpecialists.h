#pragma once
#include "LibertyMusesProjectFacts.h"
#include "LibertyMusesCore.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>

namespace liberty::muses {
inline juce::String specialistAction(Muse m){
    switch(m){
        case Muse::Luma:return juce::String::fromUTF8("Ouvrir la formation MAO");
        case Muse::Aria:return juce::String::fromUTF8("Ouvrir le moteur de composition");
        case Muse::Atlas:return juce::String::fromUTF8("Ouvrir le moteur d’arrangement");
        case Muse::Nexus:return juce::String::fromUTF8("Ouvrir le laboratoire sonore");
        default:return {};
    }
}

// LUMA: deterministic, read-only lessons based on the actual project snapshot.
// Facts are distinguished from suggestions; no model, plugin or internet required.
inline juce::String lumaLesson(const ProjectFacts& p,int topic){
    const auto u=[](const char* t){return juce::String::fromUTF8(t);};
    juce::String result;
    if(topic==1){
        result=u("RYTHME ET PLACEMENT\n\n");
        if(p.clip.available){
            result+=u("Clip actif : ")+juce::String(p.clip.notes)+u(" notes jouables, ")+juce::String(p.clip.offGrid)+u(" hors grille de double-croches.\n");
            result+=u("Densité : ")+juce::String(p.clip.density,2)+u(" notes par noire.\n\n");
            if(p.clip.offGrid>0)result+=u("Exercice : compare le placement original et une quantification partielle. Les écarts ne sont pas forcément des erreurs.");
            else result+=u("Exercice : joue le motif sur le métronome, puis décale légèrement les accents sans changer le tempo.");
        }else result+=u("Sélectionne un clip MIDI pour mesurer son placement. Exercice : programme une mesure à la noire, puis ajoute des contretemps.");
    }else if(topic==2){
        result=u("HARMONIE ET MÉLODIE\n\n");
        if(p.clip.available&&!p.clip.percussion){
            result+=u("Registre MIDI du clip : ")+juce::String(p.clip.lowPitch)+" - "+juce::String(p.clip.highPitch)+u(".\n");
            result+=u("Notes simultanées supplémentaires : ")+juce::String(p.clip.simultaneous)+u(".\n\n");
            result+=u("Exercice : choisis une gamme dans ARIA, construis une mélodie, puis compare ses notes au clip. Le registre ne suffit pas à identifier la tonalité.");
        }else result+=u("Sélectionne un clip mélodique pour analyser son registre. Exercice : joue les degrés 1, 3 et 5 d'une gamme majeure puis mineure.");
    }else{
        result=u("ORGANISATION ET MIXAGE\n\n");
        if(p.available)result+=u("Projet : ")+juce::String(p.audio)+u(" pistes audio, ")+juce::String(p.midi)+u(" pistes MIDI et ")+juce::String(p.instruments)+u(" pistes instrument.\n\n");
        else result+=u("Aucun inventaire de projet disponible.\n\n");
        result+=u("Exercice : nomme les pistes, organise les groupes, règle le volume et écoute les transitions. Mesure ensuite les crêtes avant de choisir un traitement.");
    }
    return result;
}
// NEXUS: four genuinely different local subtractive-style/additive prototypes.
// These are preview patches, not edits to a third-party instrument.
struct NexusPatch {const char* name;const char* description;double hz,attack,release;int shape;};
inline constexpr std::array<NexusPatch,4> nexusPatches{{
    {"Basse ronde","Sinusoïde enrichie, attaque courte, relâchement contrôlé.",55.,.012,.22,0},
    {"Lead analogique","Dents de scie harmoniques, attaque rapide.",220.,.025,.30,1},
    {"Nappe douce","Triangle enrichi, attaque et relâchement progressifs.",130.8128,.55,.72,2},
    {"Pluck","Impulsions harmoniques impaires, décroissance courte.",261.6256,.006,.12,3}
}};
inline std::unique_ptr<juce::AudioBuffer<float>> renderNexusPatch(int index,int brightness,const std::atomic<bool>& cancel) {
    if(index<0||index>=int(nexusPatches.size())||brightness<0||brightness>100||cancel.load())return {};
    constexpr int rate=44100,count=2*rate;constexpr double tau=6.283185307179586;
    const auto& p=nexusPatches[size_t(index)];const int harmonics=1+brightness*15/100;
    std::array<double,16> weights{};double sum=0.;
    for(int h=1;h<=harmonics;++h){
        double w=0.;
        switch(p.shape){
            case 0:w=(h==1?1.:h==2?.20:0.);break;
            case 1:w=(h%2?1.:-1.)/h;break;
            case 2:w=h%2?(h%4==1?1.:-1.)/(h*h):0.;break;
            case 3:w=h%2?1./h:0.;break;
        }
        weights[size_t(h-1)]=w;sum+=std::abs(w);
    }
    auto audio=std::make_unique<juce::AudioBuffer<float>>(2,count);
    for(int n=0;n<count;++n){
        if((n&255)==0&&cancel.load())return {};
        const double t=double(n)/rate,tail=double(count-1-n)/rate;
        double envelope=std::clamp(std::min(t/p.attack,tail/p.release),0.,1.);
        if(p.shape==3)envelope*=std::exp(-4.*t);
        double wave=0.;
        for(int h=1;h<=harmonics;++h)wave+=weights[size_t(h-1)]*std::sin(tau*p.hz*h*t);
        const float sample=float(.55*envelope*wave/sum);
        audio->setSample(0,n,sample);audio->setSample(1,n,sample);
    }
    return audio;
}
}
