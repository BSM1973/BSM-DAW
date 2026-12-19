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
        double start,duration;
        std::shared_ptr<Voice> voice;
    };
    struct Bounds {
        double first=0.,last=0.,duration=-1.;
        bool empty()const noexcept{return duration<0.;}
    };
    std::vector<Entry> entries;
    std::vector<Bounds> tree;
    std::size_t leafBase=0;
    double longest=0.,lastEnd=0.;
    bool ordered=true,valid=true;

    static Bounds merge(Bounds a,Bounds b)noexcept{
        if(a.empty())return b;
        if(b.empty())return a;
        return {std::min(a.first,b.first),std::max(a.last,b.last),
                std::max(a.duration,b.duration)};
    }
    template<class Render>
    void visitNode(std::size_t index,double rate,std::int64_t position,
                   std::int64_t end,Render& render)const {
        const auto& b=tree[index];
        if(b.empty()||std::llround(b.first*rate)>=end)return;
        // Exact monotone upper bound on the independently rounded start
        // and duration. Subtraction avoids overflowing a summed endpoint.
        const auto last=std::llround(b.last*rate);
        if(last<=position&&std::llround(b.duration*rate)<=position-last)return;
        if(index>=leafBase){
            render(*entries[index-leafBase].voice);
            return;
        }
        // Contiguous project-order subtrees preserve PCM summation order,
        // even in an arbitrarily reordered or overlapping clip list.
        visitNode(index*2,rate,position,end,render);
        visitNode(index*2+1,rate,position,end,render);
    }
public:
    explicit LibertyRegionVoices(std::size_t count){entries.reserve(count);}
    void add(double start,double duration,std::shared_ptr<Voice> voice){
        // No stale index is usable if the editor appends after sealing.
        if(leafBase){tree.clear();leafBase=0;}
        if(!entries.empty()&&entries.back().start>start)ordered=false;
        valid=valid&&std::isfinite(start)&&std::isfinite(duration)&&start>=0.&&duration>=0.;
        entries.push_back({start,duration,std::move(voice)});
        longest=std::max(longest,duration);
        lastEnd=std::max(lastEnd,start+duration);
    }
    // Editor only, before immutable publication. O(n) setup; no callback
    // allocations, sorting, mutable cursors, or sample-rate-specific cache.
    // If optional acceleration cannot be allocated, keep the old traversal.
    void seal()noexcept{
        if(leafBase||!valid||entries.size()<16)return;
        std::size_t base=1;
        const auto capacity=tree.max_size()/2;
        while(base<entries.size()){
            if(base>capacity/2)return;
            base*=2;
        }
        if(base>capacity)return;
        try{
            tree.resize(base*2);
            for(std::size_t i=0;i<entries.size();++i){
                const auto& e=entries[i];
                tree[base+i]={e.start,e.start,e.duration};
            }
            for(std::size_t i=base-1;i>0;--i)tree[i]=merge(tree[i*2],tree[i*2+1]);
            leafBase=base;
        }catch(...){tree.clear();}
    }
    double endSeconds()const noexcept{return lastEnd;}

    template<class Render>
    void visit(double rate,std::int64_t position,int frames,Render&& render)const {
        if(entries.empty()||frames<=0||!(rate>0.))return;
        constexpr auto maxFrame=(std::numeric_limits<std::int64_t>::max)();
        if(!valid||!std::isfinite(rate)||entries.size()<4||position<0||position>maxFrame-frames||
           !(lastEnd*rate < static_cast<double>(maxFrame))){
            for(const auto& entry:entries)render(*entry.voice);
            return;
        }
        const auto end=position+frames;
        if(!ordered){
            if(leafBase)visitNode(1,rate,position,end,render);
            else for(const auto& entry:entries)render(*entry.voice);
            return;
        }
        // Keep the established cheap ordered path for normal short clips.
        // Rounding the longest duration bounds every clip at this rate.
        const auto cutoff=position-std::llround(longest*rate);
        const auto first=std::partition_point(entries.begin(),entries.end(),
            [=](const Entry& entry){return std::llround(entry.start*rate)<=cutoff;});
        // A very long clip can make the global-duration window huge. Only
        // switch to the tree when the ordered candidate range exceeds 16.
        if(leafBase&&entries.end()-first>16&&std::llround((first+16)->start*rate)<end){
            visitNode(1,rate,position,end,render);
            return;
        }
        for(auto it=first;it!=entries.end()&&std::llround(it->start*rate)<end;++it)
            render(*it->voice);
    }
};
