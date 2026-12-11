#include "LibertyMusesMixAB.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    std::size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.}){
        for(std::size_t delay:{std::size_t(0),std::size_t(256),std::size_t(4096)}){
            PrePostSnapshot pcm;pcm.lane=3;pcm.rate=rate;pcm.firstFrame=4096;pcm.frames=prePostFrames;
            MixSnapshotKey key{MixSourceKind::audioTrack,1,7,9,3,rate,2,4096,prePostFrames,delay};
            std::uint32_t random=7;
            for(std::size_t i=0;i<pcm.frames;++i){
                random=random*1664525u+1013904223u;
                const float v=float(int((random>>16)&65535u)-32768)/65536.f;
                pcm.pre[0][i]=v;pcm.pre[1][i]=-.6f*v;
                if(i+delay<pcm.frames){pcm.post[0][i+delay]=.5f*v;pcm.post[1][i+delay]=-.3f*v;}
            }
            const auto saved=pcm;
            const auto p=prepareMixABPreview(key,key,pcm);
            assert(p&&mixABPreviewCurrent(*p,key)&&p->frames==prePostFrames-delay);
            assert(std::abs(p->matchGainDb-6.0205999)<.001&&p->commonAttenuationDb==0.);
            for(std::size_t ch=0;ch<2;++ch)
                for(std::size_t i=0;i<p->frames;++i){
                    assert(p->a[ch][i]==pcm.pre[ch][i]);
                    assert(std::abs(p->a[ch][i]-p->b[ch][i])<1.e-6f);
                }
            assert(pcm.pre==saved.pre&&pcm.post==saved.post);
            auto stale=key;++stale.revision;
            assert(!prepareMixABPreview(key,stale,pcm)&&!mixABPreviewCurrent(*p,stale));
            pcm.firstFrame++;assert(!prepareMixABPreview(key,key,pcm));pcm.firstFrame--;
            pcm.frames--;assert(!prepareMixABPreview(key,key,pcm));pcm.frames++;
            pcm.post[0][delay]=std::numeric_limits<float>::quiet_NaN();
            assert(!prepareMixABPreview(key,key,pcm));pcm=saved;
            for(auto& channel:pcm.post)channel.fill(0.f);
            assert(!prepareMixABPreview(key,key,pcm));pcm=saved;
            for(auto& channel:pcm.post)for(float& v:channel)v*=.01f;
            assert(!prepareMixABPreview(key,key,pcm));pcm=saved;
            for(auto& channel:pcm.pre)for(float& v:channel)v*=4.f;
            for(auto& channel:pcm.post)for(float& v:channel)v*=4.f;
            const auto safe=prepareMixABPreview(key,key,pcm);
            assert(safe&&safe->commonAttenuationDb<0.);
            double ea=0.,eb=0.;
            for(std::size_t ch=0;ch<2;++ch)for(std::size_t i=0;i<safe->frames;++i){
                const double a=safe->a[ch][i],b=safe->b[ch][i];
                assert(std::abs(a)<=.980001&&std::abs(b)<=.980001);
                ea+=a*a;eb+=b*b;
            }
            assert(std::abs(10.*std::log10(eb/ea))<.001);
            ++cases;
        }
    }
    std::cout<<"MUSES MIX A/B: "<<cases<<" rate/latency cases; RMS match, sample ceiling, stale/silence/invalid rejection and immutable input\n";
}
