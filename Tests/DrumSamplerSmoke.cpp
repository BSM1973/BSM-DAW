#include "LibertyDrumSampler.h"
#include <juce_core/juce_core.h>
#include <cmath>
#include <iostream>
#include <set>
#include <chrono>
#include <vector>

static bool near(float actual, float expected, float tolerance = 0.002f)
{
    return std::abs(actual - expected) <= tolerance;
}

static int fail(int code)
{
    std::cerr << "DrumSamplerSmoke failed at check " << code << std::endl;
    return code;
}

int main()
{
    LibertyDrumSampler sampler;
    sampler.prepare(48000.0);
    sampler.setPadChokeGroup(0, 3);
    sampler.setPadChokeFade(0, 17.0f);
    sampler.setPadGateMode(0, true);
    sampler.setPadEnvelope(0, 25.0f, 120.0f, 0.35f, 250.0f);
    auto kit = sampler.createKitXml();
    if (kit == nullptr) return fail(1);

    LibertyDrumSampler restored;
    restored.prepare(48000.0);
    if (!restored.restoreKitXml(*kit)) return fail(2);
    const auto& pad = restored.getPad(0);
    if (pad.chokeGroup.load() != 3 || !near(pad.chokeFadeMs.load(), 17.0f)
        || !pad.gateMode.load() || !near(pad.attackMs.load(), 25.0f)
        || !near(pad.decayMs.load(), 120.0f)
        || !near(pad.sustain.load(), 0.35f)
        || !near(pad.releaseMs.load(), 250.0f)) return fail(3);

    // Older manifests without ADSR or gate attributes must restore defaults.
    auto legacy = sampler.createKitXml();
    if (legacy == nullptr) return fail(4);
    for (auto* node : legacy->getChildIterator())
        if (node->hasTagName("Pad"))
        {
            node->removeAttribute("chokeFadeMs");
            node->removeAttribute("gateMode");
            node->removeAttribute("attackMs");
            node->removeAttribute("decayMs");
            node->removeAttribute("sustain");
            node->removeAttribute("releaseMs");
        }
    LibertyDrumSampler older;
    older.prepare(48000.0);
    if (!older.restoreKitXml(*legacy)) return fail(5);
    const auto& defaults = older.getPad(0);
    if (!near(defaults.chokeFadeMs.load(), 8.0f) || defaults.gateMode.load()
        || !near(defaults.attackMs.load(), 0.0f)
        || !near(defaults.decayMs.load(), 0.0f)
        || !near(defaults.sustain.load(), 1.0f)
        || !near(defaults.releaseMs.load(), 8.0f)) return fail(6);

    juce::AudioBuffer<float> output(2, 512);
    output.clear();
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)100), 0);
    midi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)100), 40);
    midi.addEvent(juce::MidiMessage::noteOff(1, 36), 80);
    midi.addEvent(juce::MidiMessage::noteOff(1, 36), 120);
    restored.renderMidi(output, midi);
    for (int channel = 0; channel < output.getNumChannels(); ++channel)
        for (int frame = 0; frame < output.getNumSamples(); ++frame)
            if (!std::isfinite(output.getSample(channel, frame))) return fail(7);

    // Generate a deterministic WAV fixture and test actual playback gain.
    const auto fixture = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-drum-smoke", ".wav");
    {
        juce::WavAudioFormat format;
        std::unique_ptr<juce::FileOutputStream> stream(fixture.createOutputStream());
        if (!stream) return fail(8);
        std::unique_ptr<juce::AudioFormatWriter> writer(
            format.createWriterFor(stream.get(), 48000.0, 1, 16, {}, 0));
        if (!writer) return fail(9);
        stream.release();
        juce::AudioBuffer<float> tone(1, 4800);
        for (int i = 0; i < tone.getNumSamples(); ++i)
            tone.setSample(0, i, 0.5f);
        if (!writer->writeFromAudioSampleBuffer(tone, 0, tone.getNumSamples())) return fail(10);
    }
    LibertyDrumSampler sounding;
    sounding.prepare(48000.0);
    if (!sounding.loadPad(0, fixture)) { fixture.deleteFile(); return fail(11); }
    sounding.setPadEnvelope(0, 0.0f, 0.0f, 1.0f, 8.0f);
    juce::AudioBuffer<float> audible(2, 256);
    audible.clear();
    juce::MidiBuffer hit;
    hit.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)127), 0);
    sounding.renderMidi(audible, hit);
    if (!near(audible.getSample(0, 100), 0.5f, 0.003f)) { fixture.deleteFile(); return fail(12); }

    // Independent native kits share immutable PCM without sharing pad
    // parameters, MIDI mappings, pattern cells or voice state.
    {
        LibertyDrumSampler original;original.prepare(48000.);
        for(int pad=0;pad<LibertyDrumSampler::padCount;++pad)
        {
            if(!original.loadPad(pad,fixture))return fail(201);
            original.setPatternVelocity(pad,pad,80+pad);
            original.setPadMidiLearn(pad,1,1,60+pad);
        }
        original.setPatternTempo(113.);
        original.setPadEnvelope(0,2.f,4.f,.7f,20.f);
        auto copy=original.cloneForTrack(48000.);
        if(!copy||copy.get()==&original||copy->getPatternTempo()!=113.)return fail(202);
        for(int pad=0;pad<LibertyDrumSampler::padCount;++pad)
        {
            const auto& a=original.getPad(pad);const auto& b=copy->getPad(pad);
            if(std::atomic_load(&a.audio)!=std::atomic_load(&b.audio)||a.name!=b.name||
                copy->getPatternVelocity(pad,pad)!=80+pad||copy->getPadMidiLearn(pad)!=0)return fail(203);
        }
        juce::AudioBuffer<float> a(2,512),b(2,512);a.clear();b.clear();
        original.renderMidi(a,hit);copy->renderMidi(b,hit);
        double peak=0,energy=0;
        for(int ch=0;ch<2;++ch)for(int n=0;n<512;++n)
        {const double x=a.getSample(ch,n),y=b.getSample(ch,n);energy+=x*x;peak=std::max(peak,std::abs(x-y));}
        if(peak>1.e-7||energy<=.01)return fail(204);
        copy->setPadEnvelope(0,50.f,4.f,.1f,20.f);copy->setPatternVelocity(0,0,12);
        if(original.getPad(0).attackMs.load()!=2.f||original.getPatternVelocity(0,0)!=80)return fail(205);
        if(!copy->loadPad(0,fixture)||std::atomic_load(&copy->getPad(0).audio)==std::atomic_load(&original.getPad(0).audio))return fail(206);
        std::cout<<"drum_native_clone_null,"<<peak<<",pads,16,shared_pcm,1"<<std::endl;
    }

    // Phase 2.6.4.9: exercise real DSP, not just empty graph allocation.
    // 32 voices per instance, shared immutable PCM and independent stop,
    // gain and pattern state across 2/4/8/16/32 native samplers.
    {
        LibertyDrumSampler seed;seed.prepare(48000.);
        if(!seed.loadPad(0,fixture))return fail(301);
        seed.setPadEnvelope(0,0.f,0.f,1.f,8.f);
        seed.setPadGain(0,.25f);
        const auto pcm=std::atomic_load(&seed.getPad(0).audio);
        if(!pcm)return fail(302);
        juce::MidiBuffer chord;
        for(int v=0;v<32;++v)
            chord.addEvent(juce::MidiMessage::noteOn(1,36,(juce::uint8)127),0);
        const juce::MidiBuffer empty;
        for(int count:{2,4,8,16,32})
        {
            std::vector<std::shared_ptr<LibertyDrumSampler>> instances;
            for(int lane=0;lane<count;++lane)
            {
                auto kit=seed.cloneForTrack(48000.);
                if(!kit||std::atomic_load(&kit->getPad(0).audio)!=pcm)return fail(303);
                kit->setPadGain(0,.25f+lane*.015625f);
                kit->setPatternVelocity(0,0,60+lane);
                instances.push_back(std::move(kit));
            }
            juce::AudioBuffer<float> block(2,256);
            const auto start=std::chrono::steady_clock::now();
            for(int lane=0;lane<count;++lane)
            {
                block.clear();instances[(size_t)lane]->renderMidi(block,chord);
                const float expected=16.f*(.25f+lane*.015625f);
                for(int ch=0;ch<2;++ch)
                    for(int n=0;n<block.getNumSamples();++n)
                        if(!near(block.getSample(ch,n),expected,.015f))return fail(304);
            }
            const double ms=std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-start).count();
            instances.front()->stopPad(0);
            for(int lane=0;lane<count;++lane)
            {
                block.clear();instances[(size_t)lane]->renderMidi(block,empty);
                const float expected=lane==0?0.f:16.f*(.25f+lane*.015625f);
                if(!near(block.getSample(0,100),expected,.015f)||
                   !near(block.getSample(1,100),expected,.015f)||
                   instances[(size_t)lane]->getPatternVelocity(0,0)!=60+lane)return fail(305);
            }
            if(seed.getPad(0).gain.load()!=.25f||seed.getPatternVelocity(0,0)!=0)return fail(306);
            std::cout<<"drum_multi_dsp,"<<count<<","<<count*32<<","<<ms<<","
                <<(size_t)pcm->getNumSamples()*pcm->getNumChannels()*sizeof(float)<<std::endl;
        }
        // A portable bundle containing two different kits must survive a
        // directory move without cross-contamination of gain or patterns.
        const auto root=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-multi-kit","");
        struct Cleanup {juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{root};
        const auto original=root.getChildFile("original"),moved=root.getChildFile("moved");
        if(!original.createDirectory().wasOk())return fail(307);
        for(int lane=0;lane<2;++lane)
        {
            auto kit=seed.cloneForTrack(48000.);
            kit->setPadGain(0,lane==0?.25f:.75f);
            kit->setPatternTempo(100.+lane*20.);
            kit->setPatternVelocity(0,0,80+lane);
            const auto manifest=original.getChildFile("Kit_"+juce::String(lane)+".xml");
            if(!kit->exportPortableKit(manifest))return fail(308);
            const auto xml=juce::XmlDocument::parse(manifest);
            if(!xml)return fail(309);
            const auto* pad=xml->getChildByName("Pad");
            if(!pad||pad->getStringAttribute("file").isEmpty()||
               juce::File::isAbsolutePath(pad->getStringAttribute("file")))return fail(310);
        }
        if(!original.moveFileTo(moved)||original.exists())return fail(311);
        for(int lane=0;lane<2;++lane)
        {
            LibertyDrumSampler kit;kit.prepare(48000.);
            if(!kit.importPortableKit(moved.getChildFile("Kit_"+juce::String(lane)+".xml"))||
                !kit.hasSample(0)||kit.getPatternTempo()!=100.+lane*20.||
                kit.getPatternVelocity(0,0)!=80+lane||
                !near(kit.getPad(0).gain.load(),lane==0?.25f:.75f)||
                !juce::File(kit.getPad(0).sourcePath).isAChildOf(moved))return fail(312);
            juce::AudioBuffer<float> block(2,256);block.clear();
            kit.renderMidi(block,hit);
            if(!near(block.getSample(0,100),lane==0?.125f:.375f,.003f))return fail(313);
        }
        // Verify relocated decoded audio and all persistent controls.
        for(int lane=0;lane<2;++lane)
        {
            auto expected=seed.cloneForTrack(48000.);
            expected->setPadGain(0,lane==0?.25f:.75f);
            expected->setPatternTempo(100.+lane*20.);
            expected->setPatternVelocity(0,0,80+lane);
            LibertyDrumSampler restored;restored.prepare(48000.);
            if(!restored.importPortableKit(moved.getChildFile("Kit_"+juce::String(lane)+".xml"))||
               !expected->hasEquivalentPortableState(restored))return fail(314);
            restored.setPatternVelocity(0,0,1);
            if(expected->hasEquivalentPortableState(restored))return fail(315);
            restored.setPatternVelocity(0,0,80+lane);
            restored.setPadGain(0,.1f);
            if(expected->hasEquivalentPortableState(restored))return fail(316);
            restored.setPadGain(0,lane==0?.25f:.75f);
            if(!expected->hasEquivalentPortableState(restored))return fail(317);
            // Same metadata but different decoded content must not compare equal.
            auto changed=std::make_shared<juce::AudioBuffer<float>>(*std::atomic_load(&expected->getPad(0).audio));
            changed->setSample(0,0,changed->getSample(0,0)*.5f);
            auto& pad=const_cast<LibertyDrumSampler::Pad&>(restored.getPad(0));
            std::shared_ptr<const juce::AudioBuffer<float>> immutable=changed;
            std::atomic_store(&pad.audio,immutable);
            if(expected->hasEquivalentPortableState(restored))return fail(318);
        }
        std::cout<<"drum_multi_portable,2,pass"<<std::endl;
    }

    // Pattern Studio: sample-accurate preview, deterministic MIDI export and
    // persistence (this shares the real audio rendering path with the DAW).
    LibertyDrumSampler groove;
    groove.prepare(48000.0);
    if(!groove.loadPad(0,fixture))return fail(101);
    groove.setPatternTempo(120.);
    groove.setPatternVelocity(0,0,127);
    groove.setPatternVelocity(0,1,100);
    if(groove.patternMidiNotes().size()!=2)return fail(102);
    const auto events=groove.patternMidiNotes();
    if(events[0].startTick!=0 || events[1].startTick!=MidiEngine::ticksPerQuarterNote/4
       || events[0].pitch!=36 || events[1].velocity!=100)return fail(103);
    const auto grooveKit=groove.createKitXml();
    LibertyDrumSampler reloaded;
    reloaded.prepare(48000.);
    if(!reloaded.restoreKitXml(*grooveKit) || reloaded.getPatternVelocity(0,1)!=100)return fail(104);
    groove.setPatternPreviewPlaying(true);
    juce::AudioBuffer<float> preview(2,13000);
    preview.clear();groove.renderMidi(preview,juce::MidiBuffer{});
    if(!near(preview.getSample(0,100),.5f,.003f)
       || std::abs(preview.getSample(0,5500))>.003f
       || !near(preview.getSample(0,6100),.5f*(100.f/127.f),.005f)
       || std::abs(preview.getSample(0,12100))>.003f)return fail(105);
    if(groove.getPatternPreviewStep()!=2)return fail(106);
    groove.allowPatternPreview(false);
    if(groove.isPatternPreviewPlaying()||groove.getPatternPreviewStep()!=-1)return fail(107);
    groove.clearPattern();if(groove.hasPatternNotes())return fail(108);
    groove.loadStarterPattern();if(!groove.hasPatternNotes())return fail(109);

    // A regression reproducer for the user-reported change of sound:
    // native preview and the resulting MIDI arrangement notes must be
    // sample-for-sample equivalent, including same-pad retriggers and
    // the factory four-variation drum articulation cycle.
    for(const int factoryStyle:{0,3,9})
    {
        LibertyDrumSampler audition,arrangement;
        audition.prepare(48000.);
        arrangement.prepare(48000.);
        if(!audition.loadFactoryKit(factoryStyle)||
           !arrangement.loadFactoryKit(factoryStyle))return fail(163);
        if(!audition.loadFactoryPattern(factoryStyle,1)||
           !arrangement.loadFactoryPattern(factoryStyle,1))return fail(164);
        audition.setPatternTempo(120.);
        arrangement.setPatternTempo(120.);
        audition.setPatternPreviewPlaying(true);
        constexpr int frameCount=96000;
        juce::AudioBuffer<float> auditionAudio(2,frameCount);
        juce::AudioBuffer<float> arrangementAudio(2,frameCount);
        auditionAudio.clear();arrangementAudio.clear();
        // One block is intentional: events are at 1/16-note offsets, not
        // quantized to a simulated audio callback boundary.
        audition.renderMidi(auditionAudio,juce::MidiBuffer{});
        juce::MidiBuffer midi;
        for(const auto& note:arrangement.patternMidiNotes())
        {
            // Headless smoke does not link MidiEngine.cpp. This is its
            // mathematically identical ticks -> sample-time conversion.
            const int frame=(int)std::llround(
                (double)note.startTick*60.0*48000.0/
                (120.0*(double)MidiEngine::ticksPerQuarterNote));
            midi.addEvent(juce::MidiMessage::noteOn(
                (int)note.channel,(int)note.pitch,(juce::uint8)note.velocity),frame);
        }
        arrangement.renderMidi(arrangementAudio,midi);
        float maxDifference=0.f,peak=0.f;
        for(int channel=0;channel<2;++channel)
            for(int frame=0;frame<frameCount;++frame)
            {
                const float a=auditionAudio.getSample(channel,frame);
                const float b=arrangementAudio.getSample(channel,frame);
                if(!std::isfinite(a)||!std::isfinite(b))return fail(165);
                peak=juce::jmax(peak,std::abs(a));
                maxDifference=juce::jmax(maxDifference,std::abs(a-b));
            }
        if(peak<.0001f||maxDifference>1.0e-5f)return fail(166);
    }

    // Icon identity follows instrument names in ALL 10 factory kits and
    // user-loaded samples, not a fixed pad index.
    using namespace LibertyDrumArt;
    if(iconFor("KICK",0,true)!=kick || iconFor("SNARE",1,true)!=snare
       || iconFor("CLOSED HAT",3,true)!=closedHat
       || iconFor("OPEN HAT",4,true)!=openHat
       || iconFor("HAND CLAP",2,true)!=clap
       || iconFor("RIM SIDE STICK",8,true)!=rim
       || iconFor("TOM FLOOR",5,true)!=tomLow
       || iconFor("TOM ELECTRONIC",6,true)!=tomMid
       || iconFor("TOM HIGH",7,true)!=tomHigh
       || iconFor("CRASH",12,true)!=crash
       || iconFor("RIDE",13,true)!=ride
       || iconFor("SHAKER",9,true)!=shaker
       || iconFor("TAMBOURINE",9,true)!=tambourine
       || iconFor("COWBELL",10,true)!=cowbell
       || iconFor("CONGA LOW",0,true)!=percussion
       || iconFor("BONGO HIGH",1,true)!=percussion
       || iconFor("808 LONG",0,true)!=kick
       || iconFor("IMPACT BOOM",14,true)!=effect
       || iconFor("mystery.wav",0,true)!=effect
       || iconFor("PAD 1",0,false)!=kick)return fail(167);
    for(int n=0;n<iconCount;++n)
        if(juce::String::fromUTF8(LibertyDrumArt::name(n)).isEmpty())return fail(168);

    // Attack should ramp from silence toward the sample's nominal level.
    sounding.reset();
    sounding.setPadEnvelope(0, 4.0f, 0.0f, 1.0f, 8.0f);
    audible.clear();
    sounding.renderMidi(audible, hit);
    if (std::abs(audible.getSample(0, 0)) > 0.003f
        || !(audible.getSample(0, 150) > audible.getSample(0, 40)))
    { fixture.deleteFile(); return fail(13); }

    // Gate note-off must attenuate the held voice after release time.
    sounding.reset();
    sounding.setPadGateMode(0, true);
    sounding.setPadEnvelope(0, 0.0f, 0.0f, 1.0f, 2.0f);
    audible.clear();
    juce::MidiBuffer gate;
    gate.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)127), 0);
    gate.addEvent(juce::MidiMessage::noteOff(1, 36), 32);
    sounding.renderMidi(audible, gate);
    if (!(audible.getSample(0, 40) > 0.0f)
        || std::abs(audible.getSample(0, 180)) > 0.003f)
    { fixture.deleteFile(); return fail(14); }
    // A second hit in the same choke group must fade the first hit smoothly.
    sounding.reset();
    if (!sounding.loadPad(1, fixture)) { fixture.deleteFile(); return fail(15); }
    sounding.setPadGateMode(0, false);
    sounding.setPadEnvelope(0, 0.0f, 0.0f, 1.0f, 8.0f);
    sounding.setPadEnvelope(1, 0.0f, 0.0f, 1.0f, 8.0f);
    sounding.setPadChokeGroup(0, 1);
    sounding.setPadChokeGroup(1, 1);
    sounding.setPadChokeFade(1, 2.0f);
    sounding.setPadGain(1, 0.0f); // Silent trigger isolates the outgoing voice.
    juce::AudioBuffer<float> chokeOutput(2, 320);
    chokeOutput.clear();
    juce::MidiBuffer chokeMidi;
    chokeMidi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)127), 0);
    chokeMidi.addEvent(juce::MidiMessage::noteOn(1, 37, (juce::uint8)127), 100);
    sounding.renderMidi(chokeOutput, chokeMidi);
    const float beforeChoke = chokeOutput.getSample(0, 99);
    const float startChoke = chokeOutput.getSample(0, 100);
    const float midChoke = chokeOutput.getSample(0, 145);
    const float endChoke = chokeOutput.getSample(0, 210);
    if (!near(beforeChoke, 0.5f, 0.003f)
        || std::abs(startChoke - beforeChoke) > 0.015f
        || !(midChoke > 0.0f && midChoke < startChoke)
        || std::abs(endChoke) > 0.003f)
    { fixture.deleteFile(); return fail(16); }

    // Triggering an empty pad must not choke an audible voice.
    sounding.reset();
    sounding.setPadChokeGroup(2, 1);
    juce::AudioBuffer<float> emptyOutput(2, 256);
    emptyOutput.clear();
    juce::MidiBuffer emptyMidi;
    emptyMidi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)127), 0);
    emptyMidi.addEvent(juce::MidiMessage::noteOn(1, 38, (juce::uint8)127), 100);
    sounding.renderMidi(emptyOutput, emptyMidi);
    if (!near(emptyOutput.getSample(0, 200), 0.5f, 0.003f))
    { fixture.deleteFile(); return fail(17); }
    // With 32 active voices, the 33rd hit must replace the oldest voice.
    // Unique velocities make an incorrect voice-stealing policy measurable.
    sounding.reset();
    sounding.setPadChokeGroup(0, 0);
    sounding.setPadGain(0, 1.0f);
    sounding.setPadGateMode(0, false);
    sounding.setPadEnvelope(0, 0.0f, 0.0f, 1.0f, 8.0f);
    juce::AudioBuffer<float> polyOutput(2, 64);
    juce::MidiBuffer polyMidi;
    for (int velocity = 1; velocity <= 32; ++velocity)
        polyMidi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)velocity), 0);
    polyOutput.clear();
    sounding.renderMidi(polyOutput, polyMidi);
    const float expected32 = 0.5f * (32.0f * 33.0f / 2.0f) / 127.0f;
    if (!near(polyOutput.getSample(0, 10), expected32, 0.02f))
    { fixture.deleteFile(); return fail(18); }

    sounding.reset();
    polyMidi.clear();
    for (int velocity = 1; velocity <= 33; ++velocity)
        polyMidi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)velocity), 0);
    polyOutput.clear();
    sounding.renderMidi(polyOutput, polyMidi);
    const float expectedStolen = 0.5f * ((33.0f * 34.0f / 2.0f) - 1.0f) / 127.0f;
    if (!near(polyOutput.getSample(0, 10), expectedStolen, 0.02f))
    { fixture.deleteFile(); return fail(19); }
    // Replacing a kit while a voice is sounding must not invalidate its audio.
    sounding.reset();
    sounding.setPadGain(0, 1.0f);
    sounding.setPadChokeGroup(0, 0);
    sounding.setPadEnvelope(0, 0.0f, 0.0f, 1.0f, 8.0f);
    juce::AudioBuffer<float> beforeSwap(2, 128);
    beforeSwap.clear();
    sounding.renderMidi(beforeSwap, hit);
    if (!near(beforeSwap.getSample(0, 100), 0.5f, 0.003f))
    { fixture.deleteFile(); return fail(20); }

    // Importing an empty kit replaces pad audio but active voices retain a shared buffer.
    const auto manifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-empty-kit", ".xml");
    {
        juce::XmlElement emptyKit("LibertyDrumKit");
        emptyKit.setAttribute("version", 1);
        if (!emptyKit.writeTo(manifest)) { fixture.deleteFile(); return fail(21); }
    }
    if (!sounding.importPortableKit(manifest))
    { manifest.deleteFile(); fixture.deleteFile(); return fail(22); }
    manifest.deleteFile();
    if (sounding.hasSample(0)) { fixture.deleteFile(); return fail(23); }
    juce::AudioBuffer<float> afterSwap(2, 128);
    afterSwap.clear();
    sounding.renderMidi(afterSwap, juce::MidiBuffer{});
    if (!near(afterSwap.getSample(0, 50), 0.5f, 0.003f))
    { fixture.deleteFile(); return fail(24); }
    // Invalid kit imports must not replace a functioning kit or silence playback.
    LibertyDrumSampler protectedKit;
    protectedKit.prepare(48000.0);
    if (!protectedKit.loadPad(0, fixture)) { fixture.deleteFile(); return fail(25); }
    protectedKit.setPadGain(0, 0.75f);
    const auto badManifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-invalid-kit", ".xml");
    {
        juce::XmlElement invalidKit("LibertyDrumKit");
        auto* pad = invalidKit.createNewChildElement("Pad");
        pad->setAttribute("index", 0);
        pad->setAttribute("file", "missing-sample-does-not-exist.wav");
        if (!invalidKit.writeTo(badManifest)) { fixture.deleteFile(); return fail(26); }
    }
    if (protectedKit.importPortableKit(badManifest))
    { badManifest.deleteFile(); fixture.deleteFile(); return fail(27); }
    badManifest.deleteFile();
    if (!protectedKit.hasSample(0) || !near(protectedKit.getPad(0).gain.load(), 0.75f))
    { fixture.deleteFile(); return fail(28); }
    juce::AudioBuffer<float> retained(2, 128);
    retained.clear();
    protectedKit.renderMidi(retained, hit);
    if (!near(retained.getSample(0, 80), 0.375f, 0.003f))
    { fixture.deleteFile(); return fail(29); }

    // A malformed document must be rejected without touching the live kit.
    const auto malformed = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-malformed-kit", ".xml");
    if (!malformed.replaceWithText("<LibertyDrumKit><Pad"))
    { fixture.deleteFile(); return fail(30); }
    if (protectedKit.importPortableKit(malformed))
    { malformed.deleteFile(); fixture.deleteFile(); return fail(31); }
    malformed.deleteFile();
    if (!protectedKit.hasSample(0) || !near(protectedKit.getPad(0).gain.load(), 0.75f))
    { fixture.deleteFile(); return fail(32); }
    // Duplicate pad indices must be rejected atomically.
    const auto duplicate = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-duplicate-kit", ".xml");
    {
        juce::XmlElement duplicateKit("LibertyDrumKit");
        for (int n = 0; n < 2; ++n)
        {
            auto* pad = duplicateKit.createNewChildElement("Pad");
            pad->setAttribute("index", 0);
            pad->setAttribute("file", fixture.getFullPathName());
        }
        if (!duplicateKit.writeTo(duplicate)) { fixture.deleteFile(); return fail(33); }
    }
    if (protectedKit.importPortableKit(duplicate))
    { duplicate.deleteFile(); fixture.deleteFile(); return fail(34); }
    duplicate.deleteFile();
    if (!protectedKit.hasSample(0) || !near(protectedKit.getPad(0).gain.load(), 0.75f))
    { fixture.deleteFile(); return fail(35); }
    // Reject malformed pad identifiers without altering the loaded kit.
    for (const auto& invalidIndex : { juce::String("abc"), juce::String("-1"),
                                      juce::String("16"), juce::String("0x1"),
                                      juce::String("999999999999999999999999") })
    {
        const auto invalidManifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-bad-index", ".xml");
        juce::XmlElement invalidKit("LibertyDrumKit");
        auto* pad = invalidKit.createNewChildElement("Pad");
        pad->setAttribute("index", invalidIndex);
        pad->setAttribute("file", fixture.getFullPathName());
        if (!invalidKit.writeTo(invalidManifest)) { fixture.deleteFile(); return fail(36); }
        const bool imported = protectedKit.importPortableKit(invalidManifest);
        invalidManifest.deleteFile();
        if (imported || !protectedKit.hasSample(0)
            || !near(protectedKit.getPad(0).gain.load(), 0.75f))
        { fixture.deleteFile(); return fail(37); }
    }
    // Non-finite envelope and gain parameters must not poison the live kit.
    for (const auto& invalidValue : { juce::String("nan"), juce::String("inf"),
                                       juce::String("-inf"), juce::String("1e100") })
    {
        const auto invalidManifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-nonfinite-kit", ".xml");
        juce::XmlElement invalidKit("LibertyDrumKit");
        auto* pad = invalidKit.createNewChildElement("Pad");
        pad->setAttribute("index", 0);
        pad->setAttribute("gain", invalidValue);
        if (!invalidKit.writeTo(invalidManifest)) { fixture.deleteFile(); return fail(38); }
        const bool imported = protectedKit.importPortableKit(invalidManifest);
        invalidManifest.deleteFile();
        if (imported || !protectedKit.hasSample(0)
            || !near(protectedKit.getPad(0).gain.load(), 0.75f))
        { fixture.deleteFile(); return fail(39); }
    }
    // Numeric attributes must parse completely, not silently become zero.
    for (const auto& invalidValue : { juce::String("abc"), juce::String("12xyz"),
                                       juce::String("1.2.3") })
    {
        const auto invalidManifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-malformed-gain", ".xml");
        juce::XmlElement invalidKit("LibertyDrumKit");
        auto* pad = invalidKit.createNewChildElement("Pad");
        pad->setAttribute("index", 0);
        pad->setAttribute("gain", invalidValue);
        if (!invalidKit.writeTo(invalidManifest)) { fixture.deleteFile(); return fail(40); }
        const bool imported = protectedKit.importPortableKit(invalidManifest);
        invalidManifest.deleteFile();
        if (imported || !protectedKit.hasSample(0)
            || !near(protectedKit.getPad(0).gain.load(), 0.75f))
        { fixture.deleteFile(); return fail(41); }
    }
    // Integer-only pad settings must reject invalid and out-of-range values.
    for (const auto& invalid : { std::pair<const char*, const char*> { "chokeGroup", "9" },
                                 { "chokeGroup", "-1" }, { "chokeGroup", "2.5" },
                                 { "gateMode", "2" }, { "gateMode", "true" },
                                 { "chokeGroup", "999999999999999999" },
                                 { "gateMode", "999999999999999999" } })
    {
        const auto invalidManifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-invalid-pad-mode", ".xml");
        juce::XmlElement invalidKit("LibertyDrumKit");
        auto* pad = invalidKit.createNewChildElement("Pad");
        pad->setAttribute("index", 0);
        pad->setAttribute(invalid.first, invalid.second);
        if (!invalidKit.writeTo(invalidManifest)) { fixture.deleteFile(); return fail(42); }
        const bool imported = protectedKit.importPortableKit(invalidManifest);
        invalidManifest.deleteFile();
        if (imported || !protectedKit.hasSample(0)
            || !near(protectedKit.getPad(0).gain.load(), 0.75f))
        { fixture.deleteFile(); return fail(43); }
    }
    // A valid number outside an audio control's supported range is still invalid.
    for (const auto& invalid : { std::pair<const char*, const char*> { "gain", "3" },
                                 { "gain", "-0.1" }, { "pan", "1.5" },
                                 { "pitch", "25" }, { "start", "1" },
                                 { "end", "0" }, { "sustain", "1.1" },
                                 { "attackMs", "-1" }, { "attackMs", "2001" },
                                 { "decayMs", "2001" }, { "releaseMs", "0" },
                                 { "releaseMs", "5001" }, { "chokeFadeMs", "0" },
                                 { "chokeFadeMs", "101" } })
    {
        const auto invalidManifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-out-of-range", ".xml");
        juce::XmlElement invalidKit("LibertyDrumKit");
        auto* pad = invalidKit.createNewChildElement("Pad");
        pad->setAttribute("index", 0);
        pad->setAttribute(invalid.first, invalid.second);
        if (!invalidKit.writeTo(invalidManifest)) { fixture.deleteFile(); return fail(44); }
        const bool imported = protectedKit.importPortableKit(invalidManifest);
        invalidManifest.deleteFile();
        if (imported || !protectedKit.hasSample(0)
            || !near(protectedKit.getPad(0).gain.load(), 0.75f))
        { fixture.deleteFile(); return fail(45); }
    }
    // Individually valid trim endpoints must also define a usable interval.
    for (const auto& trim : { std::pair<double, double> { 0.8, 0.4 },
                              { 0.5, 0.5 }, { 0.50, 0.505 } })
    {
        const auto invalidManifest = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-invalid-trim", ".xml");
        juce::XmlElement invalidKit("LibertyDrumKit");
        auto* pad = invalidKit.createNewChildElement("Pad");
        pad->setAttribute("index", 0);
        pad->setAttribute("start", trim.first);
        pad->setAttribute("end", trim.second);
        if (!invalidKit.writeTo(invalidManifest)) { fixture.deleteFile(); return fail(46); }
        const bool imported = protectedKit.importPortableKit(invalidManifest);
        invalidManifest.deleteFile();
        if (imported || !protectedKit.hasSample(0)
            || !near(protectedKit.getPad(0).gain.load(), 0.75f))
        { fixture.deleteFile(); return fail(47); }
    }
    // Atomic multi-pad import: a valid first pad must not be committed if
    // a later pad is malformed. Preserve all existing pad settings and audio.
    const auto partial = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-partial-kit", ".xml");
    {
        juce::XmlElement kit("LibertyDrumKit");
        auto* first = kit.createNewChildElement("Pad");
        first->setAttribute("index", 0);
        first->setAttribute("file", fixture.getFullPathName());
        first->setAttribute("gain", 0.25);
        auto* second = kit.createNewChildElement("Pad");
        second->setAttribute("index", 1);
        second->setAttribute("file", "missing-audio-file.wav");
        if (!kit.writeTo(partial)) { fixture.deleteFile(); return fail(48); }
    }
    const bool partialImported = protectedKit.importPortableKit(partial);
    partial.deleteFile();
    if (partialImported || !protectedKit.hasSample(0)
        || !near(protectedKit.getPad(0).gain.load(), 0.75f))
    { fixture.deleteFile(); return fail(49); }
    juce::AudioBuffer<float> stillWorking(2, 128);
    stillWorking.clear();
    protectedKit.reset();
    protectedKit.renderMidi(stillWorking, hit);
    if (!near(stillWorking.getSample(0, 80), 0.375f, 0.003f))
    { fixture.deleteFile(); return fail(50); }
    // A later pad with an invalid audio setting must also abort the whole
    // import, even if the preceding pad was valid and changed its gain.
    const auto invalidSecond = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-invalid-second-pad", ".xml");
    {
        juce::XmlElement kit("LibertyDrumKit");
        auto* first = kit.createNewChildElement("Pad");
        first->setAttribute("index", 0);
        first->setAttribute("file", fixture.getFullPathName());
        first->setAttribute("gain", 0.25);
        auto* second = kit.createNewChildElement("Pad");
        second->setAttribute("index", 1);
        second->setAttribute("gain", "not-a-number");
        if (!kit.writeTo(invalidSecond)) { fixture.deleteFile(); return fail(51); }
    }
    const bool invalidSecondImported = protectedKit.importPortableKit(invalidSecond);
    invalidSecond.deleteFile();
    if (invalidSecondImported || !protectedKit.hasSample(0)
        || !near(protectedKit.getPad(0).gain.load(), 0.75f))
    { fixture.deleteFile(); return fail(52); }
    // Portable kit round-trip must preserve sample data and pad controls.
    const auto exportFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-roundtrip", "");
    if (!exportFolder.createDirectory()) { fixture.deleteFile(); return fail(53); }
    const auto exportedManifest = exportFolder.getChildFile("roundtrip.xml");
    LibertyDrumSampler exportSource;
    exportSource.prepare(48000.0);
    if (!exportSource.loadPad(0, fixture)) { exportFolder.deleteRecursively(); fixture.deleteFile(); return fail(54); }
    exportSource.setPadGain(0, 0.8f);
    exportSource.setPadPan(0, -0.25f);
    exportSource.setPadPitch(0, 5.0f);
    exportSource.setPadChokeGroup(0, 2);
    exportSource.setPadChokeFade(0, 18.0f);
    exportSource.setPadGateMode(0, true);
    exportSource.setPadEnvelope(0, 0.0f, 0.0f, 1.0f, 80.0f);
    if (!exportSource.exportPortableKit(exportedManifest)
        || !exportedManifest.existsAsFile())
    { exportFolder.deleteRecursively(); fixture.deleteFile(); return fail(55); }
    LibertyDrumSampler importedRoundtrip;
    importedRoundtrip.prepare(48000.0);
    if (!importedRoundtrip.importPortableKit(exportedManifest)
        || !importedRoundtrip.hasSample(0))
    { exportFolder.deleteRecursively(); fixture.deleteFile(); return fail(56); }
    const auto& roundtripPad = importedRoundtrip.getPad(0);
    if (!near(roundtripPad.gain.load(), 0.8f)
        || !near(roundtripPad.pan.load(), -0.25f)
        || !near(roundtripPad.pitchSemitones.load(), 5.0f)
        || roundtripPad.chokeGroup.load() != 2
        || !near(roundtripPad.chokeFadeMs.load(), 18.0f)
        || !roundtripPad.gateMode.load()
        || !near(roundtripPad.releaseMs.load(), 80.0f))
    { exportFolder.deleteRecursively(); fixture.deleteFile(); return fail(57); }
    importedRoundtrip.reset();
    juce::AudioBuffer<float> roundtripAudio(2, 128);
    roundtripAudio.clear();
    importedRoundtrip.renderMidi(roundtripAudio, hit);
    if (std::abs(roundtripAudio.getSample(0, 80)) < 0.01f)
    { exportFolder.deleteRecursively(); fixture.deleteFile(); return fail(58); }
    // A portable kit must survive moving its entire folder, because the
    // manifest references samples relative to its own location.
    const auto relocatedFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-relocated-kit", "");
    if (!exportFolder.moveFileTo(relocatedFolder))
    { exportFolder.deleteRecursively(); fixture.deleteFile(); return fail(59); }
    const auto relocatedManifest = relocatedFolder.getChildFile("roundtrip.xml");
    LibertyDrumSampler relocatedKit;
    relocatedKit.prepare(48000.0);
    if (!relocatedKit.importPortableKit(relocatedManifest)
        || !relocatedKit.hasSample(0)
        || !near(relocatedKit.getPad(0).gain.load(), 0.8f)
        || !near(relocatedKit.getPad(0).pan.load(), -0.25f))
    { relocatedFolder.deleteRecursively(); fixture.deleteFile(); return fail(60); }
    juce::AudioBuffer<float> relocatedAudio(2, 128);
    relocatedAudio.clear();
    relocatedKit.renderMidi(relocatedAudio, hit);
    if (std::abs(relocatedAudio.getSample(0, 80)) < 0.01f)
    { relocatedFolder.deleteRecursively(); fixture.deleteFile(); return fail(61); }
    relocatedFolder.deleteRecursively();
    // Multiple pads must receive unique sample destinations and round-trip.
    const auto multiFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-multipad-export", "");
    if (!multiFolder.createDirectory()) { fixture.deleteFile(); return fail(62); }
    const auto secondFixture = multiFolder.getChildFile("another-sample.wav");
    if (!fixture.copyFileTo(secondFixture))
    { multiFolder.deleteRecursively(); fixture.deleteFile(); return fail(63); }
    LibertyDrumSampler multiSource;
    multiSource.prepare(48000.0);
    if (!multiSource.loadPad(0, fixture) || !multiSource.loadPad(1, secondFixture))
    { multiFolder.deleteRecursively(); fixture.deleteFile(); return fail(64); }
    multiSource.setPadGain(0, 0.6f);
    multiSource.setPadGain(1, 0.9f);
    const auto multiManifest = multiFolder.getChildFile("multi.xml");
    if (!multiSource.exportPortableKit(multiManifest))
    { multiFolder.deleteRecursively(); fixture.deleteFile(); return fail(65); }
    const auto sampleDir = multiFolder.getChildFile("multi_samples");
    if (!sampleDir.getChildFile("pad_01.wav").existsAsFile()
        || !sampleDir.getChildFile("pad_02.wav").existsAsFile())
    { multiFolder.deleteRecursively(); fixture.deleteFile(); return fail(66); }
    LibertyDrumSampler multiImported;
    multiImported.prepare(48000.0);
    if (!multiImported.importPortableKit(multiManifest)
        || !multiImported.hasSample(0) || !multiImported.hasSample(1)
        || !near(multiImported.getPad(0).gain.load(), 0.6f)
        || !near(multiImported.getPad(1).gain.load(), 0.9f))
    { multiFolder.deleteRecursively(); fixture.deleteFile(); return fail(67); }
    multiFolder.deleteRecursively();
    // A missing source sample must fail export without publishing a manifest.
    const auto missingFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-missing-export", "");
    if (!missingFolder.createDirectory()) { fixture.deleteFile(); return fail(68); }
    const auto transientSample = missingFolder.getChildFile("transient.wav");
    if (!fixture.copyFileTo(transientSample))
    { missingFolder.deleteRecursively(); fixture.deleteFile(); return fail(69); }
    LibertyDrumSampler missingSource;
    missingSource.prepare(48000.0);
    if (!missingSource.loadPad(0, transientSample))
    { missingFolder.deleteRecursively(); fixture.deleteFile(); return fail(70); }
    transientSample.deleteFile();
    const auto missingManifest = missingFolder.getChildFile("should-not-exist.xml");
    if (missingSource.exportPortableKit(missingManifest)
        || missingManifest.existsAsFile())
    { missingFolder.deleteRecursively(); fixture.deleteFile(); return fail(71); }
    missingFolder.deleteRecursively();
    // If the second source disappears, the staged copy for the first pad
    // must be removed and no manifest should be published.
    const auto stagedFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-staged-rollback", "");
    if (!stagedFolder.createDirectory()) { fixture.deleteFile(); return fail(72); }
    const auto disappearing = stagedFolder.getChildFile("disappearing.wav");
    if (!fixture.copyFileTo(disappearing))
    { stagedFolder.deleteRecursively(); fixture.deleteFile(); return fail(73); }
    LibertyDrumSampler stagedSource;
    stagedSource.prepare(48000.0);
    if (!stagedSource.loadPad(0, fixture) || !stagedSource.loadPad(1, disappearing))
    { stagedFolder.deleteRecursively(); fixture.deleteFile(); return fail(74); }
    disappearing.deleteFile();
    const auto stagedManifest = stagedFolder.getChildFile("staged.xml");
    const auto stagedTemp = stagedFolder.getChildFile("staged_samples")
        .getChildFile("pad_01.wav.tmp");
    if (stagedSource.exportPortableKit(stagedManifest)
        || stagedManifest.existsAsFile() || stagedTemp.existsAsFile())
    { stagedFolder.deleteRecursively(); fixture.deleteFile(); return fail(75); }
    stagedFolder.deleteRecursively();
    // Failed re-export must not overwrite an existing, previously valid manifest.
    const auto preserveFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("liberty-preserve-export", "");
    if (!preserveFolder.createDirectory()) { fixture.deleteFile(); return fail(76); }
    const auto preserveManifest = preserveFolder.getChildFile("kit.xml");
    LibertyDrumSampler preserveSource;
    preserveSource.prepare(48000.0);
    if (!preserveSource.loadPad(0, fixture)
        || !preserveSource.exportPortableKit(preserveManifest))
    { preserveFolder.deleteRecursively(); fixture.deleteFile(); return fail(77); }
    const auto originalManifest = preserveManifest.loadFileAsString();
    const auto disappearingAgain = preserveFolder.getChildFile("vanishing.wav");
    if (!fixture.copyFileTo(disappearingAgain)
        || !preserveSource.loadPad(1, disappearingAgain))
    { preserveFolder.deleteRecursively(); fixture.deleteFile(); return fail(78); }
    disappearingAgain.deleteFile();
    if (preserveSource.exportPortableKit(preserveManifest)
        || preserveManifest.loadFileAsString() != originalManifest)
    { preserveFolder.deleteRecursively(); fixture.deleteFile(); return fail(79); }
    preserveFolder.deleteRecursively();
    // Repeated pad hits restart long samples without stacking their audio.
    LibertyDrumSampler retrigger;
    retrigger.prepare(48000.0);
    if (!retrigger.loadPad(0, fixture)) { fixture.deleteFile(); return fail(80); }
    retrigger.setPadEnvelope(0, 0.0f, 0.0f, 1.0f, 8.0f);
    juce::AudioBuffer<float> firstHit(2, 128), repeatedHit(2, 128);
    firstHit.clear();
    repeatedHit.clear();
    retrigger.auditionPad(0, 1.0f);
    retrigger.processAuditions();
    retrigger.render(firstHit, 0, 128);
    retrigger.auditionPad(0, 1.0f);
    retrigger.processAuditions();
    retrigger.render(repeatedHit, 0, 128);
    if (!near(firstHit.getSample(0, 80), repeatedHit.getSample(0, 80), 0.003f))
    { fixture.deleteFile(); return fail(81); }
    retrigger.stopPad(0);
    juce::AudioBuffer<float> stoppedHit(2, 128);
    stoppedHit.clear();
    retrigger.renderMidi(stoppedHit, juce::MidiBuffer{});
    if (std::abs(stoppedHit.getSample(0, 80)) > 0.003f)
    { fixture.deleteFile(); return fail(82); }
    // Factory hi-hat MIDI 52 must produce an audible semi-open articulation
    // while the ordinary open-hat pad remains mapped to MIDI 40.
    LibertyDrumSampler factoryHats;
    factoryHats.prepare(48000.0);
    if (!factoryHats.loadFactoryKit(0)) { fixture.deleteFile(); return fail(83); }
    if (factoryHats.getPad(4).midiNote != 40
        || !factoryHats.getPad(4).factoryTone.load())
    { fixture.deleteFile(); return fail(84); }
    juce::AudioBuffer<float> semiHat(2, 2048), openHat(2, 2048);
    juce::MidiBuffer semiNote, openNote;
    semiNote.addEvent(juce::MidiMessage::noteOn(1, 52, (juce::uint8)110), 0);
    openNote.addEvent(juce::MidiMessage::noteOn(1, 40, (juce::uint8)110), 0);
    semiHat.clear();
    factoryHats.renderMidi(semiHat, semiNote);
    factoryHats.reset();
    openHat.clear();
    factoryHats.renderMidi(openHat, openNote);
    double semiEnergy = 0.0, openEnergy = 0.0;
    for (int frame = 0; frame < semiHat.getNumSamples(); ++frame)
    {
        const float semi = semiHat.getSample(0, frame);
        const float open = openHat.getSample(0, frame);
        if (!std::isfinite(semi) || !std::isfinite(open))
        { fixture.deleteFile(); return fail(85); }
        if (frame >= 1024)
        {
            semiEnergy += (double)semi * semi;
            openEnergy += (double)open * open;
        }
    }
    if (!(semiEnergy > 0.0 && openEnergy > semiEnergy))
    { fixture.deleteFile(); return fail(86); }
    // Imported pads must never acquire the factory-only MIDI 52 alias.
    LibertyDrumSampler importedHats;
    importedHats.prepare(48000.0);
    if (!importedHats.loadPad(4, fixture))
    { fixture.deleteFile(); return fail(87); }
    juce::AudioBuffer<float> importedAlias(2, 256);
    importedAlias.clear();
    importedHats.renderMidi(importedAlias, semiNote);
    if (!near(importedAlias.getSample(0, 100), 0.0f, 0.0001f))
    { fixture.deleteFile(); return fail(88); }
    // A closed factory hat must fade an already ringing semi-open hat
    // smoothly. Mute the new closed hit to isolate the outgoing voice.
    factoryHats.reset();
    factoryHats.setPadGain(3, 0.0f);
    juce::AudioBuffer<float> pedalFade(2, 2400);
    pedalFade.clear();
    juce::MidiBuffer pedalMidi;
    pedalMidi.addEvent(juce::MidiMessage::noteOn(1, 52, (juce::uint8)127), 0);
    pedalMidi.addEvent(juce::MidiMessage::noteOn(1, 39, (juce::uint8)127), 800);
    factoryHats.renderMidi(pedalFade, pedalMidi);
    double preFadeEnergy = 0.0, midFadeEnergy = 0.0, tailFadeEnergy = 0.0;
    for (int frame = 0; frame < pedalFade.getNumSamples(); ++frame)
    {
        const double value = pedalFade.getSample(0, frame);
        if (!std::isfinite(value)) { fixture.deleteFile(); return fail(89); }
        if (frame >= 700 && frame < 800) preFadeEnergy += value * value;
        if (frame >= 950 && frame < 1050) midFadeEnergy += value * value;
        if (frame >= 1300 && frame < 1400) tailFadeEnergy += value * value;
    }
    if (!(preFadeEnergy > 0.0 && midFadeEnergy > 0.0
          && tailFadeEnergy < midFadeEnergy * 0.01))
    { fixture.deleteFile(); return fail(90); }
    // Opening the factory hat must not choke a closed-hat voice.
    // Compare the closed-only tail with the same hit followed by a
    // silent open-hat trigger; both should retain the same tail.
    factoryHats.reset();
    factoryHats.setPadGain(3, 1.0f);
    factoryHats.setPadGain(4, 0.0f);
    juce::AudioBuffer<float> closedReference(2, 1200), closedThenOpen(2, 1200);
    juce::MidiBuffer closedNote, openAfterClosed;
    closedNote.addEvent(juce::MidiMessage::noteOn(1, 39, (juce::uint8)127), 0);
    openAfterClosed.addEvent(juce::MidiMessage::noteOn(1, 39, (juce::uint8)127), 0);
    openAfterClosed.addEvent(juce::MidiMessage::noteOn(1, 40, (juce::uint8)127), 100);
    closedReference.clear();
    factoryHats.renderMidi(closedReference, closedNote);
    // Reloading the same factory kit resets its deterministic round-robin
    // counters, so both comparisons use the identical closed-hat variation.
    if (!factoryHats.loadFactoryKit(0))
    { fixture.deleteFile(); return fail(93); }
    factoryHats.setPadGain(4, 0.0f);
    // Kit changes queue a stop-all command, consumed on the next render.
    // Flush it before the comparison so the first MIDI hit is not cleared.
    juce::AudioBuffer<float> kitFlush(2, 64);
    kitFlush.clear();
    factoryHats.renderMidi(kitFlush, juce::MidiBuffer{});
    closedThenOpen.clear();
    factoryHats.renderMidi(closedThenOpen, openAfterClosed);
    double referenceEnergy = 0.0, protectedEnergy = 0.0;
    for (int frame = 120; frame < 500; ++frame)
    {
        const double reference = closedReference.getSample(0, frame);
        const double withOpen = closedThenOpen.getSample(0, frame);
        if (!std::isfinite(reference) || !std::isfinite(withOpen))
        { fixture.deleteFile(); return fail(91); }
        referenceEnergy += reference * reference;
        protectedEnergy += withOpen * withOpen;
    }
    // Round-robin variations can change waveforms, but the closed-hat
    // tail must remain audible after an open-hat trigger.
    if (!(referenceEnergy > 1.0e-10
        && protectedEnergy > referenceEnergy * 0.10))
    { fixture.deleteFile(); return fail(92); }
    // The protected closed hat must also retain measurable energy later
    // in its tail, rather than only immediately after the open trigger.
    double laterReferenceEnergy = 0.0, laterProtectedEnergy = 0.0;
    for (int frame = 500; frame < 850; ++frame)
    {
        const double reference = closedReference.getSample(0, frame);
        const double withOpen = closedThenOpen.getSample(0, frame);
        if (!std::isfinite(reference) || !std::isfinite(withOpen))
        { fixture.deleteFile(); return fail(94); }
        laterReferenceEnergy += reference * reference;
        laterProtectedEnergy += withOpen * withOpen;
    }
    if (!(laterReferenceEnergy > 1.0e-12
        && laterProtectedEnergy > laterReferenceEnergy * 0.10))
    { fixture.deleteFile(); return fail(95); }
    // Switching from a factory kit to a custom WAV pad must revoke the
    // factory-only MIDI 52 semi-open articulation immediately.
    factoryHats.reset();
    if (!factoryHats.loadPad(4, fixture))
    { fixture.deleteFile(); return fail(96); }
    if (factoryHats.getPad(4).factoryTone.load())
    { fixture.deleteFile(); return fail(97); }
    // Previous choke tests deliberately muted this pad; restore its gain
    // before asserting that the replacement WAV remains audible.
    factoryHats.setPadGain(4, 1.0f);
    juce::AudioBuffer<float> replacedAlias(2, 256), replacedNormal(2, 256);
    replacedAlias.clear();
    factoryHats.renderMidi(replacedAlias, semiNote);
    factoryHats.reset();
    replacedNormal.clear();
    factoryHats.renderMidi(replacedNormal, openNote);
    double aliasEnergy = 0.0, normalEnergy = 0.0;
    for (int frame = 0; frame < 256; ++frame)
    {
        const double alias = replacedAlias.getSample(0, frame);
        const double normal = replacedNormal.getSample(0, frame);
        if (!std::isfinite(alias) || !std::isfinite(normal))
        { fixture.deleteFile(); return fail(98); }
        aliasEnergy += alias * alias;
        normalEnergy += normal * normal;
    }
    if (!(aliasEnergy < 1.0e-12 && normalEnergy > 1.0e-10))
    { fixture.deleteFile(); return fail(99); }
    // Returning to a factory kit must restore the MIDI 52 articulation
    // after the pad has been replaced with a user WAV.
    if (!factoryHats.loadFactoryKit(0))
    { fixture.deleteFile(); return fail(100); }
    if (!factoryHats.getPad(4).factoryTone.load()
        || factoryHats.getPad(4).midiNote != 40)
    { fixture.deleteFile(); return fail(101); }
    juce::AudioBuffer<float> factoryRestored(2, 1024);
    factoryRestored.clear();
    factoryHats.renderMidi(factoryRestored, semiNote);
    double restoredEnergy = 0.0;
    for (int frame = 0; frame < factoryRestored.getNumSamples(); ++frame)
    {
        const double sample = factoryRestored.getSample(0, frame);
        if (!std::isfinite(sample)) { fixture.deleteFile(); return fail(102); }
        restoredEnergy += sample * sample;
    }
    if (!(restoredEnergy > 1.0e-10))
    { fixture.deleteFile(); return fail(103); }
    // Every factory genre must populate all 16 pads and restore the
    // factory hat choke configuration, regardless of previous user edits.
    LibertyDrumSampler allFactoryKits;
    allFactoryKits.prepare(48000.0);
    for (int kitIndex = 0; kitIndex < 10; ++kitIndex)
    {
        allFactoryKits.setPadChokeGroup(3, 7);
        allFactoryKits.setPadChokeGroup(4, 8);
        allFactoryKits.setPadChokeFade(3, 35.0f);
        if (!allFactoryKits.loadFactoryKit(kitIndex))
        { fixture.deleteFile(); return fail(104); }
        for (int padIndex = 0; padIndex < LibertyDrumSampler::padCount; ++padIndex)
        {
            const auto& factoryPad = allFactoryKits.getPad(padIndex);
            if (!factoryPad.factoryTone.load()
                || std::atomic_load(&factoryPad.audio) == nullptr)
            { fixture.deleteFile(); return fail(105); }
        }
        if (allFactoryKits.getPad(3).chokeGroup.load() != 1
            || allFactoryKits.getPad(4).chokeGroup.load() != 1
            || !near(allFactoryKits.getPad(3).chokeFadeMs.load(), 5.0f)
            || allFactoryKits.getPad(4).midiNote != 40)
        { fixture.deleteFile(); return fail(106); }
        // Factory kit switching queues a stop; flush before triggering.
        juce::AudioBuffer<float> flush(2, 64);
        flush.clear();
        allFactoryKits.renderMidi(flush, juce::MidiBuffer{});
        juce::AudioBuffer<float> factoryPlayback(2, 1024);
        factoryPlayback.clear();
        juce::MidiBuffer factoryKick;
        factoryKick.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)127), 0);
        allFactoryKits.renderMidi(factoryPlayback, factoryKick);
        double playbackEnergy = 0.0;
        for (int frame = 0; frame < factoryPlayback.getNumSamples(); ++frame)
        {
            const double sample = factoryPlayback.getSample(0, frame);
            if (!std::isfinite(sample))
            { fixture.deleteFile(); return fail(107); }
            playbackEnergy += sample * sample;
        }
        if (!(playbackEnergy > 1.0e-10))
        { fixture.deleteFile(); return fail(108); }
        // Exercise every factory pad, not just the kick. Each pad should
        // produce finite, non-silent output with its assigned MIDI note.
        for (int padIndex = 0; padIndex < LibertyDrumSampler::padCount; ++padIndex)
        {
            allFactoryKits.reset();
            juce::AudioBuffer<float> padPlayback(2, 2048);
            padPlayback.clear();
            juce::MidiBuffer padHit;
            const int note = allFactoryKits.getPad(padIndex).midiNote;
            padHit.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8)127), 0);
            allFactoryKits.renderMidi(padPlayback, padHit);
            double padEnergy = 0.0;
            for (int frame = 0; frame < padPlayback.getNumSamples(); ++frame)
            {
                const double sample = padPlayback.getSample(0, frame);
                if (!std::isfinite(sample))
                { fixture.deleteFile(); return fail(109); }
                padEnergy += sample * sample;
            }
            if (!(padEnergy > 1.0e-12))
            { fixture.deleteFile(); return fail(110); }
        }
    }
    // Verify factory velocity response on kick, snare and cymbal.
    // Reloading the same kit before each render resets round-robin tone
    // variation so the comparison isolates the velocity difference.
    for (int instrument : { 0, 1, 12 })
    {
        double energies[2] {};
        for (int level = 0; level < 2; ++level)
        {
            if (!allFactoryKits.loadFactoryKit(0))
            { fixture.deleteFile(); return fail(111); }
            juce::AudioBuffer<float> flush(2, 32);
            flush.clear();
            allFactoryKits.renderMidi(flush, juce::MidiBuffer{});
            juce::AudioBuffer<float> velocityOutput(2, 2048);
            velocityOutput.clear();
            juce::MidiBuffer velocityHit;
            velocityHit.addEvent(juce::MidiMessage::noteOn(
                1, allFactoryKits.getPad(instrument).midiNote,
                (juce::uint8)(level == 0 ? 35 : 120)), 0);
            allFactoryKits.renderMidi(velocityOutput, velocityHit);
            for (int frame = 0; frame < velocityOutput.getNumSamples(); ++frame)
            {
                const double sample = velocityOutput.getSample(0, frame);
                if (!std::isfinite(sample))
                { fixture.deleteFile(); return fail(112); }
                energies[level] += sample * sample;
            }
        }
        if (!(energies[0] > 1.0e-12 && energies[1] > energies[0]))
        { fixture.deleteFile(); return fail(113); }
    }
    // Factory playback must produce valid audio on both stereo channels.
    // Check a representative instrument in each of the ten genres.
    for (int kitIndex = 0; kitIndex < 10; ++kitIndex)
    {
        if (!allFactoryKits.loadFactoryKit(kitIndex))
        { fixture.deleteFile(); return fail(114); }
        juce::AudioBuffer<float> flush(2, 32);
        flush.clear();
        allFactoryKits.renderMidi(flush, juce::MidiBuffer{});
        juce::AudioBuffer<float> stereoOutput(2, 2048);
        stereoOutput.clear();
        juce::MidiBuffer stereoHit;
        stereoHit.addEvent(juce::MidiMessage::noteOn(
            1, allFactoryKits.getPad(0).midiNote, (juce::uint8)100), 0);
        allFactoryKits.renderMidi(stereoOutput, stereoHit);
        double channelEnergy[2] {};
        for (int channel = 0; channel < 2; ++channel)
            for (int frame = 0; frame < stereoOutput.getNumSamples(); ++frame)
            {
                const double sample = stereoOutput.getSample(channel, frame);
                if (!std::isfinite(sample))
                { fixture.deleteFile(); return fail(115); }
                channelEnergy[channel] += sample * sample;
            }
        if (!(channelEnergy[0] > 1.0e-12 && channelEnergy[1] > 1.0e-12))
        { fixture.deleteFile(); return fail(116); }
    }
    // Verify that the pad pan control routes factory playback toward
    // the requested stereo side rather than only checking both outputs.
    if (!allFactoryKits.loadFactoryKit(0))
    { fixture.deleteFile(); return fail(117); }
    juce::AudioBuffer<float> panFlush(2, 64);
    panFlush.clear();
    allFactoryKits.renderMidi(panFlush, juce::MidiBuffer{});
    for (int side = 0; side < 2; ++side)
    {
        allFactoryKits.reset();
        allFactoryKits.setPadPan(0, side == 0 ? -1.0f : 1.0f);
        juce::AudioBuffer<float> panOutput(2, 2048);
        panOutput.clear();
        juce::MidiBuffer panHit;
        panHit.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)110), 0);
        allFactoryKits.renderMidi(panOutput, panHit);
        double energy[2] {};
        for (int channel = 0; channel < 2; ++channel)
            for (int frame = 0; frame < panOutput.getNumSamples(); ++frame)
            {
                const double sample = panOutput.getSample(channel, frame);
                if (!std::isfinite(sample))
                { fixture.deleteFile(); return fail(118); }
                energy[channel] += sample * sample;
            }
        if (!(energy[side] > energy[1 - side] && energy[side] > 1.0e-12))
        { fixture.deleteFile(); return fail(119); }
    }
    // Pad gain must affect the audible factory signal, independently
    // of the velocity-sensitive timbre processing.
    double gainEnergy[2] {};
    for (int level = 0; level < 2; ++level)
    {
        if (!allFactoryKits.loadFactoryKit(0))
        { fixture.deleteFile(); return fail(120); }
        allFactoryKits.setPadGain(0, level == 0 ? 0.25f : 1.0f);
        juce::AudioBuffer<float> gainFlush(2, 64);
        gainFlush.clear();
        allFactoryKits.renderMidi(gainFlush, juce::MidiBuffer{});
        juce::AudioBuffer<float> gainOutput(2, 2048);
        gainOutput.clear();
        juce::MidiBuffer gainHit;
        gainHit.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)100), 0);
        allFactoryKits.renderMidi(gainOutput, gainHit);
        for (int frame = 0; frame < gainOutput.getNumSamples(); ++frame)
        {
            const double sample = gainOutput.getSample(0, frame);
            if (!std::isfinite(sample))
            { fixture.deleteFile(); return fail(121); }
            gainEnergy[level] += sample * sample;
        }
    }
    if (!(gainEnergy[0] > 1.0e-12 && gainEnergy[1] > gainEnergy[0]))
    { fixture.deleteFile(); return fail(122); }
    // Reset must silence a sustained factory cymbal immediately,
    // including after the voice has already started rendering.
    if (!allFactoryKits.loadFactoryKit(0))
    { fixture.deleteFile(); return fail(123); }
    juce::AudioBuffer<float> resetFlush(2, 64);
    resetFlush.clear();
    allFactoryKits.renderMidi(resetFlush, juce::MidiBuffer{});
    juce::AudioBuffer<float> cymbalBeforeReset(2, 512);
    cymbalBeforeReset.clear();
    juce::MidiBuffer cymbalHit;
    cymbalHit.addEvent(juce::MidiMessage::noteOn(
        1, allFactoryKits.getPad(12).midiNote, (juce::uint8)120), 0);
    allFactoryKits.renderMidi(cymbalBeforeReset, cymbalHit);
    double cymbalEnergy = 0.0;
    for (int frame = 0; frame < cymbalBeforeReset.getNumSamples(); ++frame)
    {
        const double sample = cymbalBeforeReset.getSample(0, frame);
        if (!std::isfinite(sample))
        { fixture.deleteFile(); return fail(124); }
        cymbalEnergy += sample * sample;
    }
    if (!(cymbalEnergy > 1.0e-12))
    { fixture.deleteFile(); return fail(125); }
    allFactoryKits.reset();
    juce::AudioBuffer<float> cymbalAfterReset(2, 1024);
    cymbalAfterReset.clear();
    allFactoryKits.renderMidi(cymbalAfterReset, juce::MidiBuffer{});
    for (int channel = 0; channel < 2; ++channel)
        for (int frame = 0; frame < cymbalAfterReset.getNumSamples(); ++frame)
            if (!std::isfinite(cymbalAfterReset.getSample(channel, frame))
                || std::abs(cymbalAfterReset.getSample(channel, frame)) > 1.0e-8f)
            { fixture.deleteFile(); return fail(126); }
    // New recorded CC0 factory kits: all ten must preserve their distinct sound
    // mapping and be reconstructible from the portable kit manifest alone.
    std::set<std::uint64_t> soundFingerprints;
    for(int style=0;style<10;++style)
    {
        if(!allFactoryKits.loadFactoryKit(style))return fail(151);
        if(allFactoryKits.getFactoryKit()!=style)return fail(152);
        std::uint64_t fingerprint=1469598103934665603ULL;
        for(int padIndex:{0,1,3,10})
        {
            const auto audio=std::atomic_load(&allFactoryKits.getPad(padIndex).audio);
            if(!audio||audio->getNumSamples()<300)return fail(153);
            fingerprint^=(std::uint64_t)audio->getNumSamples();
            fingerprint*=1099511628211ULL;
            for(int k=0;k<300;++k)
            {
                const int n=(k*audio->getNumSamples()/300);
                const float sample=audio->getSample(0,n);
                if(!std::isfinite(sample)||std::abs(sample)>.98f)return fail(154);
                const auto quantized=(std::int32_t)std::llround(sample*32768.f);
                fingerprint^=(std::uint32_t)quantized;
                fingerprint*=1099511628211ULL;
            }
        }
        if(!soundFingerprints.insert(fingerprint).second)return fail(155);
        auto manifest=allFactoryKits.createKitXml();
        if(!manifest||manifest->getIntAttribute("factoryKit",-1)!=style)return fail(156);
        LibertyDrumSampler fromManifest;
        fromManifest.prepare(48000.);
        if(!fromManifest.restoreKitXml(*manifest)||!fromManifest.hasSample(0)
            ||fromManifest.getFactoryKit()!=style)return fail(157);
    }
    // Saved presets retain their original ID; direct editing changes the
    // selected identity to CUSTOM without ever altering the factory library.
    for(int style=0;style<10;++style)
        for(int groove=0;groove<10;++groove)
        {
            if(!allFactoryKits.loadFactoryPattern(style,groove))return fail(158);
            if(allFactoryKits.getActivePatternPreset()!=style*10+groove)return fail(159);
            const auto notes=allFactoryKits.patternMidiNotes();
            if(notes.empty())return fail(160);
            auto saved=allFactoryKits.createKitXml();
            LibertyDrumSampler restoredPreset;
            restoredPreset.prepare(48000.);
            if(!restoredPreset.restoreKitXml(*saved)
                ||restoredPreset.getActivePatternPreset()!=style*10+groove
                ||restoredPreset.patternMidiNotes().size()!=notes.size())return fail(161);
        }
    allFactoryKits.setPatternVelocity(0,2,94);
    if(allFactoryKits.getActivePatternPreset()!=-1)return fail(162);

    // Physical MIDI Learn: note and CC, exact channel matching, duplicate
    // bindings removed, persistence across factory kit and portable manifest.
    LibertyDrumSampler mapped;
    mapped.prepare(48000.);
    if(!mapped.setPadMidiLearn(2,1,3,64)||
       mapped.getPadMidiLearn(2)!=LibertyDrumSampler::packMidiLearn(1,3,64))
        return fail(201);
    if(!mapped.routeLearnedMidi(juce::MidiMessage::noteOn(3,64,(juce::uint8)111))||
        mapped.routeLearnedMidi(juce::MidiMessage::noteOn(4,64,(juce::uint8)111)))
        return fail(202);
    if(!mapped.setPadMidiLearn(1,1,3,64)||mapped.getPadMidiLearn(2)!=0)
        return fail(203);
    if(!mapped.setPadMidiLearn(4,2,10,39)||
       !mapped.routeLearnedMidi(juce::MidiMessage::controllerEvent(10,39,127))||
       !mapped.routeLearnedMidi(juce::MidiMessage::controllerEvent(10,39,0)))
        return fail(204);
    if(!mapped.loadFactoryKit(9)||mapped.getPadMidiLearn(4)==0)return fail(205);
    auto savedMidiLearn=mapped.createKitXml();
    LibertyDrumSampler restoredLearn;restoredLearn.prepare(48000.);
    if(!restoredLearn.restoreKitXml(*savedMidiLearn)||
        restoredLearn.getPadMidiLearn(4)!=mapped.getPadMidiLearn(4)||
        restoredLearn.getPadMidiLearn(1)!=mapped.getPadMidiLearn(1))
        return fail(206);
    restoredLearn.clearPadMidiLearn(4);
    if(restoredLearn.getPadMidiLearn(4)!=0||
        restoredLearn.routeLearnedMidi(juce::MidiMessage::controllerEvent(10,39,127)))
        return fail(207);
    if(mapped.setPadMidiLearn(0,2,17,0)||
       mapped.setPadMidiLearn(0,1,1,128)||
       mapped.setPadMidiLearn(-1,1,1,60))return fail(208);
    // Stronger sound QA than merely having non-silent buffers. Each genre
    // ships its own source/tone profile and a curated per-role layer.
    if(LibertyDrumFactory::layer(1,0).source!=nullptr||
       LibertyDrumFactory::layer(3,0).source==nullptr||
       LibertyDrumFactory::layer(9,0).source==nullptr||
       LibertyDrumFactory::layer(5,0).source==nullptr)return fail(209);
    std::set<std::uint64_t> kickToneHashes;
    for(int genre=0;genre<LibertyDrumFactory::styles;++genre)
    {
        if(!mapped.loadFactoryKit(genre))return fail(210);
        const auto sample=std::atomic_load(&mapped.getPad(0).audio);
        if(!sample||sample->getNumSamples()<200)return fail(211);
        float maxPeak=0.f;double energy=0.;
        std::uint64_t hash=1469598103934665603ULL;
        const int length=std::min(sample->getNumSamples(),16000);
        for(int n=0;n<length;++n)
        {
            const float v=sample->getSample(0,n);
            if(!std::isfinite(v))return fail(212);
            maxPeak=std::max(maxPeak,std::abs(v));
            energy+=(double)v*v;
            if(n%41==0){hash^=(std::uint32_t)std::lround(v*32768.f);hash*=1099511628211ULL;}
        }
        if(maxPeak>.882f||energy<.0001)return fail(213);
        kickToneHashes.insert(hash);
    }
    if(kickToneHashes.size()<9)return fail(214);
    fixture.deleteFile();

    std::cout << "Drum Sampler smoke tests passed\\n";
    return 0;
}
