#pragma once
#include "AudioEngine.h"
#include <cstdio>

namespace liberty::muses {
// Dedicated offline fixture only. Drive the real idle callback after
// renderOfflineForTesting has prepared buffers and MIDI at the requested rate.
// No device is opened. Do not equate elapsed wall time with hardware xruns.
struct MonitorCallbackProbe {
    static bool run(AudioEngine& e,const PrePostSnapshot& captured,int rate,int block,
                    LibertyCpu::Snapshot& idle,LibertyCpu::Snapshot& preview,
                    LibertyCpu::DeadlineBreakdown& idleTime,LibertyCpu::DeadlineBreakdown& previewTime){
        if(e.isInitialised()||e.isAudioDeviceRunning()||e.isPlaying()||e.isInputMonitoringEnabled()||
           e.isStepPreviewPlaying()||e.musesMonitor().active()||e.getSampleRate()!=rate||
           captured.rate!=rate||captured.frames!=prePostFrames||block<32||block>512||1024%block)return false;
        auto pair=std::make_unique<PrePostSnapshot>(captured);
        // Controlled -6.02 dB POST fixture makes the two sides distinguishable.
        double peak=0.;
        for(size_t ch=0;ch<2;++ch)for(size_t i=0;i<prePostFrames;++i){
            const auto v=pair->pre[ch][i];
            if(!std::isfinite(v))return false;
            peak=std::max(peak,std::abs(double(v)));
            pair->post[ch][i]=v*.5f;
        }
        if(peak<.01||peak>.98||e.getMasterGain()!=1.f)return false;
        auto& m=e.musesMonitor();
        const auto startPosition=e.transportSamples.load();
        juce::AudioBuffer<float> output(2,block);
        juce::AudioIODeviceCallbackContext context{};
        auto callback=[&](LibertyCpu::DeadlineBreakdown* timing=nullptr,int frame=0){
            auto* channels=output.getArrayOfWritePointers();
            const auto prior=timing?e.getCpuPerformance():LibertyCpu::Snapshot{};
            const auto start=timing?LibertyCpu::DeadlineBreakdown::threadNs():-1;
            e.audioDeviceIOCallbackWithContext(nullptr,0,channels,2,block,context);
            const auto end=timing?LibertyCpu::DeadlineBreakdown::threadNs():-1;
            if(timing)timing->observe(frame,prior,e.getCpuPerformance(),start,end,LibertyCpu::budgetFor(rate,block));
        };
        // Check every sample, on both channels, including non-finite failures.
        auto silent=[&]{
            for(int ch=0;ch<2;++ch)for(int i=0;i<block;++i){
                const float v=output.getSample(ch,i);
                if(!std::isfinite(v)||std::abs(v)>1.e-6f)return false;
            }
            return true;
        };
        struct Reset {
            AudioEngine& engine;
            ~Reset(){engine.musesMonitor().cancel();engine.setMasterGain(1.f);engine.deviceRunning.store(false);}
        } reset{e};
        e.deviceRunning.store(true);
        constexpr int interval=1024, frames=64*interval;
        const auto preStart=m.renderedFrames(false),postStart=m.renderedFrames(true);
        const auto switchesStart=m.renderedSwitches();
        if(!pair->captureId||m.lastComparedCapture()>=pair->captureId)return false;
        e.resetCpuPerformanceWhileStopped();
        for(int p=0;p<frames;p+=block){
            callback(&idleTime,p);
            if(m.active()||!silent()||e.transportSamples.load()!=startPosition)return false;
        }
        idle=e.getCpuPerformance();
        if(e.previewActivity().blocks||e.captureActivity().blocks)return false;
        e.resetCpuPerformanceWhileStopped();
        int switches=0;
        for(int p=0;p<frames;p+=block){
            const int segment=p/interval;
            if(p%interval==0){
                if(!m.listen(1,*pair,0,false,(segment&1)!=0,rate))return false;
                // A different client cannot change the side or stop this lease.
                if(m.listen(2,*pair,0,false,(segment&1)==0,rate))return false;
                m.stop(2);
                if(!m.active())return false;
                if(p)++switches;
            }
            callback(&previewTime,p);
            if(!m.active()||e.transportSamples.load()!=startPosition)return false;
            for(int i=0;i<block;++i){
                const size_t j=size_t(p+i)%prePostFrames;
                const double fade=std::min(1.,double(std::min(j,prePostFrames-1-j))/(rate*.002));
                const double progress=std::min(1.,double((p+i)%interval+1)/128.);
                const double b=segment==0?0.:(segment&1)?progress:1.-progress;
                for(int ch=0;ch<2;++ch){
                    const double expected=pair->pre[size_t(ch)][j]*fade*(1.-.5*b);
                    const float actual=output.getSample(ch,i);
                    if(!std::isfinite(actual)||std::abs(actual-expected)>2.e-6)return false;
                }
            }
        }
        preview=e.getCpuPerformance();
        const auto marked=e.previewActivity();
        if(marked.blocks!=preview.blocks||marked.overruns!=preview.overruns||e.captureActivity().blocks)return false;
        if(m.lastComparedCapture()!=pair->captureId)return false;
        if(m.renderedFrames(false)-preStart!=frames/2||m.renderedFrames(true)-postStart!=frames/2||
           m.renderedSwitches()-switchesStart!=63)return false;
        if(idle.blocks!=std::uint64_t(frames/block)||preview.blocks!=idle.blocks||switches!=63)return false;
        m.stop(1);
        callback();
        if(m.active()||!silent()||e.transportSamples.load()!=startPosition)return false;
        // Rejected starts must not arm the monitor or leak stale PCM.
        if(m.listen(1,*pair,0,false,false,rate==48000?44100.:48000.)||
           m.listen(1,*pair,4097,false,false,rate)||m.active())return false;
        callback();
        if(!silent())return false;
        if(!m.listen(1,*pair,0,true,true,rate))return false;
        callback();
        for(int ch=0;ch<2;++ch)for(int i=0;i<block;++i){
            const double expected=pair->pre[size_t(ch)][size_t(i)]*std::min(1.,i/(rate*.002));
            const float actual=output.getSample(ch,i);
            if(!std::isfinite(actual)||std::abs(actual-expected)>2.e-6)return false;
        }
        // Cancel (not only Stop) must silence the next stereo callback,
        // and release the lease for another client.
        m.cancel();
        callback();
        if(m.active()||!silent())return false;
        if(!m.listen(2,*pair,0,false,false,rate))return false;
        callback();
        for(int ch=0;ch<2;++ch)for(int i=0;i<block;++i){
            const double expected=pair->pre[size_t(ch)][size_t(i)]*std::min(1.,i/(rate*.002));
            const float actual=output.getSample(ch,i);
            if(!std::isfinite(actual)||std::abs(actual-expected)>2.e-6)return false;
        }
        m.stop(2);
        callback();
        if(m.active()||!silent()||e.transportSamples.load()!=startPosition)return false;
        // Check the actual output and both peak meters outside the timed run.
        // Preview follows attenuation and never boosts above unity.
        for(float level:{0.f,.5f,1.f,1.5f}){
            e.setMasterGain(level);
            e.consumeMasterStereoMeterPeaks();
            if(!m.listen(2,*pair,0,false,false,rate))return false;
            callback();
            const auto peaks=e.consumeMasterStereoMeterPeaks();
            for(int ch=0;ch<2;++ch){
                float maximum=0.f;
                for(int i=0;i<block;++i){
                    const double expected=pair->pre[size_t(ch)][size_t(i)]*
                        std::min(1.,i/(rate*.002))*std::min(1.f,level);
                    const float actual=output.getSample(ch,i);
                    if(!std::isfinite(actual)||std::abs(actual-expected)>2.e-6)return false;
                    maximum=std::max(maximum,std::abs(actual));
                }
                if(peaks[size_t(ch)]!=maximum)return false;
            }
            m.stop(2);
            callback();
            if(!silent()||m.active()||e.transportSamples.load()!=startPosition)return false;
        }
        e.setMasterGain(1.f);
        // A notified edit must stop playback on the very next audio block
        // without polling the panel or incrementing activity counters.
        if(!m.listen(2,*pair,0,false,true,rate))return false;
        const auto activeBefore=e.previewActivity().blocks;
        const auto framesBefore=m.renderedFrames(true);
        LibertyAudioInsertRevision::changed(pair->lane);
        callback();
        if(m.active()||!silent()||e.transportSamples.load()!=startPosition||
           e.previewActivity().blocks!=activeBefore||m.renderedFrames(true)!=framesBefore||
           m.listen(2,*pair,0,false,false,rate))return false;
        std::printf("MUSES RT GUARDS: rate=%d block=%d stereo_silence=PASS ownership=PASS invalid_start=PASS cancel_restart=PASS master_peaks=PASS\n",rate,block);
        return true;
    }
};
}
