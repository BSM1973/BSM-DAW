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
    std::printf("MUSES UTF-8: native widget strings, accents, punctuation and legacy repairs passed\n");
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
    LocalPreferences neural;neural.useBundledVoice=false;neural.neuralEnabled=true;neural.piperExe=utf8("/local/Voix françaises/piper");
    for(size_t i=0;i<5;++i){neural.neuralModels[i]=utf8("/local/Modèles/voix ")+juce::String(int(i))+".onnx";neural.neuralSpeakers[i]=int(i)*25;}
    const auto roundtrip=LocalPreferences::decode(neural.encode());
    if(roundtrip.useBundledVoice||!roundtrip.neuralEnabled||roundtrip.piperExe!=neural.piperExe||roundtrip.neuralModels!=neural.neuralModels||roundtrip.neuralSpeakers!=neural.neuralSpeakers||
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
    neural.neuralSpeakers[2]=0;
    const auto args=neuralVoiceArguments(neural,2,100,input,wav);
    if(args.size()!=13||args[0]!=neural.piperExe||args[2]!=model.getFullPathName()||args[4]!=wav.getFullPathName()||
       args[6]!=input.getFullPathName()||std::abs(args[8].getDoubleValue()-1.)>1.e-4||args[9]!="--speaker"||args[10]!="0"||args[11]!="--sentence-silence"||args[12]!="0.18"||
       neuralVoiceArguments(neural,5,100,input,wav).size()!=0)return fail("neural arguments and Unicode paths");
    auto tuned=neural;tuned.neuralModels[2]=temp.getChildFile("fr_FR-gilles-low.onnx").getFullPathName();
    const auto tunedArgs=neuralVoiceArguments(tuned,2,100,input,wav);
    if(tunedArgs.size()!=17||std::abs(tunedArgs[8].getDoubleValue()-.95)>1.e-4||tunedArgs[13]!="--noise-scale"||tunedArgs[14]!="0.4"||tunedArgs[15]!="--noise-w-scale"||tunedArgs[16]!="0.4")return fail("Gilles screened articulation settings");
    const auto slowArgs=neuralVoiceArguments(tuned,2,70,input,wav),fastArgs=neuralVoiceArguments(tuned,2,130,input,wav);
    if(slowArgs.size()!=17||fastArgs.size()!=17||std::abs(slowArgs[8].getDoubleValue()-.95*100./70.)>1.e-4||std::abs(fastArgs[8].getDoubleValue()-.95*100./130.)>1.e-4)return fail("Gilles articulation speed scaling");
    tuned.neuralModels[2]=temp.getChildFile("fr_FR-tom-medium.onnx").getFullPathName();
    const auto tomArgs=neuralVoiceArguments(tuned,2,100,input,wav);
    if(tomArgs.size()!=17||std::abs(tomArgs[8].getDoubleValue()-.95)>1.e-4||tomArgs[14]!="0.0"||tomArgs[16]!="0.0")return fail("TOM repeatable articulation profile");
    tuned.neuralModels[2]=temp.getChildFile("fr_FR-tiny-voca.onnx").getFullPathName();tuned.neuralSpeakers[2]=1;
    const auto tinyArgs=neuralVoiceArguments(tuned,2,100,input,wav);
    if(tinyArgs.size()!=13||tinyArgs[10]!="1"||std::abs(tinyArgs[8].getDoubleValue()-1.)>1.e-4)return fail("Tiny-Voca French speaker mapping");
    if(!input.replaceWithText(correct,false,false)||input.loadFileAsString()!=correct)return fail("neural UTF-8 input file");
    neural.piperExe=temp.getChildFile("missing-piper").getFullPathName();
    std::atomic<bool> noCancel{false};
    const auto unavailable=synthesizeMuse(Muse::Aria,100,noCancel,correct,{},neural);
    if(!unavailable.unavailable||unavailable.pcm||unavailable.neural)return fail("neural missing executable must not fall back");
    if(!synthesizeMuse(Muse::Aria,100,cancelled,correct,{},neural).cancelled)return fail("neural cancellation");
    if(!isNeuralVoiceReady(model.getFullPathName(),0)||isNeuralVoiceReady(model.getFullPathName(),1)||
       isNeuralVoiceReady(model.getFullPathName(),-1)||neuralSpeakerCount(R"json({"espeak":{"voice":"fr"},"num_speakers":"125"})json")!=0)
        return fail("speaker range");
    const auto packModel=temp.getChildFile("fr_FR-mls-medium.onnx");
    const juce::File packConfig(packModel.getFullPathName()+".json");
    const auto manifest=temp.getChildFile("manifest.json");
    if(!packModel.replaceWithText("metadata fixture only")||
       !packConfig.replaceWithText(R"json({"espeak":{"voice":"fr"},"num_speakers":125})json")||
       !manifest.replaceWithText(R"json({"schema":1,"pack":"liberty-muses-fr-mls-medium-v1","speakers":[0,25,50,75,100]})json"))
        return fail("pack fixtures");
    LocalPreferences imported=prefs;
    if(!importNeuralPack(manifest,imported)||distinctNeuralVoices(imported)!=5||imported.neuralEnabled!=prefs.neuralEnabled||
       imported.piperExe!=prefs.piperExe||imported.voices!=prefs.voices||imported.neuralSpeakers[4]!=100)return fail("five speaker import");
    const auto before=imported.encode();
    if(!manifest.replaceWithText(R"json({"schema":1,"pack":"liberty-muses-fr-mls-medium-v1","speakers":[0,0,50,75,100]})json")||
       importNeuralPack(manifest,imported)||imported.encode()!=before)return fail("duplicate pack rejection without mutation");
    if(!manifest.replaceWithText(R"json({"schema":1,"pack":"liberty-muses-fr-mls-medium-v1","speakers":[0,25,50,75,125]})json")||
       importNeuralPack(manifest,imported)||imported.encode()!=before)return fail("speaker outside model");
    const auto siwis=temp.getChildFile("fr_FR-siwis-medium.onnx");
    const auto upmc=temp.getChildFile("fr_FR-upmc-medium.onnx");
    if(!siwis.replaceWithText("metadata fixture only")||!upmc.replaceWithText("metadata fixture only")||
       !juce::File(siwis.getFullPathName()+".json").replaceWithText(R"json({"espeak":{"voice":"fr"},"num_speakers":1})json")||
       !juce::File(upmc.getFullPathName()+".json").replaceWithText(R"json({"espeak":{"voice":"fr"},"num_speakers":2})json"))
        return fail("multimodel pack fixtures");
    const juce::String v2=R"json({"schema":2,"pack":"liberty-muses-fr-multimodel-v2","voices":[{"identity":"LUMA","model":"fr_FR-siwis-medium.onnx","speaker":0},{"identity":"PULSE","model":"fr_FR-upmc-medium.onnx","speaker":0},{"identity":"ARIA","model":"fr_FR-upmc-medium.onnx","speaker":1},{"identity":"ATLAS","model":"fr_FR-mls-medium.onnx","speaker":25},{"identity":"NEXUS","model":"fr_FR-mls-medium.onnx","speaker":50}]})json";
    if(!manifest.replaceWithText(v2)||!importNeuralPack(manifest,imported)||distinctNeuralVoices(imported)!=5||
       imported.neuralModels[0]!=siwis.getFullPathName()||imported.neuralModels[2]!=upmc.getFullPathName()||imported.neuralSpeakers[2]!=1)
        return fail("multimodel pack import");
    const auto beforeV2=imported.encode();
    if(!manifest.replaceWithText(v2.replace("fr_FR-siwis-medium.onnx","../fr_FR-siwis-medium.onnx"))||
       importNeuralPack(manifest,imported)||imported.encode()!=beforeV2)return fail("multimodel traversal rejection");
    if(!manifest.replaceWithText(v2.replace(R"json("speaker":50)json",R"json("speaker":25)json"))||
       importNeuralPack(manifest,imported)||imported.encode()!=beforeV2)return fail("multimodel duplicate rejection");
    if(!manifest.replaceWithText(v2.replace(R"json("identity":"LUMA")json",R"json("identity":"ARIA")json"))||
       importNeuralPack(manifest,imported)||imported.encode()!=beforeV2)return fail("multimodel identity order rejection");
    // Migration preserves the user's custom paths while defaulting to the
    // installation-relative built-in voice pack. Missing bundles never fall back.
    if(!LocalPreferences::decode(R"json({"neuralEnabled":false})json").useBundledVoice||
       !LocalPreferences::decode(LocalPreferences{}.encode()).useBundledVoice)return fail("built-in default and legacy migration");
    auto missing=effectiveVoicePreferences(prefs,temp.getChildFile("no-bundle"));
    if(!missing.neuralEnabled||missing.piperExe.isNotEmpty()||!missing.useBundledVoice||
       !synthesizeMuse(Muse::Luma,100,noCancel,correct,{},missing).unavailable)return fail("missing integrated bundle must not fall back");
    LocalPreferences manual=neural;manual.useBundledVoice=false;
    if(effectiveVoicePreferences(manual,temp).encode()!=manual.encode())return fail("explicit custom mode");
    const auto require=juce::SystemStats::getEnvironmentVariable("LIBERTY_MUSES_REQUIRE_BUNDLE",{})=="1";
    const auto qaAudio=juce::SystemStats::getEnvironmentVariable("LIBERTY_MUSES_PIPER_AUDIO",{});
    const auto real=effectiveVoicePreferences(LocalPreferences{});
    const bool ready=neuralExecutableReady(real.piperExe)&&distinctNeuralVoices(real)==5;
    if(require&&!ready)return fail("integrated five-voice package unavailable");
    if(qaAudio.isNotEmpty()&&!ready)return fail("integrated listening package unavailable");
    if(ready){
        if(!real.useBundledVoice||!real.neuralEnabled||real.piperExe!=bundledVoiceExecutable(bundledVoiceRoot()).getFullPathName())
            return fail("installation-relative runtime");
        const auto output=qaAudio.isNotEmpty()?juce::File(qaAudio):temp.getChildFile("listening");
        if(output.createDirectory().failed())return fail("QA audio directory");
        const auto passage=utf8("À quatre temps, j’écoute la mélodie. Réglez la vélocité, les trois accords et le décalage. Le projet est prêt.");
        const auto passage2=utf8("Bonjour, enregistrez une piste audio. Écoutez le rythme et réglez la latence du moteur sonore.");
        if(!output.getChildFile("reference.txt").replaceWithText(passage,false,false)||!output.getChildFile("reference-mao.txt").replaceWithText(passage2,false,false))return fail("listening reference");
        std::vector<std::vector<float>> previous;
        juce::StringArray speakers;
        for(int p=0;p<(qaAudio.isNotEmpty()?2:1);++p)for(auto id:identities){
            const auto render=synthesizeMuse(id.id,100,noCancel,p==0?passage:passage2,{},real);
            if(!render.neural||!render.pcm||(render.sampleRate!=16000.&&render.sampleRate!=22050.&&render.sampleRate!=24000.&&render.sampleRate!=44100.)||render.voiceCount!=5||render.pcm->getNumSamples()<render.sampleRate||
               render.pcm->getMagnitude(0,render.pcm->getNumSamples())<=1.e-6f||render.pcm->getMagnitude(0,render.pcm->getNumSamples())>.76f){
                std::fprintf(stderr,"MUSES PIPER: %s\n",render.error.toRawUTF8());return fail("actual neural PCM");
            }
            const auto frames=render.pcm->getNumSamples();
            const auto* samples=render.pcm->getReadPointer(0);
            std::vector<float> wave(samples,samples+frames);
            if(std::find(previous.begin(),previous.end(),wave)!=previous.end())return fail("identical speaker PCM");
            previous.push_back(std::move(wave));if(p==0)speakers.addIfNotAlreadyThere(render.voice);
            const auto name=juce::String::fromUTF8(id.name.data(),int(id.name.size()));
            const auto file=output.getChildFile(name+(p==0?".wav":"-MAO.wav"));
            if(file.existsAsFile()&&!file.deleteFile())return fail("replace QA WAV");
            auto stream=file.createOutputStream();
            if(!stream)return fail("QA WAV stream");
            juce::WavAudioFormat format;
            std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(stream.get(),render.sampleRate,2,16,{},0));
            if(!writer)return fail("QA WAV writer");stream.release();
            if(!writer->writeFromAudioSampleBuffer(*render.pcm,0,frames))return fail("QA WAV export");
            const int speakerId=real.neuralSpeakers[static_cast<size_t>(id.id)];
            std::printf("MUSES PIPER: %s speaker=%d rate=%.0f frames=%d peak=%.4f rms=%.4f\n",name.toRawUTF8(),speakerId,render.sampleRate,frames,
                        render.pcm->getMagnitude(0,frames),render.pcm->getRMSLevel(0,0,frames));
        }
        if(speakers.size()!=5)return fail("five distinct speaker identities");
        std::printf("MUSES BUNDLED: five actual neural speaker renders from installation-relative helper; listening WAV files exported; human listening NOT RUN\n");
    }else std::printf("MUSES BUNDLED: not packaged in this source-only build; listening qualification NOT RUN\n");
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
