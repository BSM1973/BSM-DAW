#include "LibertyDelayCompensation.h"
#include <array>
#include <cassert>
#include <cstring>
#include <thread>
using namespace LibertyPdc;
// Frozen scalar reference from before the fast path. Compare the complete
// streams including signed zeros and history after bypass, not just peaks.
class ScalarDynamicDelay {
    std::vector<float> left,right;
    std::size_t cursor=0,valid=0;
    int from=0,to=0,requested=0,progress=0,fade=0;
    float read(const std::vector<float>& ring,int delay,float input) const noexcept {
        if(delay==0)return input;
        if(static_cast<std::size_t>(delay)>valid)return 0.f;
        const auto distance=static_cast<std::size_t>(delay);
        return ring[cursor>=distance?cursor-distance:cursor+ring.size()-distance];
    }
    void begin(int delay,int frames) noexcept {
        from=to;to=delay;progress=0;fade=frames;
    }
public:
    void prepare(int capacity,int delay) {
        left.assign(static_cast<std::size_t>(capacity)+1,0.f);
        right.assign(left.size(),0.f);
        from=to=requested=delay;cursor=valid=0;progress=fade=0;
    }
    void reset(int delay) noexcept {
        from=to=requested=delay;cursor=valid=0;progress=fade=0;
    }
    void retarget(int delay,int frames) noexcept {
        requested=delay;
        if(fade==0&&to!=requested)begin(requested,frames);
    }
    void process(float* l,float* r,int frames,int transitionFrames) noexcept {
        if(left.empty()||frames<=0)return;
        for(int i=0;i<frames;++i){
            const float x=l?l[i]:0.f,y=r?r[i]:0.f;
            const float mix=fade>0?static_cast<float>(progress+1)/static_cast<float>(fade):1.f;
            const float a=read(left,from,x),b=read(right,from,y);
            if(l)l[i]=fade>0?a+(read(left,to,x)-a)*mix:read(left,to,x);
            if(r)r[i]=fade>0?b+(read(right,to,y)-b)*mix:read(right,to,y);
            left[cursor]=x;right[cursor]=y;
            if(++cursor==left.size())cursor=0;
            if(valid<left.size()-1)++valid;
            if(fade>0&&++progress>=fade){
                from=to;fade=progress=0;
                if(requested!=to)begin(requested,transitionFrames);
            }
        }
    }
};

static void checkDynamicDelayBitParity(){
    for(int capacity:{0,1,7,31,128,513,8192})
        for(int frames:{1,32,64,127,512,1024}){
            DynamicDelay fast;
            ScalarDynamicDelay scalar;
            fast.prepare(capacity,0);scalar.prepare(capacity,0);
            std::array<float,1024> l{},r{},refL{},refR{};
            unsigned state=12345;
            const auto next=[&](){
                state=state*1664525u+1013904223u;
                return float(int((state>>16)%2001)-1000)/1000.f;
            };
            for(int block=0;block<48;++block){
                // Primed unity, rapid retarget during transition, return to
                // zero mid-block, ring wrap, seek/reset and another retarget.
                const int fade=1+(block*31)%257;
                if(block==3||block==4||block==6||block==11||block==12||
                   block==19||block==23||block==24||block==32||block==41){
                    const int target=block==6||block==12||block==24||block==41?0:
                        block==4||block==19?capacity/2:capacity;
                    fast.retarget(target,fade);scalar.retarget(target,fade);
                }
                if(block==15||block==29||block==36){
                    const int d=block==29?capacity:0;
                    fast.reset(d);scalar.reset(d);
                }
                for(int i=0;i<frames;++i){
                    l[i]=(i+block)%23==0?-0.f:next();
                    r[i]=(i+block)%17==0?0.f:next();
                }
                refL=l;refR=r;
                // Exercise stereo, each absent channel, both absent, and
                // aliasing (the reference writes the right channel last).
                const bool noL=block%7==1||block%7==3;
                const bool noR=block%7==2||block%7==3;
                const bool alias=block%7==4;
                auto* lp=noL?nullptr:l.data();
                auto* rp=noR?nullptr:alias?l.data():r.data();
                auto* sl=noL?nullptr:refL.data();
                auto* sr=noR?nullptr:alias?refL.data():refR.data();
                fast.process(lp,rp,frames,fade);
                scalar.process(sl,sr,frames,fade);
                assert(std::memcmp(l.data(),refL.data(),sizeof(l))==0);
                assert(std::memcmp(r.data(),refR.data(),sizeof(r))==0);
            }
            // Read back the newest retained input after the final zero
            // stretch, including the first samples after the transition.
            fast.retarget(capacity,1);scalar.retarget(capacity,1);
            l.fill(.25f);r.fill(-.75f);refL=l;refR=r;
            fast.process(l.data(),r.data(),1024,1);
            scalar.process(refL.data(),refR.data(),1024,1);
            assert(std::memcmp(l.data(),refL.data(),sizeof(l))==0);
            assert(std::memcmp(r.data(),refR.data(),sizeof(r))==0);
        }
}

int main(){
    checkDynamicDelayBitParity();
    PlanMailbox mailbox;
    PlanMessage m;
    for(unsigned i=1;i<=3;++i){m.generation=i;assert(mailbox.publish(m));}
    assert(!mailbox.publish(m));
    for(unsigned i=1;i<=3;++i){assert(mailbox.consume(m));assert(m.generation==i);}
    assert(!mailbox.consume(m));
    // Concurrent producer/consumer, verify complete coherent payloads.
    constexpr unsigned count=20000;
    std::thread producer([&]{
        PlanMessage p;
        for(unsigned i=1;i<=count;++i){
            p.generation=i;p.plan.latency=static_cast<int>(i);
            p.plan.compensation[255]=static_cast<int>(i*2);
            while(!mailbox.publish(p))std::this_thread::yield();
        }
    });
    for(unsigned i=1;i<=count;++i){
        while(!mailbox.consume(m))std::this_thread::yield();
        assert(m.generation==i&&m.plan.latency==static_cast<int>(i)&&m.plan.compensation[255]==static_cast<int>(2*i));
    }
    producer.join();assert(!mailbox.consume(m));

    for(int delay:{0,1,31,32,63,128,513}){
        Delay line;line.prepare(delay);
        std::array<float,1024> l{},r{};
        l[3]=1.f;r[3]=-0.5f;
        for(int pos=0;pos<1024;pos+=37)line.process(l.data()+pos,r.data()+pos,(std::min)(37,1024-pos));
        for(int i=0;i<1024;++i){assert(l[i]==(i==3+delay?1.f:0.f));assert(r[i]==(i==3+delay?-0.5f:0.f));}
        line.prepare(delay);l.fill(0.f);r.fill(0.f);line.process(l.data(),r.data(),1024);
        for(float v:l)assert(v==0.f);
        for(float v:r)assert(v==0.f);
    }
    // Changing taps preserves constant signal after history is primed.
    DynamicDelay variable;variable.prepare(128,0);
    std::array<float,512> dl{},dr{};dl.fill(1.f);dr.fill(-1.f);
    variable.process(dl.data(),dr.data(),256,64);
    variable.retarget(95,64);variable.process(dl.data()+256,dr.data()+256,32,64);
    variable.retarget(17,64);variable.process(dl.data()+288,dr.data()+288,224,64);
    for(int i=0;i<512;++i){assert(dl[i]==1.f);assert(dr[i]==-1.f);}
    variable.reset(17);dl.fill(0.f);dr.fill(0.f);dl[0]=1.f;
    variable.process(dl.data(),dr.data(),512,64);
    for(int i=0;i<512;++i)assert(dl[i]==(i==17?1.f:0.f));
    LibertyRealtime::Lane lanes[]={{0,32},{0,0},{-1,64}};
    LibertyRealtime::Plan plan;assert(plan.build(lanes,3,1));
    DynamicBank dynamic;assert(dynamic.prepare(plan,3,1,128,64));
    bool changed=false;assert(dynamic.update(plan,3,1,false,changed)&&!changed);
    lanes[0].declaredLatency=72;assert(plan.build(lanes,3,1));
    assert(dynamic.update(plan,3,1,false,changed)&&changed);
    lanes[0].bus=-1;assert(plan.build(lanes,3,1));
    assert(dynamic.update(plan,3,1,false,changed)&&changed);
    assert(dynamic.update(plan,3,1,true,changed)&&changed);
    dynamic.resetHistory();
    std::array<float,128> resetL{},resetR{};
    dynamic.lane(1,resetL.data(),resetR.data(),128);
    for(float v:resetL)assert(v==0.f);
    // Bypass transitions on a primed constant stream remain unity.
    std::array<float,512> warmL{},warmR{};warmL.fill(1.f);warmR.fill(-1.f);
    dynamic.lane(1,warmL.data(),warmR.data(),256);
    dynamic.setBypass(true);dynamic.lane(1,warmL.data()+256,warmR.data()+256,128);
    dynamic.setBypass(false);dynamic.lane(1,warmL.data()+384,warmR.data()+384,128);
    for(int i=256;i<512;++i){assert(warmL[i]==1.f);assert(warmR[i]==-1.f);}
    // 128 lanes, 60 seconds of samples at 48 kHz, all delays active.
    // Exercise bank only (not physical device or full engine).
    {
        std::array<LibertyRealtime::Lane,128> many{};
        for(int i=0;i<128;++i)many[i]={-1,i+1};
        LibertyRealtime::Plan longPlan;assert(longPlan.build(many.data(),128,0));
        DynamicBank stress;assert(stress.prepare(longPlan,128,0,256,128));
        std::array<float,1024> a{},b{};
        for(int frames:{32,64,128,256,512,1024}){
            stress.resetHistory();
            for(int offset=0;offset<480000;offset+=frames){
                const int n=(std::min)(frames,480000-offset);
                for(int lane=0;lane<128;++lane){
                    std::fill_n(a.data(),n,1.f);std::fill_n(b.data(),n,-1.f);
                    stress.lane(lane,a.data(),b.data(),n);
                    if(offset>=256)for(int k=0;k<n;++k){assert(a[k]==1.f);assert(b[k]==-1.f);}
                }
            }
        }
    }
    lanes[0].declaredLatency=129;assert(plan.build(lanes,3,1));
    assert(!dynamic.update(plan,3,1,false,changed));
    lanes[0]={0,32};assert(plan.build(lanes,3,1));
    Bank bank;assert(bank.prepare(plan,3,1,128));
    assert(!bank.prepare(plan,3,1,32));
    std::array<float,128> l{},r{},busL{},busR{};
    l[0]=1.f;r[0]=-1.f;bank.lane(1,l.data(),r.data(),128);
    busL[32]=1.f;busR[32]=-1.f;
    for(int i=0;i<128;++i){busL[i]+=l[i];busR[i]+=r[i];}
    bank.bus(0,busL.data(),busR.data(),128);
    for(int i=0;i<128;++i){assert(busL[i]==(i==64?2.f:0.f));assert(busR[i]==(i==64?-2.f:0.f));}
}
