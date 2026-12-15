#pragma once
#include "LibertyCpuMeter.h"

namespace LibertyCpu {
// A driver's count may disappear or restart without a device change.
// Never infer that a later reading has recovered the missing interval.
class XRunTracker {
    int first=-1,last=-1;
    bool interrupted=false;
public:
    int observe(int value,bool begin=false) noexcept {
        if(begin){
            first=last=value;
            interrupted=false;
        }else if(first>=0&&!interrupted){
            if(value<last)interrupted=true;
            else last=value;
        }
        return first<0||interrupted?-1:last;
    }
    bool lostContinuity() const noexcept {return interrupted;}
    int observedBeforeGap() const noexcept {return interrupted?last-first:0;}
};
// UI snapshots only. No live meter reset and no device changes.
struct DevicePoint {
    Snapshot cpu{};
    Counts capture{},preview{};
    std::uint64_t starts{},stops{},oversized{},captures{},pre{},post{},switches{};
    std::uint64_t comparedCapture{};
    double rate{};
    int frames{},outputs{},xruns=-1;
    bool running{};
    bool usable() const noexcept {
        return running && outputs>0 && budgetFor(rate,frames)>0;
    }
};
struct DeviceInterval {
    Counts capture{},preview{};
    std::uint64_t blocks{},elapsedNs{},budgetNs{},misses{},oversized{},captures{},pre{},post{},switches{};
    int xruns=-1;
    bool freshPair=false;
    double averagePercent() const noexcept {
        return budgetNs?100.*double(elapsedNs)/double(budgetNs):0.;
    }
    bool hasData() const noexcept {return blocks>0 && budgetNs>0;}
    bool includesComparison() const noexcept {
        return freshPair&&captures&&capture.blocks&&pre&&post&&preview.blocks&&switches;
    }
};
inline bool measureInterval(const DevicePoint& a,const DevicePoint& b,DeviceInterval& out) noexcept {
    out={};
    if(!a.usable()||!b.usable()||a.starts!=b.starts||a.stops!=b.stops||
       a.rate!=b.rate||a.frames!=b.frames||a.outputs!=b.outputs||
       b.cpu.blocks<a.cpu.blocks||b.cpu.elapsedNs<a.cpu.elapsedNs||
       b.cpu.budgetNs<a.cpu.budgetNs||b.cpu.overruns<a.cpu.overruns||
       b.oversized<a.oversized||b.captures<a.captures||b.pre<a.pre||b.post<a.post||
       b.switches<a.switches||b.capture.blocks<a.capture.blocks||b.capture.overruns<a.capture.overruns||
       b.preview.blocks<a.preview.blocks||b.preview.overruns<a.preview.overruns)return false;
    out.capture={b.capture.blocks-a.capture.blocks,b.capture.overruns-a.capture.overruns};
    out.preview={b.preview.blocks-a.preview.blocks,b.preview.overruns-a.preview.overruns};
    out.blocks=b.cpu.blocks-a.cpu.blocks;
    out.elapsedNs=b.cpu.elapsedNs-a.cpu.elapsedNs;
    out.budgetNs=b.cpu.budgetNs-a.cpu.budgetNs;
    out.misses=b.cpu.overruns-a.cpu.overruns;
    out.oversized=b.oversized-a.oversized;
    out.captures=b.captures-a.captures;
    out.pre=b.pre-a.pre;
    out.post=b.post-a.post;
    out.switches=b.switches-a.switches;
    // The highest capture ID with both sides rendered must belong to this
    // interval. Switching on an older panel cannot validate a new capture.
    out.freshPair=b.comparedCapture>a.captures&&b.comparedCapture<=b.captures;
    // Some drivers report no counter, or reset it independently.
    if(a.xruns>=0 && b.xruns>=a.xruns)out.xruns=b.xruns-a.xruns;
    return true;
}
}
