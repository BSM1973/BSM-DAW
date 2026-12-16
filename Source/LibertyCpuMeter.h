#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <limits>
#if defined(__APPLE__)
#include <time.h>
#endif
namespace LibertyCpu {
using Clock=std::chrono::steady_clock;
struct Snapshot {
    std::uint64_t blocks{},elapsedNs{},budgetNs{},peakBasisPoints{},overruns{};
    double averagePercent() const noexcept {return budgetNs?100.0*double(elapsedNs)/double(budgetNs):0.0;}
    double peakPercent() const noexcept {return double(peakBasisPoints)/100.0;}
};
inline std::uint64_t budgetFor(double rate,int frames) noexcept {
    if(!std::isfinite(rate)||rate<=0||frames<=0)return 0;
    const double ns=1.e9*double(frames)/rate;
    return ns>=1.0&&ns<double((std::numeric_limits<std::uint64_t>::max)())?static_cast<std::uint64_t>(ns):0;
}
// Detached test driver only. Sample thread CPU outside the renderer and
// classify only overruns already recorded by the existing wall-clock meter.
struct DeadlineBreakdown {
    struct Miss {
        int frame{};
        std::uint64_t wallNs{},limitNs{};
        std::int64_t cpuNs=-1;
    };
    std::array<Miss,8> first{};
    std::uint64_t over=0,within=0,unknown=0;
    void observe(int frame,const Snapshot& before,const Snapshot& after,
                 std::int64_t start,std::int64_t end,std::uint64_t limit) noexcept {
        if(after.overruns==before.overruns)return;
        if(total()<first.size())
            first[total()]={frame,after.elapsedNs-before.elapsedNs,limit,
                            start>=0&&end>=start?end-start:-1};
        classify(start,end,limit);
    }
    std::uint64_t total()const noexcept{return over+within+unknown;}
    static std::int64_t threadNs() noexcept {
#if defined(__APPLE__)
        timespec ts{};
        if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts)==0)
            return static_cast<std::int64_t>(ts.tv_sec)*1000000000LL+ts.tv_nsec;
#endif
        return -1;
    }
    void classify(std::int64_t begin,std::int64_t end,std::uint64_t budget) noexcept {
        if(begin<0||end<begin||budget==0)++unknown;
        else if(static_cast<std::uint64_t>(end-begin)>budget)++over;
        else ++within;
    }
};
// Detached GROUP driver. Boundaries partition the existing outer clocks.
// Wall intervals include scheduling delays. CPU intervals include probe cost.
struct GroupPhases {
    enum Stage : std::size_t { setup, audio, instruments, buses, master, count };
    using Times=std::array<std::int64_t,count>;
    struct Sample { Times wall{},cpu{}; bool valid=false,cpuValid=false; };
    std::array<Clock::time_point,count> at{};
    Times thread{};
    std::size_t seen=0;
    void mark(Stage stage) noexcept {
        at[stage]=Clock::now();
        thread[stage]=DeadlineBreakdown::threadNs();
        seen|=std::size_t(1)<<stage;
    }
    Sample finish(Clock::time_point start,std::int64_t cpuStart) const noexcept {
        Sample result;
        if(seen!=(std::size_t(1)<<count)-1)return result;
        result.cpuValid=cpuStart>=0;
        for(std::size_t i=0;i<count;++i){
            if(at[i]<start)return {};
            result.wall[i]=std::chrono::duration_cast<std::chrono::nanoseconds>(at[i]-start).count();
            if(thread[i]<cpuStart)result.cpuValid=false;
            if(result.cpuValid)result.cpu[i]=thread[i]-cpuStart;
            start=at[i];cpuStart=thread[i];
        }
        if(!result.cpuValid)result.cpu.fill(-1);
        result.valid=true;
        return result;
    }
};
// One serial audio insert per block in the hosted test. Wall time inside
// the call includes the host wrapper and any preemption, not just plugin DSP.
struct HostedBlock {
    std::uint64_t elapsedNs{},calls{},failed{};
    void add(Clock::duration duration,bool ok) noexcept {
        elapsedNs+=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count());
        ++calls;
        if(!ok)++failed;
    }
};
struct HostedTiming {
    struct Miss {
        int frame{};
        std::uint64_t wallNs{},innerNs{},insertNs{};
    };
    std::array<Miss,64> first{};
    std::uint64_t blocks{},calls{},failed{},invalid{},innerMisses{},wallMisses{};
    std::uint64_t insertOnly{},otherOnly{},both{},combined{},totalInsertNs{},maxInsertNs{};
    void observe(int frame,const HostedBlock& block,const Snapshot& before,const Snapshot& after,
                 std::uint64_t wall,std::uint64_t limit,bool late) noexcept {
        ++blocks;
        calls+=block.calls;
        failed+=block.failed;
        totalInsertNs+=block.elapsedNs;
        if(block.elapsedNs>maxInsertNs)maxInsertNs=block.elapsedNs;
        const auto inner=after.elapsedNs-before.elapsedNs;
        const auto over=after.overruns-before.overruns;
        innerMisses+=over;
        if(after.blocks!=before.blocks+1||block.calls!=1||!limit||block.elapsedNs>inner||
           inner>wall||over!=std::uint64_t(inner>limit)||(over&&!late)){
            ++invalid;
            return;
        }
        if(!late)return;
        if(wallMisses<first.size())first[wallMisses]={frame,wall,inner,block.elapsedNs};
        ++wallMisses;
        const bool insertLate=block.elapsedNs>limit;
        const bool otherLate=wall-block.elapsedNs>limit;
        if(insertLate&&otherLate)++both;
        else if(insertLate)++insertOnly;
        else if(otherLate)++otherOnly;
        else ++combined;
    }
};
// Test driver only. A quick callback may still finish after its scheduled
// end during a catch-up. Never add these counts to elapsed-time overruns.
struct PacedRelease {
    Clock::time_point at{};
    bool waited=false;
};
struct PacedSchedule {
    std::uint64_t blocks=0,lateFinishes=0,lateAtEntry=0,alsoOverBudget=0;
    std::uint64_t consecutive=0,longestRun=0;
    std::uint64_t lateAfterWait=0,lateBacklog=0,lateDuringSetup=0;
    Clock::duration worstDelay{};
    int worstFrame=-1;
    void observe(int frame,Clock::time_point start,Clock::time_point end,
                 Clock::time_point deadline,bool overBudget,PacedRelease release) noexcept {
        ++blocks;
        if(end<=deadline){consecutive=0;return;}
        ++lateFinishes;
        if(start>deadline){
            ++lateAtEntry;
            // Partition by the first observed point past the block end.
            // These are observations in the driver, not device XRuns.
            if(release.at<=deadline)++lateDuringSetup;
            else if(release.waited)++lateAfterWait;
            else ++lateBacklog;
        }
        if(overBudget)++alsoOverBudget;
        if(++consecutive>longestRun)longestRun=consecutive;
        if(end-deadline>worstDelay){worstDelay=end-deadline;worstFrame=frame;}
    }
};
class Meter {
    // Single callback writer; approximate atomic snapshots; reset only when quiescent.
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free,"64-bit realtime atomics required");
    std::atomic<std::uint64_t> blocks{0},elapsed{0},budget{0},peak{0},overruns{0};
public:
    void add(std::uint64_t ns,std::uint64_t limit) noexcept {
        if(!limit)return;
        elapsed.fetch_add(ns,std::memory_order_relaxed);budget.fetch_add(limit,std::memory_order_relaxed);
        const double scaled=10000.0*double(ns)/double(limit);
        const auto max=(std::numeric_limits<std::uint64_t>::max)();
        const auto bp=scaled>=double(max)?max:static_cast<std::uint64_t>(scaled);
        if(bp>peak.load(std::memory_order_relaxed))peak.store(bp,std::memory_order_relaxed);
        if(ns>limit)overruns.fetch_add(1,std::memory_order_relaxed);
        blocks.fetch_add(1,std::memory_order_release);
    }
    Snapshot snapshot() const noexcept {
        return {blocks.load(std::memory_order_acquire),elapsed.load(std::memory_order_relaxed),budget.load(std::memory_order_relaxed),peak.load(std::memory_order_relaxed),overruns.load(std::memory_order_relaxed)};
    }
    void reset() noexcept {blocks.store(0);elapsed.store(0);budget.store(0);peak.store(0);overruns.store(0);}
};
// Subsets of the global callback count. These record which audio work
// took place, not the cause of an overrun. Same clock and deadline as Meter.
struct Counts {
    std::uint64_t blocks{},overruns{};
};
class Activity {
    std::atomic<std::uint64_t> blocks{0},overruns{0};
public:
    void record(bool late) noexcept {
        // Only the callback writes while running.
        if(late)overruns.store(overruns.load(std::memory_order_relaxed)+1,std::memory_order_relaxed);
        blocks.store(blocks.load(std::memory_order_relaxed)+1,std::memory_order_release);
    }
    Counts snapshot() const noexcept {
        return {blocks.load(std::memory_order_acquire),overruns.load(std::memory_order_relaxed)};
    }
    void reset() noexcept {blocks.store(0);overruns.store(0);}
};
class Scope {
    Meter* meter;std::uint64_t budget;Clock::time_point start;
    Activity* activity=nullptr;
public:
    Scope(Meter* target,std::uint64_t limit) noexcept:meter(limit?target:nullptr),budget(limit),start(meter?Clock::now():Clock::time_point{}){}
    void mark(Activity& tag) noexcept {activity=&tag;}
    ~Scope() noexcept {
        if(!meter)return;
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
        const auto elapsed=ns>0?static_cast<std::uint64_t>(ns):0;
        meter->add(elapsed,budget);
        if(activity)activity->record(elapsed>budget);
    }
    Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
};
}
