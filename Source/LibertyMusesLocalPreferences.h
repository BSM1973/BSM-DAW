#pragma once
#include <juce_core/juce_core.h>
#include "LibertyMusesCore.h"
namespace liberty::muses {
struct LocalPreferences{
    std::array<juce::String,5> voices{};
    juce::String whisperExe,whisperModel;
    // Bundled speech is the default even when migrating old voice settings.
    bool useBundledVoice=true;
    bool neuralEnabled=false;
    juce::String piperExe;
    std::array<juce::String,5> neuralModels{};
    std::array<int,5> neuralSpeakers{};
    static juce::File location(){return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Liberty Music Software").getChildFile("MusesLocal.json");}
    static LocalPreferences decode(const juce::String& text){
        LocalPreferences p;
        juce::var root;
        if(text.getNumBytesAsUTF8()>32768||juce::JSON::parse(text,root).failed()||!root.isObject())return p;
        const auto values=root.getProperty("voices",juce::var());
        if(const auto* arr=values.getArray())for(int i=0;i<juce::jmin(5,arr->size());++i)
            if((*arr)[i].isString())p.voices[size_t(i)]=(*arr)[i].toString().trim().substring(0,200);
        const auto exe=root.getProperty("whisperExe",juce::var()),model=root.getProperty("whisperModel",juce::var());
        if(exe.isString())p.whisperExe=exe.toString().substring(0,4096);
        if(model.isString())p.whisperModel=model.toString().substring(0,4096);
        const auto enabled=root.getProperty("neuralEnabled",juce::var());
        p.neuralEnabled=enabled.isBool()&&bool(enabled);
        const auto bundled=root.getProperty("useBundledVoice",juce::var());
        if(bundled.isBool())p.useBundledVoice=bool(bundled);
        const auto piper=root.getProperty("piperExe",juce::var());
        if(piper.isString())p.piperExe=piper.toString().trim().substring(0,4096);
        const auto models=root.getProperty("neuralModels",juce::var());
        if(const auto* arr=models.getArray())for(int i=0;i<juce::jmin(5,arr->size());++i)
            if((*arr)[i].isString())p.neuralModels[size_t(i)]=(*arr)[i].toString().trim().substring(0,4096);
        const auto speakers=root.getProperty("neuralSpeakers",juce::var());
        if(const auto* arr=speakers.getArray())for(int i=0;i<juce::jmin(5,arr->size());++i)
            if((*arr)[i].isInt()&&int((*arr)[i])>=0&&int((*arr)[i])<4096)p.neuralSpeakers[size_t(i)]=int((*arr)[i]);
        return p;
    }
    juce::String encode()const{
        auto* obj=new juce::DynamicObject();juce::Array<juce::var> a;
        for(const auto& name:voices)a.add(juce::var(name));
        obj->setProperty("voices",juce::var(a));obj->setProperty("whisperExe",whisperExe);obj->setProperty("whisperModel",whisperModel);
        obj->setProperty("useBundledVoice",useBundledVoice);obj->setProperty("neuralEnabled",neuralEnabled);obj->setProperty("piperExe",piperExe);
        juce::Array<juce::var> models;for(const auto& model:neuralModels)models.add(juce::var(model));
        obj->setProperty("neuralModels",juce::var(models));
        juce::Array<juce::var> speakers;for(const auto id:neuralSpeakers)speakers.add(juce::var(id));
        obj->setProperty("neuralSpeakers",juce::var(speakers));
        return juce::JSON::toString(juce::var(obj));
    }
    static LocalPreferences load(){const auto f=location();return f.existsAsFile()&&f.getSize()<=32768?decode(f.loadFileAsString()):LocalPreferences{};}
    bool save()const{const auto f=location();const auto encoded=encode();return encoded.getNumBytesAsUTF8()<=32768&&f.getParentDirectory().createDirectory().wasOk()&&f.replaceWithText(encoded);}
};
}
