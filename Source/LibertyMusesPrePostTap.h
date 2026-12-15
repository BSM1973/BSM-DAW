#pragma once
#include "LibertyInsertPresence.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
namespace liberty::muses {
// One audio producer and one message-thread consumer. Fixed one-shot capture.
// No callbacks, locks, heap allocations or waiting in begin/end.
inline constexpr size_t prePostFrames=8192;
struct PrePostSnapshot{
    int lane=-1;
    double rate=0.;
    std::int64_t firstFrame=0;
    size_t frames=0;
    std::array<std::array<float,prePostFrames>,2> pre{},post{};
    std::uint64_t insertRevision=0,captureId=0;
    bool insertsCurrent() const noexcept {
        return insertRevision==LibertyAudioInsertRevision::read(lane);
    }
};
class PrePostTap final{
    enum Phase:int {idle,configuring,armed,writing,ready,cancelling,reading};
    static_assert(std::atomic<int>::is_always_lock_free,"tap state must be lock-free");
    std::atomic<int> phase{idle},lane{-1};
    PrePostSnapshot data;
    size_t pending=0,unchangedPrefix=0;
    std::atomic<std::uint64_t> delivered{0};
    void publish(Phase next)noexcept{
        int expected=writing;
        if(!phase.compare_exchange_strong(expected,next,std::memory_order_release,std::memory_order_relaxed)){
            // Only a concurrent cancellation can change the writing phase.
            phase.store(idle,std::memory_order_release);
        }
    }
public:
    bool arm(int selected)noexcept{
        if(selected<0||selected>=512)return false;
        int expected=idle;
        if(!phase.compare_exchange_strong(expected,configuring,std::memory_order_acq_rel))return false;
        lane.store(selected,std::memory_order_relaxed);data.lane=selected;
        data.frames=0;data.rate=0.;data.firstFrame=0;pending=0;
        data.insertRevision=LibertyAudioInsertRevision::read(selected);
        if(LibertyAudioInsertRevision::editing(selected)){
            phase.store(idle,std::memory_order_release);
            return false;
        }
        phase.store(armed,std::memory_order_release);return true;
    }
    // The device is about to resume callback processing. A partial
    // excerpt cannot span two device runs, even at the same sample rate.
    void restartPending()noexcept{
        int expected=armed;
        if(!phase.compare_exchange_strong(expected,writing,std::memory_order_acq_rel))return;
        data.frames=0;pending=0;
        publish(armed);
    }
    void cancel()noexcept{
        auto state=phase.load(std::memory_order_acquire);
        for(;;){
            if(state!=armed&&state!=ready&&state!=writing)return;
            const int next=state==writing?cancelling:idle;
            if(phase.compare_exchange_weak(state,next,std::memory_order_acq_rel))return;
        }
    }
    bool isReady()const noexcept{return phase.load(std::memory_order_acquire)==ready;}
    bool isBusy()const noexcept{
        const int state=phase.load(std::memory_order_acquire);
        return state==armed||state==writing||state==cancelling||state==configuring;
    }
    size_t begin(int selected,double rate,std::int64_t position,const float* const* pcm,int channels,int frames)noexcept{
        // Closed analyzer: one relaxed atomic load per audio lane.
        if(phase.load(std::memory_order_relaxed)!=armed||lane.load(std::memory_order_relaxed)!=selected)return 0;
        int expected=armed;
        if(!phase.compare_exchange_strong(expected,writing,std::memory_order_acq_rel))return 0;
        if(lane.load(std::memory_order_relaxed)!=selected){publish(armed);return 0;}
        if(!pcm||channels<1||channels>2||frames<=0||!pcm[0]||(channels==2&&!pcm[1])||
           !std::isfinite(rate)||rate<44100.||rate>192000.||position<0||position>INT64_MAX-int64_t(prePostFrames)){
            publish(idle);return 0;
        }
        // Never join excerpts across seeks, loops, missing blocks or rate changes.
        if(data.frames&& (data.rate!=rate||position!=data.firstFrame+int64_t(data.frames)))data.frames=0;
        if(!data.frames){data.firstFrame=position;data.rate=rate;unchangedPrefix=0;}
        pending=std::min(size_t(frames),prePostFrames-data.frames);
        for(size_t ch=0;ch<2;++ch)std::copy_n(pcm[channels==1?0:ch],pending,data.pre[ch].data()+data.frames);
        return pending;
    }
    // A nonblocking insert miss invalidates the entire partial pair.
    // Retry from the next contiguous block unless cancelled by the UI.
    void discardBlock(size_t count)noexcept{
        if(!count)return;
        data.frames=0;pending=0;
        publish(armed);
    }
    void end(size_t count,const float* const* pcm,int channels,int frames,bool unchanged=false)noexcept{
        if(!count)return;
        if(phase.load(std::memory_order_relaxed)==cancelling){pending=0;publish(idle);return;}
        if(count!=pending||!pcm||channels<1||channels>2||frames<=0||size_t(frames)<count||!pcm[0]||(channels==2&&!pcm[1])){
            pending=0;publish(idle);return;
        }
        // The engine can guarantee untouched PCM only for a neutral strip
        // without inserts. Once processing starts, retain every POST block
        // through completion, including any subsequent neutral blocks.
        if(unchanged&&unchangedPrefix==data.frames)unchangedPrefix+=count;
        else for(size_t ch=0;ch<2;++ch)
            std::copy_n(pcm[channels==1?0:ch],count,data.post[ch].data()+data.frames);
        data.frames+=count;pending=0;
        publish(data.frames==prePostFrames?ready:armed);
    }
    std::uint64_t deliveredCount()const noexcept{return delivered.load(std::memory_order_relaxed);}
    bool take(PrePostSnapshot& output)noexcept{
        if(!isReady())return false;
        int expected=ready;
        if(!phase.compare_exchange_strong(expected,reading,std::memory_order_acq_rel))return false;
        if(!data.insertsCurrent()){
            phase.store(idle,std::memory_order_release);
            return false;
        }
        // Materialise independent PRE and POST arrays off the audio thread.
        output.lane=data.lane;output.rate=data.rate;output.firstFrame=data.firstFrame;
        output.frames=data.frames;output.pre=data.pre;
        output.insertRevision=data.insertRevision;
        for(size_t ch=0;ch<2;++ch){
            auto* dst=output.post[ch].data();
            if(unchangedPrefix)std::copy_n(data.pre[ch].data(),unchangedPrefix,dst);
            if(unchangedPrefix<data.frames)
                std::copy_n(data.post[ch].data()+unchangedPrefix,data.frames-unchangedPrefix,dst+unchangedPrefix);
        }
        if(!output.insertsCurrent()){
            phase.store(idle,std::memory_order_release);
            return false;
        }
        output.captureId=delivered.fetch_add(1,std::memory_order_relaxed)+1;
        phase.store(idle,std::memory_order_release);return true;
    }
};
}
