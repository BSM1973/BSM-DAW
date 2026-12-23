#pragma once
#include "LibertyMusesLocalPreferences.h"
#include <algorithm>
#include <atomic>
#include <utility>

namespace liberty::muses {
// Bundled Piper CLI is a separate process, with a fixed installation-relative
// path. Explicit external configuration remains available; no shell, PATH
// search, network call or automatic fallback.
inline bool frenchNeuralLocale(juce::String locale){
    locale=locale.trim().replaceCharacter('_','-').toLowerCase();
    return locale=="fr"||locale.startsWith("fr-");
}
inline bool frenchNeuralMetadata(const juce::String& text){
    if(text.getNumBytesAsUTF8()>1048576)return false;
    juce::var root;
    if(juce::JSON::parse(text,root).failed()||!root.isObject())return false;
    const auto language=root.getProperty("language",juce::var()).getProperty("code",juce::var()).toString();
    const auto voice=root.getProperty("espeak",juce::var()).getProperty("voice",juce::var()).toString();
    // Require French phonemization; reject contradictory language metadata.
    return frenchNeuralLocale(voice)&&(language.isEmpty()||frenchNeuralLocale(language));
}
inline int neuralSpeakerCount(const juce::String& metadata){
    if(!frenchNeuralMetadata(metadata))return 0;
    juce::var root;
    if(juce::JSON::parse(metadata,root).failed())return 0;
    const auto count=root.getProperty("num_speakers",1);
    return count.isInt()&&int(count)>=1&&int(count)<=4096?int(count):0;
}
inline int neuralModelSpeakerCount(const juce::String& path){
    if(path.isEmpty()||!juce::File::isAbsolutePath(path))return 0;
    const juce::File model(path);
    if(!model.hasFileExtension("onnx")||!model.existsAsFile()||model.getSize()<=0||model.getSize()>1024LL*1024*1024)return 0;
    const juce::File config(model.getFullPathName()+".json");
    return config.existsAsFile()&&config.getSize()>0&&config.getSize()<=1048576?neuralSpeakerCount(config.loadFileAsString()):0;
}
inline bool isNeuralModelReady(const juce::String& path){return neuralModelSpeakerCount(path)>0;}
inline bool isNeuralVoiceReady(const juce::String& path,int speaker){return speaker>=0&&speaker<neuralModelSpeakerCount(path);}
inline bool neuralExecutableReady(const juce::String& path){
    if(path.isEmpty()||!juce::File::isAbsolutePath(path))return false;
    const juce::File f(path);
#if JUCE_WINDOWS
    return f.existsAsFile()&&f.hasFileExtension("exe");
#else
    return f.existsAsFile()&&f.getSize()>0;
#endif
}
inline int distinctNeuralVoices(const LocalPreferences& prefs){
    // Count model/speaker pairs, not file paths alone. A multispeaker ONNX
    // uses different learned speaker embeddings inside a single model.
    std::array<std::pair<juce::File,int>,5> valid{};
    int count=0;
    for(size_t i=0;i<prefs.neuralModels.size();++i){
        if(!isNeuralVoiceReady(prefs.neuralModels[i],prefs.neuralSpeakers[i]))continue;
        const auto voice=std::make_pair(juce::File(prefs.neuralModels[i]),prefs.neuralSpeakers[i]);
        if(std::find(valid.begin(),valid.begin()+count,voice)==valid.begin()+count)valid[size_t(count++)]=voice;
    }
    return count;
}
// Import only data, never an executable or an arbitrary path from a manifest.
// The caller commits the preferences only after explicit Save.
inline bool importNeuralPack(const juce::File& manifest,LocalPreferences& prefs){
    if(!manifest.existsAsFile()||manifest.getSize()<=0||manifest.getSize()>16384)return false;
    juce::var root;
    if(juce::JSON::parse(manifest.loadFileAsString(),root).failed()||!root.isObject())return false;
    const auto schema=root.getProperty("schema",juce::var());
    if(!schema.isInt())return false;
    const auto pack=root.getProperty("pack",juce::var()).toString();
    if(int(schema)==2&&pack=="liberty-muses-fr-multimodel-v2"){
        const auto entries=root.getProperty("voices",juce::var());
        const auto* voices=entries.getArray();
        if(voices==nullptr||voices->size()!=5)return false;
        static constexpr std::array<const char*,5> identities{{"LUMA","PULSE","ARIA","ATLAS","NEXUS"}};
        LocalPreferences candidate=prefs;
        for(int i=0;i<5;++i){
            const auto& entry=(*voices)[i];
            if(!entry.isObject()||entry.getProperty("identity",juce::var()).toString()!=identities[size_t(i)])return false;
            const auto file=entry.getProperty("model",juce::var()).toString();
            const auto speaker=entry.getProperty("speaker",juce::var());
            // Only reviewed French pack filenames; reject paths and executable references.
            if(file!="fr_FR-mls-medium.onnx"&&file!="fr_FR-siwis-medium.onnx"&&file!="fr_FR-upmc-medium.onnx"&&file!="fr_FR-gilles-low.onnx"&&file!="fr_FR-tom-medium.onnx"&&file!="fr_FR-tiny-voca.onnx")return false;
            const auto model=manifest.getParentDirectory().getChildFile(file);
            if(!speaker.isInt()||!isNeuralVoiceReady(model.getFullPathName(),int(speaker)))return false;
            candidate.neuralModels[size_t(i)]=model.getFullPathName();
            candidate.neuralSpeakers[size_t(i)]=int(speaker);
        }
        if(distinctNeuralVoices(candidate)!=5)return false;
        prefs=std::move(candidate);return true;
    }
    if(int(schema)!=1||pack!="liberty-muses-fr-mls-medium-v1")return false;
    const juce::File model=manifest.getParentDirectory().getChildFile("fr_FR-mls-medium.onnx");
    const auto count=neuralModelSpeakerCount(model.getFullPathName());
    if(count!=125)return false;
    const auto voices=root.getProperty("speakers",juce::var());
    const auto* arr=voices.getArray();
    if(arr==nullptr||arr->size()!=5)return false;
    LocalPreferences candidate=prefs;
    for(int i=0;i<5;++i){
        const auto& id=(*arr)[i];
        if(!id.isInt()||int(id)<0||int(id)>=count)return false;
        candidate.neuralModels[size_t(i)]=model.getFullPathName();
        candidate.neuralSpeakers[size_t(i)]=int(id);
    }
    if(distinctNeuralVoices(candidate)!=5)return false;
    prefs=std::move(candidate);return true;
}
inline juce::File bundledVoiceRoot(const juce::File& executable){
#if JUCE_MAC
    return executable.getParentDirectory().getParentDirectory().getChildFile("Resources").getChildFile("MusesVoice");
#else
    return executable.getParentDirectory().getChildFile("MusesVoice");
#endif
}
inline juce::File bundledVoiceRoot(){
    return bundledVoiceRoot(juce::File::getSpecialLocation(juce::File::currentExecutableFile));
}
inline juce::File bundledVoiceExecutable(const juce::File& root){
#if JUCE_WINDOWS
    return root.getChildFile("runtime").getChildFile("MusesVoice.exe");
#else
    return root.getChildFile("runtime").getChildFile("MusesVoice");
#endif
}
// Never persist installation-specific paths into preferences. Resolve every
// launch against the executable, including after moving the app or upgrading.
inline bool resolveBundledVoice(const juce::File& root, LocalPreferences& prefs){
    LocalPreferences candidate=prefs;
    const auto exe=bundledVoiceExecutable(root);
    if(!neuralExecutableReady(exe.getFullPathName())||
       !importNeuralPack(root.getChildFile("voices").getChildFile("manifest.json"),candidate))return false;
    candidate.neuralEnabled=true;candidate.piperExe=exe.getFullPathName();
    prefs=std::move(candidate);return true;
}
inline LocalPreferences effectiveVoicePreferences(LocalPreferences prefs,const juce::File& root=bundledVoiceRoot()){
    if(!prefs.useBundledVoice)return prefs;
    if(resolveBundledVoice(root,prefs))return prefs;
    // Explicit built-in mode must never silently use a stale external helper
    // or a low-quality system voice when an installed file is missing.
    prefs.neuralEnabled=true;prefs.piperExe.clear();prefs.neuralModels={};prefs.neuralSpeakers={};
    return prefs;
}
inline juce::StringArray neuralVoiceArguments(const LocalPreferences& prefs,unsigned index,int speed,const juce::File& input,const juce::File& wav){
    if(index>=prefs.neuralModels.size())return {};
    // Speed changes neural phoneme length; no pitch shifting or timestretch.
    const bool gilles=juce::File(prefs.neuralModels[index]).getFileName()=="fr_FR-gilles-low.onnx";
    const bool tom=juce::File(prefs.neuralModels[index]).getFileName()=="fr_FR-tom-medium.onnx";
    const bool upmc=juce::File(prefs.neuralModels[index]).getFileName()=="fr_FR-upmc-medium.onnx";
    // UPMC speakers 0/1: prior blind repeatability audit 50994431383
    // passed all six renders per speaker at zero noise and length 0.95.
    const auto length=juce::String((gilles||tom||upmc?0.95:1.0)*100.0/double(std::clamp(speed,70,130)),4);
    juce::StringArray args{prefs.piperExe,"-m",prefs.neuralModels[index],"-f",wav.getFullPathName(),"--input-file",input.getFullPathName(),"--length-scale",length,"--speaker",juce::String(prefs.neuralSpeakers[index]),"--sentence-silence","0.18"};
    // Independently screened Gilles settings; preserve the user's relative speed.
    if(gilles){args.add("--noise-scale");args.add("0.4");args.add("--noise-w-scale");args.add("0.4");}
    if(tom||upmc){args.add("--noise-scale");args.add("0.0");args.add("--noise-w-scale");args.add("0.0");}
    return args;
}
}
