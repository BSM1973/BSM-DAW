#pragma once
#include "LibertyMusesVoiceEngine.h"
#include "LibertyMusesPanel.h"
#include "LibertyFrenchLabels.h"
#include "PolyphonicStepGridFrench.h"
#include <cstdio>
namespace liberty::muses {
inline bool runVoiceEngineSmoke(){
    auto fail=[](const char* reason){std::fprintf(stderr,"MUSES VOICE: %s\n",reason);return false;};
    // Real JUCE strings and widgets, not a byte-pattern-only test.
    const auto cp=[](int point){return juce::String::charToString(point);};
    const auto correct=utf8("É È Ê é è ê à â ç î ï ô ù û ü œ Œ — … ★");
    const auto repair=[](const juce::String& text){return LibertyFrenchLabels::repairLegacyText(text);};
    if(correct[0]!=0x00C9||repair(correct)!=correct||juce::String::fromUTF8(correct.toRawUTF8())!=correct||
       !LibertyPolyGridFrench::correctUnicode()||LibertyFrenchLabels::mixerDetails()!=utf8("DÉTAILS"))return fail("French code point and preservation");
    const auto legacy=cp(0x00C3)+cp(0x0089)+" "+cp(0x00C3)+cp(0x2030)+" "+cp(0x00C3)+cp(0x00A9)+" "+cp(0x00C5)+cp(0x201C)+" "+cp(0x00E2)+cp(0x20AC)+cp(0x2122);
    const auto repaired=utf8("É É é œ ’");
    if(repair(legacy)!=repaired||repair(repair(legacy))!=repaired)return fail("French legacy byte repair");
    juce::TextButton caption;caption.setButtonText(correct);
    juce::Label label;label.setText(correct,juce::dontSendNotification);
    juce::ComboBox combo;combo.addItem(correct,1);combo.setSelectedId(1,juce::dontSendNotification);
    if(caption.getButtonText()!=correct||label.getText()!=correct||combo.getText()!=correct)return fail("French native widget text");
    std::printf("MUSES UTF-8: native widget strings, accents, punctuation and legacy repairs passed\\n");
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
    LocalPreferences neural;neural.neuralEnabled=true;neural.piperExe=utf8("/local/Voix françaises/piper");
    for(size_t i=0;i<5;++i)neural.neuralModels[i]=utf8("/local/Modèles/voix ")+juce::String(int(i))+".onnx";
    const auto roundtrip=LocalPreferences::decode(neural.encode());
    if(!roundtrip.neuralEnabled||roundtrip.piperExe!=neural.piperExe||roundtrip.neuralModels!=neural.neuralModels||
       LocalPreferences::decode(prefs.encode()).neuralEnabled)return fail("neural preference migration/roundtrip");
    if(!frenchNeuralMetadata(R"json({"language":{"code":"fr_FR"},"espeak":{"voice":"fr-fr"}})json")||
       !frenchNeuralMetadata(R"json({"espeak":{"voice":"fr"}})json")||
       frenchNeuralMetadata(R"json({"language":{"code":"en_US"},"espeak":{"voice":"fr"}})json")||
       frenchNeuralMetadata(R"json({"espeak":{"voice":"en-us"}})json")||frenchNeuralMetadata("invalid"))return fail("French model metadata");
    const auto temp=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Liberty-Muses-QA-"+juce::Uuid().toString());
    struct NeuralFixtureCleanup{juce::File path;~NeuralFixtureCleanup(){path.deleteRecursively();}} fixture{temp};
    if(temp.createDirectory().failed())return fail("neural fixture directory");
    const auto model=temp.getChildFile(utf8("Modèle français.onnx"));
    const juce::File config(model.getFullPathName()+".json");
    if(!model.replaceWithText("metadata validation fixture; not a neural model")||isNeuralModelReady(model.getFullPathName())||
       !config.replaceWithText(R"json({"language":{"code":"fr_FR"},"espeak":{"voice":"fr-fr"}})json")||
       !isNeuralModelReady(model.getFullPathName()))return fail("neural model companion validation");
    neural.neuralModels[2]=model.getFullPathName();
    const auto input=temp.getChildFile(utf8("Texte français.txt")),wav=temp.getChildFile("speech.wav");
    const auto args=neuralVoiceArguments(neural,2,100,input,wav);
    if(args.size()!=9||args[0]!=neural.piperExe||args[2]!=model.getFullPathName()||args[4]!=wav.getFullPathName()||
       args[6]!=input.getFullPathName()||std::abs(args[8].getDoubleValue()-1.)>1.e-4||
       neuralVoiceArguments(neural,5,100,input,wav).size()!=0)return fail("neural arguments and Unicode paths");
    if(!input.replaceWithText(correct,false,false)||input.loadFileAsString()!=correct)return fail("neural UTF-8 input file");
    neural.piperExe=temp.getChildFile("missing-piper").getFullPathName();
    std::atomic<bool> noCancel{false};
    const auto unavailable=synthesizeMuse(Muse::Aria,100,noCancel,correct,{},neural);
    if(!unavailable.unavailable||unavailable.pcm||unavailable.neural)return fail("neural missing executable must not fall back");
    if(!synthesizeMuse(Muse::Aria,100,cancelled,correct,{},neural).cancelled)return fail("neural cancellation");
    // Actual inference is opt-in. The CI report cannot confuse fixtures or
    // system voices with a neural render. Set both variables on a runner.
    const auto qaExe=juce::SystemStats::getEnvironmentVariable("LIBERTY_MUSES_PIPER_EXE",{});
    const auto qaModel=juce::SystemStats::getEnvironmentVariable("LIBERTY_MUSES_PIPER_MODEL",{});
    if(qaExe.isNotEmpty()||qaModel.isNotEmpty()){
        LocalPreferences real;real.neuralEnabled=true;real.piperExe=qaExe;real.neuralModels.fill(qaModel);
        if(!neuralExecutableReady(qaExe)||!isNeuralModelReady(qaModel))return fail("configured neural qualification assets unavailable");
        for(auto id:identities){
            const auto render=synthesizeMuse(id.id,100,noCancel,{}, {},real);
            if(!render.neural||!render.pcm||render.sampleRate<8000.||render.pcm->getMagnitude(0,render.pcm->getNumSamples())<=1.e-6f){
                std::fprintf(stderr,"MUSES PIPER: %s\\n",render.error.toRawUTF8());return fail("actual neural PCM");
            }
        }
        std::printf("MUSES PIPER: five actual neural utterances rendered using configured test model; listening quality not tested\\n");
    }else std::printf("MUSES PIPER: actual neural inference NOT RUN (external executable/model not configured)\\n");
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
