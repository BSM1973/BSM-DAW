#pragma once
#include "LibertyMusesLocalPreferences.h"
#include <algorithm>
#include <atomic>
#include <utility>

namespace liberty::muses {
// External, user-selected Piper CLI (piper-tts >= 1.3, file-input interface).
// No downloaded model, library linkage, shell, PATH search, network call, or
// automatic fallback. The selected executable is explicitly trusted by the user.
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
    if(!schema.isInt()||int(schema)!=1||root.getProperty("pack",juce::var()).toString()!="liberty-muses-fr-mls-medium-v1")return false;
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
inline juce::StringArray neuralVoiceArguments(const LocalPreferences& prefs,unsigned index,int speed,const juce::File& input,const juce::File& wav){
    if(index>=prefs.neuralModels.size())return {};
    // Speed changes neural phoneme length; no pitch shifting or timestretch.
    const auto length=juce::String(100.0/double(std::clamp(speed,70,130)),4);
    return {prefs.piperExe,"-m",prefs.neuralModels[index],"-f",wav.getFullPathName(),"--input-file",input.getFullPathName(),"--length-scale",length,"--speaker",juce::String(prefs.neuralSpeakers[index])};
}
}
