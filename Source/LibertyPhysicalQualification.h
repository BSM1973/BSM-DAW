#pragma once
#include "LibertyCpuMeter.h"

namespace LibertyPhysical {
enum class Result { passedCallback, incompleteDriverCounter, failed };
struct Evidence {
    double rate{},wallSeconds{};
    int requiredSeconds{},frames{};
    std::uint64_t renderedFrames{},oversized{},knownXruns{};
    LibertyCpu::Snapshot cpu{};
    bool stableDevice{},signalObserved{},continuousSignal{},pdcOk{true};
    int nativeXruns=-1;
};
inline Result classify(const Evidence& e) noexcept {
    const auto budget=LibertyCpu::budgetFor(e.rate,e.frames);
    if(!budget||e.requiredSeconds<=0||!std::isfinite(e.wallSeconds)||
       !e.stableDevice||!e.signalObserved||!e.continuousSignal||!e.pdcOk||
       e.wallSeconds<e.requiredSeconds||
       double(e.renderedFrames)<e.rate*e.requiredSeconds||
       !e.cpu.blocks||!e.cpu.budgetNs||!e.cpu.elapsedNs||
       e.cpu.overruns||e.oversized||e.knownXruns||e.nativeXruns>0)
        return Result::failed;
    // The meter includes the short start/stop boundary of playback, so
    // allow one second for asynchronous snapshots and ns rounding, not a
    // missing section of the endurance test.
    const double measuredBudgetSeconds=double(e.cpu.budgetNs)*1.e-9;
    if(std::abs(measuredBudgetSeconds-double(e.renderedFrames)/e.rate)>1.)
        return Result::failed;
    if(e.nativeXruns<0)return Result::incompleteDriverCounter;
    return Result::passedCallback;
}
inline const char* name(Result r) noexcept {
    switch(r){
        case Result::passedCallback:return "CALLBACK_PASS";
        case Result::incompleteDriverCounter:return "INCOMPLETE_DRIVER_XRUN";
        default:return "FAIL";
    }
}
}
