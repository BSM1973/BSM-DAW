#include "LibertyCpuMeter.h"
#include "LibertyPacedWait.h"
#include "AudioCrossfadeCurve.h"
#include "LibertyDeviceInterval.h"
#include "LibertyMusesMonitor.h"
#include "LibertyRegionVoices.h"
#include "LibertyMidiSchedule.h"
#include <cassert>
#include <cstdio>
#include <random>

#include "LibertyPhysicalQualification.h"
static void checkPhysicalEvidence(){
    using namespace LibertyPhysical;
    Evidence e;
    e.rate=48000.;e.frames=32;e.requiredSeconds=3600;e.wallSeconds=3600.1;
    e.renderedFrames=172800000;e.cpu={5400000,360000000000,3599996400000,1800,0};
    e.stableDevice=e.signalObserved=e.continuousSignal=true;e.nativeXruns=0;
    assert(classify(e)==Result::passedCallback);
    auto missing=e;missing.nativeXruns=-1;
    assert(classify(missing)==Result::incompleteDriverCounter);
    auto x=missing;x.knownXruns=1;assert(classify(x)==Result::failed);
    x=e;x.nativeXruns=1;assert(classify(x)==Result::failed);
    x=e;x.cpu.overruns=1;assert(classify(x)==Result::failed);
    x=e;x.oversized=1;assert(classify(x)==Result::failed);
    x=e;x.stableDevice=false;assert(classify(x)==Result::failed);
    x=e;x.continuousSignal=false;assert(classify(x)==Result::failed);
    x=e;x.signalObserved=false;assert(classify(x)==Result::failed);
    x=e;x.pdcOk=false;assert(classify(x)==Result::failed);
    x=e;x.renderedFrames--;assert(classify(x)==Result::failed);
    x=e;x.wallSeconds=3599.99;assert(classify(x)==Result::failed);
    x=e;x.cpu.budgetNs/=2;assert(classify(x)==Result::failed);
    x=e;x.cpu.blocks=0;assert(classify(x)==Result::failed);
    x=e;x.rate=0.;assert(classify(x)==Result::failed);
    x=e;x.wallSeconds=std::numeric_limits<double>::quiet_NaN();assert(classify(x)==Result::failed);
}

static void checkRegionWindows(){
    // Same 60 secondary clips as GROUP. The primary is rendered separately.
    LibertyRegionVoices<int> index(60);
    for(int i=1;i<=60;++i)index.add(60.*i,60.,std::make_shared<int>(i));
    index.seal();
    int calls=0;
    for(int p=0;p<48000*3600;p+=256){
        int selected=0;
        index.visit(48000.,p,256,[&](int i){assert(!selected);selected=i;++calls;});
        assert(selected==p/(60*48000));
    }
    assert(calls==663750);
    std::printf("GROUP index: 675000 blocks, %d secondary visits vs 40500000 full scan\n",calls);

    // Non-monotonic seeks and rate changes, nested intervals, equal starts
    // and sub-sample edges. Compare with the renderer's two separate rounds.
    struct Region {double start,duration;};
    const Region clips[]={{0.,.1},{.003,.002},{.003,.0001},{.01,.003},
                          {130.51/48000.,9.51/48000.},{0.,.002}};
    for(int sorted:{0,1}){
        std::vector<Region> list(std::begin(clips),std::end(clips));
        if(sorted)std::stable_sort(list.begin(),list.end(),[](auto a,auto b){return a.start<b.start;});
        LibertyRegionVoices<int> regions(list.size());
        for(int i=0;i<int(list.size());++i)regions.add(list[i].start,list[i].duration,std::make_shared<int>(i));
        for(int rate:{192000,48000,44100,96000})for(int n:{1,32,127,512})
            for(int p=rate/8;p>=0;p-=7){
                auto active=[&](int i){
                    const auto first=std::llround(list[i].start*rate);
                    return p+n>first && p<first+std::llround(list[i].duration*rate);
                };
                int order=0,expected=0;
                regions.visit(rate,p,n,[&](int i){if(active(i))order=10*order+i+1;});
                for(int i=0;i<int(list.size());++i)if(active(i))expected=10*expected+i+1;
                assert(order==expected);
            }
    }
}

static void checkRegionIntervalTree(){
    struct Region {double start,duration;};
    std::vector<Region> list;
    // One long voice defeats the old ordered global-duration window.
    list.push_back({0.,1200.});
    for(int i=1;i<=2000;++i)list.push_back({double(i)*.5,.1});
    auto exercise=[&](const std::vector<Region>& clips,bool nearEnd){
        LibertyRegionVoices<int> index(clips.size());
        for(int i=0;i<int(clips.size());++i)
            index.add(clips[i].start,clips[i].duration,std::make_shared<int>(i));
        index.seal();
        std::size_t visits=0,expectedVisits=0;
        for(int rate:{44100,48000,96000,192000})
            for(int frames:{1,32,64,127,512,1024})
                for(double seconds:{998.52,20.0,0.0,999.5,1201.0,500.0,1.0}){
                    const auto p=std::llround(seconds*rate);
                    std::vector<int> actual,expected;
                    auto active=[&](int i){
                        const auto a=std::llround(clips[i].start*rate);
                        const auto b=a+std::llround(clips[i].duration*rate);
                        return p+frames>a&&p<b;
                    };
                    index.visit(rate,p,frames,[&](int i){
                        ++visits;if(active(i))actual.push_back(i);
                    });
                    for(int i=0;i<int(clips.size());++i)if(active(i))expected.push_back(i);
                    expectedVisits+=expected.size();
                    assert(actual==expected); // exact project-order parity
                }
        assert(visits<expectedVisits+168*16); // only a bounded small ordered window
        if(nearEnd){
            int candidates=0;
            index.visit(48000.,std::llround(998.52*48000.),32,[&](int){++candidates;});
            assert(candidates==2);
            std::printf("Long-session index: %d candidate voices vs 1998+ global-duration candidates\n",candidates);
        }
    };
    exercise(list,true);
    // Deliberately unsorted: reverse the temporal order and add fractional
    // ties and nested overlaps, preserving the original summation sequence.
    std::reverse(list.begin(),list.end());
    list.push_back({998.52,2.});
    list.push_back({998.52,.00001});
    list.push_back({998.52+0.51/48000.,9.51/48000.});
    exercise(list,false);
    std::mt19937 rng(61);
    std::shuffle(list.begin(),list.end(),rng);
    exercise(list,false);

    // Re-seal after an editor append; both stale and rebuilt paths must
    // remain safe, and the appended voice must never be dropped.
    LibertyRegionVoices<int> index(16);
    for(int i=0;i<16;++i)index.add(double(i),1.,std::make_shared<int>(i));
    index.seal();
    index.add(0.,2.,std::make_shared<int>(16));
    for(bool sealed:{false,true}){
        if(sealed)index.seal();
        std::vector<int> active;
        index.visit(48000.,0,32,[&](int i){if(i==0||i==16)active.push_back(i);});
        assert((active==std::vector<int>{0,16}));
    }
}

// Independent frozen scheduling oracle: probability draw precedes the
// time-window test as it did in the old callback.
static std::uint64_t referenceMidiDraw(std::uint64_t key){
    key ^= key >> 30;key *= UINT64_C(0xbf58476d1ce4e5b9);
    key ^= key >> 27;key *= UINT64_C(0x94d049bb133111eb);
    key ^= key >> 31;return key;
}
static void checkMidiScheduleWindows(){
    using namespace LibertyMidiSchedule;
    assert(events(1.,2.,1.,2.,false)==onset); // end of block exclusive
    assert(events(1.,2.,2.,3.,true)==ending); // no phantom resume on end
    assert(events(.5,2.,1.,3.,true)==(resumed|ending));
    assert(events(.5,2.,1.,3.,false)==ending);
    assert(events(2.,2.5,1.,2.,false)==0);

    constexpr int notes=10000;
    for(int rate:{44100,48000,96000,192000})
        for(int frames:{32,64,127,512})
            for(bool resume:{false,true})
                for(double seconds:{0.,.005,5.,9.99,10.5}){
                    const double blockStart=seconds,blockEnd=seconds+double(frames)/rate;
                    int candidates=0;
                    for(int i=0;i<notes;++i){
                        const double start=double(i)*.001,end=start+.01;
                        const int pitch=i%128,channel=i%16+1,probability=i%101;
                        const auto key=static_cast<std::uint64_t>(std::llround(start*1000000.0))
                            ^ (static_cast<std::uint64_t>(pitch)<<24)
                            ^ (static_cast<std::uint64_t>(channel)<<40);
                        const bool accepted=probability>0&&(probability>=100||
                            referenceMidiDraw(key)%100<static_cast<std::uint64_t>(probability));
                        unsigned expected=0;
                        if(accepted){
                            if(resume&&start<blockStart&&end>blockStart)expected|=resumed;
                            else if(start>=blockStart&&start<blockEnd)expected|=onset;
                            if(end>=blockStart&&end<blockEnd)expected|=ending;
                        }
                        auto actual=events(start,end,blockStart,blockEnd,resume);
                        if(actual&&probability>0){
                            ++candidates;
                            if(!arrangementProbability(probability,start,pitch,channel))actual=0;
                        }else actual=0;
                        assert(actual==expected);
                    }
                    assert(candidates<64);
                    if(!resume&&rate==48000&&seconds==5.&&(frames==32||frames==64))
                        std::printf("MIDI window: %d samples, %d of %d candidate notes\n",frames,candidates,notes);
                }

    // Preview uses a distinct loop-iteration key. Check both events share
    // the same probability at cycle edges, including negative iteration.
    for(std::int64_t iteration:{-1,0,1,7,16384})
        for(int probability:{0,1,17,50,99,100})
            for(int i=0;i<128;++i){
                const int pitch=i,channel=i%16+1;
                const double start=double(i)*.003;
                const auto key=static_cast<std::uint64_t>(iteration)
                    ^ (static_cast<std::uint64_t>(std::llround(start*1000000.0))<<1)
                    ^ (static_cast<std::uint64_t>(pitch)<<24)
                    ^ (static_cast<std::uint64_t>(channel)<<40);
                const bool expected=probability>0&&(probability>=100||
                    referenceMidiDraw(key)%100<static_cast<std::uint64_t>(probability));
                assert(previewProbability(probability,iteration,start,pitch,channel)==expected);
            }
}

static void checkCaptureBlocks(){
    using namespace liberty::muses;
    auto tap=std::make_unique<PrePostTap>();
    auto pair=std::make_unique<PrePostSnapshot>();
    constexpr int n=97;
    float l[n],r[n],pl[n],pr[n];
    const float* dry[]={l,r};
    const float* wet[]={pl,pr};
    for(int i=0;i<n;++i){
        l[i]=float(i+1);r[i]=-2*l[i];pl[i]=l[i]*.5f;pr[i]=r[i]*.25f;
    }
    for(int channels:{1,2})for(int start:{0,3,85}){
        assert(tap->arm(0));
        for(int p=0;p<int(prePostFrames);p+=n){
            assert(!tap->take(*pair));
            const auto used=tap->begin(0,48000.,p,dry,channels,n);
            assert(used==std::min(size_t(n),prePostFrames-p));
            const bool neutral=p/n<start||p/n>=start+20;
            tap->end(used,neutral?dry:wet,channels,n,neutral);
        }
        tap->restartPending(); // a complete pair survives a device restart
        assert(tap->take(*pair)&&pair->frames==prePostFrames&&pair->firstFrame==0);
        for(int ch=0;ch<2;++ch)for(int i=0;i<int(prePostFrames);++i){
            const int src=channels==1?0:ch;
            const auto ref=(i/n>=start&&i/n<start+20)?wet:dry;
            assert(pair->pre[ch][i]==dry[src][i%n]&&pair->post[ch][i]==ref[src][i%n]);
        }
        pair->pre[0][0]=42.f;
        assert(pair->post[0][0]!=42.f);
    }
    for(int reset:{0,1,2}){
        assert(tap->arm(0));
        auto first=tap->begin(0,48000.,0,dry,2,32);
        tap->end(first,dry,2,32,true);
        int start=32;
        if(reset==0)tap->restartPending();
        if(reset==1){tap->discardBlock(tap->begin(0,48000.,32,dry,2,32));start=64;}
        if(reset==2)start=1024;
        for(int p=0;p<int(prePostFrames);p+=32){
            auto count=tap->begin(0,48000.,start+p,dry,2,32);
            assert(count==32);
            tap->end(count,wet,2,32);
        }
        assert(tap->take(*pair)&&pair->firstFrame==start&&pair->post[0][0]==pl[0]);
    }
    assert(tap->arm(0));
    const auto count=tap->begin(0,48000.,0,dry,2,n);
    tap->cancel();tap->end(count,dry,2,n,true);
    assert(!tap->isBusy()&&!tap->take(*pair)&&tap->deliveredCount()==9);
}

static void checkInsertChanges(){
    using namespace liberty::muses;
    auto tap=std::make_unique<PrePostTap>();
    auto pair=std::make_unique<PrePostSnapshot>();
    auto monitor=std::make_unique<CaptureMonitor>();
    LibertyAudioInsertRevision::Gestures a,b;
    a.prepare(2);b.prepare(1);
    a.begin(3,0);a.end(3,1);a.end(3,-1);
    assert(!tap->arm(3)); // unrelated and malformed ends cannot release parameter 0
    a.begin(3,1);b.begin(3,0);
    assert(!tap->arm(3)&&tap->arm(2));
    tap->cancel();
    a.end(3,0);a.detach(3);
    assert(!tap->arm(3));
    b.end(3,0);b.end(3,0);
    assert(!LibertyAudioInsertRevision::editing(3)&&tap->arm(3));
    std::array<float,prePostFrames> pcm{};
    pcm.fill(.5f);
    const float* dry[]={pcm.data()};
    auto capture=[&]{
        const auto n=tap->begin(3,48000.,0,dry,1,int(prePostFrames));
        assert(n==prePostFrames);
        tap->end(n,dry,1,int(n),true);
    };
    capture();
    b.begin(3,0);b.end(3,0);
    assert(!tap->take(*pair)&&tap->arm(3));
    capture();
    assert(tap->take(*pair)&&pair->insertsCurrent()&&pair->captureId==1&&pair->captureId==tap->deliveredCount());
    float l[32]{},r[32]{};
    float* out[]={l,r};
    assert(monitor->listen(1,*pair,0,false,false,48000.));
    a.prepare(1);a.begin(4,0);
    assert(monitor->render(out,2,32,48000.,1.f));
    a.end(4,0);
    assert(monitor->listen(1,*pair,0,false,true,48000.));
    std::fill_n(l,32,.25f);std::fill_n(r,32,-.25f);
    b.begin(3,0);b.detach(3);
    assert(!pair->insertsCurrent()&&!monitor->render(out,2,32,48000.,1.f));
    assert(!monitor->active()&&!monitor->listen(1,*pair,0,false,false,48000.));
    assert(monitor->renderedFrames(false)==32&&!monitor->renderedFrames(true)&&!monitor->renderedSwitches());
    for(int i=0;i<32;++i)assert(l[i]==.25f&&r[i]==-.25f);
    assert(tap->arm(3));
    tap->cancel();
}

static void checkComparisonCoverage(){
    using namespace liberty::muses;
    auto monitor=std::make_unique<CaptureMonitor>();
    auto pair=std::make_unique<PrePostSnapshot>();
    pair->captureId=1;pair->rate=48000.;pair->frames=prePostFrames;
    for(auto& channel:pair->pre)channel.fill(.5f);
    for(auto& channel:pair->post){
        channel.fill(-.25f);
        std::fill_n(channel.data()+224,32,0.f);
    }
    float l[32]{},r[32]{};
    float* out[]={l,r};
    auto play=[&](bool post,float gain=1.f){
        assert(monitor->listen(1,*pair,0,false,post,pair->rate));
        assert(monitor->render(out,2,32,pair->rate,gain));
    };
    play(false);play(true);play(false);
    assert(monitor->renderedSwitches()==2&&!monitor->lastComparedCapture());
    for(int i=0;i<4;++i)play(true);
    assert(!monitor->lastComparedCapture()); // exactly 128 transition frames
    play(true); // first settled block is silent
    play(true,0.f); // muted master
    assert(!monitor->lastComparedCapture());
    play(true);
    assert(monitor->lastComparedCapture()==1);
    pair->captureId=2;
    assert(!monitor->listen(1,*pair,0,false,false,pair->rate));
    monitor->stop(1);
    play(true);
    monitor->stop(1);
    play(false);
    assert(monitor->lastComparedCapture()==1); // separate auditions
    for(int i=0;i<5;++i)play(true);
    assert(monitor->lastComparedCapture()==2);
    monitor->stop(1);
}

static void checkGroupPhases(){
    using namespace LibertyCpu;
    GroupPhases trace;
    const auto start=Clock::time_point{};
    assert(!trace.finish(start,0).valid);
    for(std::size_t k=0;k<GroupPhases::count;++k){
        trace.mark(static_cast<GroupPhases::Stage>(k));
        trace.at[k]=start+std::chrono::milliseconds((k+1)*(k+2)/2);
        trace.thread[k]=100+std::int64_t(k+1)*20;
    }
    const auto sample=trace.finish(start,100);
    assert(sample.valid&&sample.cpuValid);
    std::int64_t wall=0,cpu=0;
    for(std::size_t k=0;k<GroupPhases::count;++k){
        assert(sample.wall[k]==std::int64_t(k+1)*1000000&&sample.cpu[k]==20);
        wall+=sample.wall[k];cpu+=sample.cpu[k];
    }
    assert(wall==15000000&&cpu==100);
    assert(!trace.finish(start,-1).cpuValid);
    trace.thread[2]=-1;
    const auto unavailable=trace.finish(start,100);
    assert(unavailable.valid&&!unavailable.cpuValid&&unavailable.wall==sample.wall);
    for(auto time:unavailable.cpu)assert(time==-1);
    trace.at[2]=start;
    assert(!trace.finish(start,100).valid);
    trace.seen=0;
    trace.mark(GroupPhases::master);
    assert(!trace.finish(start,100).valid);
}
int main(){
    checkPhysicalEvidence();
    checkGroupPhases();
    checkRegionWindows();
    checkRegionIntervalTree();
    checkMidiScheduleWindows();
    checkComparisonCoverage();
    checkInsertChanges();
    for(int i=1;i<=60;++i){
        const double start=i*15360/48000.;
        const double end=(i-1)*15360/48000.+15360/48000.;
        assert(!LibertyAudioCrossfade::hasOverlap(start,end));
        assert(!LibertyAudioCrossfade::hasOverlap(start,start));
        assert(!LibertyAudioCrossfade::hasOverlap(start,std::nextafter(start,start+1.)));
        for(int rate:{44100,48000,96000,192000}){
            assert(LibertyAudioCrossfade::hasOverlap(start-1./rate,end));
            assert(!LibertyAudioCrossfade::hasOverlap(start+1./rate,end));
        }
    }
    checkCaptureBlocks();
    using namespace LibertyCpu;
    assert(budgetFor(48000,480)==10000000);
    assert(budgetFor(0,128)==0&&budgetFor(48000,0)==0);
    {
        HostedTiming report;
        auto observe=[&](int offset,std::uint64_t total,std::uint64_t inner,std::uint64_t insert){
            Snapshot before{3,400,300,0,1},after{4,400+inner,400,0,1u+(inner>100)};
            const HostedBlock block{insert,1,0};
            report.observe(offset,block,before,after,total,100,total>100);
        };
        observe(0,100,95,90);
        observe(1,111,110,101);
        observe(2,120,99,10); // outer only
        observe(3,240,235,121);
        observe(4,140,130,40); // remainder equals the limit
        assert(report.blocks==5&&report.calls==5&&!report.failed&&!report.invalid);
        assert(report.wallMisses==4&&report.innerMisses==3);
        assert(report.insertOnly==1&&report.otherOnly==1&&report.both==1&&report.combined==1);
        assert(report.first[1].frame==2&&report.first[1].innerNs==99&&report.first[1].insertNs==10);
        assert(report.totalInsertNs==362&&report.maxInsertNs==121);
        observe(5,100,80,81);
        observe(6,90,91,20);
        HostedBlock skipped;
        report.observe(7,skipped,{},Snapshot{1,10,100,0,0},11,100,false);
        skipped.add(std::chrono::milliseconds(1),false);
        assert(skipped.calls==1&&skipped.elapsedNs==1000000&&skipped.failed==1);
        report.observe(8,skipped,{},Snapshot{1,1010000,2000000,0,0},1100000,2000000,false);
        assert(report.invalid==3&&report.failed==1);
        for(int i=0;i<100;++i)observe(i+9,110,109,105);
        assert(report.wallMisses==104&&report.first.back().frame==68);
    }
    {
        PacedSchedule schedule;
        auto at=[](int ms){return Clock::time_point{}+std::chrono::milliseconds(ms);};
        // One long block, two fast but late blocks, then recovery.
        schedule.observe(0,at(0),at(31),at(10),true,{at(0),false});
        schedule.observe(10,at(31),at(32),at(20),false,{at(31),false});
        schedule.observe(20,at(32),at(33),at(30),false,{at(32),false});
        schedule.observe(30,at(33),at(40),at(40),false,{at(33),false});
        assert(schedule.blocks==4&&schedule.lateFinishes==3&&schedule.lateAtEntry==2);
        assert(schedule.alsoOverBudget==1&&schedule.longestRun==3&&!schedule.consecutive);
        assert(schedule.worstDelay==std::chrono::milliseconds(21)&&schedule.worstFrame==0);
        schedule.observe(40,at(49),at(51),at(50),false,{at(47),true});
        assert(schedule.lateAtEntry==2&&schedule.lateFinishes==4&&schedule.consecutive==1);
        schedule.observe(50,at(61),at(62),at(60),false,{at(61),true});
        schedule.observe(60,at(71),at(72),at(70),false,{at(69),true});
        assert(schedule.lateAtEntry==4&&schedule.lateBacklog==2&&
               schedule.lateAfterWait==1&&schedule.lateDuringSetup==1);
        std::uint64_t target=0;
        assert(machDeadline(17,100,1,1,target)&&target==117);
        assert(machDeadline(17,125,125,3,target)&&target==20);
        assert(machDeadline(17,126,125,3,target)&&target==21);
        assert(!machDeadline(17,0,1,1,target)&&!machDeadline(17,125,0,1,target));
        assert(!machDeadline(17,1,1,0,target)&&!machDeadline(17,UINT64_MAX,1,3,target));
        assert(!machDeadline(UINT64_MAX,1,1,1,target));
        PacedWait timer(true);
        const auto due=Clock::now()+std::chrono::milliseconds(2);
        assert(timer.until(due).at>=due);
        const auto late=timer.until(due);
        assert(!late.waited&&late.at>=due&&timer.waits+timer.skipped==2);

    }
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
    XRunTracker driver;
    assert(driver.observe(7,true)==7&&driver.observe(10)==10);
    assert(driver.observe(1)==-1&&driver.observe(7)==-1&&driver.observe(20)==-1);
    assert(driver.lostContinuity()&&driver.observedBeforeGap()==3);
    assert(driver.observe(6,true)==6&&!driver.lostContinuity());
    assert(driver.observe(-1)==-1&&driver.observe(8)==-1&&driver.lostContinuity());
    assert(driver.observe(-1,true)==-1&&driver.observe(7)==-1&&!driver.lostContinuity());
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
    assert(!result.includesComparison());
    a.capture={10,1};b.capture={14,2};
    assert(measureInterval(a,b,result)&&!result.includesComparison());
    a.preview={8,1};b.preview={13,1};
    b.comparedCapture=a.captures;
    assert(measureInterval(a,b,result)&&!result.includesComparison()); // older capture
    b.comparedCapture=b.captures;
    assert(measureInterval(a,b,result)&&result.includesComparison());
    assert(result.capture.blocks==4&&result.capture.overruns==1);
    assert(result.preview.blocks==5&&!result.preview.overruns);
    auto stale=b;stale.capture.blocks=9;assert(!measureInterval(a,stale,result));
    stale=b;stale.preview.overruns=0;assert(!measureInterval(a,stale,result));
    b.xruns=-1;assert(measureInterval(a,b,result)&&result.xruns==-1);
    b.xruns=1;assert(measureInterval(a,b,result)&&result.xruns==-1);
    b.starts++;assert(!measureInterval(a,b,result)&&!result.hasData());
    b=a;b.frames=64;assert(!measureInterval(a,b,result));
    b=a;b.rate=48000.;assert(!measureInterval(a,b,result));
    b=a;b.running=false;assert(!measureInterval(a,b,result));
    b=a;b.cpu.blocks=0;assert(!measureInterval(a,b,result));
    {
        Activity capture,preview;
        Meter total;
        {Scope disabled(nullptr,1);disabled.mark(capture);}
        {Scope invalid(&total,0);invalid.mark(preview);}
        assert(!capture.snapshot().blocks&&!preview.snapshot().blocks);
        {Scope first(&total,1);first.mark(capture);}
        assert(capture.snapshot().blocks==1&&capture.snapshot().overruns==total.snapshot().overruns);
        {Scope second(&total,1000000000);second.mark(preview);}
        {Scope other(&total,1000000000);}
        assert(total.snapshot().blocks==3&&preview.snapshot().blocks==1);
        capture.reset();assert(!capture.snapshot().blocks&&!capture.snapshot().overruns);
    }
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
            assert(monitor.render(outputs,2,97,pair.rate,.5f));
            for(int i=0;i<97;++i){
                if(p+i>=length){assert(l[i]==2.f&&r[i]==2.f);continue;}
                mix+=std::clamp(float(post)-mix,-1.f/128,1.f/128);
                const int j=(p+i)%loop;
                const double fade=std::min(1.,std::min(j,loop-1-j)/96.);
                assert(l[i]==r[i]&&std::abs(l[i]-(.5-.75*mix)*fade*.5)<1.e-6);
            }
        }
        assert(!monitor.active()&&monitor.renderedSwitches()==3);
        assert(!monitor.render(outputs,2,97,pair.rate,.5f));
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
