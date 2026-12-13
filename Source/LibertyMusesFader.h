#pragma once
#include "AudioEngine.h"
#include <optional>

namespace liberty::muses {
// One static clip and a linear strip only. The fader precedes the inserts.
// Bind before arming, then reconstruct the same state on explicit confirmation.
struct FaderCapture {
    int lane=-1, count=0, bus=-1;
    std::uint64_t topology=0, content=0;
    double rate=0.;
    float gain=0,pan=0;
    AudioEngine::ChannelProcessingSettings strip;
    std::weak_ptr<const juce::AudioBuffer<float>> source;
    juce::String clip;
    static std::optional<FaderCapture> read(AudioEngine& engine,int index,std::uint64_t revision){
        if(index<0||index>=engine.getAudioTrackCount()||engine.isTrackMuted(index)||
           engine.hasMusesInsert(index))return {};
        const auto clips=engine.getArrangementAudioClips(index);
        if(clips.size()!=1)return {};
        const auto& c=clips.front();
        if(c.muted||c.gainAutomation||c.panAutomation||c.warp.enabled||c.spectralCache)return {};
        FaderCapture f;
        f.strip=engine.getChannelProcessingSettings(index);
        if(f.strip.compressorEnabled||f.strip.gateEnabled)return {};
        f.lane=index;f.count=engine.getAudioTrackCount();f.topology=revision;
        f.content=engine.getAudioContentRevision(index);f.bus=engine.getTrackMixerBus(index);
        f.rate=engine.getSampleRate();f.gain=engine.getTrackGain(index);f.pan=engine.getTrackPan(index);
        f.source=c.sourceBuffer?c.sourceBuffer:engine.getAudioBufferSnapshot(index);
        if(f.source.expired()||!std::isfinite(f.gain)||f.gain<=0||f.gain>2)return {};
        juce::XmlElement xml("clip");
        AudioEngine::writeAudioClipProperties(xml,c);
        f.clip=xml.toString();
        return f;
    }
    bool commit(AudioEngine& engine,std::uint64_t revision,double db)const{
        if(topology!=revision||engine.isPlaying())return false;
        auto now=read(engine,lane,revision);
        if(!now||now->count!=count||now->content!=content||now->bus!=bus||now->rate!=rate||
           now->gain!=gain||now->pan!=pan||now->clip!=clip||source.expired()||
           now->source.lock()!=source.lock())return false;
        const auto& s=now->strip;
        if(s.inputGainDb!=strip.inputGainDb||s.highPassHz!=strip.highPassHz||
           s.eqEnabled!=strip.eqEnabled||s.eqLowDb!=strip.eqLowDb||
           s.eqMidDb!=strip.eqMidDb||s.eqHighDb!=strip.eqHighDb)return false;
        return engine.attenuateMusesFader(lane,gain,db);
    }
};
}
