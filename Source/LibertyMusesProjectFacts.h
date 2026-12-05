#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
namespace liberty::muses {
// Snapshot only: never changes note positions, selection, clip lengths or audio.
struct ClipFacts{
    bool available=false,percussion=false;
    int notes=0,offGrid=0,simultaneous=0;
    double density=0.;
    std::array<int,12> pitchClasses{};
    int lowPitch=0,highPitch=0;
    double meanVelocity=0.,meanDurationBeats=0.;
    std::array<double,12> durationWeights{};
};
template<class Notes> ClipFacts analyzeMusesClip(const Notes& source,std::int64_t lengthTicks,bool percussion){
    ClipFacts out;out.percussion=percussion;
    if(lengthTicks<=0||source.empty()||source.size()>512)return out;
    std::vector<std::int64_t> onsets;onsets.reserve(source.size());
    double totalVelocity=0.,totalDuration=0.;
    for(const auto& n:source){
        if(n.muted||n.probability==0||n.velocity==0)continue;
        if(n.startTick<0||n.startTick>=lengthTicks||n.lengthTicks<1||n.lengthTicks>lengthTicks-n.startTick||int(n.pitch)<0||n.pitch>127)return {};
        if(int(n.velocity)<1||int(n.velocity)>127||int(n.probability)<1||int(n.probability)>100)return {};
        ++out.notes;
        totalVelocity+=double(n.velocity);totalDuration+=double(n.lengthTicks);
        if(n.startTick%240!=0)++out.offGrid;
        if(!percussion){
            const int pitch=int(n.pitch);
            ++out.pitchClasses[pitch%12];
            out.durationWeights[pitch%12]+=double(n.lengthTicks);
            if(out.notes==1)out.lowPitch=out.highPitch=pitch;
            else {out.lowPitch=std::min(out.lowPitch,pitch);out.highPitch=std::max(out.highPitch,pitch);}
        }
        onsets.push_back(n.startTick);
    }
    if(!out.notes)return out;
    std::sort(onsets.begin(),onsets.end());
    for(size_t i=1;i<onsets.size();++i)if(onsets[i]==onsets[i-1])++out.simultaneous;
    out.density=double(out.notes)*960./double(lengthTicks);
    out.meanVelocity=totalVelocity/out.notes;out.meanDurationBeats=totalDuration/(960.*out.notes);
    if(!percussion&&totalDuration>0.)for(double& weight:out.durationWeights)weight/=totalDuration;
    out.available=true;return out;
}
struct ProjectFacts{
    bool available=false;int audio=0,midi=0,instruments=0,numerator=4,denominator=4,selectedKind=0,selectedNumber=0;
    ClipFacts clip;
};
}
