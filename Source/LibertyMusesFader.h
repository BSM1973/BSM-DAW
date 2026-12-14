#pragma once
#include "AudioEngine.h"
#include <optional>

namespace liberty::muses {
// One static clip and a linear strip only. The fader precedes the inserts.
// Bind before arming, then reconstruct the same state on explicit confirmation.
struct FaderCapture {
    int lane=-1, count=0, bus=-1;
    std::uint64_t topology=0, content=0, inserts=0;
    double rate=0.;
    float gain=0,pan=0;
    AudioEngine::ChannelProcessingSettings strip;
    std::weak_ptr<const juce::AudioBuffer<float>> source;
    juce::String clip;
    static std::optional<FaderCapture> read(AudioEngine& engine,int index,std::uint64_t revision){
        const auto insertsBefore=LibertyAudioInsertRevision::read(index);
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
        f.inserts=LibertyAudioInsertRevision::read(index);
        if(f.inserts!=insertsBefore)return {};
        return f;
    }
    bool matches(AudioEngine& engine,std::uint64_t revision,float expected)const{
        if(topology!=revision||engine.isPlaying())return false;
        auto now=read(engine,lane,revision);
        if(!now||now->count!=count||now->content!=content||now->inserts!=inserts||now->bus!=bus||now->rate!=rate||
           now->gain!=expected||now->pan!=pan||now->clip!=clip||source.expired()||
           now->source.lock()!=source.lock())return false;
        const auto& s=now->strip;
        if(s.inputGainDb!=strip.inputGainDb||s.highPassHz!=strip.highPassHz||
           s.eqEnabled!=strip.eqEnabled||s.eqLowDb!=strip.eqLowDb||
           s.eqMidDb!=strip.eqMidDb||s.eqHighDb!=strip.eqHighDb)return false;
        return true;
    }
    bool commit(AudioEngine& engine,std::uint64_t revision,double db,float* applied=nullptr)const{
        return matches(engine,revision,gain)&&engine.attenuateMusesFader(lane,gain,db,applied);
    }
};

// Message-thread history shared by both PRE/POST entry points. No audio
// buffers are retained. The cursor moves only after a successful exchange.
class FaderHistory final {
    struct Edit { FaderCapture before;float after; };
    static constexpr size_t limit=64;
    std::vector<Edit> edits;
    size_t cursor=0;
    std::uint64_t version=0;
public:
    std::uint64_t generation()const noexcept{return version;}
    int lane(bool redo,std::uint64_t revision)const noexcept{
        if(redo?cursor==edits.size():cursor==0)return -1;
        const auto& f=edits[redo?cursor:cursor-1].before;
        return f.topology==revision?f.lane:-1;
    }
    bool apply(AudioEngine& engine,std::uint64_t revision,const FaderCapture& capture,double db){
        Edit edit{capture,0.f};
        edits.reserve(limit);
        if(!capture.commit(engine,revision,db,&edit.after))return false;
        if(!edits.empty()&&edits.front().before.topology!=revision){edits.clear();cursor=0;}
        edits.erase(edits.begin()+cursor,edits.end());
        if(edits.size()==limit)edits.erase(edits.begin());
        edits.push_back(std::move(edit));
        cursor=edits.size();++version;
        return true;
    }
    bool restore(AudioEngine& engine,std::uint64_t revision,bool redo,int displayedLane){
        if(displayedLane<0||lane(redo,revision)!=displayedLane||engine.isPlaying()||
           engine.isStepPreviewPlaying()||engine.isInputMonitoringEnabled()||engine.musesMonitor().active())return false;
        const auto& edit=edits[redo?cursor:cursor-1];
        float expected=redo?edit.before.gain:edit.after;
        const float target=redo?edit.after:edit.before.gain;
        if(!edit.before.matches(engine,revision,expected))return false;
        if(!engine.tracks[size_t(displayedLane)]->gain.compare_exchange_strong(expected,target))return false;
        if(redo)++cursor;else --cursor;
        ++version;
        return true;
    }
};
}
