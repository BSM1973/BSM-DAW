#pragma once
#include "LibertyMusesPrePostTap.h"

namespace liberty::muses {
// Single control producer. The device owns the cursor and never releases
// the buffers to the producer until its last read has completed.
class CaptureMonitor final {
    enum Phase : int { idle, preparing, ready, rendering, stopping };
    std::atomic<int> phase{idle}, side{0};
    std::array<std::array<std::array<float,prePostFrames>,2>,2> samples{};
    size_t frames=0, cursor=0, remaining=0;
    double rate=0.;
    float blend=0.f;
    int owner=0; // control thread only
public:
    bool active() const noexcept { return phase.load(std::memory_order_acquire)!=idle; }
    void cancel() noexcept {
        const int old=phase.exchange(stopping);
        if(old==idle||old==ready)phase.store(idle);
    }
    void stop(int client) noexcept { if(client==owner)cancel(); }
    bool listen(int client,const PrePostSnapshot& s,size_t delay,bool match,bool post,double hz) noexcept {
        if(s.frames!=prePostFrames||delay>4096||s.rate!=hz||!std::isfinite(hz)||hz<8000||hz>384000)return false;
        int expected=idle;
        if(!phase.compare_exchange_strong(expected,preparing)){
            // The UI always stops before replacing a capture or changing matching.
            if(owner!=client||(expected!=ready&&expected!=rendering))return false;
            side.store(post);
            return true;
        }
        frames=s.frames-delay;
        double power[2]{},peak[2]{};
        for(size_t k=0;k<2;++k)for(size_t ch=0;ch<2;++ch)
            for(size_t i=0;i<frames;++i){
                const double x=k?s.post[ch][i+delay]:s.pre[ch][i];
                if(!std::isfinite(x)){phase.store(idle);return false;}
                power[k]+=x*x;
                peak[k]=std::max(peak[k],std::abs(x));
            }
        if(std::min(power[0],power[1])<=2.*frames*1.e-8){phase.store(idle);return false;}
        const double ratio=match?std::sqrt(power[0]/power[1]):1.;
        if(std::abs(20.*std::log10(ratio))>24.){phase.store(idle);return false;}
        const double common=std::min(1.,.98/std::max(peak[0],peak[1]*ratio));
        for(size_t i=0;i<frames;++i){
            const double fade=std::min(1.,double(std::min(i,frames-1-i))/(hz*.002));
            for(size_t ch=0;ch<2;++ch){
                samples[0][ch][i]=float(s.pre[ch][i]*common*fade);
                samples[1][ch][i]=float(s.post[ch][i+delay]*common*ratio*fade);
            }
        }
        owner=client;rate=hz;cursor=0;remaining=frames*std::max(size_t(1),size_t(5.*hz)/frames);
        side.store(post);blend=post?1.f:0.f;
        expected=preparing;
        if(!phase.compare_exchange_strong(expected,ready)){phase.store(idle);return false;}
        return true;
    }
    // Called after idle master processing, exclusively on hardware outputs.
    void render(float* const* out,int channels,int n,double hz,float master) noexcept {
        int expected=ready;
        if(!phase.compare_exchange_strong(expected,rendering))return;
        if(rate!=hz||channels<2||!out||!out[0]||!out[1]||!std::isfinite(master)){
            phase.store(idle);return;
        }
        const float target=side.load()?1.f:0.f;
        const float gain=std::clamp(master,0.f,1.f);
        for(int i=0;i<n&&remaining;++i){
            blend+=std::clamp(target-blend,-1.f/128,1.f/128);
            for(size_t ch=0;ch<2;++ch){
                const float a=samples[0][ch][cursor],b=samples[1][ch][cursor];
                out[ch][i]=(a+(b-a)*blend)*gain;
            }
            if(++cursor==frames)cursor=0;
            --remaining;
        }
        expected=rendering;
        if(!phase.compare_exchange_strong(expected,remaining?ready:idle))phase.store(idle);
    }
};
}
