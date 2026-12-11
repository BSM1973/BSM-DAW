#include "LibertyMusesMixSnapshot.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    std::size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.}){
        PrePostSnapshot pcm;pcm.lane=3;pcm.rate=rate;pcm.firstFrame=4096;pcm.frames=prePostFrames;
        MixSnapshotKey key{MixSourceKind::audioTrack,1,7,9,3,rate,2,4096,prePostFrames,256};
        std::uint32_t random=7;
        for(std::size_t i=0;i<pcm.frames;++i){
            random=random*1664525u+1013904223u;
            const float v=float(int((random>>16)&65535u)-32768)/65536.f;
            pcm.pre[0][i]=v;pcm.pre[1][i]=-v;
            if(i+256<pcm.frames){pcm.post[0][i+256]=.5f*v;pcm.post[1][i+256]=-.5f*v;}
        }
        const auto obs=analyzeMixTrackSnapshot(key,key,pcm);
        assert(obs&&mixObservationCurrent(*obs,key));
        assert(std::abs(obs->report.rmsDeltaDb+6.0205999)<.001);
        assert(obs->report.alignmentSamples==256&&obs->report.comparedFrames==prePostFrames-256);
        auto reject=[&](MixSnapshotKey stale){
            assert(!analyzeMixTrackSnapshot(key,stale,pcm));
            assert(!mixObservationCurrent(*obs,stale));
            ++cases;
        };
        auto stale=key;++stale.revision;reject(stale);
        stale=key;++stale.sourceId;reject(stale);
        stale=key;++stale.projectId;reject(stale);
        stale=key;++stale.lane;reject(stale);
        stale=key;++stale.firstFrame;reject(stale);
        stale=key;--stale.frames;reject(stale);
        stale=key;--stale.latencySamples;reject(stale);
        stale=key;stale.channels=1;reject(stale);
        stale=key;stale.rate=rate==48000.?96000.:48000.;reject(stale);
        stale=key;stale.kind=MixSourceKind::bus;reject(stale);
        assert(!analyzeMixTrackSnapshot(stale,stale,pcm));
        stale=key;stale.kind=MixSourceKind::master;stale.lane=-1;
        assert(validMixSnapshotKey(stale)&&!analyzeMixTrackSnapshot(stale,stale,pcm));
        stale=key;stale.firstFrame=std::numeric_limits<std::int64_t>::max();
        assert(!validMixSnapshotKey(stale));
        stale=key;stale.revision=0;assert(!validMixSnapshotKey(stale));
        stale=key;stale.latencySamples=4097;
        assert(!analyzeMixTrackSnapshot(stale,stale,pcm));
        stale=key;stale.kind=static_cast<MixSourceKind>(255);assert(!validMixSnapshotKey(stale));
        pcm.firstFrame++;assert(!analyzeMixTrackSnapshot(key,key,pcm));pcm.firstFrame--;
        pcm.frames--;assert(!analyzeMixTrackSnapshot(key,key,pcm));pcm.frames++;
        pcm.pre[0][0]=std::numeric_limits<float>::quiet_NaN();
        assert(!analyzeMixTrackSnapshot(key,key,pcm));
        pcm.pre[0][0]=0.f;
        for(auto& channel:pcm.post)channel.fill(0.f);
        const auto silent=analyzeMixTrackSnapshot(key,key,pcm);
        assert(silent&&!silent->report.levelComparable&&suggestPrePostReview(silent->report).signalLost);
        ++cases;
    }
    std::cout<<"MUSES MIX SNAPSHOT: "<<cases<<" revision/identity and observation cases across four rates; no live integration\n";
}
