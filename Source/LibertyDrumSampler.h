#pragma once
#include "LibertyDesignSystem.h"
#include "MidiEngine.h"
#include "LibertyDrumPatternLibrary.h"
#include "LibertyDrumFactoryCC0.h"
#include <functional>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_core/juce_core.h>
#include <array>
#include <memory>
#include <vector>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <atomic>

// Liberty Drum Sampler: first milestone, 16 velocity-sensitive one-shot pads.
// Prepare and load on the message thread, then render on the audio thread.
class LibertyDrumSampler final
{
public:
    static constexpr int padCount = 16;
    struct Pad
    {
        juce::String name;
        juce::String sourcePath;
        std::shared_ptr<const juce::AudioBuffer<float>> audio;
        std::atomic<double> sourceRate { 44100.0 };
        std::atomic<float> gain { 1.0f };
        std::atomic<float> pan { 0.0f };
        std::atomic<float> pitchSemitones { 0.0f };
        std::atomic<float> startFraction { 0.0f };
        std::atomic<float> endFraction { 1.0f };
        std::atomic<bool> loopEnabled { false };
        std::atomic<int> colourArgb { (int)0xff253c4a };
        std::atomic<bool> factoryTone { false };
        std::atomic<int> chokeGroup { 0 };
        std::atomic<float> chokeFadeMs { 8.0f };
        std::atomic<bool> gateMode { false };
        std::atomic<float> attackMs { 0.0f }, decayMs { 0.0f }, sustain { 1.0f }, releaseMs { 8.0f };
        int midiNote = 36;
    };
    LibertyDrumSampler()
    {
        for (int i = 0; i < padCount; ++i)
        {
            pads[(size_t)i].name = "Pad " + juce::String(i + 1);
            pads[(size_t)i].midiNote = 36 + i;
        }
        formats.registerBasicFormats();
    }
    void prepare(double rate) noexcept { outputRate = rate > 0 ? rate : 44100.0; reset(); }

    // Message-thread clone. Samples are immutable published PCM: replacement
    // on either pad changes its own shared pointer, never the other kit.
    // Voice pools, auditions, choke state and preview clocks start independently.
    std::shared_ptr<LibertyDrumSampler> cloneForTrack(double rate,bool copyMidiLearn=false) const
    {
        auto copy=std::make_shared<LibertyDrumSampler>();
        copy->prepare(rate);
        for(size_t i=0;i<padCount;++i)
        {
            const auto& src=pads[i];auto& dst=copy->pads[i];
            dst.name=src.name;dst.sourcePath=src.sourcePath;dst.midiNote=src.midiNote;
            std::atomic_store(&dst.audio,std::atomic_load(&src.audio));
            dst.sourceRate.store(src.sourceRate.load());dst.gain.store(src.gain.load());
            dst.pan.store(src.pan.load());dst.pitchSemitones.store(src.pitchSemitones.load());
            dst.startFraction.store(src.startFraction.load());dst.endFraction.store(src.endFraction.load());
            dst.loopEnabled.store(src.loopEnabled.load());dst.colourArgb.store(src.colourArgb.load());
            dst.factoryTone.store(src.factoryTone.load());dst.chokeGroup.store(src.chokeGroup.load());
            dst.chokeFadeMs.store(src.chokeFadeMs.load());dst.gateMode.store(src.gateMode.load());
            dst.attackMs.store(src.attackMs.load());dst.decayMs.store(src.decayMs.load());
            dst.sustain.store(src.sustain.load());dst.releaseMs.store(src.releaseMs.load());
            if(copyMidiLearn)copy->midiLearnBindings[i].store(midiLearnBindings[i].load());
        }
        for(size_t n=0;n<patternCells.size();++n)copy->patternCells[n].store(patternCells[n].load());
        copy->patternTempo.store(patternTempo.load());
        copy->currentFactoryKit.store(currentFactoryKit.load());
        copy->activePatternPreset.store(activePatternPreset.load());
        return copy;
    }
    // UI threads queue auditions; the audio callback owns the voices.
    void auditionPad(int index, float velocity = 1.0f) noexcept
    {
        if (index >= 0 && index < padCount)
        {
            pendingVelocity[(size_t)index].store(juce::jlimit(0.0f, 1.0f, velocity), std::memory_order_relaxed);
            pendingTriggers.fetch_or(static_cast<unsigned int>(1u << index), std::memory_order_release);
        }
    }
    void stopPad(int index) noexcept
    {
        if (index >= 0 && index < padCount)
        {
            pendingTriggers.fetch_and(~(1u << index), std::memory_order_acq_rel);
            pendingStops.fetch_or(1u << index, std::memory_order_release);
        }
    }
    void processAuditions() noexcept
    {
        if (pendingStopAll.exchange(false, std::memory_order_acq_rel))
        {
            pendingTriggers.store(0, std::memory_order_release);
            for (auto& voice : voices)
            {
                voice.active = false;
                voice.audio.reset();
            }
            for (auto& position : playbackPositions)
                position.store(-1.0f, std::memory_order_relaxed);
        }
        const auto stops = pendingStops.exchange(0, std::memory_order_acquire);
        for (auto& voice : voices)
            if (voice.active && (stops & (1u << voice.pad)) != 0)
            {
                voice.active = false;
                voice.audio.reset();
            }
        const auto triggered = pendingTriggers.exchange(0, std::memory_order_acquire);
        for (int i = 0; i < padCount; ++i)
            if ((triggered & (1u << i)) != 0)
                noteOn(36 + i, pendingVelocity[(size_t)i].load(std::memory_order_relaxed), true);
    }
    void reset() noexcept
    {
        for (auto& voice : voices) voice.active = false;
        for (auto& position : playbackPositions) position.store(-1.0f, std::memory_order_relaxed);
    }
    float getPlaybackPosition(int index) const noexcept
    {
        return index >= 0 && index < padCount
            ? playbackPositions[(size_t)index].load(std::memory_order_relaxed) : -1.0f;
    }
    bool loadPad(int index, const juce::File& file)
    {
        if (index < 0 || index >= padCount || !file.existsAsFile()) return false;
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (!reader || reader->lengthInSamples <= 0 || reader->lengthInSamples > 44100LL * 60 * 5)
            return false;
        juce::AudioBuffer<float> loaded(juce::jlimit(1, 2, (int)reader->numChannels),
                                        (int)reader->lengthInSamples);
        if (!reader->read(&loaded, 0, loaded.getNumSamples(), 0, true, true)) return false;
        auto published = std::make_shared<const juce::AudioBuffer<float>>(std::move(loaded));
        std::atomic_store(&pads[(size_t)index].audio, std::move(published));
        pads[(size_t)index].sourceRate.store(reader->sampleRate);
        pads[(size_t)index].name = file.getFileNameWithoutExtension();
        pads[(size_t)index].sourcePath = file.getFullPathName();
        pads[(size_t)index].factoryTone.store(false);
        return true;
    }
    // 10 style-specific kits made from real CC0 source recordings, drum-machine
    // samples and original synthesised hits. No runtime file/network dependency.
    // Decode and validate all 16 pads before publishing any pad to the audio thread.
    bool loadFactoryKit(int kitIndex)
    {
        if(kitIndex<0||kitIndex>=LibertyDrumFactory::styles)return false;
        std::array<std::shared_ptr<const juce::AudioBuffer<float>>,padCount> decoded{};
        std::array<double,padCount> rates{};
        for(int i=0;i<padCount;++i)
        {
            decoded[(size_t)i]=LibertyDrumFactory::render(formats,kitIndex,i,rates[(size_t)i]);
            if(!decoded[(size_t)i]||rates[(size_t)i]<8000.)return false;
        }
        static constexpr const char* instruments[16]={
            "KICK","SNARE","CLAP","CLOSED HAT","OPEN HAT","LOW TOM","MID TOM",
            "HIGH TOM","RIM","SHAKER","PERC 1","PERC 2","CRASH","RIDE","FX","SUB KICK"
        };
        for(int i=0;i<padCount;++i)
        {
            auto& pad=pads[(size_t)i];
            std::atomic_store(&pad.audio,std::move(decoded[(size_t)i]));
            pad.sourceRate.store(rates[(size_t)i]);
            pad.name=instruments[i];
            if(kitIndex==7)
            {
                static constexpr const char* names[]={
                    "CONGA LOW","BONGO HIGH","HAND CLAP","RIQ SHAKER","TAMBOURINE",
                    "CONGA LOW","CONGA","BONGO HIGH","CLAVES","SHAKER",
                    "BONGO LOW","CONGA","CRASH","TAMBOURINE","GONG","SUB BASS"};
                pad.name=names[i];
            }
            else if(kitIndex==9)
            {
                static constexpr const char* names[]={
                    "808 LONG","TRAP SNARE","CLAP 808","CLOSED HAT","OPEN HAT",
                    "808 TOM","TOM LOW","TOM HIGH","RIM","HAT ANALOG",
                    "COWBELL","CLAVES","CRASH","RIDE","BOOM FX","808 PUNCH"};
                pad.name=names[i];
            }
            else if(kitIndex==5&&i==1)pad.name="CROSS STICK";
            else if(kitIndex==3&&i==15)pad.name="HARD DOUBLE KICK";
            pad.sourcePath.clear();
            pad.factoryTone.store(true); // Preserve factory MIDI 52 semi-open hats and 4-hit articulations.
            pad.gain.store(1.f);pad.pan.store(0.f);pad.pitchSemitones.store(0.f);
            pad.startFraction.store(0.f);pad.endFraction.store(1.f);
            pad.loopEnabled.store(false);
            pad.chokeGroup.store(i==3||i==4?1:0);
            pad.chokeFadeMs.store(i==3?5.f:8.f);
            pad.gateMode.store(false);
            pad.attackMs.store(0.f);pad.decayMs.store(0.f);
            pad.sustain.store(1.f);pad.releaseMs.store(8.f);
            pad.colourArgb.store((int)(i<3?0xffbb5147u:
                i<5?0xffd8a343u:i<8?0xff3b91a8u:i<12?0xff7c65bbu:0xff477a67u));
        }
        currentFactoryKit.store(kitIndex,std::memory_order_release);
        for(auto& counter:factoryHitCounters)counter.store(0u,std::memory_order_relaxed);
        stopAllPads();
        return true;
    }
    int getFactoryKit() const noexcept{return currentFactoryKit.load(std::memory_order_acquire);}

    // External MIDI controller mappings are distinct from the fixed native
    // 36..51 pattern pitches; only hardware messages use the learned binding.
    static std::uint32_t packMidiLearn(int kind,int channel,int number) noexcept
    {
        if((kind!=1&&kind!=2)||channel<1||channel>16||number<0||number>127)return 0;
        return (std::uint32_t)((kind<<16)|(channel<<8)|number);
    }
    bool setPadMidiLearn(int pad,int kind,int channel,int number) noexcept
    {
        if(pad<0||pad>=padCount)return false;
        const auto binding=packMidiLearn(kind,channel,number);
        if(binding==0)return false;
        for(int i=0;i<padCount;++i)if(i!=pad &&
            midiLearnBindings[(size_t)i].load(std::memory_order_acquire)==binding)
        {
            midiLearnBindings[(size_t)i].store(0,std::memory_order_release);
            midiCcHigh[(size_t)i].store(false,std::memory_order_release);
        }
        midiCcHigh[(size_t)pad].store(false,std::memory_order_release);
        midiLearnBindings[(size_t)pad].store(binding,std::memory_order_release);
        return true;
    }
    void clearPadMidiLearn(int pad) noexcept
    {
        if(pad<0||pad>=padCount)return;
        midiLearnBindings[(size_t)pad].store(0,std::memory_order_release);
        midiCcHigh[(size_t)pad].store(false,std::memory_order_release);
    }
    std::uint32_t getPadMidiLearn(int pad) const noexcept
    {
        return pad>=0&&pad<padCount?
            midiLearnBindings[(size_t)pad].load(std::memory_order_acquire):0;
    }
    // Called by the MIDI input thread. Only atomic triggers are published:
    // voices, pitch and sample buffers remain owned by the audio callback.
    bool routeLearnedMidi(const juce::MidiMessage& msg) noexcept
    {
        const bool note=msg.isNoteOnOrOff(),cc=msg.isController();
        if(!note&&!cc)return false;
        const auto binding=packMidiLearn(cc?2:1,msg.getChannel(),
            cc?msg.getControllerNumber():msg.getNoteNumber());
        bool consumed=false;
        for(int i=0;i<padCount;++i)
        {
            if(midiLearnBindings[(size_t)i].load(std::memory_order_acquire)!=binding)continue;
            consumed=true;
            if(cc)
            {
                // CC buttons trigger only once on the low->high crossing,
                // unlike continuous knobs that otherwise repeat each block.
                const bool high=msg.getControllerValue()>=64;
                const bool last=midiCcHigh[(size_t)i].exchange(high,std::memory_order_acq_rel);
                if(high&&!last)auditionPad(i,(float)msg.getControllerValue()/127.f);
                if(!high&&last&&pads[(size_t)i].gateMode.load())stopPad(i);
            }
            else if(msg.isNoteOn())auditionPad(i,msg.getFloatVelocity());
            else if(msg.isNoteOff()&&pads[(size_t)i].gateMode.load())stopPad(i);
        }
        return consumed;
    }

    // Pattern Studio: one bar, 16 instruments, 16 quantised steps.
    // The UI publishes individual velocity cells atomically. Playback ticks
    // and all sample voices remain exclusively on the audio thread.
    static constexpr int patternSteps=16;
    void setPatternVelocity(int pad,int step,int velocity) noexcept
    {
        if(pad<0||pad>=padCount||step<0||step>=patternSteps)return;
        patternCells[(size_t)(pad*patternSteps+step)].store(
            (unsigned char)juce::jlimit(0,127,velocity),std::memory_order_release);
        activePatternPreset.store(-1,std::memory_order_release);
    }
    int getPatternVelocity(int pad,int step) const noexcept
    {
        if(pad<0||pad>=padCount||step<0||step>=patternSteps)return 0;
        return patternCells[(size_t)(pad*patternSteps+step)].load(std::memory_order_acquire);
    }
    bool hasPatternNotes() const noexcept
    {
        for(int pad=0;pad<padCount;++pad)
            for(int step=0;step<patternSteps;++step)
                if(getPatternVelocity(pad,step)>0)return true;
        return false;
    }
    void clearPattern() noexcept
    {
        activePatternPreset.store(-1,std::memory_order_release);
        for(auto& cell:patternCells)cell.store(0,std::memory_order_release);
    }
    bool loadFactoryPattern(int style,int variation) noexcept
    {
        if(style<0||style>=LibertyDrumPatterns::styleCount||
           variation<0||variation>=LibertyDrumPatterns::variationsPerStyle)return false;
        const auto notes=LibertyDrumPatterns::make(style,variation);
        for(std::size_t i=0;i<notes.size();++i)
            patternCells[i].store(notes[i],std::memory_order_release);
        activePatternPreset.store(style*10+variation,std::memory_order_release);
        return true;
    }
    int getActivePatternPreset() const noexcept
    {
        return activePatternPreset.load(std::memory_order_acquire);
    }
    void loadStarterPattern() noexcept{loadFactoryPattern(0,0);}
    static constexpr int factoryPatternCount=100;
    void setPatternTempo(double bpm) noexcept
    {
        if(std::isfinite(bpm))patternTempo.store(juce::jlimit(30.,300.,bpm),std::memory_order_release);
    }
    double getPatternTempo() const noexcept{return patternTempo.load(std::memory_order_acquire);}
    void stopAllPads() noexcept
    {
        pendingTriggers.store(0,std::memory_order_release);
        pendingStopAll.store(true,std::memory_order_release);
    }
    void setPatternPreviewPlaying(bool playing) noexcept
    {
        if(previewPlaying.exchange(playing,std::memory_order_acq_rel)!=playing)
            previewEpoch.fetch_add(1,std::memory_order_acq_rel);
        if(!playing)previewStepVisual.store(-1,std::memory_order_release);
    }
    bool isPatternPreviewPlaying() const noexcept{return previewPlaying.load(std::memory_order_acquire);}
    int getPatternPreviewStep() const noexcept{return previewStepVisual.load(std::memory_order_acquire);}
    void allowPatternPreview(bool allowed) noexcept
    {
        // When ARRANGE starts, end the isolated preview and its old tails
        // before the first native-instrument MIDI notes are processed.
        if(!allowed && previewPlaying.load(std::memory_order_acquire))
        {
            setPatternPreviewPlaying(false);
            stopAllPads();
        }
    }
    // Native MIDI clip, not a graphic/placeholder clip. Render only on UI thread.
    std::vector<MidiEngine::NoteEvent> patternMidiNotes() const
    {
        std::vector<MidiEngine::NoteEvent> notes;
        notes.reserve(padCount*patternSteps);
        constexpr auto ticksPerStep=MidiEngine::ticksPerQuarterNote/4;
        for(int step=0;step<patternSteps;++step)
            for(int pad=0;pad<padCount;++pad)
            {
                const int v=getPatternVelocity(pad,step);
                if(v<=0)continue;
                MidiEngine::NoteEvent note;
                note.startTick=(std::int64_t)step*ticksPerStep;
                note.lengthTicks=ticksPerStep;
                note.pitch=(std::uint8_t)(36+pad);
                note.velocity=(std::uint8_t)v;
                note.channel=1;
                notes.push_back(note);
            }
        return notes;
    }
    static constexpr std::int64_t patternLengthTicks=MidiEngine::ticksPerQuarterNote*4;

    // Serializable kit description; sample audio remains in external WAV/AIFF files.
    std::unique_ptr<juce::XmlElement> createKitXml() const
    {
        auto kit = std::make_unique<juce::XmlElement>("LibertyDrumKit");
        kit->setAttribute("version", 2);
        kit->setAttribute("factoryKit",getFactoryKit());
        for (int i = 0; i < padCount; ++i)
        {
            const auto& pad = pads[(size_t)i];
            auto* node = kit->createNewChildElement("Pad");
            node->setAttribute("index", i);
            node->setAttribute("name", pad.name);
            node->setAttribute("file", pad.sourcePath);
            node->setAttribute("gain", (double)pad.gain.load());
            node->setAttribute("pan", (double)pad.pan.load());
            node->setAttribute("pitch", (double)pad.pitchSemitones.load());
            node->setAttribute("start", (double)pad.startFraction.load());
            node->setAttribute("end", (double)pad.endFraction.load());
            node->setAttribute("loopEnabled", pad.loopEnabled.load() ? 1 : 0);
            node->setAttribute("colour", juce::String::toHexString(pad.colourArgb.load()));
            node->setAttribute("chokeGroup", pad.chokeGroup.load());
            node->setAttribute("chokeFadeMs", (double)pad.chokeFadeMs.load());
            node->setAttribute("gateMode", pad.gateMode.load() ? 1 : 0);
            node->setAttribute("attackMs", (double)pad.attackMs.load());
            node->setAttribute("decayMs", (double)pad.decayMs.load());
            node->setAttribute("sustain", (double)pad.sustain.load());
            node->setAttribute("releaseMs", (double)pad.releaseMs.load());
            node->setAttribute("midiLearn",(int)getPadMidiLearn(i));
        }
        auto* sequence=kit->createNewChildElement("Pattern");
        sequence->setAttribute("tempo",getPatternTempo());
        sequence->setAttribute("factoryPreset",getActivePatternPreset());
        for(int pad=0;pad<padCount;++pad)
            for(int step=0;step<patternSteps;++step)
                if(const int velocity=getPatternVelocity(pad,step);velocity>0)
                {
                    auto* hit=sequence->createNewChildElement("Hit");
                    hit->setAttribute("pad",pad);
                    hit->setAttribute("step",step);
                    hit->setAttribute("velocity",velocity);
                }
        return kit;
    }
    // Message-thread verification only. Compare the complete serialized
    // controls and decoded PCM, deliberately excluding relocated file paths.
    // Tolerance covers the existing portable 24-bit WAV quantization.
    bool hasEquivalentPortableState(const LibertyDrumSampler& other) const
    {
        auto a=createKitXml(),b=other.createKitXml();
        for(auto* xml:{a.get(),b.get()})
            for(auto* node:xml->getChildIterator())
                if(node->hasTagName("Pad"))node->removeAttribute("file");
        if(a->toString()!=b->toString())return false;
        for(int i=0;i<padCount;++i)
        {
            const auto& x=pads[(size_t)i];const auto& y=other.pads[(size_t)i];
            const auto lhs=std::atomic_load(&x.audio),rhs=std::atomic_load(&y.audio);
            if(bool(lhs)!=bool(rhs))return false;
            if(!lhs)continue;
            if(x.sourceRate.load()!=y.sourceRate.load()||
               lhs->getNumChannels()!=rhs->getNumChannels()||
               lhs->getNumSamples()!=rhs->getNumSamples())return false;
            for(int ch=0;ch<lhs->getNumChannels();++ch)
                for(int n=0;n<lhs->getNumSamples();++n)
                {
                    const float u=lhs->getSample(ch,n),v=rhs->getSample(ch,n);
                    if(!std::isfinite(u)||!std::isfinite(v)||std::abs(u-v)>2.e-6f)return false;
                }
        }
        return true;
    }

    bool restoreKitXml(const juce::XmlElement& kit)
    {
        if (!kit.hasTagName("LibertyDrumKit")) return false;
        const int factoryKit=kit.getIntAttribute("factoryKit",-1);
        if(factoryKit<-1||factoryKit>=LibertyDrumFactory::styles)return false;
        if(factoryKit>=0&&!loadFactoryKit(factoryKit))return false;
        for(int i=0;i<padCount;++i)clearPadMidiLearn(i);
        for (auto* node : kit.getChildIterator())
        {
            if (!node->hasTagName("Pad")) continue;
            const int i = node->getIntAttribute("index", -1);
            if (i < 0 || i >= padCount) continue;
            const auto path = node->getStringAttribute("file");
            if (path.isNotEmpty())
                loadPad(i, juce::File(path));
            const auto restoredName = node->getStringAttribute("name");
            if (restoredName.isNotEmpty())
                pads[(size_t)i].name = restoredName.substring(0, 80);

            const int rawLearn=node->getIntAttribute("midiLearn",0);
            if(rawLearn!=0)
            {
                if(rawLearn<0||rawLearn>0x3ffff||!setPadMidiLearn(i,
                    (rawLearn>>16)&255,(rawLearn>>8)&255,rawLearn&255))return false;
            }
            setPadGain(i, (float)node->getDoubleAttribute("gain", 1.0));
            setPadPan(i, (float)node->getDoubleAttribute("pan", 0.0));
            setPadPitch(i, (float)node->getDoubleAttribute("pitch", 0.0));
            setPadTrim(i, (float)node->getDoubleAttribute("start", 0.0),
                          (float)node->getDoubleAttribute("end", 1.0));
            setPadLoop(i, node->getIntAttribute("loopEnabled", 0) != 0);
            const auto colourText = node->getStringAttribute("colour");
            if (colourText.isNotEmpty() && colourText.length() == 8
                && colourText.containsOnly("0123456789abcdefABCDEF"))
                setPadColour(i, (int)colourText.getHexValue32());
            setPadChokeGroup(i, node->getIntAttribute("chokeGroup", 0));
            setPadChokeFade(i, (float)node->getDoubleAttribute("chokeFadeMs", 8.0));
            setPadGateMode(i, node->getIntAttribute("gateMode", 0) != 0);
            setPadEnvelope(i, (float)node->getDoubleAttribute("attackMs", 0.0),
                           (float)node->getDoubleAttribute("decayMs", 0.0),
                           (float)node->getDoubleAttribute("sustain", 1.0),
                           (float)node->getDoubleAttribute("releaseMs", 8.0));
        }
        clearPattern();
        if(const auto* sequence=kit.getChildByName("Pattern"))
        {
            const double restoredTempo=sequence->getDoubleAttribute("tempo",120.);
            if(!std::isfinite(restoredTempo)||restoredTempo<30.||restoredTempo>300.)return false;
            setPatternTempo(restoredTempo);
            size_t visited=0;
            for(const auto* hit=sequence->getFirstChildElement();hit;hit=hit->getNextElement())
            {
                if(++visited>padCount*patternSteps)return false;
                if(!hit->hasTagName("Hit"))continue;
                const int pad=hit->getIntAttribute("pad",-1);
                const int step=hit->getIntAttribute("step",-1);
                const int velocity=hit->getIntAttribute("velocity",-1);
                if(pad<0||pad>=padCount||step<0||step>=patternSteps||velocity<1||velocity>127)
                    return false;
                setPatternVelocity(pad,step,velocity);
            }
            const int selected=sequence->getIntAttribute("factoryPreset",-1);
            if(selected<-1||selected>=factoryPatternCount)return false;
            activePatternPreset.store(selected,std::memory_order_release);
        }
        return true;
    }
    // Export a portable kit: copy referenced samples next to the kit manifest.
    // The original sample files are never modified.
    bool exportPortableKit(const juce::File& manifestFile)
    {
        if (manifestFile.getFileExtension().toLowerCase() != ".xml") return false;
        const auto folder = manifestFile.getParentDirectory();
        if (!folder.createDirectory()) return false;
        const auto samplesFolder = folder.getChildFile(manifestFile.getFileNameWithoutExtension() + "_samples");
        if (!samplesFolder.createDirectory()) return false;
        auto kit = createKitXml();
        std::vector<std::pair<juce::File, juce::File>> staged;
        auto rollback = [&]
        {
            for (const auto& files : staged) files.first.deleteFile();
        };
        for (auto* node : kit->getChildIterator())
        {
            if (!node->hasTagName("Pad")) continue;
            const int index = node->getIntAttribute("index", -1);
            if (index < 0 || index >= padCount) continue;
            const auto path = pads[(size_t)index].sourcePath;
            if (path.isEmpty())
            {
                // Factory kits contain decoded audio in memory, not source files.
                // Materialize that audio as a portable WAV alongside the manifest.
                const auto audio = std::atomic_load(&pads[(size_t)index].audio);
                if (audio == nullptr) continue;
                const auto destination = samplesFolder.getChildFile("pad_"
                    + juce::String(index + 1).paddedLeft('0', 2) + ".wav");
                const auto temp = destination.getSiblingFile(destination.getFileName() + ".tmp");
                if (temp.existsAsFile()) temp.deleteFile();
                auto stream = std::unique_ptr<juce::FileOutputStream>(temp.createOutputStream());
                if (!stream || !stream->openedOk()) { rollback(); return false; }
                juce::WavAudioFormat wav;
                const auto rate = pads[(size_t)index].sourceRate.load();
                auto writer = std::unique_ptr<juce::AudioFormatWriter>(wav.createWriterFor(
                    stream.get(), rate > 0.0 ? rate : 44100.0,
                    (unsigned int)audio->getNumChannels(), 24, {}, 0));
                if (!writer) { stream.reset(); temp.deleteFile(); rollback(); return false; }
                stream.release(); // Writer owns the output stream.
                const bool written = writer->writeFromAudioSampleBuffer(*audio, 0, audio->getNumSamples());
                writer.reset();
                if (!written) { temp.deleteFile(); rollback(); return false; }
                staged.emplace_back(temp, destination);
                node->setAttribute("file", destination.getRelativePathFrom(folder));
                continue;
            }
            const juce::File original(path);
            if (!original.existsAsFile()) { rollback(); return false; }
            const auto destination = samplesFolder.getChildFile("pad_"
                + juce::String(index + 1).paddedLeft('0', 2) + original.getFileExtension());
            if (original != destination)
            {
                const auto temp = destination.getSiblingFile(destination.getFileName() + ".tmp");
                if (temp.existsAsFile()) temp.deleteFile();
                if (!original.copyFileTo(temp)) { rollback(); return false; }
                staged.emplace_back(temp, destination);
            }
            node->setAttribute("file", destination.getRelativePathFrom(folder));
        }
        // Do not publish the manifest until all samples have been copied.
        for (const auto& files : staged)
        {
            if (!files.first.replaceFileIn(files.second))
            {
                rollback();
                return false;
            }
        }
        juce::TemporaryFile temporaryManifest(manifestFile);
        if (!kit->writeTo(temporaryManifest.getFile())) return false;
        return temporaryManifest.overwriteTargetFileWithTemporary();
    }
    bool importPortableKit(const juce::File& manifestFile)
    {
        const auto xml = juce::XmlDocument::parse(manifestFile);
        if (xml == nullptr || !xml->hasTagName("LibertyDrumKit")) return false;
        const int savedFactory=xml->getIntAttribute("factoryKit",-1);
        if(savedFactory<-1||savedFactory>=LibertyDrumFactory::styles)return false;
        // Resolve relative paths against the kit manifest, not the current working directory.
        for (auto* node : xml->getChildIterator())
        {
            if (!node->hasTagName("Pad")) continue;
            const auto path = node->getStringAttribute("file");
            if (path.isNotEmpty() && !juce::File::isAbsolutePath(path))
                node->setAttribute("file", manifestFile.getParentDirectory().getChildFile(path).getFullPathName());
        }
        // Validate and decode the entire kit before changing any live pad.
        LibertyDrumSampler candidate;
        candidate.prepare(outputRate);
        std::array<bool, padCount> seenPads {};
        for (auto* node : xml->getChildIterator())
        {
            if (!node->hasTagName("Pad")) continue;
            // A missing or non-numeric index must never default to pad zero.
            const auto indexText = node->getStringAttribute("index");
            if (indexText.isEmpty() || indexText.length() > 2
                || !indexText.containsOnly("0123456789"))
                return false;
            const int index = node->getIntAttribute("index", -1);
            // Duplicate entries are ambiguous and must not silently overwrite
            // previously validated samples or pad parameters.
            if (index < 0 || index >= padCount || seenPads[(size_t)index])
                return false;
            seenPads[(size_t)index] = true;
            // Reject non-finite numeric settings before publishing any pad.
            // NaN/Infinity can otherwise propagate into pitch, envelope or output gain.
            for (const auto* attribute : { "gain", "pan", "pitch", "start", "end",
                                           "chokeFadeMs", "attackMs", "decayMs",
                                           "sustain", "releaseMs" })
            {
                if (!node->hasAttribute(attribute)) continue;
                const auto value = node->getStringAttribute(attribute).trim();
                if (value.isEmpty()) return false;
                const auto utf8 = value.toRawUTF8();
                char* end = nullptr;
                const double parsed = std::strtod(utf8, &end);
                // Reject partially parsed numbers (e.g. "12abc"), not just NaN.
                if (end == utf8 || *end != '\0' || !std::isfinite(parsed)
                    || parsed > std::numeric_limits<float>::max()
                    || parsed < -std::numeric_limits<float>::max())
                    return false;
                const juce::String key(attribute);
                // Reject out-of-range settings rather than silently clamping a
                // damaged manifest to a different, unintended sound.
                if ((key == "gain" && (parsed < 0.0 || parsed > 2.0))
                    || (key == "pan" && (parsed < -1.0 || parsed > 1.0))
                    || (key == "pitch" && (parsed < -24.0 || parsed > 24.0))
                    || (key == "start" && (parsed < 0.0 || parsed > 0.99))
                    || (key == "end" && (parsed < 0.01 || parsed > 1.0))
                    || (key == "sustain" && (parsed < 0.0 || parsed > 1.0))
                    || ((key == "attackMs" || key == "decayMs")
                        && (parsed < 0.0 || parsed > 2000.0))
                    || (key == "releaseMs" && (parsed < 1.0 || parsed > 5000.0))
                    || (key == "chokeFadeMs" && (parsed < 1.0 || parsed > 100.0)))
                    return false;
            }
            // Validate trim endpoints together: each is individually in range,
            // but the playback window must still span at least one percent.
            const double trimStart = node->getDoubleAttribute("start", 0.0);
            const double trimEnd = node->getDoubleAttribute("end", 1.0);
            if (trimEnd - trimStart < 0.01 - 1.0e-7)
                return false;

            if(node->hasAttribute("midiLearn"))
            {
                const auto value=node->getStringAttribute("midiLearn").trim();
                if(value.isEmpty()||value.length()>6||!value.containsOnly("0123456789"))return false;
                const int raw=node->getIntAttribute("midiLearn",0);
                if(raw<0||raw>0x3ffff)return false;
                if(raw!=0&&packMidiLearn((raw>>16)&255,(raw>>8)&255,raw&255)!=(std::uint32_t)raw)return false;
            }
            for (const auto* attribute : { "chokeGroup", "gateMode" })
            {
                if (!node->hasAttribute(attribute)) continue;
                const auto value = node->getStringAttribute(attribute).trim();
                // Both settings are single-digit enumerations: avoid overflow
                // and accidental acceptance of huge numeric strings.
                if (value.length() != 1 || !value.containsOnly("0123456789"))
                    return false;
                const int parsed = value.getIntValue();
                if ((juce::String(attribute) == "chokeGroup" && parsed > 8)
                    || (juce::String(attribute) == "gateMode" && parsed > 1))
                    return false;
            }
            const auto path = node->getStringAttribute("file");
            if (path.isNotEmpty() && !candidate.loadPad(index, juce::File(path)))
                return false;
        }
        if (!candidate.restoreKitXml(*xml)) return false;
        for (int i = 0; i < padCount; ++i)
        {
            auto& dst = pads[(size_t)i];
            const auto& src = candidate.pads[(size_t)i];
            std::atomic_store(&dst.audio, std::atomic_load(&src.audio));
            dst.name = src.name;
            dst.sourcePath = src.sourcePath;
            dst.sourceRate.store(src.sourceRate.load());
            dst.gain.store(src.gain.load());
            dst.pan.store(src.pan.load());
            dst.pitchSemitones.store(src.pitchSemitones.load());
            dst.startFraction.store(src.startFraction.load());
            dst.endFraction.store(src.endFraction.load());
            dst.loopEnabled.store(src.loopEnabled.load());
            dst.colourArgb.store(src.colourArgb.load());
            dst.factoryTone.store(src.factoryTone.load());
            dst.chokeGroup.store(src.chokeGroup.load());
            dst.chokeFadeMs.store(src.chokeFadeMs.load());
            dst.gateMode.store(src.gateMode.load());
            dst.attackMs.store(src.attackMs.load());
            dst.decayMs.store(src.decayMs.load());
            dst.sustain.store(src.sustain.load());
            dst.releaseMs.store(src.releaseMs.load());
            midiLearnBindings[(size_t)i].store(candidate.getPadMidiLearn(i),std::memory_order_release);
            midiCcHigh[(size_t)i].store(false,std::memory_order_release);
        }
        clearPattern();
        for(int pad=0;pad<padCount;++pad)
            for(int step=0;step<patternSteps;++step)
                setPatternVelocity(pad,step,candidate.getPatternVelocity(pad,step));
        setPatternTempo(candidate.getPatternTempo());
        activePatternPreset.store(candidate.getActivePatternPreset(),std::memory_order_release);
        currentFactoryKit.store(candidate.getFactoryKit(),std::memory_order_release);
        setPatternPreviewPlaying(false);
        // Existing voices retain their decoded audio and their original envelope.
        // Mark notes as released before switching kits so a later Note Off
        // cannot inadvertently release a newly-triggered voice.
        for (auto& voice : voices)
            if (voice.active)
                voice.noteReleased = true;
        return true;
    }
    bool hasSample(int index) const noexcept
    {
        return index >= 0 && index < padCount && std::atomic_load(&pads[(size_t)index].audio) != nullptr;
    }
    void noteOff(int note) noexcept
    {
        // Pair overlapping note-ons with note-offs in trigger order.
        // Voices which have finished or have been stolen cannot consume a note-off.
        Voice* oldestHeld = nullptr;
        for (auto& voice : voices)
            if (voice.active && voice.midiNote == note && voice.gateMode
                && !voice.noteReleased
                && (oldestHeld == nullptr || voice.sequence < oldestHeld->sequence))
                oldestHeld = &voice;

        if (oldestHeld == nullptr) return;
        oldestHeld->noteReleased = true;
        const int release = juce::jmax(1, (int)(outputRate * oldestHeld->releaseMs / 1000.0));
        if (oldestHeld->releaseSamplesRemaining == 0
            || release < oldestHeld->releaseSamplesRemaining)
        {
            const float currentLevel = oldestHeld->releaseSamplesRemaining == 0
                ? envelopeAtAge(*oldestHeld, outputRate)
                : oldestHeld->releaseStartLevel
                    * (float)oldestHeld->releaseSamplesRemaining
                    / juce::jmax(1, oldestHeld->releaseSamplesTotal);
            oldestHeld->releaseStartLevel = currentLevel;
            oldestHeld->releaseSamplesRemaining = release;
            oldestHeld->releaseSamplesTotal = release;
        }
    }
    void noteOn(int note, float velocity, bool restartPad = false) noexcept
    {
        if (velocity <= 0.0f) return;
        for (int i = 0; i < padCount; ++i)
            if (pads[(size_t)i].midiNote == note
                || (i == 4 && note == 52 && pads[(size_t)i].factoryTone.load()))
            {
                // An empty pad must not silence other pads in its choke group.
                auto audio = std::atomic_load(&pads[(size_t)i].audio);
                if (audio == nullptr || audio->getNumSamples() == 0) return;
                const int group = pads[(size_t)i].chokeGroup.load();
                if (group > 0)
                    for (auto& activeVoice : voices)
                        if (activeVoice.active && activeVoice.chokeGroup == group)
                        {
                            // Factory hats behave like a pedal: a closed hat
                            // chokes an open hat, but an open hat must not
                            // prematurely silence a preceding closed hit.
                            const bool factoryHatTrigger = pads[(size_t)i].factoryTone.load()
                                && (i == 3 || i == 4);
                            if (factoryHatTrigger && i == 4 && activeVoice.pad == 3)
                                continue;
                            // Closing a semi-open hat uses a slightly longer
                            // pedal transition than closing a fully open hat.
                            const float fadeMs = factoryHatTrigger && i == 3
                                && activeVoice.semiOpenHat ? 7.0f
                                : pads[(size_t)i].chokeFadeMs.load();
                            const int requested = juce::jmax(1,
                                (int)(outputRate * fadeMs / 1000.0));
                            if (activeVoice.releaseSamplesRemaining == 0
                                || requested < activeVoice.releaseSamplesRemaining)
                            {
                                // Preserve the instantaneous gain when shortening a release.
                                const float currentLevel = activeVoice.releaseSamplesRemaining == 0
                                    ? envelopeAtAge(activeVoice, outputRate)
                                    : activeVoice.releaseStartLevel
                                        * (float)activeVoice.releaseSamplesRemaining
                                        / juce::jmax(1, activeVoice.releaseSamplesTotal);
                                activeVoice.releaseStartLevel = currentLevel;
                                activeVoice.releaseSamplesRemaining = requested;
                                activeVoice.releaseSamplesTotal = requested;
                            }
                        }
                // Retriggering a pad restarts its sample instead of stacking
                // another long loop over the previous playback.
                for (auto& previous : voices)
                    if (restartPad && previous.active && previous.pad == i)
                    {
                        previous.active = false;
                        previous.audio.reset();
                    }
                // Prefer an idle voice; when polyphony is exhausted, steal the
                // oldest active voice instead of repeatedly cutting voice zero.
                auto* voice = &voices[0];
                bool foundIdle = false;
                for (auto& candidate : voices)
                    if (!candidate.active)
                    {
                        voice = &candidate;
                        foundIdle = true;
                        break;
                    }
                if (!foundIdle)
                    for (auto& candidate : voices)
                        if (candidate.sequence < voice->sequence)
                            voice = &candidate;
                const int frames = audio->getNumSamples();
                const float start = pads[(size_t)i].startFraction.load();
                *voice = {true, i, (double)juce::jlimit(0, frames - 1, (int)(start * (frames - 1))),
                          juce::jlimit(0.0f, 1.0f, velocity), std::move(audio), pads[(size_t)i].sourceRate.load(),
                          pads[(size_t)i].endFraction.load(), pads[(size_t)i].gain.load(),
                          pads[(size_t)i].pan.load(), pads[(size_t)i].pitchSemitones.load(), ++voiceSequence,
                          pads[(size_t)i].chokeGroup.load(), 0, 0, 1.0f, note, pads[(size_t)i].gateMode.load(),
                          false, 0, pads[(size_t)i].attackMs.load(), pads[(size_t)i].decayMs.load(),
                          pads[(size_t)i].sustain.load(), pads[(size_t)i].releaseMs.load()};
                voice->factoryTone = pads[(size_t)i].factoryTone.load();
                // MIDI 52 adds a semi-open factory hi-hat articulation
                // without consuming or remapping any of the 16 pads.
                voice->semiOpenHat = (i == 4 && note == 52 && voice->factoryTone);
                // Deterministic four-step timbre cycle, independent for each pad.
                // Keep imported samples bit-identical to the original playback path.
                if (voice->factoryTone)
                {
                    const unsigned int step = factoryHitCounters[(size_t)i].fetch_add(1u, std::memory_order_relaxed) % 4u;
                    static constexpr float variations[4] = { 0.0f, -0.07f, 0.045f, -0.025f };
                    voice->toneVariation = variations[step];
                    // Subtle pitch offsets (cents), captured per hit so a
                    // sounding voice never changes pitch mid-note.
                    static constexpr float pitchCents[4] = { 0.0f, -3.0f, 2.0f, -1.5f };
                    voice->pitchVariationSemitones = pitchCents[step] / 100.0f;
                }
                return;
            }
    }
    // Render sample-accurate MIDI events within the host's audio block.
    // Call this from the audio thread; pad loading must be stopped while rendering.
    void renderMidi(juce::AudioBuffer<float>& output, const juce::MidiBuffer& midi) noexcept
    {
        processAuditions();
        int cursor = 0;
        for (const auto metadata : midi)
        {
            const int offset = juce::jlimit(0, output.getNumSamples(), metadata.samplePosition);
            if (offset > cursor)
                render(output, cursor, offset - cursor);
            const auto message = metadata.getMessage();
            if (message.isNoteOn())
                noteOn(message.getNoteNumber(), message.getFloatVelocity());
            else if (message.isNoteOff())
                noteOff(message.getNoteNumber());
            else if (message.isAllSoundOff() || message.isAllNotesOff())
                reset();
            cursor = juce::jmax(cursor, offset);
        }
        if (cursor < output.getNumSamples())
            render(output, cursor, output.getNumSamples() - cursor);
    }
    void setPadEnvelope(int index, float attack, float decay, float sustainLevel, float release) noexcept
    {
        if (index < 0 || index >= padCount) return;
        auto& pad = pads[(size_t)index];
        pad.attackMs.store(juce::jlimit(0.0f, 2000.0f, attack));
        pad.decayMs.store(juce::jlimit(0.0f, 2000.0f, decay));
        pad.sustain.store(juce::jlimit(0.0f, 1.0f, sustainLevel));
        pad.releaseMs.store(juce::jlimit(1.0f, 5000.0f, release));
    }
    void setPadGateMode(int index, bool enabled) noexcept
    {
        if (index >= 0 && index < padCount)
            pads[(size_t)index].gateMode.store(enabled);
    }
    void setPadChokeFade(int index, float milliseconds) noexcept
    {
        if (index >= 0 && index < padCount)
            pads[(size_t)index].chokeFadeMs.store(juce::jlimit(1.0f, 100.0f, milliseconds));
    }
    void setPadChokeGroup(int index, int group) noexcept
    {
        if (index >= 0 && index < padCount)
            pads[(size_t)index].chokeGroup.store(juce::jlimit(0, 8, group));
    }
    void setPadGain(int index, float gain) noexcept
    {
        if (index >= 0 && index < padCount)
            pads[(size_t)index].gain.store(juce::jlimit(0.0f, 2.0f, gain));
    }
    void setPadPan(int index, float pan) noexcept
    {
        if (index >= 0 && index < padCount)
            pads[(size_t)index].pan.store(juce::jlimit(-1.0f, 1.0f, pan));
    }
    void setPadPitch(int index, float semitones) noexcept
    {
        if (index >= 0 && index < padCount)
            pads[(size_t)index].pitchSemitones.store(juce::jlimit(-24.0f, 24.0f, semitones));
    }
    void setPadColour(int index, int argb) noexcept
    {
        if (index >= 0 && index < padCount)
            pads[(size_t)index].colourArgb.store((int)(0xff000000u | ((unsigned int)argb & 0x00ffffffu)));
    }
    void setPadLoop(int index, bool enabled) noexcept
    {
        if (index >= 0 && index < padCount) pads[(size_t)index].loopEnabled.store(enabled);
    }
    void setPadTrim(int index, float start, float end) noexcept
    {
        if (index < 0 || index >= padCount) return;
        const float safeStart = juce::jlimit(0.0f, 0.99f, start);
        const float safeEnd = juce::jlimit(safeStart + 0.01f, 1.0f, end);
        pads[(size_t)index].startFraction.store(safeStart);
        pads[(size_t)index].endFraction.store(safeEnd);
    }
    void render(juce::AudioBuffer<float>& output, int start, int count) noexcept
    {
        if (output.getNumChannels() < 1 || count <= 0) return;
        const int end = juce::jmin(output.getNumSamples(), start + count);
        for (auto& position : playbackPositions) position.store(-1.0f, std::memory_order_relaxed);
        const auto epoch=previewEpoch.load(std::memory_order_acquire);
        if(epoch!=audioPreviewEpoch)
        {
            audioPreviewEpoch=epoch;
            nextPatternStep=0;
            samplesUntilNextStep=0.;
        }
        const bool preview=previewPlaying.load(std::memory_order_acquire);
        const double bpm=patternTempo.load(std::memory_order_acquire);
        const double stepSamples=outputRate*60.0/juce::jlimit(30.,300.,bpm)/4.0;
        for (int n = juce::jmax(0, start); n < end; ++n)
        {
            if(preview)
            {
                if(samplesUntilNextStep<=0.)
                {
                    const int step=nextPatternStep;
                    previewStepVisual.store(step,std::memory_order_release);
                    for(int pad=0;pad<padCount;++pad)
                    {
                        const int v=getPatternVelocity(pad,step);
                        // Identical retrigger/polyphony semantics as
                        // renderMidi() for the inserted arrangement clip.
                        if(v>0)noteOn(36+pad,(float)v/127.f);
                    }
                    nextPatternStep=(nextPatternStep+1)%patternSteps;
                    samplesUntilNextStep+=stepSamples;
                }
                samplesUntilNextStep-=1.;
            }
            for (auto& voice : voices)
            {
                if (!voice.active) continue;
                // Read current pad controls while the voice is playing: moving a
                // slider must not require retriggering a long sample or loop.
                const auto& livePad = pads[(size_t)voice.pad];
                voice.gain = livePad.gain.load(std::memory_order_relaxed);
                voice.pan = livePad.pan.load(std::memory_order_relaxed);
                voice.pitchSemitones = livePad.pitchSemitones.load(std::memory_order_relaxed);
                voice.endFraction = livePad.endFraction.load(std::memory_order_relaxed);
                voice.attackMs = livePad.attackMs.load(std::memory_order_relaxed);
                voice.decayMs = livePad.decayMs.load(std::memory_order_relaxed);
                voice.sustain = livePad.sustain.load(std::memory_order_relaxed);
                voice.releaseMs = livePad.releaseMs.load(std::memory_order_relaxed);
                // Wrap the current voice inside the live trim markers, without retriggering.
                if (voice.audio != nullptr && livePad.loopEnabled.load(std::memory_order_relaxed))
                {
                    const int frames = voice.audio->getNumSamples();
                    const double loopStart = juce::jlimit(0.0, (double)frames - 1.0,
                        (double)livePad.startFraction.load(std::memory_order_relaxed) * frames);
                    const double loopEnd = juce::jlimit(loopStart + 1.0, (double)frames,
                        (double)voice.endFraction * frames);
                    if (voice.position >= loopEnd)
                        voice.position = loopStart + std::fmod(voice.position - loopStart, loopEnd - loopStart);
                }
                const int frame = (int)voice.position;
                if (voice.audio != nullptr && voice.audio->getNumSamples() > 0)
                    playbackPositions[(size_t)voice.pad].store(
                        (float)(voice.position / voice.audio->getNumSamples()), std::memory_order_relaxed);
                if (voice.audio == nullptr || frame >= (int)(voice.audio->getNumSamples() * voice.endFraction)) { voice.active = false; voice.audio.reset(); continue; }
                const float fraction = (float)(voice.position - frame);
                const int next = juce::jmin(frame + 1, voice.audio->getNumSamples() - 1);
                const float envelope = voice.releaseSamplesRemaining > 0
                    ? voice.releaseStartLevel
                    : envelopeAtAge(voice, outputRate);
                for (int channel = 0; channel < output.getNumChannels(); ++channel)
                {
                    const int source = juce::jmin(channel, voice.audio->getNumChannels() - 1);
                    const float a = voice.audio->getSample(source, frame);
                    const float b = voice.audio->getSample(source, next);
                    const float panGain = channel == 0 ? juce::jmin(1.0f, 1.0f - voice.pan)
                                                       : juce::jmin(1.0f, 1.0f + voice.pan);
                    const float releaseGain = voice.releaseSamplesRemaining > 0
                        ? juce::jlimit(0.0f, 1.0f, (float)voice.releaseSamplesRemaining / juce::jmax(1.0f, (float)voice.releaseSamplesTotal))
                        : 1.0f;
                    const float rawSample = a + (b - a) * fraction;
                    // Velocity-sensitive one-pole tone shaping: gentle hits
                    // have fewer highs, strong hits retain their transients.
                    // Filter state belongs to the voice (no cross-pad bleed).
                    const int filterChannel = juce::jmin(channel, 1);
                    // Low drums retain their fundamental on soft hits; hats and
                    // cymbals respond more strongly in the high frequencies.
                    const int instrument = voice.pad;
                    const float minimumBrightness = (instrument == 0 || instrument == 15) ? 0.40f
                        : (instrument >= 5 && instrument <= 7) ? 0.28f
                        : (instrument == 3 || instrument == 4 || instrument == 12 || instrument == 13) ? 0.045f
                        : 0.12f;
                    const float velocityCurve = (instrument == 3 || instrument == 4
                        || instrument == 12 || instrument == 13)
                        ? voice.velocity * voice.velocity * voice.velocity
                        : voice.velocity * voice.velocity;
                    const float brightness = juce::jlimit(0.015f, 1.0f,
                        minimumBrightness + (1.0f - minimumBrightness) * velocityCurve
                        + (voice.factoryTone ? voice.toneVariation : 0.0f));
                    auto& filtered = voice.toneState[(size_t)filterChannel];
                    filtered += brightness * (rawSample - filtered);
                    // Three synthetic velocity layers: soft favors the filtered
                    // body, medium blends body/attack, hard retains more attack.
                    // Interpolation avoids abrupt timbral jumps at boundaries.
                    const float layerBlend = juce::jlimit(0.0f, 1.0f,
                        (voice.velocity - 0.30f) / 0.60f);
                    const float attackAmount = 0.10f + 0.40f * layerBlend;
                    const float layered = filtered * (1.0f - attackAmount)
                        + rawSample * attackAmount;
                    // Brief attack emphasis on stronger synthesized hits.
                    // Exponential decay prevents the extra transient from
                    // affecting the body and tail of the drum.
                    const float transientWeight = voice.factoryTone
                        ? juce::jmax(0.0f, (voice.velocity - 0.45f) / 0.55f)
                            * (float)std::exp(-(double)voice.ageSamples
                                / juce::jmax(1.0, outputRate * 0.009))
                        : 0.0f;
                    const float shapedSample = voice.factoryTone
                        ? layered + 0.16f * transientWeight * (rawSample - filtered)
                        : rawSample;
                    // Softer factory cymbal and hat hits decay sooner. The
                    // envelope is per voice, preserving independent overlaps.
                    const bool factoryMetal = voice.factoryTone
                        && (instrument == 3 || instrument == 4
                            || instrument == 12 || instrument == 13);
                    const double decaySeconds = instrument == 3 ? 0.055
                        : instrument == 4 ? 0.28 : instrument == 12 ? 0.65 : 0.85;
                    const float softDamping = factoryMetal
                        ? (float)std::exp(-(double)voice.ageSamples
                            * (1.0 - (double)voice.velocity)
                            / juce::jmax(1.0, outputRate * decaySeconds))
                        : 1.0f;
                    const float articulationDamping = voice.semiOpenHat
                        ? (float)std::exp(-(double)voice.ageSamples
                            / juce::jmax(1.0, outputRate * 0.115))
                        : 1.0f;
                    output.addSample(channel, n, shapedSample * softDamping * articulationDamping * voice.velocity * voice.gain * panGain * releaseGain * envelope);
                }
                if (voice.releaseSamplesRemaining > 0 && --voice.releaseSamplesRemaining == 0)
                {
                    voice.active = false;
                    voice.audio.reset();
                    continue;
                }
                ++voice.ageSamples;
                voice.position += (voice.sourceRate / outputRate)
                    * std::pow(2.0, ((double)voice.pitchSemitones
                        + (double)voice.pitchVariationSemitones) / 12.0);
            }
        }
    }
    const Pad& getPad(int index) const noexcept { return pads[(size_t)juce::jlimit(0, padCount-1, index)]; }
private:
    struct Voice
    {
        bool active = false;
        int pad = 0;
        double position = 0;
        float velocity = 1;
        std::shared_ptr<const juce::AudioBuffer<float>> audio;
        double sourceRate = 44100.0;
        float endFraction = 1.0f;
        float gain = 1.0f;
        float pan = 0.0f;
        float pitchSemitones = 0.0f;
        uint64_t sequence = 0;
        int chokeGroup = 0;
        int releaseSamplesRemaining = 0;
        int releaseSamplesTotal = 0;
        float releaseStartLevel = 1.0f;
        int midiNote = -1;
        bool gateMode = false;
        bool noteReleased = false;
        int64_t ageSamples = 0;
        float attackMs = 0.0f, decayMs = 0.0f, sustain = 1.0f, releaseMs = 8.0f;
        std::array<float, 2> toneState {};
        bool factoryTone = false;
        bool semiOpenHat = false;
        float toneVariation = 0.0f;
        float pitchVariationSemitones = 0.0f;
    };
    static float envelopeAtAge(const Voice& voice, double rate) noexcept
    {
        const double attack = rate * voice.attackMs / 1000.0;
        const double decay = rate * voice.decayMs / 1000.0;
        if (attack > 0.0 && voice.ageSamples < attack)
            return (float)(voice.ageSamples / attack);
        if (decay > 0.0 && voice.ageSamples < attack + decay)
            return 1.0f - (1.0f - voice.sustain)
                * (float)((voice.ageSamples - attack) / decay);
        return voice.sustain;
    }
    uint64_t voiceSequence = 0;
    juce::AudioFormatManager formats;
    std::array<Pad, padCount> pads;
    std::array<Voice, 32> voices{};
    std::array<std::atomic<unsigned int>, padCount> factoryHitCounters {};
    std::array<std::atomic<unsigned char>, padCount*patternSteps> patternCells {};
    std::atomic<double> patternTempo {120.0};
    std::atomic<bool> previewPlaying {false};
    std::atomic<unsigned int> previewEpoch {0};
    std::atomic<int> previewStepVisual {-1};
    unsigned int audioPreviewEpoch=0;
    int nextPatternStep=0;
    double samplesUntilNextStep=0.;
    std::atomic<int> currentFactoryKit{-1},activePatternPreset{-1};
    std::array<std::atomic<std::uint32_t>,padCount> midiLearnBindings{};
    std::array<std::atomic<bool>,padCount> midiCcHigh{};
    std::atomic<unsigned int> pendingTriggers { 0 };
    std::atomic<unsigned int> pendingStops { 0 };
    std::atomic<bool> pendingStopAll { false };
    std::array<std::atomic<float>, padCount> pendingVelocity {};
    std::array<std::atomic<float>, padCount> playbackPositions {};
    double outputRate = 44100.0;
};


// First visual prototype. Owned by the message thread; audio integration is next.
// Read-only waveform overview for the selected drum pad.
class LibertyDrumWaveform final : public juce::Component, private juce::Timer
{
public:
    explicit LibertyDrumWaveform(LibertyDrumSampler& engine) : sampler(engine) { startTimerHz(30); }
    void selectPad(int index) { selectedPad = index; viewStart = 0.0f; viewSpan = 1.0f; repaint(); }
    std::function<void()> onTrimChanged;
    void timerCallback() override { repaint(); }
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        if (!sampler.hasSample(selectedPad) || getWidth() <= 0 || wheel.deltaY == 0.0f) return;
        const float cursor = juce::jlimit(0.0f, 1.0f, (float)event.x / (float)getWidth());
        const float anchor = viewStart + cursor * viewSpan;
        const float factor = std::pow(1.2f, -wheel.deltaY * 4.0f);
        viewSpan = juce::jlimit(0.005f, 1.0f, viewSpan * factor);
        viewStart = juce::jlimit(0.0f, 1.0f - viewSpan, anchor - cursor * viewSpan);
        repaint();
    }
    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!sampler.hasSample(selectedPad) || getWidth() <= 0) return;
        const auto& pad = sampler.getPad(selectedPad);
        const float x = juce::jlimit(0.0f, 1.0f, viewStart + (float)event.x / (float)getWidth() * viewSpan);
        const float start = pad.startFraction.load();
        const float end = pad.endFraction.load();
        draggingStart = std::abs(x - start) <= std::abs(x - end);
        mouseDrag(event);
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!sampler.hasSample(selectedPad) || getWidth() <= 0) return;
        const auto& pad = sampler.getPad(selectedPad);
        const float x = juce::jlimit(0.0f, 1.0f, viewStart + (float)event.x / (float)getWidth() * viewSpan);
        if (draggingStart)
            sampler.setPadTrim(selectedPad, juce::jmin(x, pad.endFraction.load() - 0.01f),
                               pad.endFraction.load());
        else
            sampler.setPadTrim(selectedPad, pad.startFraction.load(),
                               juce::jmax(x, pad.startFraction.load() + 0.01f));
        if (onTrimChanged) onTrimChanged();
        repaint();
    }
    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        juce::ColourGradient surface(juce::Colour(0xff18212b), 0.0f, 0.0f,
                                      juce::Colour(0xff0b0f14), 0.0f, bounds.getBottom(), false);
        g.setGradientFill(surface);
        g.fillRoundedRectangle(bounds, 5.0f);
        // Defined Obsidian frame separates the sample editor from its host panel.
        g.setColour(juce::Colour(0xff48606d));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, 1.0f);
        // Subdued centre reference stays visible without competing with the waveform.
        g.setColour(juce::Colour(0xff91bbc3).withAlpha(0.34f));
        g.drawHorizontalLine(getHeight() / 2, 4.0f, (float)juce::jmax(4, getWidth() - 4));
        const auto& pad = sampler.getPad(selectedPad);
        const auto audio = std::atomic_load(&pad.audio);
        if (audio == nullptr || audio->getNumSamples() == 0)
        {
            g.setColour(juce::Colour(0xffb5c3d1));
            g.drawFittedText("CHARGER UN SAMPLE POUR VOIR SA FORME D'ONDE",
                             getLocalBounds(), juce::Justification::centred, 1);
            return;
        }
        const int width = getWidth();
        const float mid = getHeight() * 0.5f;
        const float amplitude = juce::jmax(1.0f, mid - 5.0f);
        const int frames = audio->getNumSamples();
        g.setColour(juce::Colour(0xff54d6dc));
        for (int x = 0; x < width; ++x)
        {
            const int begin = juce::jlimit(0, frames, (int)((viewStart + (float)x / juce::jmax(1, width) * viewSpan) * frames));
            const int finish = juce::jlimit(begin, frames, (int)std::ceil((viewStart + (float)(x + 1) / juce::jmax(1, width) * viewSpan) * frames));
            float peak = 0.0f;
            for (int n = begin; n < finish; ++n)
                for (int ch = 0; ch < audio->getNumChannels(); ++ch)
                    peak = juce::jmax(peak, std::abs(audio->getSample(ch, n)));
            const float height = juce::jmin(1.0f, peak) * amplitude;
            g.drawVerticalLine(x, mid - height, mid + height);
        }
        const float start = pad.startFraction.load();
        const float end = pad.endFraction.load();
        // Stronger graphite veil distinguishes excluded audio from the playable region.
        g.setColour(juce::Colour(0xb30b0f14));
        const float startX = (start - viewStart) / viewSpan * bounds.getWidth();
        const float endX = (end - viewStart) / viewSpan * bounds.getWidth();
        g.fillRect(0.0f, 0.0f, juce::jlimit(0.0f, bounds.getWidth(), startX), bounds.getHeight());
        const float endShade = juce::jlimit(0.0f, bounds.getWidth(), endX);
        g.fillRect(endShade, 0.0f, bounds.getWidth() - endShade, bounds.getHeight());
        // Amber trim markers remain legible over dense waveforms.
        g.setColour(juce::Colour(0xffffc078));
        if (startX >= 0.0f && startX < bounds.getWidth())
            g.drawVerticalLine((int)startX, 0.0f, bounds.getHeight());
        if (endX >= 0.0f && endX < bounds.getWidth())
            g.drawVerticalLine((int)endX, 0.0f, bounds.getHeight());
        // The playhead uses the same zoom/scroll coordinates as the waveform.
        const float playback = sampler.getPlaybackPosition(selectedPad);
        const float playX = (playback - viewStart) / viewSpan * bounds.getWidth();
        if (playback >= 0.0f && playX >= 0.0f && playX < bounds.getWidth())
        {
            // Bright cyan-white playhead remains distinct from amber trim markers.
            g.setColour(juce::Colour(0xffd9f3f5));
            g.drawVerticalLine((int)playX, 0.0f, bounds.getHeight());
        }
    }
private:
    LibertyDrumSampler& sampler;
    int selectedPad = 0;
    bool draggingStart = true;
    float viewStart = 0.0f;
    float viewSpan = 1.0f;
};

#include "LibertyDrumPatternGrid.h"
#include "LibertyDrumPadArtwork.h"

class LibertyDrumSamplerPanel final : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit LibertyDrumSamplerPanel(LibertyDrumSampler& engine,
        std::function<bool(int)> insertClip={},
        std::function<bool()> isArrangementPlaying={},
        std::function<double()> readProjectTempo={},int instrumentLane=-1,
        std::function<std::uint64_t()> readMidiLearnEvent={},
        std::function<void(std::shared_ptr<const juce::AudioBuffer<float>>,double,juce::String,juce::File,std::function<void(const juce::File&)>)> match={})
        :sampler(engine),waveform(engine),targetInstrumentLane(instrumentLane),
         insertPattern(std::move(insertClip)),transportPlaying(std::move(isArrangementPlaying)),
         projectTempo(std::move(readProjectTempo)),patternGrid(engine),
         hardwareLearnEvent(std::move(readMidiLearnEvent)),soundMatch(std::move(match))
    {
        for(auto* button:{&pagePads,&pagePattern,&pageSample,&previewPlay,&previewStop,
                          &starterButton,&clearPatternButton,&insertButton})
        {
            button->setColour(juce::TextButton::buttonColourId,LibertyUI::Colour::control);
            button->setColour(juce::TextButton::buttonOnColourId,LibertyUI::Colour::active);
            button->setColour(juce::TextButton::textColourOffId,LibertyUI::Colour::textPrimary);
            button->setColour(juce::TextButton::textColourOnId,LibertyUI::Colour::accentLight);
            addAndMakeVisible(*button);
        }
        pagePads.setButtonText("PADS");pagePattern.setButtonText("PATTERN");pageSample.setButtonText(juce::String::fromUTF8("ÉDITION SAMPLE"));
        pagePads.onClick=[this]{setPage(0);};pagePattern.onClick=[this]{setPage(1);};pageSample.onClick=[this]{setPage(2);};
        previewPlay.setButtonText("PLAY");
        previewPlay.onClick=[this]{
            if(transportPlaying&&transportPlaying()){status=juce::String::fromUTF8("Arrêtez la lecture de l'arrangement pour écouter le pattern.");repaint();return;}
            if(!sampler.hasPatternNotes()){status=juce::String::fromUTF8("Pattern vide : dessinez des pas ou chargez le rythme de départ.");repaint();return;}
            sampler.setPatternTempo(projectTempo?projectTempo():120.);
            sampler.setPatternPreviewPlaying(true);status=juce::String::fromUTF8("Lecture du pattern en boucle.");refreshPage();};
        previewStop.setButtonText("STOP");
        previewStop.onClick=[this]{stopPreview();};
        starterButton.setButtonText("RECHARGER PRESET");
        starterButton.onClick=[this]{
            const int style=juce::jmax(0,libraryStyleSelector.getSelectedId()-1);
            const int variant=juce::jmax(0,libraryPatternSelector.getSelectedId()-1);
            chooseLibraryPattern(style,variant);
        };
        clearPatternButton.setButtonText("EFFACER PATTERN");clearPatternButton.onClick=[this]{
            sampler.clearPattern();
            libraryPatternSelector.setSelectedId(0,juce::dontSendNotification);
            patternGrid.repaint();status=juce::String::fromUTF8("Pattern personnel vidé.");
            repaint();
        };
        insertButton.setButtonText(juce::String::fromUTF8("INSÉRER DANS LA PISTE"));
        insertButton.onClick=[this]{
            if(!sampler.hasPatternNotes()){status=juce::String::fromUTF8("Aucune note à insérer.");repaint();return;}
            if(targetInstrumentLane<0||!insertPattern){status=juce::String::fromUTF8("Sélectionnez une piste instrument avec Drum Sampler.");repaint();return;}
            if(insertPattern(targetInstrumentLane))
                status=juce::String::fromUTF8("Clip MIDI inséré dans l'arrangement sur Instrument ")+juce::String(targetInstrumentLane+1);
            else status=juce::String::fromUTF8("Insertion impossible : vérifiez la piste et les clips existants.");
            repaint();
        };
        // Browse 100 real drum grooves without a 100-row popup or scrolling
        // window. First selector: 10 musical styles; second: 10 named grooves.
        for(int i=0;i<LibertyDrumPatterns::styleCount;++i)
            libraryStyleSelector.addItem(juce::String::fromUTF8(LibertyDrumPatterns::styleName(i)),i+1);
        libraryStyleSelector.setTextWhenNothingSelected("STYLE DE RYTHME");
        libraryPatternSelector.setTextWhenNothingSelected(juce::String::fromUTF8("PERSONNALISÉ"));
        libraryStyleSelector.onChange=[this]{
            const int style=libraryStyleSelector.getSelectedId()-1;
            if(style<0)return;
            populateLibraryNames(style,0);
            chooseLibraryPattern(style,0);
        };
        libraryPatternSelector.onChange=[this]{
            const int style=libraryStyleSelector.getSelectedId()-1;
            const int variation=libraryPatternSelector.getSelectedId()-1;
            if(style>=0&&variation>=0)chooseLibraryPattern(style,variation);
        };
        for(auto* combo:{&libraryStyleSelector,&libraryPatternSelector})
        {
            combo->setColour(juce::ComboBox::backgroundColourId,LibertyUI::Colour::control);
            combo->setColour(juce::ComboBox::textColourId,LibertyUI::Colour::textPrimary);
            combo->setColour(juce::ComboBox::outlineColourId,LibertyUI::Colour::divider);
            combo->setColour(juce::ComboBox::arrowColourId,LibertyUI::Colour::accent);
            addAndMakeVisible(*combo);
        }
        const int selected=sampler.getActivePatternPreset();
        const int firstStyle=selected>=0?selected/10:juce::jmax(0,sampler.getFactoryKit());
        libraryStyleSelector.setSelectedId(firstStyle+1,juce::dontSendNotification);
        populateLibraryNames(firstStyle,selected>=0?selected%10:-1);
        patternGrid.onPadSelected=[this](int pad){selectedPad=pad;updateControls();waveform.selectPad(pad);samplePadSelector.setSelectedId(pad+1,juce::dontSendNotification);refreshPage();};
        addAndMakeVisible(patternGrid);
        for(int i=0;i<LibertyDrumSampler::padCount;++i)samplePadSelector.addItem("PAD "+juce::String(i+1),i+1);
        samplePadSelector.setSelectedId(1,juce::dontSendNotification);
        samplePadSelector.onChange=[this]{selectedPad=juce::jlimit(0,LibertyDrumSampler::padCount-1,samplePadSelector.getSelectedId()-1);updateControls();waveform.selectPad(selectedPad);patternGrid.setSelectedPad(selectedPad);repaint();};
        addAndMakeVisible(samplePadSelector);
        startTimerHz(15);
        for (int i = 0; i < LibertyDrumSampler::padCount; ++i)
        {
            auto& button = pads[(size_t)i];
            button.configure("PAD " + juce::String(i + 1),i,false);
            button.setColour(juce::TextButton::buttonColourId, juce::Colour((juce::uint32)sampler.getPad(i).colourArgb.load()));
            button.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffd9f3f5));
            button.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff23535d));
            button.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffeffcfd));
            button.onContextMenu=[this,i]{openPadMidiMenu(i);};
            button.onClick = [this, i] { selectedPad = i; updateControls(); waveform.selectPad(i); patternGrid.setSelectedPad(i); samplePadSelector.setSelectedId(i+1,juce::dontSendNotification); sampler.auditionPad(i, 1.0f); repaint(); };
            addAndMakeVisible(button);
        }
        loadButton.setButtonText("CHARGER SAMPLE");
        loadButton.onClick = [this]
        {
            const int padIndex = selectedPad;
            chooser = std::make_unique<juce::FileChooser>("Charger un sample de batterie", juce::File{}, "*.wav;*.aif;*.aiff");
            const auto safe = juce::Component::SafePointer<LibertyDrumSamplerPanel>(this);
            chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe, padIndex](const juce::FileChooser& dialog)
                {
                    if (safe == nullptr) return;
                    if (safe->sampler.loadPad(padIndex, dialog.getResult()))
                        safe->refreshLabels();
                });
        };
        loadButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff25323e));
        loadButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff344452));
        loadButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffc2d8e2));
        loadButton.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        addAndMakeVisible(loadButton);
        colourButton.setButtonText("COULEUR PAD");
        colourButton.onClick = [this]
        {
            const int padIndex = selectedPad;
            const std::array<juce::uint32, 16> palette {{
                0xff253c4a, 0xffe74c3c, 0xffe67e22, 0xfff1c40f,
                0xff2ecc71, 0xff16a085, 0xff3498db, 0xff2980b9,
                0xff9b59b6, 0xffe84393, 0xff95a5a6, 0xffecf0f1,
                0xff7f8c8d, 0xff1abc9c, 0xffd35400, 0xffc0392b
            }};
            juce::PopupMenu menu;
            const char* names[] = { "BLEU ARDOISE", "ROUGE", "ORANGE", "JAUNE",
                "VERT", "TURQUOISE", "BLEU", "BLEU PROFOND", "VIOLET", "ROSE",
                "GRIS CLAIR", "BLANC", "GRIS", "MENTHE", "CUIVRE", "BORDEAUX" };
            for (int i = 0; i < (int)palette.size(); ++i)
                menu.addItem(i + 1, names[i], true,
                    (juce::uint32)sampler.getPad(padIndex).colourArgb.load() == palette[(size_t)i]);
            const auto safe = juce::Component::SafePointer<LibertyDrumSamplerPanel>(this);
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&colourButton),
                [safe, padIndex, palette](int choice)
                {
                    if (safe == nullptr || choice < 1 || choice > (int)palette.size()) return;
                    safe->sampler.setPadColour(padIndex, (int)palette[(size_t)(choice - 1)]);
                    safe->refreshPadColours();
                });
        };
        colourButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff25323e));
        colourButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff344452));
        colourButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffc2d8e2));
        colourButton.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        addAndMakeVisible(colourButton);
        stopButton.setButtonText("STOP PAD");
        stopButton.onClick = [this] { sampler.stopPad(selectedPad); };
        stopButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff3b3038));
        stopButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff59404b));
        stopButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xfff0dce3));
        addAndMakeVisible(stopButton);
        loopButton.setButtonText("LOOP START / END");
        loopButton.setClickingTogglesState(true);
        loopButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff25323e));
        loopButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff23535d));
        loopButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffd1dce7));
        loopButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffeffcfd));
        loopButton.onClick = [this] { sampler.setPadLoop(selectedPad, loopButton.getToggleState()); };
        addAndMakeVisible(loopButton);
        exportButton.setButtonText("EXPORTER KIT");
        exportButton.onClick = [this]
        {
            kitChooser = std::make_unique<juce::FileChooser>("Exporter le kit Liberty",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("LibertyDrumKit.xml"),
                "*.xml");
            const auto safe = juce::Component::SafePointer<LibertyDrumSamplerPanel>(this);
            kitChooser->launchAsync(juce::FileBrowserComponent::saveMode
                                       | juce::FileBrowserComponent::canSelectFiles
                                       | juce::FileBrowserComponent::warnAboutOverwriting,
                [safe](const juce::FileChooser& chooser)
                {
                    if (safe == nullptr) return;
                    const auto target = chooser.getResult();
                    if (target != juce::File{} && !safe->sampler.exportPortableKit(target))
                        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                            "Export du kit", "Impossible de copier les samples ou de sauvegarder le kit.");
                });
        };
        exportButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff25323e));
        exportButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff344452));
        exportButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffc2d8e2));
        exportButton.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        addAndMakeVisible(exportButton);
        importButton.setButtonText("IMPORTER KIT");
        importButton.onClick = [this]
        {
            kitChooser = std::make_unique<juce::FileChooser>("Importer un kit Liberty", juce::File{}, "*.xml");
            const auto safe = juce::Component::SafePointer<LibertyDrumSamplerPanel>(this);
            kitChooser->launchAsync(juce::FileBrowserComponent::openMode
                                       | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser& chooser)
                {
                    if (safe == nullptr) return;
                    const auto target = chooser.getResult();
                    if (target != juce::File{} && safe->sampler.importPortableKit(target))
                    {
                        safe->refreshLabels();
                        safe->updateControls();
                        safe->waveform.repaint();
                    }
                    else if (target != juce::File{})
                        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                            "Import du kit", "Fichier de kit invalide.");
                });
        };
        importButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff25323e));
        importButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff344452));
        importButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffc2d8e2));
        importButton.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        addAndMakeVisible(importButton);
        factorySelector.addItem("FACTORY KITS", 1);
        for(int i=0;i<LibertyDrumPatterns::styleCount;++i)
            factorySelector.addItem(juce::String::fromUTF8(LibertyDrumPatterns::styleName(i)),i+2);
        factorySelector.setSelectedId(juce::jmax(1,sampler.getFactoryKit()+2),
            juce::dontSendNotification);
        factorySelector.onChange = [this]
        {
            const int kitIndex = factorySelector.getSelectedId() - 2;
            if (kitIndex >= 0 && sampler.loadFactoryKit(kitIndex))
            {
                selectedPad = 0;
                refreshLabels();
                updateControls();
                waveform.selectPad(selectedPad);
                samplePadSelector.setSelectedId(1,juce::dontSendNotification);
                waveform.repaint();
                status=juce::String::fromUTF8("KIT ")+
                    juce::String::fromUTF8(LibertyDrumPatterns::styleName(kitIndex))+
                    juce::String::fromUTF8(" : échantillons CC0 chargés. Le pattern reste indépendant.");
                repaint();
            }
            else if(kitIndex>=0)
            {
                status=juce::String::fromUTF8("Échec du chargement du kit : échantillons manquants.");
                repaint();
            }
        };
        addAndMakeVisible(factorySelector);
        addAndMakeVisible(waveform);
        waveform.onTrimChanged = [this] { updateControls(); };
        gainSlider.setRange(0.0, 2.0, 0.01);
        gainSlider.setValue(1.0, juce::dontSendNotification);
        gainSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 22);
        // Obsidian parameter readouts: consistent bright values on deep graphite.
        for (auto* slider : { &gainSlider, &panSlider, &pitchSlider })
        {
            slider->setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffd9f3f5));
            slider->setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff101821));
            slider->setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff48606d));
        }
        gainSlider.onValueChange = [this] { sampler.setPadGain(selectedPad, (float)gainSlider.getValue()); };
        addAndMakeVisible(gainSlider);
        panSlider.setRange(-1.0, 1.0, 0.01);
        panSlider.setValue(0.0, juce::dontSendNotification);
        panSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 22);
        panSlider.onValueChange = [this] { sampler.setPadPan(selectedPad, (float)panSlider.getValue()); };
        addAndMakeVisible(panSlider);
        pitchSlider.setRange(-24.0, 24.0, 1.0);
        pitchSlider.setValue(0.0, juce::dontSendNotification);
        pitchSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 22);
        pitchSlider.onValueChange = [this] { sampler.setPadPitch(selectedPad, (float)pitchSlider.getValue()); };
        addAndMakeVisible(pitchSlider);
        pitchLabel.setText("PITCH", juce::dontSendNotification);
        pitchLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(pitchLabel);
        startSlider.setRange(0.0, 99.0, 1.0);
        endSlider.setRange(1.0, 100.0, 1.0);
        startSlider.setValue(0.0, juce::dontSendNotification);
        endSlider.setValue(100.0, juce::dontSendNotification);
        for (auto* slider : { &startSlider, &endSlider })
        {
            slider->setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 22);
            // Obsidian trim readouts match gain, pan and pitch without changing ranges.
            slider->setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffd9f3f5));
            slider->setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff101821));
            slider->setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff48606d));
            addAndMakeVisible(*slider);
        }
        startSlider.onValueChange = [this] { applyTrim(); };
        endSlider.onValueChange = [this] { applyTrim(); };
        startLabel.setText("START", juce::dontSendNotification);
        endLabel.setText("END", juce::dontSendNotification);
        for (auto* label : { &startLabel, &endLabel })
        {
            label->setColour(juce::Label::textColourId, juce::Colours::white);
            addAndMakeVisible(*label);
        }
        chokeLabel.setText("CHOKE", juce::dontSendNotification);
        chokeLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(chokeLabel);
        chokeSelector.addItem("OFF", 1);
        for (int group = 1; group <= 8; ++group)
            chokeSelector.addItem("GROUPE " + juce::String(group), group + 1);
        chokeSelector.onChange = [this]
        {
            sampler.setPadChokeGroup(selectedPad, chokeSelector.getSelectedId() - 1);
        };
        addAndMakeVisible(chokeSelector);
        chokeFadeLabel.setText("FADE ms", juce::dontSendNotification);
        chokeFadeLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(chokeFadeLabel);
        chokeFadeSlider.setRange(1.0, 100.0, 1.0);
        chokeFadeSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 22);
        chokeFadeSlider.onValueChange = [this] { sampler.setPadChokeFade(selectedPad, (float)chokeFadeSlider.getValue()); };
        addAndMakeVisible(chokeFadeSlider);
        playModeLabel.setText("MODE", juce::dontSendNotification);
        playModeLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(playModeLabel);
        playModeSelector.addItem("ONE SHOT", 1);
        playModeSelector.addItem("GATE", 2);
        playModeSelector.onChange = [this] { sampler.setPadGateMode(selectedPad, playModeSelector.getSelectedId() == 2); };
        addAndMakeVisible(playModeSelector);
        const char* names[] = { "ATTACK", "DECAY", "SUSTAIN", "RELEASE" };
        const double maximums[] = { 2000.0, 2000.0, 100.0, 5000.0 };
        const double defaults[] = { 0.0, 0.0, 100.0, 8.0 };
        for (int k = 0; k < 4; ++k)
        {
            adsrLabels[(size_t)k].setText(names[k], juce::dontSendNotification);
            adsrLabels[(size_t)k].setColour(juce::Label::textColourId, juce::Colours::white);
            addAndMakeVisible(adsrLabels[(size_t)k]);
            auto& slider = adsrSliders[(size_t)k];
            slider.setRange(k == 3 ? 1.0 : 0.0, maximums[k], k == 2 ? 1.0 : 1.0);
            slider.setValue(defaults[k], juce::dontSendNotification);
            slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 22);
            slider.onValueChange = [this] { applyEnvelope(); };
            addAndMakeVisible(slider);
        }
        gainLabel.setText("GAIN", juce::dontSendNotification);
        panLabel.setText("PAN", juce::dontSendNotification);
        gainLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        panLabel.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(gainLabel);
        addAndMakeVisible(panLabel);
        // Secondary parameter captions are softer than editable values.
        for (auto* label : { &gainLabel, &panLabel, &pitchLabel, &startLabel,
                             &endLabel, &chokeLabel, &chokeFadeLabel, &playModeLabel })
            label->setColour(juce::Label::textColourId, juce::Colour(0xffb9c8d6));
        for (auto& label : adsrLabels)
            label.setColour(juce::Label::textColourId, juce::Colour(0xffb9c8d6));
        // Shared Obsidian control palette, without changing slider values or callbacks.
        for (auto* slider : { &gainSlider, &panSlider, &pitchSlider, &startSlider,
                              &endSlider, &chokeFadeSlider })
        {
            slider->setColour(juce::Slider::backgroundColourId, juce::Colour(0xff25323e));
            slider->setColour(juce::Slider::trackColourId, juce::Colour(0xff54d6dc));
            slider->setColour(juce::Slider::thumbColourId, juce::Colour(0xffe8eff7));
            slider->setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffd9f3f5));
            slider->setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff101821));
            slider->setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff48606d));
        }
        for (auto& slider : adsrSliders)
        {
            slider.setColour(juce::Slider::backgroundColourId, juce::Colour(0xff25323e));
            slider.setColour(juce::Slider::trackColourId, juce::Colour(0xff54d6dc));
            slider.setColour(juce::Slider::thumbColourId, juce::Colour(0xffe8eff7));
            slider.setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffd9f3f5));
            slider.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff101821));
            slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff48606d));
        }
        for (auto* selector : { &factorySelector, &chokeSelector, &playModeSelector })
        {
            selector->setColour(juce::ComboBox::backgroundColourId, LibertyUI::Colour::control);
            selector->setColour(juce::ComboBox::textColourId, LibertyUI::Colour::textPrimary);
            selector->setColour(juce::ComboBox::outlineColourId, LibertyUI::Colour::divider);
            selector->setColour(juce::ComboBox::arrowColourId, LibertyUI::Colour::accent);
        }
        // The same kit/pad model drives every page; no duplicate display-only controls.
        // Action colours are configured beside each button above, so their
        // individual Obsidian states are not overwritten by a shared palette.
        refreshLabels();
        updateControls();
        // JUCE assigns a component its initial dimensions only after ownership.
        // Layout calculations must never run against the default 0x0 size.
        setSize(960,700);
        setPage(0);
    }
    ~LibertyDrumSamplerPanel() override{stopTimer();learningPad=-1;sampler.setPatternPreviewPlaying(false);}
    void setTargetInstrumentLane(int lane){targetInstrumentLane=lane;repaint();}
    void stopPreview(bool closingWindow=false)
    {
        const bool wasPreviewing=sampler.isPatternPreviewPlaying();
        sampler.setPatternPreviewPlaying(false);
        // Closing the editor during ARRANGE must never stop song drum voices.
        if(wasPreviewing || (!closingWindow && (!transportPlaying||!transportPlaying())))
            sampler.stopAllPads();
        status="STOP";refreshPage();
    }
    void timerCallback() override
    {
        if(learningPad>=0&&hardwareLearnEvent)
        {
            const std::uint64_t event=hardwareLearnEvent();
            const auto serial=(std::uint32_t)(event>>32);
            if(serial!=learnBaseline)
            {
                learnBaseline=serial;
                const int kind=(int)((event>>24)&255);
                const int channel=(int)((event>>16)&255);
                const int number=(int)((event>>8)&255);
                if(kind==learningKind&&sampler.setPadMidiLearn(learningPad,kind,channel,number))
                {
                    const int assigned=learningPad;learningPad=-1;
                    status=juce::String::fromUTF8("MIDI LEARN : PAD ")+
                        juce::String(assigned+1)+" / "+(kind==1?"NOTE ":"CC ")+
                        juce::String(number)+" / CH "+juce::String(channel);
                    updatePadMidiTooltips();repaint();
                }
            }
        }
        if(transportPlaying&&transportPlaying()&&sampler.isPatternPreviewPlaying())stopPreview();
        if(projectTempo)sampler.setPatternTempo(projectTempo());
        const int preset=sampler.getActivePatternPreset();
        if(preset>=0)
        {
            const int style=preset/10,variation=preset%10;
            if(libraryStyleSelector.getSelectedId()!=style+1)
            {
                libraryStyleSelector.setSelectedId(style+1,juce::dontSendNotification);
                populateLibraryNames(style,variation);
            }
            else if(libraryPatternSelector.getSelectedId()!=variation+1)
                libraryPatternSelector.setSelectedId(variation+1,juce::dontSendNotification);
        }
        else if(libraryPatternSelector.getSelectedId()!=0)
            libraryPatternSelector.setSelectedId(0,juce::dontSendNotification);
        if(isShowing()&&sampler.isPatternPreviewPlaying())repaint();
    }
    void populateLibraryNames(int style,int variation)
    {
        if(style<0||style>=LibertyDrumPatterns::styleCount)return;
        libraryPatternSelector.clear(juce::dontSendNotification);
        for(int i=0;i<LibertyDrumPatterns::variationsPerStyle;++i)
            libraryPatternSelector.addItem(juce::String::fromUTF8(
                LibertyDrumPatterns::name(style,i)),i+1);
        libraryPatternSelector.setSelectedId(variation+1,juce::dontSendNotification);
    }
    void chooseLibraryPattern(int style,int variation)
    {
        const bool wasPlaying=sampler.isPatternPreviewPlaying();
        if(wasPlaying)sampler.setPatternPreviewPlaying(false);
        if(!sampler.loadFactoryPattern(style,variation))return;
        libraryStyleSelector.setSelectedId(style+1,juce::dontSendNotification);
        libraryPatternSelector.setSelectedId(variation+1,juce::dontSendNotification);
        status=juce::String::fromUTF8("RYTHME ")+juce::String(style*10+variation+1)+
            " / 100  -  "+juce::String::fromUTF8(LibertyDrumPatterns::styleName(style))+
            "  -  "+juce::String::fromUTF8(LibertyDrumPatterns::name(style,variation));
        if(wasPlaying && (!transportPlaying||!transportPlaying()))
            sampler.setPatternPreviewPlaying(true);
        patternGrid.repaint();refreshPage();
    }
    void setPage(int next)
    {
        page=juce::jlimit(0,2,next);refreshPage();resized();repaint();
    }
    void refreshPage()
    {
        const bool padsVisible=page==0,patternVisible=page==1,sampleVisible=page==2;
        for(auto& b:pads)b.setVisible(padsVisible);
        factorySelector.setVisible(padsVisible);
        for(auto* b:{&exportButton,&importButton})b->setVisible(padsVisible);
        for(auto* b:{&loadButton,&stopButton,&loopButton,&colourButton})b->setVisible(sampleVisible);
        waveform.setVisible(sampleVisible);samplePadSelector.setVisible(sampleVisible);
        for(auto* slider:{&gainSlider,&panSlider,&pitchSlider,&startSlider,&endSlider,&chokeFadeSlider})slider->setVisible(sampleVisible);
        for(auto& slider:adsrSliders)slider.setVisible(sampleVisible);
        for(auto* label:{&gainLabel,&panLabel,&pitchLabel,&startLabel,&endLabel,&chokeLabel,&chokeFadeLabel,&playModeLabel})label->setVisible(sampleVisible);
        for(auto& label:adsrLabels)label.setVisible(sampleVisible);
        chokeSelector.setVisible(sampleVisible);playModeSelector.setVisible(sampleVisible);
        patternGrid.setVisible(patternVisible);
        libraryStyleSelector.setVisible(patternVisible);
        libraryPatternSelector.setVisible(patternVisible);
        starterButton.setVisible(patternVisible);clearPatternButton.setVisible(patternVisible);insertButton.setVisible(patternVisible);
        for(auto* b:{&pagePads,&pagePattern,&pageSample})b->setToggleState(false,juce::dontSendNotification);
        (page==0?pagePads:page==1?pagePattern:pageSample).setToggleState(true,juce::dontSendNotification);
        previewPlay.setToggleState(sampler.isPatternPreviewPlaying(),juce::dontSendNotification);
        repaint();
    }
        bool isInterestedInFileDrag(const juce::StringArray& files) override
    {
        for (const auto& path : files)
        {
            const auto extension = juce::File(path).getFileExtension().toLowerCase();
            if (extension == ".wav" || extension == ".aif" || extension == ".aiff")
                return true;
        }
        return false;
    }
    void filesDropped(const juce::StringArray& files, int x, int y) override
    {
        int destination = selectedPad;
        for (int i = 0; i < LibertyDrumSampler::padCount; ++i)
            if (pads[(size_t)i].getBounds().contains(x, y))
            {
                destination = i;
                break;
            }
        for (const auto& path : files)
        {
            const juce::File file(path);
            const auto extension = file.getFileExtension().toLowerCase();
            if (extension != ".wav" && extension != ".aif" && extension != ".aiff")
                continue;
            if (sampler.loadPad(destination, file))
            {
                selectedPad = destination;
                updateControls();
                refreshLabels();
                waveform.selectPad(selectedPad);
                repaint();
            }
            break;
        }
    }
    void resized() override
    {
        constexpr int margin=14;
        pagePads.setBounds(margin,45,120,30);
        pagePattern.setBounds(margin+128,45,120,30);
        pageSample.setBounds(margin+256,45,160,30);
        previewPlay.setBounds(getWidth()-202,43,88,32);
        previewStop.setBounds(getWidth()-106,43,88,32);
        if(page==0)
        {
            factorySelector.setBounds(getWidth()-238,88,224,29);
            const int top=135,bottom=getHeight()-80,gap=12;
            const int totalWidth=getWidth()-2*margin;
            const int width=(totalWidth-gap*3)/4;
            const int height=(bottom-top-gap*3)/4;
            for(int pad=0;pad<LibertyDrumSampler::padCount;++pad)
                pads[(size_t)pad].setBounds(margin+(pad%4)*(width+gap),
                    top+(pad/4)*(height+gap),width,height);
            const int actionY=getHeight()-59,actionGap=10;
            const int actionWidth=(totalWidth-actionGap*3)/4;
            for(int i=0;i<4;++i)
                (i==0?loadButton:i==1?stopButton:i==2?exportButton:importButton).setBounds(
                    margin+i*(actionWidth+actionGap),actionY,actionWidth,30);
            // Loading a sample or stopping a pad is also available from PADS.
            loadButton.setVisible(true);stopButton.setVisible(true);
        }
        else if(page==1)
        {
            libraryStyleSelector.setBounds(margin,87,198,31);
            libraryPatternSelector.setBounds(margin+208,87,330,31);
            patternGrid.setBounds(margin,125,getWidth()-2*margin,getHeight()-266);
            const int actionY=getHeight()-95,available=getWidth()-2*margin,gap=10;
            starterButton.setBounds(margin,actionY,juce::jmin(180,available/4),34);
            clearPatternButton.setBounds(margin+190,actionY,juce::jmin(180,available/4),34);
            insertButton.setBounds(getWidth()-286,actionY,272,34);
        }
        else
        {
            samplePadSelector.setBounds(margin,87,245,28);
            waveform.setBounds(margin,134,getWidth()-2*margin,114);
            const int available=getWidth()-2*margin,gap=10,w=(available-gap*3)/4;
            for(int i=0;i<4;++i)
                (i==0?loadButton:i==1?stopButton:i==2?loopButton:colourButton).setBounds(
                    margin+i*(w+gap),264,w,30);
            const int columnGap=22,columnWidth=(available-columnGap)/2;
            const int labelW=90,top=316,rowGap=39;
            auto field=[&](juce::Label& label,juce::Component& control,int col,int row)
            {
                const int x=margin+col*(columnWidth+columnGap),y=top+row*rowGap;
                label.setBounds(x,y,labelW,28);
                control.setBounds(x+labelW,y,columnWidth-labelW,28);
            };
            field(gainLabel,gainSlider,0,0);field(panLabel,panSlider,1,0);
            field(pitchLabel,pitchSlider,0,1);field(startLabel,startSlider,1,1);
            field(endLabel,endSlider,0,2);field(chokeLabel,chokeSelector,1,2);
            field(chokeFadeLabel,chokeFadeSlider,0,3);field(playModeLabel,playModeSelector,1,3);
            for(int i=0;i<4;++i)field(adsrLabels[(size_t)i],adsrSliders[(size_t)i],i%2,4+i/2);
        }
    }
    void paint(juce::Graphics& g) override
    {
        g.setGradientFill(juce::ColourGradient(LibertyUI::Colour::header,0.f,0.f,
            LibertyUI::Colour::canvasDeep,0.f,(float)getHeight(),false));
        g.fillAll();
        g.setColour(LibertyUI::Colour::textPrimary);
        g.setFont(juce::Font(17.f,juce::Font::bold));
        g.drawText("LIBERTY DRUM STUDIO",14,7,getWidth()-28,28,juce::Justification::centredLeft);
        LibertyUI::accentRule(g,{14.f,39.f,(float)getWidth()-28.f,2.f});
        if(page==0)
        {
            g.setColour(LibertyUI::Colour::textMuted);g.setFont(11.f);
            g.drawText(juce::String::fromUTF8("16 PADS  •  KITS  •  JOUER AU CLIC"),14,91,480,30,juce::Justification::centredLeft);
            // The 16 clickable pad buttons paint their own artwork and
            // selection state; no duplicate overlay obscures their icons.
        }
        else if(page==1)
        {
            g.setColour(LibertyUI::Colour::textMuted);g.setFont(12.f);
            g.drawText(juce::String::fromUTF8("100 RYTHMES / 10 STYLES   •   4/4   •   ")+
                juce::String(sampler.getPatternTempo(),1)+" BPM",560,90,getWidth()-574,26,juce::Justification::centredRight);
            g.setColour(LibertyUI::Colour::textMuted);g.setFont(11.f);
            g.drawFittedText(juce::String::fromUTF8("Clic : ON/OFF     Maj + clic : vélocité     Glisser : dessiner"),
                {14,getHeight()-130,getWidth()-28,25},juce::Justification::centredLeft,1);
            g.setColour(LibertyUI::Colour::accentLight);g.setFont(12.f);
            g.drawText(targetInstrumentLane>=0
                ?juce::String::fromUTF8("DESTINATION : INSTRUMENT ")+juce::String(targetInstrumentLane+1)
                :juce::String::fromUTF8("CHOISISSEZ UNE PISTE INSTRUMENT"),
                14,getHeight()-55,getWidth()-28,20,juce::Justification::centredLeft);
        }
        else
        {
            g.setColour(LibertyUI::Colour::textMuted);g.setFont(11.f);
            g.drawText(juce::String::fromUTF8("FORME D'ONDE  •  START / END  •  ENVELOPPE  •  CHOKE"),
                280,90,getWidth()-300,26,juce::Justification::centredRight);
            g.setColour(LibertyUI::Colour::dividerSoft);
            g.fillRect(14,304,getWidth()-28,1);
        }
        g.setColour(LibertyUI::Colour::textMuted);
        g.setFont(juce::Font(11.f));
        g.drawFittedText(status,{14,getHeight()-28,getWidth()-28,21},
            juce::Justification::centredLeft,1);
    }
private:
    void openPadMidiMenu(int index)
    {
        selectedPad=index;waveform.selectPad(index);
        samplePadSelector.setSelectedId(index+1,juce::dontSendNotification);
        updateControls();
        juce::PopupMenu menu;
        menu.addSectionHeader("MIDI LEARN - PAD "+juce::String(index+1));
        menu.addItem(1,"APPRENDRE UNE NOTE MIDI");
        menu.addItem(2,"APPRENDRE UN CC MIDI");
        menu.addSeparator();
        menu.addItem(3,"EFFACER L'AFFECTATION",sampler.getPadMidiLearn(index)!=0);
        menu.addItem(4,"ANNULER L'APPRENTISSAGE",learningPad==index);
        menu.addSeparator();menu.addItem(5,"SOUND MATCH - SONS SIMILAIRES",bool(soundMatch)&&sampler.hasSample(index));
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&pads[(size_t)index]),
            [safe=juce::Component::SafePointer<LibertyDrumSamplerPanel>(this),index](int choice)
            {
                if(!safe)return;
                if(choice==5){safe->matchPad(index);return;}
                if(choice==1||choice==2)
                {
                    safe->learningPad=index;safe->learningKind=choice;
                    safe->learnBaseline=safe->hardwareLearnEvent?
                        (std::uint32_t)(safe->hardwareLearnEvent()>>32):0;
                    safe->status=juce::String::fromUTF8("MIDI LEARN : jouez ")+
                        (choice==1?"UNE NOTE":"UN CC")+" sur votre contrôleur pour le PAD "+
                        juce::String(index+1);
                }
                else if(choice==3)
                {
                    safe->sampler.clearPadMidiLearn(index);
                    safe->status=juce::String::fromUTF8("MIDI LEARN : affectation effacée.");
                    safe->updatePadMidiTooltips();
                }
                else if(choice==4)
                {
                    safe->learningPad=-1;
                    safe->status=juce::String::fromUTF8("MIDI LEARN : annulé.");
                }
                safe->repaint();
            });
    }
    void matchPad(int index)
    {
        if(!soundMatch||!sampler.hasSample(index))return;
        const auto& pad=sampler.getPad(index);auto snapshot=std::atomic_load(&pad.audio);
        if(!snapshot)return;
        juce::File source;if(juce::File::isAbsolutePath(pad.sourcePath))source=juce::File(pad.sourcePath);
        auto safe=juce::Component::SafePointer<LibertyDrumSamplerPanel>(this);
        soundMatch(snapshot,pad.sourceRate.load(),pad.name,source,[safe,index,snapshot](const juce::File& file){
            if(safe==nullptr||!safe->isShowing())return;
            // Never overwrite a pad changed during the asynchronous search.
            if(std::atomic_load(&safe->sampler.getPad(index).audio)!=snapshot){safe->status=juce::String::fromUTF8("Pad modifié : relancez la recherche.");safe->repaint();return;}
            if(safe->sampler.loadPad(index,file)){safe->refreshLabels();safe->updateControls();safe->waveform.repaint();safe->status=juce::String::fromUTF8("Sample remplacé.");safe->repaint();}
        });
    }
    void updatePadMidiTooltips()
    {
        for(int i=0;i<LibertyDrumSampler::padCount;++i)
        {
            const auto raw=sampler.getPadMidiLearn(i);
            pads[(size_t)i].setMidiLearnAssigned(raw!=0);
            if(raw)
                pads[(size_t)i].setTooltip(
                    juce::String::fromUTF8("MIDI LEARN : ")+
                    (((raw>>16)&255)==1?"NOTE ":"CC ")+juce::String(raw&255)+
                    " / CH "+juce::String((raw>>8)&255)+
                    juce::String::fromUTF8(" — clic droit pour modifier"));
            else pads[(size_t)i].setTooltip(juce::String::fromUTF8(
                "Clic droit : APPRENDRE NOTE / CC MIDI"));
        }
    }
    void refreshPadColours()
    {
        for (int i = 0; i < LibertyDrumSampler::padCount; ++i)
            pads[(size_t)i].setColour(juce::TextButton::buttonColourId,
                juce::Colour((juce::uint32)sampler.getPad(i).colourArgb.load()));
    }
    void applyEnvelope()
    {
        sampler.setPadEnvelope(selectedPad, (float)adsrSliders[0].getValue(),
            (float)adsrSliders[1].getValue(), (float)adsrSliders[2].getValue() / 100.0f,
            (float)adsrSliders[3].getValue());
    }
    void applyTrim()
    {
        auto start = (float)startSlider.getValue() / 100.0f;
        auto end = (float)endSlider.getValue() / 100.0f;
        if (end < start + 0.01f)
        {
            end = juce::jmin(1.0f, start + 0.01f);
            endSlider.setValue(end * 100.0f, juce::dontSendNotification);
        }
        sampler.setPadTrim(selectedPad, start, end);
        waveform.repaint();
    }
    void updateControls()
    {
        // One visual selection state across PADS, PATTERN and SAMPLE.
        for(int i=0;i<LibertyDrumSampler::padCount;++i)
            pads[(size_t)i].setPadSelected(i==selectedPad);
        const auto& pad = sampler.getPad(selectedPad);
        loopButton.setToggleState(pad.loopEnabled.load(), juce::dontSendNotification);
        gainSlider.setValue(pad.gain.load(), juce::dontSendNotification);
        panSlider.setValue(pad.pan.load(), juce::dontSendNotification);
        pitchSlider.setValue(pad.pitchSemitones.load(), juce::dontSendNotification);
        startSlider.setValue(pad.startFraction.load() * 100.0f, juce::dontSendNotification);
        endSlider.setValue(pad.endFraction.load() * 100.0f, juce::dontSendNotification);
        chokeSelector.setSelectedId(pad.chokeGroup.load() + 1, juce::dontSendNotification);
        chokeFadeSlider.setValue(pad.chokeFadeMs.load(), juce::dontSendNotification);
        playModeSelector.setSelectedId(pad.gateMode.load() ? 2 : 1, juce::dontSendNotification);
        const double values[] = { pad.attackMs.load(), pad.decayMs.load(), pad.sustain.load() * 100.0, pad.releaseMs.load() };
        for (int k = 0; k < 4; ++k)
            adsrSliders[(size_t)k].setValue(values[k], juce::dontSendNotification);
    }
    void refreshLabels()
    {
        refreshPadColours();
        for (int i = 0; i < LibertyDrumSampler::padCount; ++i)
        {
            const bool loaded=sampler.hasSample(i);
            pads[(size_t)i].configure(loaded?sampler.getPad(i).name
                :"PAD "+juce::String(i+1),i,loaded);
        }
        updatePadMidiTooltips();
        patternGrid.repaint();
    }
    LibertyDrumSampler& sampler;
    std::array<LibertyDrumArt::Button, LibertyDrumSampler::padCount> pads;
    juce::TextButton loadButton, stopButton, exportButton, importButton, loopButton, colourButton;
    juce::ComboBox factorySelector;
    LibertyDrumWaveform waveform;
    juce::Slider gainSlider, panSlider, pitchSlider, startSlider, endSlider;
    juce::Label gainLabel, panLabel, pitchLabel, startLabel, endLabel, chokeLabel;
    juce::ComboBox chokeSelector;
    juce::Slider chokeFadeSlider;
    juce::Label chokeFadeLabel;
    juce::ComboBox playModeSelector;
    juce::Label playModeLabel;
    std::array<juce::Slider, 4> adsrSliders;
    std::array<juce::Label, 4> adsrLabels;
    int selectedPad = 0;
    int page=0,targetInstrumentLane=-1;
    std::function<bool(int)> insertPattern;
    std::function<bool()> transportPlaying;
    std::function<double()> projectTempo;
    LibertyDrumPatternGrid patternGrid;
    std::function<std::uint64_t()> hardwareLearnEvent;
    std::function<void(std::shared_ptr<const juce::AudioBuffer<float>>,double,juce::String,juce::File,std::function<void(const juce::File&)>)> soundMatch;
    int learningPad=-1,learningKind=1;
    std::uint32_t learnBaseline=0;
    juce::TextButton pagePads,pagePattern,pageSample,previewPlay,previewStop;
    juce::TextButton starterButton,clearPatternButton,insertButton;
    juce::ComboBox samplePadSelector,libraryStyleSelector,libraryPatternSelector;
    juce::String status=juce::String::fromUTF8("Prêt : 100 rythmes, 10 kits CC0.");
    std::unique_ptr<juce::FileChooser> chooser, kitChooser;
};
