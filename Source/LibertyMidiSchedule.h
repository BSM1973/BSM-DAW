#pragma once
#include <cmath>
#include <cstdint>

namespace LibertyMidiSchedule {
// Half-open event window; a resumed note is emitted at sample zero even
// though its original onset lies before the block. No ordering changes.
enum Event : unsigned { onset=1u, ending=2u, resumed=4u };
inline unsigned events(double start,double end,double blockStart,double blockEnd,bool resume) noexcept {
    unsigned result=0;
    if(resume&&start<blockStart&&end>blockStart)result|=resumed;
    else if(start>=blockStart&&start<blockEnd)result|=onset;
    if(end>=blockStart&&end<blockEnd)result|=ending;
    return result;
}
inline std::uint64_t mix(std::uint64_t key) noexcept {
    key^=key>>30;key*=UINT64_C(0xbf58476d1ce4e5b9);
    key^=key>>27;key*=UINT64_C(0x94d049bb133111eb);
    key^=key>>31;
    return key;
}
inline bool arrangementProbability(int probability,double absoluteStart,int pitch,int channel) noexcept {
    if(probability<=0)return false;
    if(probability>=100)return true;
    const auto key=static_cast<std::uint64_t>(std::llround(absoluteStart*1000000.0))
        ^ (static_cast<std::uint64_t>(pitch)<<24)
        ^ (static_cast<std::uint64_t>(channel)<<40);
    return mix(key)%100<static_cast<std::uint64_t>(probability);
}
inline bool previewProbability(int probability,std::int64_t iteration,double noteStart,int pitch,int channel) noexcept {
    if(probability<=0)return false;
    if(probability>=100)return true;
    const auto key=static_cast<std::uint64_t>(iteration)
        ^ (static_cast<std::uint64_t>(std::llround(noteStart*1000000.0))<<1)
        ^ (static_cast<std::uint64_t>(pitch)<<24)
        ^ (static_cast<std::uint64_t>(channel)<<40);
    return mix(key)%100<static_cast<std::uint64_t>(probability);
}
}
