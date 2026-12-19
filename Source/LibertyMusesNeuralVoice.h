#pragma once
#include "LibertyMusesLocalPreferences.h"
#include <algorithm>
#include <atomic>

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
inline bool isNeuralModelReady(const juce::String& path){
    if(path.isEmpty()||!juce::File::isAbsolutePath(path))return false;
    const juce::File model(path);
    if(!model.hasFileExtension("onnx")||!model.existsAsFile()||model.getSize()<=0||model.getSize()>1024LL*1024*1024)return false;
    const juce::File config(model.getFullPathName()+".json");
    return config.existsAsFile()&&config.getSize()>0&&config.getSize()<=1048576&&frenchNeuralMetadata(config.loadFileAsString());
}
inline bool neuralExecutableReady(const juce::String& path){
    if(path.isEmpty()||!juce::File::isAbsolutePath(path))return false;
    const juce::File f(path);
#if JUCE_WINDOWS
    return f.existsAsFile()&&f.hasFileExtension("exe");
#else
    return f.existsAsFile()&&f.getSize()>0;
#endif
}
inline int distinctNeuralModels(const LocalPreferences& prefs){
    juce::StringArray valid;
    for(const auto& name:prefs.neuralModels)if(isNeuralModelReady(name))valid.addIfNotAlreadyThere(juce::File(name).getFullPathName());
    return valid.size();
}
inline juce::StringArray neuralVoiceArguments(const LocalPreferences& prefs,unsigned index,int speed,const juce::File& input,const juce::File& wav){
    if(index>=prefs.neuralModels.size())return {};
    // Speed changes neural phoneme length; no pitch shifting or timestretch.
    const auto length=juce::String(100.0/double(std::clamp(speed,70,130)),4);
    return {prefs.piperExe,"-m",prefs.neuralModels[index],"-f",wav.getFullPathName(),"--input-file",input.getFullPathName(),"--length-scale",length};
}
}
