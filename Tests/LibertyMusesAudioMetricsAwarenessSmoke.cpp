#include "LibertyMusesAudioAwareness.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.})for(size_t fft:{1024u,2048u,4096u,8192u}){
        const size_t n=size_t(rate);
        std::vector<float> x(n),y(n);
        for(size_t i=0;i<n;++i){x[i]=float(.5*std::sin(2.*awarenessPi*1000.*double(i)/rate));y[i]=-x[i];}
        const float* stereo[]={x.data(),y.data()};
        const auto f=analyzeAudioAwareness(stereo,2,n,rate,fft);
        assert(validAudioAwareness(f)&&!f.silent&&std::abs(f.rmsDb+9.03089987)<.001&&std::abs(f.peakDb+6.02059991)<.02);
        assert(std::abs(f.crestDb-3.0103)<.02&&f.transients==0&&f.clippedSamples==0);
        std::fill(x.begin(),x.end(),0.f);std::fill(y.begin(),y.end(),0.f);
        const auto silent=analyzeAudioAwareness(stereo,2,n,rate,fft);
        assert(validAudioAwareness(silent)&&silent.silent&&silent.peakDb==-160.);
        for(size_t start:{n/4,n/2,3*n/4})for(size_t i=start;i<start+size_t(rate*.015);++i)x[i]=1.f;
        const auto trans=analyzeAudioAwareness(stereo,1,n,rate,fft);
        assert(validAudioAwareness(trans)&&trans.transients==3&&trans.clippedSamples>0&&trans.peakDb==0.);
        assert(suggestAudioMixReview(trans).checkHeadroom);
        x[0]=std::nanf("");
        assert(!analyzeAudioAwareness(stereo,1,n,rate,fft).available);
        ++cases;
    }
    assert(!analyzeAudioAwareness(nullptr,1,8192,48000.,1024).available);
    std::cout<<"MUSES AUDIO METRICS: "<<cases<<" rate/FFT combinations; RMS, sample peak, crest, silence, anti-phase stereo, three transients and invalid PCM passed\n";
}
