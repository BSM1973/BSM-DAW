#include "LibertyMusesMixContext.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    std::size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.}){
        PrePostSnapshot a,b;
        a.lane=1;b.lane=2;a.rate=b.rate=rate;a.firstFrame=b.firstFrame=4096;
        a.frames=b.frames=prePostFrames;
        MixSnapshotKey ka{MixSourceKind::audioTrack,1,7,9,1,rate,2,4096,prePostFrames,0};
        auto kb=ka;kb.sourceId=8;kb.lane=2;
        auto fill=[&](double freqB,bool separate,bool quiet,bool silent){
            const auto window=std::size_t(rate*.01);
            const auto split=(prePostFrames/window/2)*window;
            for(std::size_t i=0;i<prePostFrames;++i){
                const float v=float(.5*std::sin(2.*awarenessPi*1000.*double(i)/rate));
                const float w=float((quiet?.001:.25)*std::sin(2.*awarenessPi*freqB*double(i)/rate));
                const float x=separate&&i>=split?0.f:v;
                const float y=silent||(separate&&i<split)?0.f:w;
                a.pre[0][i]=a.post[0][i]=x;a.pre[1][i]=a.post[1][i]=x;
                b.pre[0][i]=b.post[0][i]=y;b.pre[1][i]=b.post[1][i]=-y;
            }
        };
        fill(1000.,false,false,false);
        auto x=analyzeMixContext(ka,ka,a,kb,kb,b);
        assert(x&&mixContextCurrent(*x,ka,kb)&&x->reviewOverlap&&x->reviewBand==4);
        assert(x->spectralOverlap>.99&&std::abs(x->rmsBalanceDb+6.0205999)<.001);
        assert(x->stereoA.correlationAvailable&&std::abs(x->stereoA.correlation-1.)<1.e-9);
        assert(x->stereoB.correlationAvailable&&std::abs(x->stereoB.correlation+1.)<1.e-9);
        assert(x->stereoA.monoLevelAvailable&&std::abs(x->stereoA.monoDeltaDb)<1.e-9);
        assert(x->stereoB.monoLevelAvailable&&x->stereoB.monoDeltaDb<=-150.);
        auto stale=kb;++stale.revision;
        assert(!mixContextCurrent(*x,ka,stale)&&!analyzeMixContext(ka,ka,a,kb,stale,b));
        assert(!analyzeMixContext(ka,ka,a,ka,ka,a));
        stale=kb;++stale.firstFrame;++b.firstFrame;
        assert(!analyzeMixContext(ka,ka,a,stale,stale,b));--b.firstFrame;
        fill(8000.,false,false,false);
        x=analyzeMixContext(ka,ka,a,kb,kb,b);assert(x&&!x->reviewOverlap&&x->spectralOverlap<.05);
        fill(1000.,true,false,false);
        x=analyzeMixContext(ka,ka,a,kb,kb,b);assert(x&&!x->reviewOverlap&&x->jointActive==0);
        fill(1000.,false,true,false);
        x=analyzeMixContext(ka,ka,a,kb,kb,b);assert(x&&!x->reviewOverlap);
        fill(1000.,false,false,true);
        x=analyzeMixContext(ka,ka,a,kb,kb,b);assert(x&&!x->balanceAvailable&&!x->overlapAvailable&&!x->stereoB.correlationAvailable);
        b.post[0][0]=std::numeric_limits<float>::quiet_NaN();
        assert(!analyzeMixContext(ka,ka,a,kb,kb,b));
        ++cases;
    }
    std::cout<<"MUSES MIX CONTEXT: "<<cases<<" sample rates; overlap, non-overlap, sequential activity, relative level, stereo, mono and stale guards\n";
}
