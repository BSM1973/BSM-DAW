#include "LibertyMusesMixGainTrial.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    std::size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.})
        for(std::size_t delay:{std::size_t(0),std::size_t(256)}){
            PrePostSnapshot pcm;pcm.lane=3;pcm.rate=rate;pcm.firstFrame=4096;pcm.frames=prePostFrames;
            MixSnapshotKey key{MixSourceKind::audioTrack,1,7,9,3,rate,2,4096,prePostFrames,delay};
            for(std::size_t i=0;i<pcm.frames;++i){
                const float v=i%2==0?1.25f:-1.25f;
                pcm.pre[0][i]=v;pcm.pre[1][i]=-.5f*v;
                if(i+delay<pcm.frames){pcm.post[0][i+delay]=v;pcm.post[1][i+delay]=-.5f*v;}
            }
            const auto saved=pcm;
            auto trial=MixGainTrial::prepare(key,key,pcm,-4.);
            assert(trial&&trial->current(key)&&trial->monitorAttenuationDb()<0.);
            const auto* a=trial->samples(MixTrialSelection::original,key);
            const auto* b=trial->samples(MixTrialSelection::proposed,key);
            assert(a&&b&&(*a)[0].size()==prePostFrames-delay);
            const auto gain=std::pow(10.,-4./20.);
            for(std::size_t ch=0;ch<2;++ch)
                for(std::size_t i=0;i<(*a)[ch].size();++i){
                    assert(std::abs((*a)[ch][i])<=.980001f);
                    assert(std::abs(double((*b)[ch][i])-double((*a)[ch][i])*gain)<1.e-6);
                }
            const auto original=*a,proposed=*b;
            assert(!trial->approvedIntent(key)&&!trial->approve(key,false));
            assert(trial->approve(key,true)&&!trial->approve(key,true));
            const auto intent=trial->approvedIntent(key);
            assert(intent&&sameMixSnapshot(intent->key,key)&&intent->relativeGainDb==-4.);
            auto stale=key;++stale.revision;
            assert(!trial->approvedIntent(stale)&&!trial->samples(MixTrialSelection::original,stale));
            assert(!trial->undoApproval(stale)&&!trial->approve(stale,true));
            assert(trial->undoApproval(key)&&!trial->approvedIntent(key)&&!trial->undoApproval(key));
            assert(*a==original&&*b==proposed);
            assert(trial->approve(key,true)&&trial->approvedIntent(key));
            assert(pcm.pre==saved.pre&&pcm.post==saved.post);
            assert(!MixGainTrial::prepare(key,stale,pcm,-4.));
            assert(!MixGainTrial::prepare(key,key,pcm,-1.));
            assert(!MixGainTrial::prepare(key,key,pcm,-30.));
            assert(!MixGainTrial::prepare(key,key,pcm,std::numeric_limits<double>::quiet_NaN()));
            for(auto& channel:pcm.post)for(float& v:channel)v*=.1f;
            assert(!MixGainTrial::prepare(key,key,pcm,-4.));
            pcm=saved;pcm.post[0][delay]=std::numeric_limits<float>::quiet_NaN();
            assert(!MixGainTrial::prepare(key,key,pcm,-4.));
            ++cases;
        }
    std::cout<<"MUSES MIX GAIN TRIAL: "<<cases<<" rate/latency cases; relative gain, safe detached buffers, explicit approval, exact approval undo and stale rejection\n";
}
