#include "LibertyCpuMeter.h"
#include "LibertyDeviceInterval.h"
#include "LibertyMusesMonitor.h"
#include <cassert>
int main(){
    using namespace LibertyCpu;
    assert(budgetFor(48000,480)==10000000);
    assert(budgetFor(0,128)==0&&budgetFor(48000,0)==0);
    DeadlineBreakdown d;
    d.classify(7,1007,1000);d.classify(7,1008,1000);
    d.classify(-1,-1,1000);d.classify(9,8,1000);d.classify(0,20,0);
    assert(d.total()==5&&d.over==1&&d.within==1&&d.unknown==3);
    DeadlineBreakdown trace;
    Snapshot before{},after{};
    trace.observe(0,before,after,1,2,1000);
    assert(!trace.total());
    after.overruns=1;after.elapsedNs=1300;
    for(int i=0;i<10;++i)trace.observe(i*32,before,after,15,950,1000);
    assert(trace.total()==10&&trace.within==10&&trace.first.back().frame==224);
    assert(trace.first[0].wallNs==1300&&trace.first[0].cpuNs==935&&trace.first[0].limitNs==1000);
    DevicePoint a;
    a.rate=192000.;a.frames=32;a.running=true;a.outputs=2;a.xruns=7;
    a.cpu={30,600,3000,0,2};a.pre=2048;a.post=512;a.captures=2;
    DeviceInterval result;
    assert(measureInterval(a,a,result)&&!result.hasData());
    auto b=a;
    b.cpu={40,800,4000,0,3};b.pre+=4096;b.post+=8192;b.captures++;b.switches+=3;
    b.xruns+=2;b.oversized++;
    assert(measureInterval(a,b,result)&&result.hasData()&&result.blocks==10);
    assert(result.averagePercent()==20.&&result.misses==1&&result.xruns==2&&result.oversized==1);
    assert(result.pre==4096&&result.post==8192&&result.captures==1&&result.switches==3);
    b.xruns=-1;assert(measureInterval(a,b,result)&&result.xruns==-1);
    b.xruns=1;assert(measureInterval(a,b,result)&&result.xruns==-1);
    b.starts++;assert(!measureInterval(a,b,result)&&!result.hasData());
    b=a;b.frames=64;assert(!measureInterval(a,b,result));
    b=a;b.rate=48000.;assert(!measureInterval(a,b,result));
    b=a;b.running=false;assert(!measureInterval(a,b,result));
    b=a;b.cpu.blocks=0;assert(!measureInterval(a,b,result));
    // A non-aligned loop wraps mid-block. A rapid reversal must continue
    // from the current blend. Stop exactly at the last full loop.
    {
        using namespace liberty::muses;
        CaptureMonitor monitor;
        PrePostSnapshot pair;
        pair.rate=48000.;pair.frames=prePostFrames;
        for(auto& channel:pair.pre)channel.fill(.5f);
        for(auto& channel:pair.post)channel.fill(-.25f);
        constexpr int delay=57,loop=int(prePostFrames)-delay;
        constexpr int length=loop*(240000/loop);
        float l[97],r[97];float* outputs[]={l,r};
        float mix=0.f;
        assert(monitor.listen(1,pair,delay,false,false,pair.rate));
        for(int p=0;p<length;p+=97){
            const bool post=p==97||p>=388;
            assert(monitor.listen(1,pair,delay,false,post,pair.rate));
            std::fill_n(l,97,2.f);std::fill_n(r,97,2.f);
            monitor.render(outputs,2,97,pair.rate,.5f);
            for(int i=0;i<97;++i){
                if(p+i>=length){assert(l[i]==2.f&&r[i]==2.f);continue;}
                mix+=std::clamp(float(post)-mix,-1.f/128,1.f/128);
                const int j=(p+i)%loop;
                const double fade=std::min(1.,std::min(j,loop-1-j)/96.);
                assert(l[i]==r[i]&&std::abs(l[i]-(.5-.75*mix)*fade*.5)<1.e-6);
            }
        }
        assert(!monitor.active()&&monitor.renderedSwitches()==3);
        assert(monitor.renderedFrames(false)==291&&monitor.renderedFrames(true)==length-291);
    }
    Meter m;m.add(500,1000);m.add(1500,1000);m.add(1000,1000);m.add(5,0);
    const auto s=m.snapshot();
    assert(s.blocks==3&&s.elapsedNs==3000&&s.budgetNs==3000&&s.overruns==1);
    assert(s.averagePercent()==100.0&&s.peakPercent()==150.0);
    m.reset();assert(m.snapshot().blocks==0&&m.snapshot().peakPercent()==0);
    {Scope scope(&m,1000000000);}assert(m.snapshot().blocks==1);
    {Scope disabled(nullptr,1000);}assert(m.snapshot().blocks==1);
}
