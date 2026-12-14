#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

// Built by the editor and published together with the voices. Never sort
// the voices: overlapping clips must still be summed in project order.
template<class Voice>
class LibertyRegionVoices final {
    struct Entry {
        double start;
        std::shared_ptr<Voice> voice;
    };
    std::vector<Entry> entries;
    double longest=0.,lastEnd=0.;
    bool ordered=true;
public:
    explicit LibertyRegionVoices(std::size_t count){entries.reserve(count);}
    void add(double start,double duration,std::shared_ptr<Voice> voice){
        if(!entries.empty()&&entries.back().start>start)ordered=false;
        entries.push_back({start,std::move(voice)});
        longest=std::max(longest,duration);
        lastEnd=std::max(lastEnd,start+duration);
    }
    double endSeconds()const noexcept{return lastEnd;}

    template<class Render>
    void visit(double rate,std::int64_t position,int frames,Render&& render)const {
        if(entries.empty()||frames<=0||!(rate>0.))return;
        constexpr auto maxFrame=(std::numeric_limits<std::int64_t>::max)();
        if(!ordered||entries.size()<4||position<0||position>maxFrame-frames||
           !(lastEnd*rate < static_cast<double>(maxFrame))){
            for(const auto& entry:entries)render(*entry.voice);
            return;
        }
        // mixAudioVoice rounds start and duration independently. Monotonic
        // rounding of the longest duration bounds every clip at this rate.
        // Leave exact start/end and mute checks to the voice renderer.
        const auto cutoff=position-std::llround(longest*rate);
        const auto first=std::partition_point(entries.begin(),entries.end(),
            [=](const Entry& entry){return std::llround(entry.start*rate)<=cutoff;});
        const auto end=position+frames;
        for(auto it=first;it!=entries.end()&&std::llround(it->start*rate)<end;++it)
            render(*it->voice);
    }
};
