#pragma once
#include "LibertyMusesDialogueWindow.h"
#include <cstdio>
namespace liberty::muses {
inline bool runDialogueSmoke(){
    auto fail=[](const char* reason){std::fprintf(stderr,"MUSES DIALOGUE: %s\n",reason);return false;};
    DialogueHistory memory;
    for(auto id:identities)for(int i=0;i<12;++i)memory.add(id.id,"question "+juce::String(i),"answer "+juce::String(i));
    for(auto id:identities)if(memory.get(id.id).size()!=8||memory.get(id.id).front().question!="question 4")return fail("bounded memory");
    memory.clear(Muse::Luma);if(!memory.get(Muse::Luma).empty()||memory.get(Muse::Pulse).size()!=8)return fail("isolated memory");
    DialogueContext ctx{Muse::Pulse,137.5,false,true,64,"Metal"};
    const auto body=dialogueRequest(ctx,memory.get(Muse::Pulse),utf8("Quel rythme pour ce morceau ?"));
    juce::var root;if(juce::JSON::parse(body,root).failed())return fail("request JSON");
    const auto messages=root.getProperty("messages",juce::var());const auto* a=messages.getArray();
    if(!a||a->size()!=18||root.getProperty("stream",true)!=juce::var(false))return fail("message inventory");
    const auto system=a->getReference(0).getProperty("content",juce::var()).toString();
    if(!system.contains("137.50")||!system.contains("PULSE")||!system.contains("Metal")||!system.contains("64"))return fail("actual context");
    if(a->getReference(17).getProperty("content",juce::var()).toString()!=utf8("Quel rythme pour ce morceau ?"))return fail("question content");
    const auto good=parseDialogueResponse(utf8("{\"choices\":[{\"message\":{\"content\":\"Essayez un rythme en doubles croches.\"}}]}"));
    if(good.answer!=utf8("Essayez un rythme en doubles croches.")||good.error.isNotEmpty())return fail("model response");
    for(const auto& bad:juce::StringArray{"{}","not json","{\"choices\":[{\"message\":{\"content\":null}}]}","{\"choices\":[{\"message\":{\"content\":\" \"}}]}"})
        if(parseDialogueResponse(bad).error.isEmpty())return fail("invalid model response");
    std::atomic<bool> cancelled{true};if(!askLocalModel(body,cancelled).cancelled)return fail("cancel before request");
    juce::AudioDeviceManager device;VoiceEngine voice(device);
    DialoguePanel panel(voice,[&]{return ctx;},[]{return true;});
    panel.configure(Muse::Pulse,100,utf8("Quel rythme ?"));
    for(auto size:std::array<std::array<int,2>,3>{{{{480,460}},{{560,540}},{{760,650}}}}){
        panel.setSize(size[0],size[1]);
        for(int i=0;i<panel.getNumChildComponents();++i){
            auto* child=panel.getChildComponent(i);if(!child->isVisible())continue;
            if(child->getBounds().isEmpty()||!panel.getLocalBounds().contains(child->getBounds()))return fail("dialogue geometry");
            for(int j=i+1;j<panel.getNumChildComponents();++j){auto* other=panel.getChildComponent(j);if(other->isVisible()&&child->getBounds().intersects(other->getBounds()))return fail("dialogue overlap");}
        }
        if(!panel.createComponentSnapshot(panel.getLocalBounds(),true,1.f).isValid())return fail("native dialogue snapshot");
    }
    std::printf("MUSES DIALOGUE: 5 isolated histories, 8 turns each, read-only context, JSON response validation, cancellation and 3 native layouts passed; actual local model inference and reply audio not tested\n");
    return true;
}
}
