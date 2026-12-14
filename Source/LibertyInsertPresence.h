#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

// The two singleton FX managers share one revision per capturable audio
// lane. Parameter callbacks may originate on the audio thread. No plugin
// pointer, editor lock or state serialization is needed by the consumer.
class LibertyAudioInsertRevision final {
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    inline static std::array<std::atomic<std::uint64_t>,512> revisions{};
public:
    static void changed(int lane) noexcept {
        if(lane>=0&&std::size_t(lane)<revisions.size())
            revisions[std::size_t(lane)].fetch_add(1,std::memory_order_release);
    }
    static std::uint64_t read(int lane) noexcept {
        return lane>=0&&std::size_t(lane)<revisions.size()
            ?revisions[std::size_t(lane)].load(std::memory_order_acquire):0;
    }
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
