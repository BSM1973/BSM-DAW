#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

// The two singleton FX managers share one revision per capturable audio
// lane. Parameter callbacks may originate on the audio thread. No plugin
// pointer, editor lock or state serialization is needed by the consumer.
class LibertyAudioInsertRevision final {
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    inline static std::array<std::atomic<std::uint64_t>,512> revisions{};
    inline static std::array<std::atomic<unsigned>,512> gestures{};
    static_assert(std::atomic<unsigned>::is_always_lock_free);
public:
    static bool editing(int lane) noexcept {
        return lane>=0&&std::size_t(lane)<gestures.size()&&
               gestures[std::size_t(lane)].load(std::memory_order_acquire)!=0;
    }
    static void changed(int lane) noexcept {
        if(lane>=0&&std::size_t(lane)<revisions.size())
            revisions[std::size_t(lane)].fetch_add(1,std::memory_order_release);
    }
    static std::uint64_t read(int lane) noexcept {
        return lane>=0&&std::size_t(lane)<revisions.size()
            ?revisions[std::size_t(lane)].load(std::memory_order_acquire):0;
    }
    // Allocate on listener registration only. Gesture end B must never
    // release gesture A, even when both belong to the same processor.
    class Gestures final {
        std::unique_ptr<std::atomic<unsigned>[]> depth;
        int parameters=0;
    public:
        void prepare(int count){
            if(count<=0)return;
            depth=std::make_unique<std::atomic<unsigned>[]>(std::size_t(count));
            for(int i=0;i<count;++i)depth[i].store(0,std::memory_order_relaxed);
            parameters=count;
        }
        void begin(int lane,int index) noexcept {
            if(lane<0||std::size_t(lane)>=gestures.size())return;
            if(index>=0&&index<parameters){
                gestures[std::size_t(lane)].fetch_add(1,std::memory_order_release);
                depth[index].fetch_add(1,std::memory_order_release);
            }
            // Also expire evidence on events outside the registered layout.
            changed(lane);
        }
        void end(int lane,int index) noexcept {
            changed(lane);
            if(lane<0||std::size_t(lane)>=gestures.size()||index<0||index>=parameters)return;
            auto& current=depth[index];
            auto count=current.load(std::memory_order_acquire);
            while(count){
                if(current.compare_exchange_weak(count,count-1,std::memory_order_acq_rel)){
                    gestures[std::size_t(lane)].fetch_sub(1,std::memory_order_release);
                    break;
                }
            }
        }
        // Only after removing the listener, never in the render callback.
        void detach(int lane) noexcept {
            if(lane<0||std::size_t(lane)>=gestures.size())return;
            unsigned open=0;
            for(int i=0;i<parameters;++i)open+=depth[i].load(std::memory_order_relaxed);
            if(open){
                changed(lane);
                gestures[std::size_t(lane)].fetch_sub(open,std::memory_order_release);
            }
            parameters=0;
            depth.reset();
        }
    };
};

// Writers hold their manager's existing lock. Audio sees only occupancy,
// never a processor pointer. Loaded slots still use the protected renderer.
class LibertyInsertPresence final {
    static_assert(std::atomic<unsigned>::is_always_lock_free,"insert masks must be lock-free");
    static constexpr int lanes=1024;
    std::array<std::atomic<unsigned>,2*lanes> masks{};
public:
    LibertyInsertPresence() noexcept {
        for(auto& mask:masks)mask.store(0,std::memory_order_relaxed);
    }
    void clear() noexcept {
        for(int i=0;i<2*lanes;++i){
            const auto prior=masks[std::size_t(i)].exchange(0,std::memory_order_release);
            if(i<lanes&&prior)LibertyAudioInsertRevision::changed(i);
        }
    }
    void publish(int lane,bool instrument,unsigned occupied) noexcept {
        if(lane>=0&&lane<lanes){
            const auto next=occupied&255u;
            const auto prior=masks[std::size_t(lane+(instrument?lanes:0))].exchange(next,std::memory_order_release);
            // Replacing an insert in the same slot preserves the mask.
            if(!instrument&&(prior||next))LibertyAudioInsertRevision::changed(lane);
        }
    }
    unsigned read(int lane,bool instrument)const noexcept {
        if(lane<0)return 0;
        if(lane>=lanes)return 255u; // keep legacy slot checks beyond the cache
        return masks[std::size_t(lane+(instrument?lanes:0))].load(std::memory_order_acquire);
    }
    template<class Hosted,class Knob>
    static void visit(unsigned hosted,unsigned knob,Hosted processHost,Knob processKnob){
        if(!(hosted|knob))return;
        for(int i=0;i<8;++i){
            if(hosted&(1u<<i))processHost(i);
            if(knob&(1u<<i))processKnob(i);
        }
    }
};
