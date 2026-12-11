#include "LibertyMusesMixSpectralDynamics.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    std::size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.}){
        PrePostSnapshot pcm;pcm.lane=3;pcm.rate=rate;pcm.firstFrame=4096;pcm.frames=prePostFrames;
        MixSnapshotKey key{MixSourceKind::audioTrack,1,7,9,3,rate,2,4096,prePostFrames,0};
        const auto window=std::size_t(rate*.01);
        for(std::size_t i=0;i<pcm.frames;++i){
            const float amplitude=(i/window)%2==0?.125f:.5f;
            const float v=i%2==0?amplitude:-amplitude;
            pcm.pre[0][i]=v;pcm.pre[1][i]=-v;
            pcm.post[0][i]=v*.5f;pcm.post[1][i]=-v*.5f;
        }
        auto x=analyzeMixSpectralDynamics(key,key,pcm);
        assert(x&&mixSpectralDynamicsCurrent(*x,key));
        assert(x->pre.spreadAvailable&&x->post.spreadAvailable);
        assert(x->pre.completeWindows==prePostFrames/window);
        assert(std::abs(x->pre.activeRmsSpreadDb-12.0411998)<.001);
        assert(std::abs(x->post.activeRmsSpreadDb-x->pre.activeRmsSpreadDb)<.001);
        assert(std::abs(x->post.peakDb-x->pre.peakDb+6.0205999)<.001);
        assert(x->pre.fullScaleSamples==0&&x->post.fullScaleSamples==0);
        assert(std::abs(x->binWidthHz-rate/4096.)<1.e-9);
        assert(x->bandResolved[0]==(60.>=3.*rate/4096.));
        assert(x->bandComparable[7]);
        auto stale=key;++stale.revision;
        assert(!mixSpectralDynamicsCurrent(*x,stale)&&!analyzeMixSpectralDynamics(key,stale,pcm));
        pcm.post[0][0]=1.25f;pcm.post[1][0]=-1.f;
        x=analyzeMixSpectralDynamics(key,key,pcm);
        assert(x&&x->post.fullScaleSamples==2&&x->post.peakDb>0.);
        for(auto& channel:pcm.post)channel.fill(0.f);
        x=analyzeMixSpectralDynamics(key,key,pcm);
        assert(x&&!x->post.spreadAvailable&&x->post.activeWindows==0);
        for(bool comparable:x->bandComparable)assert(!comparable);
        pcm.pre[0][0]=std::numeric_limits<float>::quiet_NaN();
        assert(!analyzeMixSpectralDynamics(key,key,pcm));
        ++cases;
    }
    std::cout<<"MUSES MIX SPECTRAL DYNAMICS: "<<cases<<" sample rates; RMS spread, sample peaks, resolution, silence and stale capture guards\n";
}
