#include "LibertyMusesSongAudio.h"
#include <cassert>
#include <iostream>
#include <limits>
#include <chrono>
using namespace liberty::muses;
int main(){
    assert(!validPhrasePreviewMix(7,{{0.f,0.f,0.f}}));
    assert(!validPhrasePreviewMix(7,{{1.f,-1.f,1.f}}));
    assert(!validPhrasePreviewMix(1,{{0.f,1.f,1.f}}));
    assert(!validPhrasePreviewMix(7,{{1.f,1.01f,1.f}}));
    assert(!validPhrasePreviewMix(7,{{1.f,std::numeric_limits<float>::quiet_NaN(),1.f}}));
    assert(!validPhrasePreviewMix(7,{{1.f,std::numeric_limits<float>::infinity(),1.f}}));
    assert(!validPhrasePreviewMix(0,{{1.f,1.f,1.f}})&&!validPhrasePreviewMix(8,{{1.f,1.f,1.f}}));
    for(unsigned mask=1;mask<=7;++mask)assert(validPhrasePreviewMix(mask,{{1.f,.5f,.25f}}));
    assert(validPhrasePreviewMix(2,{{0.f,.5f,0.f}}));
    assert(songPreviewFrames(40,20.)==21168000);
    assert(size_t(songPreviewFrames(40,20.))*2*sizeof(float)<=maxSongPcmBytes);
    assert(!songPreviewFrames(41,20.)&&!songPreviewFrames(40,19.)&&!songPreviewFrames(16,401.)&&!songPreviewFrames(16,120.,48000));
    assert(songPlaybackRate(40,20.)==16000&&songPlaybackRate(40,120.)==44100);
    for(int bars=8;bars<=40;++bars)for(double bpm:{20.,30.,45.,60.,90.,120.,400.}){
        const int rate=songPlaybackRate(bars,bpm);const int frames=songPreviewFrames(bars,bpm,rate);
        assert(rate>=16000&&rate<=44100&&frames>0&&size_t(frames)*2*sizeof(float)<=songPlaybackBudgetBytes);
        assert(std::abs(double(frames)/rate-bars*240./bpm)<=1./rate);
    }
    assert(!songPlaybackRate(41,20.)&&!songPlaybackRate(40,0.));
    std::atomic<bool> cancel{false};int cases=0;
    for(bool bridge:{false,true}){
        auto plan=defaultCustomSongSections(65,bridge);for(auto& section:plan)section.bars=2;
        const auto song=makeCustomSong(2,true,1,0,plan);
        assert(validCustomSong(song));
        for(double bpm:{180.,400.}){
            const int rate=8000,frames=songPreviewFrames(song.bars,bpm,rate);
            assert(frames>0);
            std::vector<float> l(size_t(frames),0.f),r(size_t(frames),0.f),halfL(size_t(frames),0.f),halfR(size_t(frames),0.f);
            for(size_t k=0;k<4;++k){
                SongMix mix;mix.enabled.fill(false);mix.enabled[k]=true;
                assert(renderCustomSongPcm(song,mix,bpm,rate,l.data(),r.data(),frames,cancel));
                mix.gain[k]=50;assert(renderCustomSongPcm(song,mix,bpm,rate,halfL.data(),halfR.data(),frames,cancel));
                bool audible=false;for(int n=0;n<frames;++n){
                    assert(std::isfinite(l[n])&&std::isfinite(r[n])&&std::abs(l[n])<=.7f&&std::abs(r[n])<=.7f);
                    assert(std::abs(l[n]*.5f-halfL[n])<1.e-6f&&std::abs(r[n]*.5f-halfR[n])<1.e-6f);
                    audible|=l[n]!=0.f||r[n]!=0.f;
                }
                assert(audible);++cases;
            }
            SongMix mix;assert(renderCustomSongPcm(song,mix,bpm,rate,l.data(),r.data(),frames,cancel));++cases;
            cancel.store(true);assert(!renderCustomSongPcm(song,mix,bpm,rate,l.data(),r.data(),frames,cancel));cancel.store(false);
            mix.enabled.fill(false);assert(!renderCustomSongPcm(song,mix,bpm,rate,l.data(),r.data(),frames,cancel));
            assert(!renderCustomSongPcm(song,SongMix{},bpm,rate,l.data(),r.data(),frames-1,cancel));
        }
    }
    {
        auto sections=defaultCustomSongSections(65,true);for(auto& section:sections)section.bars=8;
        const auto begin=std::chrono::steady_clock::now();
        const auto song=makeCustomSong(2,true,1,0,sections);
        assert(validCustomSong(song)&&song.bars==40);
        const auto generated=std::chrono::steady_clock::now();
        const int rate=songPlaybackRate(song.bars,20.),frames=songPreviewFrames(song.bars,20.,rate);
        std::vector<float> l(size_t(frames),0.f),r(size_t(frames),0.f);
        assert(renderCustomSongPcm(song,SongMix{},20.,rate,l.data(),r.data(),frames,cancel));
        const auto rendered=std::chrono::steady_clock::now();
        std::cout<<"MUSES 40 BAR / 20 BPM: generation_ms="<<std::chrono::duration<double,std::milli>(generated-begin).count()
                 <<" render_ms="<<std::chrono::duration<double,std::milli>(rendered-generated).count()
                 <<" PCM_bytes="<<size_t(frames)*2*sizeof(float)<<" rate="<<rate<<"\n";
    }
    std::cout<<"MUSES SONG PCM: "<<cases<<" independent and collective gain cases passed; playback memory cap "<<songPlaybackBudgetBytes<<" bytes\n";
}
