#include "LibertyMusesAudioAwareness.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    size_t cases=0;
    for(double rate:{44100.,48000.,96000.,192000.})for(size_t fft:{1024u,2048u,4096u,8192u}){
        const size_t n=size_t(rate*.5);std::vector<float> a(n),b(n),c(n);
        for(size_t i=0;i<n;++i){
            const double t=double(i)/rate;
            a[i]=float(.3*std::sin(2.*awarenessPi*1000.*t));
            b[i]=float(.1*std::sin(2.*awarenessPi*1000.*t+.4));
            c[i]=float(.3*std::sin(2.*awarenessPi*8000.*t));
        }
        const float* ap[]={a.data()},*bp[]={b.data()},*cp[]={c.data()};
        const auto x=analyzeAudioAwareness(ap,1,n,rate,fft),y=analyzeAudioAwareness(bp,1,n,rate,fft),z=analyzeAudioAwareness(cp,1,n,rate,fft);
        assert(validAudioAwareness(x)&&validAudioAwareness(y)&&validAudioAwareness(z));
        // 500–2000 Hz is band 4; 6000–12000 Hz is band 6.
        assert(x.bands[4]>.9&&z.bands[6]>.9);
        const auto same=compareAudioAwareness(x,y),different=compareAudioAwareness(x,z);
        assert(same.available&&same.similarity>.95&&same.dominantBand==4);
        assert(different.available&&different.similarity<.05);
        assert(suggestAudioMixReview(x,&y).checkEQ&&!suggestAudioMixReview(x,&z).checkEQ);
        auto invalid=y;invalid.bands[0]=2.;assert(!compareAudioAwareness(x,invalid).available);
        invalid=y;invalid.rate=44100.==rate?48000.:44100.;assert(!compareAudioAwareness(x,invalid).available);
        ++cases;
    }
    std::cout<<"MUSES AUDIO SPECTRUM: "<<cases<<" rate/FFT combinations; separated tones, shared band, level-invariant overlap and advisory EQ passed\n";
}
