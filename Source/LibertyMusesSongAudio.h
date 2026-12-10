#pragma once
#include "LibertyMusesCustomSong.h"
#include <atomic>
namespace liberty::muses {
// Reject silent or invalid selections before allocating or rendering a PCM buffer.
inline bool validPhrasePreviewMix(unsigned mask,const std::array<float,3>& levels) noexcept{
    if(mask==0||mask>7)return false;
    bool audible=false;
    for(size_t k=0;k<levels.size();++k){
        const float level=levels[k];
        if(!std::isfinite(level)||level<0.f||level>1.f)return false;
        if((mask&(1u<<k))&&level>0.f)audible=true;
    }
    return audible;
}
// One stereo buffer, no per-track PCM allocation; bounded even at 40 bars / 20 BPM.
inline constexpr size_t maxSongPcmBytes=170u*1024u*1024u;
inline int songPreviewFrames(int bars,double bpm,int rate=44100) noexcept{
    if(bars<8||bars>40||!std::isfinite(bpm)||bpm<20.||bpm>400.||rate<8000||rate>44100)return 0;
    const auto frames=std::llround(double(bars)*4.*60.*rate/bpm);
    if(frames<=0||size_t(frames)>maxSongPcmBytes/(2*sizeof(float)))return 0;
    return int(frames);
}
// Playback budget, distinct from the 44.1 kHz reference renderer.
inline constexpr size_t songPlaybackBudgetBytes=64u*1024u*1024u;
inline int songPlaybackRate(int bars,double bpm) noexcept{
    for(int rate:{44100,32000,22050,16000}){
        const int frames=songPreviewFrames(bars,bpm,rate);
        if(frames>0&&size_t(frames)<=songPlaybackBudgetBytes/(2*sizeof(float)))return rate;
    }
    return 0;
}
inline bool renderCustomSongPcm(const CustomSong& song,const SongMix& mix,double bpm,int rate,float* left,float* right,int frames,const std::atomic<bool>& cancel){
    if(!validCustomSong(song)||!validSongMix(mix)||!left||!right||left==right||frames<=0||frames!=songPreviewFrames(song.bars,bpm,rate)||cancel.load())return false;
    for(int i=0;i<frames;++i){
        if((i&4095)==0&&cancel.load())return false;
        left[i]=right[i]=0.f;
    }
    const double factor=double(rate)*60./(bpm*Phrase::ppq);
    constexpr double pans[4][2]={{.85,.55},{.55,.85},{.7,.7},{.6,.8}};
    for(size_t k=0;k<4;++k){
        if(!mix.enabled[k]||mix.gain[k]==0)continue;
        for(const auto& n:song.tracks[k]){
            if(cancel.load())return false;
            const int start=int(std::lround(n.tick*factor)),end=std::min(frames,int(std::lround((n.tick+n.duration)*factor)));
            const double frequency=440.*std::pow(2.,(n.pitch-69)/12.);
            if(frequency>=rate*.5)continue;
            const double phase=6.283185307179586*frequency/rate,ds=std::sin(phase),dc=std::cos(phase);
            double sn=0.,cs=1.;
            const double gain=.085*n.velocity/127.*mix.gain[k]/100.;
            for(int i=start;i<end;++i){
                const int pos=i-start;
                if((pos&1023)==0){
                    if(cancel.load())return false;
                    sn=std::sin(phase*pos);cs=std::cos(phase*pos);
                }
                const double envelope=std::min({1.,double(pos)/(rate*.005),double(end-1-i)/(rate*.01)});
                const double x=gain*envelope*(sn+(frequency*2.<rate*.5?.36*sn*cs:0.));
                left[i]+=float(pans[k][0]*x);right[i]+=float(pans[k][1]*x);
                const double next=sn*dc+cs*ds;cs=cs*dc-sn*ds;sn=next;
            }
        }
    }
    bool audible=false;
    for(int i=0;i<frames;++i){
        if((i&4095)==0&&cancel.load())return false;
        if(!std::isfinite(left[i])||!std::isfinite(right[i]))return false;
        // Fixed ceiling, no auto-normalization that would change another part's gain.
        left[i]=std::clamp(left[i],-.7f,.7f);right[i]=std::clamp(right[i],-.7f,.7f);
        audible|=left[i]!=0.f||right[i]!=0.f;
    }
    return audible&&!cancel.load();
}
}
