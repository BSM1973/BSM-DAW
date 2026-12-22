#pragma once
#include "LibertyMusesSpeechSynth.h"
namespace liberty::muses {
inline juce::File bundledInteractionRoot(const juce::File& executable=juce::File::getSpecialLocation(juce::File::currentExecutableFile)){
#if JUCE_MAC
    return executable.getParentDirectory().getParentDirectory().getChildFile("Resources").getChildFile("MusesInteraction");
#else
    return executable.getParentDirectory().getChildFile("MusesInteraction");
#endif
}
inline juce::File interactionExecutable(const juce::File& root,const juce::String& name){
#if JUCE_WINDOWS
    return root.getChildFile(name+".exe");
#else
    return root.getChildFile(name);
#endif
}
inline juce::File bundledWhisperModel(const juce::File& root){return root.getChildFile("ggml-small.bin");}
inline juce::File bundledDialogueModel(const juce::File& root){return root.getChildFile("qwen2.5-1.5b-instruct-q4_k_m.gguf");}
inline bool bundledDialogueReady(const juce::File& root=bundledInteractionRoot()){
    return interactionExecutable(root,"llama-cli").existsAsFile()&&bundledDialogueModel(root).getSize()>100000000;
}
}
