#pragma once
#include "LibertyMusesAudioAwareness.h"
#include "AudioEngine.h"
#include <chrono>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <future>
#include <memory>
#include <functional>
namespace liberty::muses {
struct NativeAudioSource{
    int lane=-1;
    double rate=0.;
    std::shared_ptr<const juce::AudioBuffer<float>> pcm;
    std::vector<AudioEngine::AudioClipMetadata> clips{};
    double timelineStart=0.;bool timelineLimited=false;
};
using AudioSources=std::vector<NativeAudioSource>;
using AudioSourceProvider=std::function<AudioSources()>;
struct NativeAudioResult{int lane=-1;AudioAwarenessFacts facts;double elapsedMs=0.;size_t renderBytes=0;};
inline NativeAudioResult analyzeNativeAudioSource(const NativeAudioSource& s,size_t fftSize){
    NativeAudioResult out;out.lane=s.lane;
    if(s.lane<0||!s.pcm||!std::isfinite(s.rate)||s.rate<44100.||s.rate>192000.||
       s.pcm->getNumChannels()<1||s.pcm->getNumChannels()>2)return out;
    const auto frames=std::min(size_t(s.pcm->getNumSamples()),size_t(s.rate*10.));
    out.facts=analyzeAudioAwareness(s.pcm->getArrayOfReadPointers(),size_t(s.pcm->getNumChannels()),frames,s.rate,fftSize);
    return out;
}
inline std::vector<NativeAudioResult> analyzeNativeAudioSources(const AudioSources& sources,size_t fftSize,const std::atomic<bool>& cancel,bool timeline=false){
    std::vector<NativeAudioResult> out;
    if(sources.size()>8)return out;
    std::unique_ptr<AudioEngine> detached;
    if(timeline&&!cancel.load())detached=std::make_unique<AudioEngine>();
    for(const auto& source:sources){
        if(cancel.load())return {};
        const auto start=std::chrono::steady_clock::now();
        NativeAudioResult result;result.lane=source.lane;
        if(!timeline)result=analyzeNativeAudioSource(source,fftSize);
        else if(detached&&!source.timelineLimited){
            constexpr double rate=48000.;
            auto pcm=detached->renderMusesTimelineWindow(source.clips,source.timelineStart,10.,rate,cancel);
            if(pcm){
                result=analyzeNativeAudioSource({source.lane,rate,pcm},fftSize);
                result.renderBytes=size_t(pcm->getNumSamples())*size_t(pcm->getNumChannels())*sizeof(float);
            }
        }
        result.elapsedMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        out.push_back(std::move(result));
    }
    return cancel.load()?std::vector<NativeAudioResult>{}:out;
}
class AudioAwarenessPanel final:public juce::Component,private juce::Timer{
public:
    explicit AudioAwarenessPanel(AudioSourceProvider source):provider(std::move(source)){
        setOpaque(true);
        for(auto* c:std::array<juce::Component*,9>{{&trackA,&trackB,&resolution,&run,&cancelButton,&status,&metrics,&advice,&timelineMode}})addAndMakeVisible(*c);
        trackA.setComponentID("muses-audio-a");trackB.setComponentID("muses-audio-b");resolution.setComponentID("muses-audio-fft");
        run.setComponentID("muses-audio-analyze");cancelButton.setComponentID("muses-audio-cancel");
        for(int n:{1024,2048,4096,8192})resolution.addItem(juce::String(n)+" FFT",n);
        resolution.setSelectedId(4096,juce::dontSendNotification);
        run.setButtonText("Analyser");cancelButton.setButtonText("Annuler");
        timelineMode.setButtonText("Clips timeline (avant inserts)");timelineMode.setComponentID("muses-audio-timeline");
        timelineMode.onClick=[this]{results.clear();showResults();};
        run.onClick=[this]{begin();};cancelButton.onClick=[this]{if(flag)flag->store(true);status.setText(juce::String::fromUTF8("Annulation demandée"),juce::dontSendNotification);};
        trackA.onChange=trackB.onChange=[this]{showResults();};
        resolution.onChange=[this]{results.clear();showResults();};
        metrics.setFont(juce::Font(13.f));advice.setMultiLine(true);advice.setReadOnly(true);advice.setScrollbarsShown(true);
        setSize(660,500);showResults();startTimerHz(15);
    }
    ~AudioAwarenessPanel()override{stopTimer();if(flag)flag->store(true);if(worker.valid())worker.wait();}
    void resized()override{
        auto row=juce::Rectangle<int>(12,48,getWidth()-24,28);
        trackA.setBounds(row.removeFromLeft(150));row.removeFromLeft(6);
        trackB.setBounds(row.removeFromLeft(150));row.removeFromLeft(6);
        resolution.setBounds(row.removeFromLeft(104));row.removeFromLeft(6);
        run.setBounds(row.removeFromLeft(100));row.removeFromLeft(6);cancelButton.setBounds(row);
        timelineMode.setBounds(12,80,224,25);status.setBounds(242,80,getWidth()-254,25);
        metrics.setBounds(12,300,getWidth()-24,28);advice.setBounds(12,340,getWidth()-24,148);
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xff769aff));g.setFont(18.f);
        g.drawText("NEXUS - MIX ANALYSIS v0.2.7",12,8,getWidth()-24,28,juce::Justification::centredLeft);
        const auto* a=find(trackA.getSelectedId()),*b=find(trackB.getSelectedId());
        const float width=float(getWidth()-24)/8.f;
        constexpr const char* labels[]={"0-60","60-120","120-250","250-500","500-2k","2-6k","6-12k","12k+"};
        for(size_t k=0;k<8;++k){
            const float x=12.f+float(k)*width;
            g.setColour(juce::Colour(0xff263544));g.fillRect(x+3,120.f,width-6,145.f);
            if(a&&validAudioAwareness(a->facts)){const float h=145.f*float(a->facts.bands[k]);g.setColour(juce::Colour(0xff72d7a3));g.fillRect(x+5,265.f-h,width*.42f,h);}
            if(b&&validAudioAwareness(b->facts)){const float h=145.f*float(b->facts.bands[k]);g.setColour(juce::Colour(0xffbf88ed));g.fillRect(x+width*.5f,265.f-h,width*.42f,h);}
            g.setColour(juce::Colour(0xffb7cad6));g.setFont(11.f);g.drawText(labels[k],int(x),270,int(width),20,juce::Justification::centred);
        }
    }
    bool busy()const{return worker.valid();}
    size_t resultCount()const{return results.size();}
    void pollAnalysis(){timerCallback();}
private:
    const NativeAudioResult* find(int id)const{
        for(const auto& r:results)if(r.lane+1==id)return &r;
        return nullptr;
    }
    void begin(){
        if(worker.valid()||!provider)return;
        auto sources=provider();results.clear();
        if(sources.empty()||sources.size()>8){status.setText(juce::String::fromUTF8("Aucune source audio compatible."),juce::dontSendNotification);showResults();return;}
        flag=std::make_shared<std::atomic<bool>>(false);
        const auto f=flag;const size_t fft=size_t(resolution.getSelectedId());const bool timeline=timelineMode.getToggleState();
        try{worker=std::async(std::launch::async,[sources=std::move(sources),f,fft,timeline]{return analyzeNativeAudioSources(sources,fft,*f,timeline);});}
        catch(...){status.setText(juce::String::fromUTF8("Analyse indisponible."),juce::dontSendNotification);showResults();return;}
        status.setText(juce::String::fromUTF8("Analyse hors temps réel en cours"),juce::dontSendNotification);showResults();
    }
    void timerCallback()override{
        if(!worker.valid()||worker.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        try{results=worker.get();}catch(...){results.clear();}
        const int oldA=trackA.getSelectedId(),oldB=trackB.getSelectedId();
        trackA.clear(juce::dontSendNotification);trackB.clear(juce::dontSendNotification);
        for(const auto& r:results){if(r.lane<0||!validAudioAwareness(r.facts))continue;
            trackA.addItem("Audio "+juce::String(r.lane+1),r.lane+1);trackB.addItem("Audio "+juce::String(r.lane+1),r.lane+1);}
        if(trackA.getNumItems()>0){
            trackA.setSelectedId(trackA.indexOfItemId(oldA)>=0?oldA:trackA.getItemId(0),juce::dontSendNotification);
            trackB.setSelectedId(trackB.indexOfItemId(oldB)>=0?oldB:trackB.getItemId(std::min(1,trackB.getNumItems()-1)),juce::dontSendNotification);
        }
        status.setText(flag&&flag->load()?juce::String::fromUTF8("Analyse annulée."):(timelineMode.getToggleState()?juce::String::fromUTF8("Timeline : 10 s / avant inserts"):juce::String::fromUTF8("Source : 10 s max. / avant effets")),juce::dontSendNotification);
        showResults();
    }
    void showResults(){
        run.setEnabled(bool(provider)&&!busy());cancelButton.setEnabled(busy());resolution.setEnabled(!busy());timelineMode.setEnabled(!busy());
        const auto* a=find(trackA.getSelectedId()),*b=find(trackB.getSelectedId());
        metrics.setText(a&&validAudioAwareness(a->facts)?juce::String("A RMS ")+juce::String(a->facts.rmsDb,1)+" dBFS | Peak "+juce::String(a->facts.peakDb,1)+" dBFS | Crest "+juce::String(a->facts.crestDb,1)+" dB | "+juce::String(int(a->facts.transients))+" attaques":juce::String(),juce::dontSendNotification);
        auto message=timelineMode.getToggleState()?juce::String::fromUTF8("Timeline depuis le curseur, rendu natif des clips sans cache spectral ni inserts."):
            juce::String::fromUTF8("Spectres moyens des sources A (vert) et B (violet).");
        message+=juce::String::fromUTF8("\nPas de mesure de masquage simultané.");
        if(a&&validAudioAwareness(a->facts)){
            message+="\nCalcul A : "+juce::String(a->elapsedMs,1)+" ms | PCM "+juce::String(double(a->renderBytes)/1048576.,2)+" MiB.";
            const auto* comparison=b&&b!=a?&b->facts:nullptr;
            const auto review=suggestAudioMixReview(a->facts,comparison);
            if(a->facts.diagnosticsAvailable&&!a->facts.silent){
                const auto& f=a->facts;
                message+=juce::String::fromUTF8("\nMarge avant 0 dBFS (crête échantillon) : ")+juce::String(-f.peakDb,1)+" dB";
                message+=juce::String::fromUTF8(" | échantillons ≥ 0 dBFS : ")+juce::String(f.sampleClipFraction*100.,3)+" %.";
                if(f.windowRangeAvailable)message+=juce::String::fromUTF8("\nÉcart RMS P90-P10 des fenêtres actives de 10 ms : ")+juce::String(f.windowRangeDb,1)+" dB.";
                if(f.stereo){
                    message+=juce::String::fromUTF8("\nRMS G/D : ")+juce::String(f.channelRmsDb[0],1)+" / "+juce::String(f.channelRmsDb[1],1)+" dBFS.";
                    if(f.correlationAvailable)message+=juce::String::fromUTF8(" Corrélation : ")+juce::String(f.correlation,2)+".";
                    else message+=juce::String::fromUTF8(" Corrélation non mesurable sur cet extrait.");
                    if(f.balanceAvailable)message+=juce::String::fromUTF8(" Balance G-D : ")+juce::String(f.balanceDb,1)+" dB.";
                }
                if(review.checkStereo)message+=juce::String::fromUTF8("\nNEXUS : corrélation négative ; contrôler à l’écoute mono.");
                if(review.checkBalance)message+=juce::String::fromUTF8("\nNEXUS : écart G/D important ; vérifier s’il est intentionnel.");
                if(review.oneSidedChannel)message+=juce::String::fromUTF8("\nNEXUS : un seul canal stéréo est actif dans cet extrait.");
                if(review.checkDC)message+=juce::String::fromUTF8("\nNEXUS : composante continue mesurable ; vérifier la source.");
                message+=juce::String::fromUTF8("\nMesures d’extrait : ni LUFS, ni true peak, ni diagnostic de masquage.");
            }
            if(review.checkHeadroom)message+=juce::String::fromUTF8("\nNEXUS : vérifier la marge de niveau.");
            if(review.checkDynamics)message+=juce::String::fromUTF8("\nNEXUS : écouter la dynamique avant compression.");
            if(comparison){const auto overlap=compareAudioAwareness(a->facts,*comparison);
                if(overlap.available)message+="\nRecouvrement spectral : "+juce::String(overlap.similarity*100.,1)+" %.";
                else message+=juce::String::fromUTF8("\nComparaison indisponible (silence ou fréquences différentes).");
            }
            if(review.checkEQ)message+=juce::String::fromUTF8("\nNEXUS : vérifier l’égalisation de la bande ")+juce::String(audioBandEdges[size_t(review.reviewBand)],0)+"-"+juce::String(std::min(a->facts.rate/2.,audioBandEdges[size_t(review.reviewBand+1)]),0)+" Hz.";
        }
        advice.setText(message,false);repaint();
    }
    AudioSourceProvider provider;std::vector<NativeAudioResult> results;std::shared_ptr<std::atomic<bool>> flag;
    std::future<std::vector<NativeAudioResult>> worker;
    juce::ComboBox trackA,trackB,resolution;juce::TextButton run,cancelButton;juce::ToggleButton timelineMode;juce::Label status,metrics;juce::TextEditor advice;
};
}
