#include "LibertyMusesAudioAwareness.h"
#include <cassert>
#include <chrono>
#include <iostream>
using namespace liberty::muses;
int main(){
    PrePostTap tap;PrePostSnapshot result;
    std::array<float,512> left{},right{},afterLeft{},afterRight{};
    const float* pre[]={left.data(),right.data()},*post[]={afterLeft.data(),afterRight.data()};
    assert(!tap.arm(-1)&&!tap.arm(512)&&!tap.take(result));
    size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.})for(int block:{32,64,128,256,512}){
        assert(tap.arm(3)&&!tap.arm(4));
        for(size_t offset=0;offset<prePostFrames;offset+=size_t(block)){
            for(int i=0;i<block;++i){
                left[size_t(i)]=float(.5*std::sin(2.*awarenessPi*1000.*double(offset+size_t(i))/rate));
                right[size_t(i)]=-left[size_t(i)];
                afterLeft[size_t(i)]=left[size_t(i)]*.5f;afterRight[size_t(i)]=right[size_t(i)]*.5f;
            }
            assert(!tap.begin(2,rate,int64_t(offset),pre,2,block));
            const auto n=tap.begin(3,rate,int64_t(offset),pre,2,block);assert(n==size_t(block));
            tap.end(n,post,2,block);
        }
        assert(tap.isReady()&&tap.take(result)&&!tap.take(result)&&result.lane==3&&result.frames==prePostFrames);
        for(size_t i=0;i<result.frames;++i){
            assert(result.pre[0][i]==-result.pre[1][i]);
            assert(result.post[0][i]==result.pre[0][i]*.5f&&result.post[1][i]==result.pre[1][i]*.5f);
        }
        auto report=analyzePrePostSnapshot(result);
        assert(report.available&&report.levelComparable&&std::abs(report.rmsDeltaDb+6.0205999)<.001);
        assert(suggestPrePostReview(report).checkLevel);
        assert(std::abs(report.rmsMatchGainDb-6.0205999)<.001&&std::abs(report.matchedPeakDeltaDb)<.001);
        assert(report.matchedBandAvailable[4]&&std::abs(report.matchedBandDeltaDb[4])<.001);
        for(double delta:report.bandShareDeltaPoints)assert(std::abs(delta)<.001);
        ++cases;
    }
    // A non-periodic reference avoids ambiguous sine-wave alignment.
    PrePostSnapshot delayed;delayed.lane=0;delayed.rate=48000.;delayed.frames=prePostFrames;
    std::uint32_t random=7;constexpr size_t delay=256;
    for(size_t i=0;i<prePostFrames;++i){
        random=random*1664525u+1013904223u;
        const float v=float(int((random>>16)&65535u)-32768)/65536.f;
        delayed.pre[0][i]=v;delayed.pre[1][i]=-v;
        if(i+delay<prePostFrames){delayed.post[0][i+delay]=v*.5f;delayed.post[1][i+delay]=-v*.5f;}
    }
    const auto aligned=analyzePrePostSnapshot(delayed,4096,delay);
    assert(aligned.available&&aligned.alignmentSamples==delay&&aligned.comparedFrames==prePostFrames-delay);
    assert(std::abs(aligned.rmsDeltaDb+6.0205999)<.001&&std::abs(aligned.matchedPeakDeltaDb)<.001);
    for(double delta:aligned.bandShareDeltaPoints)assert(std::abs(delta)<.001);
    assert(!analyzePrePostSnapshot(delayed,4096,4097).available);
    assert(tap.arm(0));tap.cancel();assert(!tap.isBusy()&&!tap.isReady()&&tap.arm(0));
    const auto n=tap.begin(0,48000.,0,pre,2,512);assert(n==512);tap.cancel();tap.end(n,post,2,512);
    assert(!tap.isBusy()&&!tap.isReady()&&tap.arm(0));
    auto count=tap.begin(0,48000.,0,pre,2,512);tap.end(count,post,2,512);
    for(size_t offset=0;offset<prePostFrames;offset+=512){
        count=tap.begin(0,48000.,10000+int64_t(offset),pre,2,512);tap.end(count,post,2,512);
    }
    assert(tap.take(result)&&result.firstFrame==10000&&result.frames==prePostFrames);
    result.post[0].fill(0.f);result.post[1].fill(0.f);
    auto report=analyzePrePostSnapshot(result);
    assert(report.available&&!report.levelComparable&&suggestPrePostReview(report).signalLost);
    assert(tap.arm(0));assert(!tap.begin(0,0.,0,pre,2,512));assert(!tap.isBusy());
    const auto start=std::chrono::steady_clock::now();
    for(int i=0;i<100000;++i)assert(!tap.begin(0,48000.,i,pre,2,512));
    const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::cout<<"MUSES PRE/POST TAP: "<<cases<<" rate/block combinations; paired samples, level, cancellation, discontinuity and disabled path; tap_bytes="<<sizeof(PrePostTap)<<" disabled_100k_ms="<<ms<<"\n";
}
