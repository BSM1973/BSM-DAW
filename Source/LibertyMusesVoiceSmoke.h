#pragma once
#include "LibertyMusesVoiceEngine.h"
#include "LibertyMusesPanel.h"
#include <cstdio>
namespace liberty::muses {
inline bool runVoiceEngineSmoke(){
    auto fail=[](const char* reason){std::fprintf(stderr,"MUSES VOICE: %s\n",reason);return false;};
    juce::AudioBuffer<float> signal(2,512);signal.clear();
    juce::AudioSourceChannelInfo info(&signal,0,512);
    if(outputEnvelope(info)!=0.f)return fail("silent meter");
    for(int c=0;c<2;++c)for(int i=0;i<512;++i)signal.setSample(c,i,.1f);
    if(std::abs(outputEnvelope(info)-.5f)>1.e-5f)return fail("real PCM envelope");
    std::atomic<bool> cancelled{true};
    if(!synthesizeMuse(Muse::Pulse,100,cancelled).cancelled)return fail("cancel before synthesis");
    for(auto id:identities)if(utf8(voiceProfiles[static_cast<size_t>(id.id)].text).isEmpty())return fail("French profile");
    const juce::StringArray ranked{"A Compact","B Enhanced","Z Premium","Y Premium"};
    if(chooseFrenchVoice(ranked,0)!="Y Premium"||chooseFrenchVoice(ranked,1)!="Z Premium"||
       chooseFrenchVoice(ranked,4,"A Compact")!="A Compact"||chooseFrenchVoice(ranked,0,"absent").isNotEmpty()||
       chooseFrenchVoice({},0).isNotEmpty())return fail("quality-first French voice selection");
    LocalPreferences prefs;prefs.voices[0]=utf8("Amélie");prefs.voices[4]="Nexus test";prefs.whisperExe="/tmp/whisper-cli";prefs.whisperModel="/tmp/model.bin";
    const auto decoded=LocalPreferences::decode(prefs.encode());
    if(decoded.voices!=prefs.voices||decoded.whisperExe!=prefs.whisperExe||decoded.whisperModel!=prefs.whisperModel||LocalPreferences::decode("invalid").voices[0].isNotEmpty())return fail("local preference roundtrip");
    for(int i=0;i<5;++i){
        LocalPreferences custom;custom.voices[size_t(i)]=utf8("Voix française ")+juce::String(i);
        if(LocalPreferences::decode(custom.encode()).voices!=custom.voices)return fail("independent voice preference");
    }
    if(LocalPreferences::decode(juce::String::repeatedString("x",32769)).voices[0].isNotEmpty())return fail("bounded settings");
    std::printf("MUSES SETTINGS: UTF-8 JSON, 5 independent voice preferences, Whisper paths and malformed settings passed\n");
    // Native controls: mock transport for callback wiring only, separate from
    // the real system synthesizer test below. No fictitious production playback.
    int starts=0,stops=0,speed=0;Muse speaker=Muse::Luma;float gain=0.f;VoiceStatus status;
    Panel panel;
    panel.setVoiceCallbacks([&](Muse m,int s){++starts;speaker=m;speed=s;status.speaker=m;status.preparing=true;},
        [&]{++stops;status={};},[&]{return status;},[&](float g){gain=g;});
    panel.setSize(330,690);
    VoiceControls* vc=nullptr;
    for(int i=0;i<panel.getNumChildComponents();++i)
        if(auto* v=dynamic_cast<VoiceControls*>(panel.getChildComponent(i)))vc=v;
    if(!vc||!vc->isVisible()||!panel.getLocalBounds().contains(vc->getBounds())||!vc->speak.isEnabled()||vc->stopButton.isEnabled())return fail("voice control layout");
    for(int i=0;i<panel.getNumChildComponents();++i){
        auto* child=panel.getChildComponent(i);if(child!=vc&&child->isVisible()&&child->getBounds().intersects(vc->getBounds()))return fail("voice control overlap");
    }
    vc->speed.setValue(115,juce::dontSendNotification);vc->speak.onClick();
    if(starts!=1||speaker!=Muse::Luma||speed!=115||!vc->stopButton.isEnabled())return fail("voice start wiring");
    vc->volume.setValue(50,juce::dontSendNotification);vc->volume.onValueChange();
    if(std::abs(gain-.25f)>1.e-6f)return fail("voice gain wiring");
    vc->stopButton.onClick();
    if(status.preparing||status.playing||stops<1)return fail("voice stop wiring");
    panel.setWindowActive(false);
    // Headless CI can lack French voices. Explicitly report missing language
    // instead of pretending that English playback or fixtures qualify speech.
    std::atomic<bool> cancel{false};
    int rendered=0,minCount=1000;juce::StringArray distinct;std::size_t largestPcm=0;const auto begin=std::chrono::steady_clock::now();
    for(auto id:identities){
        auto result=synthesizeMuse(id.id,100,cancel);
        if(result.unavailable){std::printf("MUSES VOICE: French voice unavailable; actual speech qualification skipped (%s)\n",result.error.toRawUTF8());return true;}
        if(!result.pcm||result.sampleRate<8000.||result.voiceCount<1||result.voice.isEmpty()){
            std::fprintf(stderr,"MUSES VOICE: %s\n",result.error.toRawUTF8());return false;
        }
        if(result.pcm->getMagnitude(0,result.pcm->getNumSamples())<=1.e-6f)return fail("silent speech");
        minCount=std::min(minCount,result.voiceCount);distinct.addIfNotAlreadyThere(result.voice);largestPcm=std::max(largestPcm,size_t(result.pcm->getNumSamples())*size_t(result.pcm->getNumChannels())*sizeof(float));++rendered;
        std::printf("MUSES VOICE: %.*s actual French PCM; voice=%s; rate=%.0f; frames=%d\n",int(id.name.size()),id.name.data(),result.voice.toRawUTF8(),result.sampleRate,result.pcm->getNumSamples());
    }
    std::printf("MUSES VOICE: %d rendered utterances; %d French voices available; %d distinct voices used; elapsed_ms=%.3f peak_single_pcm_bytes=%zu; physical playback not tested\n",rendered,minCount,distinct.size(),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count(),largestPcm);
    return rendered==5;
}
}
