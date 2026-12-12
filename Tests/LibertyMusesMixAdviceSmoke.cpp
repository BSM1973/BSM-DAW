#include "LibertyMusesMixAdvice.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    std::size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.}){
        PrePostSnapshot a,b;a.lane=1;b.lane=2;a.rate=b.rate=rate;
        a.firstFrame=b.firstFrame=4096;a.frames=b.frames=prePostFrames;
        MixSnapshotKey ka{MixSourceKind::audioTrack,1,7,9,1,rate,2,4096,prePostFrames,0};
        auto kb=ka;kb.sourceId=8;kb.lane=2;
        for(std::size_t i=0;i<prePostFrames;++i){
            const float v=float(.25*std::sin(2.*awarenessPi*1000.*double(i)/rate));
            a.pre[0][i]=a.pre[1][i]=a.post[0][i]=a.post[1][i]=v;
            b.pre[0][i]=b.pre[1][i]=b.post[0][i]=b.post[1][i]=v;
        }
        const auto neutral=buildMixAdvice(ka,ka,a);
        assert(neutral&&neutral->items.empty()&&mixAdviceCurrent(*neutral,ka));
        auto pair=buildMixAdvice(ka,ka,a,&kb,&kb,&b);
        assert(pair&&pair->items.size()==1&&pair->items[0].kind==MixAdviceKind::overlapReview);
        assert(pair->items[0].evidence==MixAdviceEvidence::heuristic&&pair->items[0].band==4);
        assert(!pair->items[0].gainRangeAvailable&&mixAdviceCurrent(*pair,ka,&kb));
        auto stale=kb;++stale.revision;
        assert(!mixAdviceCurrent(*pair,ka,&stale)&&!buildMixAdvice(ka,ka,a,&kb,&stale,&b));
        assert(!buildMixAdvice(ka,ka,a,&kb));
        for(std::size_t i=0;i<prePostFrames;++i)a.post[1][i]=-a.post[0][i];
        auto mono=buildMixAdvice(ka,ka,a);
        assert(mono&&mono->items.size()==1&&mono->items[0].kind==MixAdviceKind::monoReview);
        assert(mono->items[0].observed<=-150.);
        for(auto& c:a.post)c.fill(0.f);
        auto lost=buildMixAdvice(ka,ka,a);
        assert(lost&&lost->items.size()==1&&lost->items[0].kind==MixAdviceKind::signalLost);
        a.post=a.pre;a.post[0][0]=1.25f;
        auto peak=buildMixAdvice(ka,ka,a);
        assert(peak&&!peak->items.empty()&&peak->items[0].kind==MixAdviceKind::fullScale);
        const auto& gain=peak->items[0];
        assert(gain.gainRangeAvailable&&gain.gainMinDb<=gain.gainMaxDb&&gain.gainMaxDb+gain.observed<=-1.+1.e-9);
        stale=ka;++stale.revision;
        assert(!mixAdviceCurrent(*peak,stale)&&!buildMixAdvice(ka,stale,a));
        a.post[0][0]=std::numeric_limits<float>::quiet_NaN();
        assert(!buildMixAdvice(ka,ka,a));
        ++cases;
    }
    std::cout<<"MUSES MIX ADVICE: "<<cases<<" sample rates; neutral, overlap, mono, signal loss, headroom, stale and invalid guards\n";
}
