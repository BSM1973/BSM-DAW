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
    // Real sample blocks drive acoustic shapes. These are test signals,
    // not phoneme ground truth or a physical playback test.
    juce::AudioBuffer<float> pcm(2,960);
    juce::AudioSourceChannelInfo block(&pcm,0,960);
    const std::array<double,5> levels{{0.,.008,.2,.2,.2}};
    const std::array<double,5> frequencies{{200.,200.,2000.,200.,10000.}};
    const std::array<Viseme,5> expected{{Viseme::Rest,Viseme::Closed,Viseme::Open,Viseme::Rounded,Viseme::Spread}};
    for(size_t n=0;n<expected.size();++n){
        for(int ch=0;ch<2;++ch)for(int i=0;i<960;++i)
            pcm.setSample(ch,i,float(levels[n]*std::sin(6.283185307179586*frequencies[n]*i/48000.)));
        const auto cue=measureSpeechBlock(block);
        if(cue.shape!=expected[n])return fail("acoustic mouth classification");
        const auto packed=unpackMouth(packMouth(cue));
        if(packed.shape!=cue.shape||std::abs(packed.envelope-cue.envelope)>2.e-5f)return fail("atomic cue encoding");
    }
    int freshnessChecks=0;
    for(auto shape:expected)for(bool playing:{false,true})for(bool reduced:{false,true})
        for(double age:{-.01,0.,.1,.25,.251,1.,std::numeric_limits<double>::quiet_NaN()}){
            const auto cue=freshMouth({.65f,shape},playing,age,reduced);
            const bool fresh=playing&&!reduced&&std::isfinite(age)&&age>=0.&&age<=.25;
            if(cue.shape!=(fresh?shape:Viseme::Rest)||cue.envelope!=(fresh?.65f:0.f))return fail("stale cue gate");
            ++freshnessChecks;
        }
    juce::AudioDeviceManager device;VoiceEngine voice(device);
    DialoguePanel panel(voice,[&]{return ctx;},[]{return true;},[]{return true;});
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
    int avatarFrames=0;
    std::size_t peakImageBytes=0;
    const auto start=std::chrono::steady_clock::now();const auto cpu=std::clock();
    for(auto id:identities)for(float scale:{.75f,1.f,1.25f}){
        juce::Image rest(juce::Image::ARGB,juce::roundToInt(104*scale),juce::roundToInt(104*scale),true);
        {juce::Graphics g(rest);g.addTransform(juce::AffineTransform::scale(scale));
            drawMuseAvatar(g,{0,0,104,104},id.id,{},facePose(id.id,Activity::Idle,{},true));}
        ++avatarFrames;
        for(auto shape:{Viseme::Open,Viseme::Rounded,Viseme::Spread}){
            juce::Image image(juce::Image::ARGB,rest.getWidth(),rest.getHeight(),true);
            {juce::Graphics g(image);g.addTransform(juce::AffineTransform::scale(scale));
                drawMuseAvatar(g,{0,0,104,104},id.id,{},facePose(id.id,Activity::Speaking,{},false,{id.id,true,.8,0.}),{.8f,shape});}
            int changed=0;
            for(int y=int(58*scale);y<int(66*scale);++y)for(int x=int(39*scale);x<int(65*scale);++x)
                if(image.getPixelAt(x,y)!=rest.getPixelAt(x,y))++changed;
            if(changed==0)return fail("visible mouth motion");
            peakImageBytes=std::max(peakImageBytes,size_t(image.getWidth())*size_t(image.getHeight())*4);
            ++avatarFrames;
        }
    }
    // Stop command must not leave the voice/telemetry active even if a
    // synthesis job is unavailable or cancelled before device playback.
    voice.start(Muse::Pulse,100,utf8("Test de la parole."));
    voice.stop();const auto stopped=voice.poll();
    if(stopped.playing||stopped.preparing||stopped.envelope!=0.||stopped.viseme!=Viseme::Rest)return fail("voice stop clears telemetry");
    std::printf("MUSES LIP: 5 PCM shapes, %d freshness cases, %d avatar frames, elapsed_ms=%.3f process_cpu_ms=%.3f max_avatar_image_bytes=%zu; phonetic alignment and physical speech not tested\n",
        freshnessChecks,avatarFrames,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(),1000.*double(std::clock()-cpu)/CLOCKS_PER_SEC,peakImageBytes);
    if(avatarFrames!=60||freshnessChecks!=140)return fail("lip qualification inventory");
    std::printf("MUSES DIALOGUE: 5 isolated histories, 8 turns each, read-only context, JSON response validation, cancellation and 3 native layouts passed; actual local model inference and reply audio not tested\n");
    return true;
}
}
