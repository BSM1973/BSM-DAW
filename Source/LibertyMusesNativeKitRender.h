#pragma once
#include "LibertyDrumSampler.h"
#include "LibertyMusesKitBridge.h"
#include "LibertyMusesPreviewRender.h"
#include <stdexcept>
namespace liberty::muses {
// Detached clone renders through the actual native sampler on the message
// thread. Shared immutable sample PCM, independent voices and controls.
inline PreparedGroove prepareProjectKitGroove(const LibertyDrumSampler& kit,const Groove& groove,double bpm){
    KitInventory inventory{};
    for(int i=0;i<16;++i){
        const auto& pad=kit.getPad(i);
        const auto pcm=std::atomic_load(&pad.audio);
        inventory[static_cast<std::size_t>(i)]={pad.midiNote,pcm&&pcm->getNumSamples()>0&&pcm->getNumChannels()>0,pad.factoryTone.load()};
    }
    // Factory/native slot convention: kick 0, snare 1, closed hat 3, ride 13.
    // Custom kits use these same documented slot positions. GM 64 has no
    // automatic mapping: the bridge rejects it until an explicit route exists.
    ExplicitRoutes routes{{{36,inventory[0].note},{38,inventory[1].note},{42,inventory[3].note},{51,inventory[13].note},{-1,-1}}};
    return prepareKitGroove(groove,inventory,routes,bpm,previewRate);
}
inline juce::AudioBuffer<float> renderProjectKitPreview(const LibertyDrumSampler& kit,const Groove& groove,double bpm){
    auto clone=kit.cloneForTrack(previewRate);
    auto plan=prepareProjectKitGroove(*clone,groove,bpm);
    if(!plan)throw std::runtime_error("Kit MIDI incompatible (note "+std::to_string(plan.problemPitch)+")");
    // Bounded four-bar stereo output; no audio callback allocations.
    juce::AudioBuffer<float> output(2,plan.frames);output.clear();
    constexpr int block=512;
    juce::MidiBuffer midi;
    std::size_t next=0;
    for(int offset=0;offset<plan.frames;offset+=block){
        const int count=std::min(block,plan.frames-offset);
        float* channels[]={output.getWritePointer(0,offset),output.getWritePointer(1,offset)};
        juce::AudioBuffer<float> view(channels,2,count);
        midi.clear();
        while(next<plan.events.size()&&plan.events[next].frame<offset+count){
            const auto& event=plan.events[next++];
            midi.addEvent(event.on?juce::MidiMessage::noteOn(10,event.pitch,static_cast<juce::uint8>(event.velocity)):juce::MidiMessage::noteOff(10,event.pitch),event.frame-offset);
        }
        clone->renderMidi(view,midi);
    }
    float peak=0.f;
    for(int channel=0;channel<2;++channel)for(int i=0;i<plan.frames;++i){
        const auto value=output.getSample(channel,i);
        if(!std::isfinite(value))throw std::runtime_error("PCM non fini");
        peak=std::max(peak,std::abs(value));
    }
    if(peak<=1.e-7f)throw std::runtime_error("Kit silencieux");
    if(peak>.7f)output.applyGain(.7f/peak);
    const int fade=std::min(220,plan.frames);
    for(int channel=0;channel<2;++channel){
        output.applyGainRamp(channel,plan.frames-fade,fade,1.f,0.f);
        output.setSample(channel,plan.frames-1,0.f);
    }
    return output;
}
}
