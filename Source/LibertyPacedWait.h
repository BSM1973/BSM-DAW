#pragma once
#include "LibertyCpuMeter.h"
#include <thread>
#if defined(__APPLE__)
#include <mach/mach_time.h>
#include <sys/event.h>
#include <unistd.h>
#endif

namespace LibertyCpu {
// Convert only the remaining interval, never the epoch of steady_clock.
// Mach ticks are not necessarily nanoseconds. Round up and reject overflow.
inline bool machDeadline(std::uint64_t now,std::uint64_t ns,
                         std::uint32_t numer,std::uint32_t denom,std::uint64_t& target) noexcept {
    constexpr auto max=(std::numeric_limits<std::uint64_t>::max)();
    if(!numer||!denom||!ns||ns>max/denom)return false;
    const auto product=ns*denom;
    const auto ticks=product/numer+(product%numer!=0);
    if(now>max-ticks)return false;
    target=now+ticks;
    return target<=std::uint64_t((std::numeric_limits<std::int64_t>::max)());
}

// Only used by the detached, paced test driver. Never created by the device
// callback. All paths keep the original absolute steady-clock deadlines.
class PacedWait final {
#if defined(__APPLE__)
    int queue=-1;
    mach_timebase_info_data_t scale{};
    bool waitForTimer(std::uint64_t machNow,std::uint64_t ns) noexcept {
        std::uint64_t target{};
        if(queue<0||!machDeadline(machNow,ns,scale.numer,scale.denom,target))return false;
        struct kevent64_s request{},result{};
        EV_SET64(&request,1,EVFILT_TIMER,EV_ADD|EV_ENABLE|EV_ONESHOT,
                 NOTE_MACHTIME|NOTE_ABSOLUTE|NOTE_CRITICAL|NOTE_LEEWAY,
                 static_cast<std::int64_t>(target),0,0,0);
        // Bound the system call even if no notification is delivered.
        const auto limit=ns+10000000ULL;
        const timespec timeout{static_cast<time_t>(limit/1000000000ULL),
                               static_cast<long>(limit%1000000000ULL)};
        return ::kevent64(queue,&request,1,&result,1,0,&timeout)==1&&
               result.filter==EVFILT_TIMER&&result.ident==1&&!(result.flags&EV_ERROR);
    }
#endif
public:
    std::uint64_t waits=0,skipped=0,fallbacks=0;
    explicit PacedWait(bool enabled) noexcept {
#if defined(__APPLE__)
        if(enabled&&::mach_timebase_info(&scale)==KERN_SUCCESS&&scale.numer&&scale.denom)
            queue=::kqueue();
#else
        (void)enabled;
#endif
    }
    ~PacedWait(){
#if defined(__APPLE__)
        if(queue>=0)::close(queue);
#endif
    }
    PacedWait(const PacedWait&)=delete;
    PacedWait& operator=(const PacedWait&)=delete;
    const char* method()const noexcept {
#if defined(__APPLE__)
        if(queue>=0)return "kevent64";
#endif
        return "sleep_until";
    }
    PacedRelease until(Clock::time_point due){
#if defined(__APPLE__)
        const auto machNow=::mach_absolute_time();
#endif
        const auto now=Clock::now();
        if(now>=due){++skipped;return {now,false};}
        ++waits;
#if defined(__APPLE__)
        const auto ns=std::chrono::ceil<std::chrono::nanoseconds>(due-now).count();
        if(waitForTimer(machNow,static_cast<std::uint64_t>(ns))){
            const auto wake=Clock::now();
            if(wake>=due)return {wake,true};
        }
        // Interrupted, unsupported, or early notification. Never spin,
        // skip a block, shift the timeline, or report a fallback as native.
        ++fallbacks;
#endif
        std::this_thread::sleep_until(due);
        return {Clock::now(),true};
    }
};
}
