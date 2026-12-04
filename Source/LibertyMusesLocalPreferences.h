#pragma once
#include <juce_core/juce_core.h>
#include "LibertyMusesCore.h"
namespace liberty::muses {
struct LocalPreferences{
    std::array<juce::String,5> voices{};
    juce::String whisperExe,whisperModel;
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
        return p;
    }
    juce::String encode()const{
        auto* obj=new juce::DynamicObject();juce::Array<juce::var> a;
        for(const auto& name:voices)a.add(juce::var(name));
        obj->setProperty("voices",juce::var(a));obj->setProperty("whisperExe",whisperExe);obj->setProperty("whisperModel",whisperModel);
        return juce::JSON::toString(juce::var(obj));
    }
    static LocalPreferences load(){const auto f=location();return f.existsAsFile()&&f.getSize()<=32768?decode(f.loadFileAsString()):LocalPreferences{};}
    bool save()const{const auto f=location();return f.getParentDirectory().createDirectory().wasOk()&&f.replaceWithText(encode());}
};
}
