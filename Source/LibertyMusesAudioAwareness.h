#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>
#include "LibertyMusesPrePostTap.h"
namespace liberty::muses {
// Offline/worker thread only. Input is a bounded PCM snapshot, not an
// audio callback or a live plugin. No gain, EQ or routing mutation.
inline constexpr double awarenessPi=3.14159265358979323846;
inline constexpr std::array<double,9> audioBandEdges{{0,60,120,250,500,2000,6000,12000,96001}};
inline bool validAwarenessFFT(size_t n) noexcept{return n==1024||n==2048||n==4096||n==8192;}
inline double awarenessDb(double amplitude) noexcept{return 20.*std::log10(std::max(1.e-8,amplitude));}
struct AudioAwarenessFacts{
    bool available=false,silent=true;
    double rate=0,rmsDb=-160,peakDb=-160,crestDb=0,transientsPerSecond=0;
    size_t frames=0,fftSize=0,transients=0,clippedSamples=0;
    std::array<double,8> bands{};
    // Offline statistics only. Neither sample peak nor RMS is true peak/LUFS.
    bool diagnosticsAvailable=false,stereo=false,correlationAvailable=false,balanceAvailable=false,windowRangeAvailable=false;
    size_t channelCount=0;
    double sampleClipFraction=0.,correlation=0.,balanceDb=0.,maxAbsDC=0.,windowRangeDb=0.;
    std::array<double,2> channelRmsDb{{-160.,-160.}},channelPeakDb{{-160.,-160.}},channelDC{};
};
inline void awarenessFFT(std::vector<std::complex<double>>& x){
    const size_t n=x.size();
    for(size_t i=1,j=0;i<n;++i){
        size_t bit=n>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;
        if(i<j)std::swap(x[i],x[j]);
    }
    for(size_t len=2;len<=n;len<<=1){
        const std::complex<double> step(std::cos(-2.*awarenessPi/double(len)),std::sin(-2.*awarenessPi/double(len)));
        for(size_t i=0;i<n;i+=len){
            std::complex<double> w(1,0);
            for(size_t j=0;j<len/2;++j){
                const auto a=x[i+j],b=w*x[i+j+len/2];x[i+j]=a+b;x[i+j+len/2]=a-b;w*=step;
            }
        }
    }
}
inline AudioAwarenessFacts analyzeAudioAwareness(const float* const* channels,size_t channelCount,size_t frames,double rate,size_t fftSize){
    if(!channels||channelCount<1||channelCount>2||!std::isfinite(rate)||rate<44100.||rate>192000.||
       !validAwarenessFFT(fftSize)||frames<fftSize||frames>size_t(rate*10.))return {};
    for(size_t ch=0;ch<channelCount;++ch)if(!channels[ch])return {};
    AudioAwarenessFacts out;out.rate=rate;out.frames=frames;out.fftSize=fftSize;
    double sum=0.,peak=0.,cross=0.;
    std::array<double,2> channelSum{},channelEnergy{},channelPeak{};
    std::vector<double> activeWindowRms;activeWindowRms.reserve(1001);
    const size_t envelopeSize=size_t(rate*.01),refractory=size_t(rate*.05);
    size_t lastTransient=0;bool hadTransient=false;double previous=0.;
    for(size_t start=0;start<frames;start+=envelopeSize){
        const size_t end=std::min(frames,start+envelopeSize);double energy=0.;
        for(size_t ch=0;ch<channelCount;++ch)for(size_t i=start;i<end;++i){
            const double v=channels[ch][i];
            if(!std::isfinite(v)||std::abs(v)>16.)return {};
            peak=std::max(peak,std::abs(v));sum+=v*v;energy+=v*v;
            channelSum[ch]+=v;channelEnergy[ch]+=v*v;channelPeak[ch]=std::max(channelPeak[ch],std::abs(v));
            if(std::abs(v)>=1.)++out.clippedSamples;
        }
        if(channelCount==2)for(size_t i=start;i<end;++i)cross+=double(channels[0][i])*double(channels[1][i]);
        const double current=std::sqrt(energy/double((end-start)*channelCount));
        // Ignore numerical silence; this is a 10 ms active-window spread,
        // not an integrated loudness measure or a compressor setting.
        if(current>=1.e-5)activeWindowRms.push_back(current);
        // Exclude the initial window: a sustained excerpt is not an onset.
        if(start&&current>=.01&&current>=3.*previous&&current-previous>=.01&&
           (!hadTransient||start-lastTransient>=refractory)){
            ++out.transients;lastTransient=start;hadTransient=true;
        }
        previous=current;
    }
    const double rms=std::sqrt(sum/double(frames*channelCount));
    out.rmsDb=awarenessDb(rms);out.peakDb=awarenessDb(peak);
    out.crestDb=rms>1.e-8?out.peakDb-out.rmsDb:0.;
    out.transientsPerSecond=double(out.transients)*rate/double(frames);
    out.silent=peak<1.e-5;out.diagnosticsAvailable=true;out.channelCount=channelCount;out.stereo=channelCount==2;
    out.sampleClipFraction=double(out.clippedSamples)/double(frames*channelCount);
    double channelRms[2]{};
    for(size_t ch=0;ch<channelCount;++ch){
        channelRms[ch]=std::sqrt(channelEnergy[ch]/double(frames));
        out.channelRmsDb[ch]=awarenessDb(channelRms[ch]);out.channelPeakDb[ch]=awarenessDb(channelPeak[ch]);
        out.channelDC[ch]=channelSum[ch]/double(frames);out.maxAbsDC=std::max(out.maxAbsDC,std::abs(out.channelDC[ch]));
    }
    if(out.stereo){
        // Remove constant DC before the normalized stereo correlation.
        const auto leftVar=std::max(0.,channelEnergy[0]-channelSum[0]*channelSum[0]/double(frames));
        const auto rightVar=std::max(0.,channelEnergy[1]-channelSum[1]*channelSum[1]/double(frames));
        if(leftVar>double(frames)*1.e-10&&rightVar>double(frames)*1.e-10){
            out.correlationAvailable=true;
            out.correlation=std::clamp((cross-channelSum[0]*channelSum[1]/double(frames))/std::sqrt(leftVar*rightVar),-1.,1.);
        }
        if(channelRms[0]>=1.e-5&&channelRms[1]>=1.e-5){
            out.balanceAvailable=true;out.balanceDb=out.channelRmsDb[0]-out.channelRmsDb[1];
        }
    }
    if(activeWindowRms.size()>=4){
        std::sort(activeWindowRms.begin(),activeWindowRms.end());
        const auto last=activeWindowRms.size()-1;
        out.windowRangeAvailable=true;
        out.windowRangeDb=awarenessDb(activeWindowRms[last*9/10])-awarenessDb(activeWindowRms[last/10]);
    }
    // At most 64 evenly distributed Hann-windowed FFTs per channel.
    // Sum channel powers rather than downmixing (anti-phase is not silence).
    const size_t windows=std::min(size_t(64),1+(frames-fftSize)/(fftSize/2));
    std::vector<std::complex<double>> bins(fftSize);
    std::vector<double> hann(fftSize);
    for(size_t i=0;i<fftSize;++i)hann[i]=.5-.5*std::cos(2.*awarenessPi*double(i)/double(fftSize-1));
    for(size_t w=0;w<windows;++w){
        const size_t start=windows==1?0:w*(frames-fftSize)/(windows-1);
        for(size_t ch=0;ch<channelCount;++ch){
            for(size_t i=0;i<fftSize;++i)bins[i]={double(channels[ch][start+i])*hann[i],0.};
            awarenessFFT(bins);
            for(size_t k=0;k<=fftSize/2;++k){
                const double hz=double(k)*rate/double(fftSize);
                const size_t band=size_t(std::upper_bound(audioBandEdges.begin(),audioBandEdges.end(),hz)-audioBandEdges.begin()-1);
                if(band<out.bands.size())out.bands[band]+=std::norm(bins[k])*(k==0||k==fftSize/2?1.:2.);
            }
        }
    }
    double total=0.;for(double power:out.bands)total+=power;
    if(total>0.&&!out.silent)for(auto& power:out.bands)power/=total;
    else out.bands.fill(0.);
    out.available=true;return out;
}
inline bool validAudioAwareness(const AudioAwarenessFacts& f) noexcept{
    if(!f.available||!std::isfinite(f.rate)||f.rate<44100.||f.rate>192000.||!validAwarenessFFT(f.fftSize)||
       f.frames<f.fftSize||f.frames>size_t(f.rate*10.)||!std::isfinite(f.rmsDb)||!std::isfinite(f.peakDb)||
       !std::isfinite(f.crestDb)||!std::isfinite(f.transientsPerSecond)||f.crestDb<0.||f.transientsPerSecond<0.)return false;
    if(f.diagnosticsAvailable){
        if(f.channelCount<1||f.channelCount>2||f.stereo!=(f.channelCount==2)||
           !std::isfinite(f.sampleClipFraction)||f.sampleClipFraction<0.||f.sampleClipFraction>1.||
           !std::isfinite(f.maxAbsDC)||f.maxAbsDC<0.||!std::isfinite(f.windowRangeDb)||f.windowRangeDb<0.||
           !std::isfinite(f.correlation)||f.correlation<-1.||f.correlation>1.||!std::isfinite(f.balanceDb)||
           ((f.correlationAvailable||f.balanceAvailable)&&!f.stereo))return false;
        for(size_t ch=0;ch<f.channelCount;++ch)if(!std::isfinite(f.channelRmsDb[ch])||
            !std::isfinite(f.channelPeakDb[ch])||!std::isfinite(f.channelDC[ch]))return false;
    }
    double sum=0.;for(double v:f.bands){if(!std::isfinite(v)||v<0.||v>1.)return false;sum+=v;}
    return f.silent?sum==0.:std::abs(sum-1.)<1.e-6;
}
struct SpectralOverlap{
    bool available=false;double similarity=0.;
    std::array<double,8> shared{};
    int dominantBand=-1;
};
inline SpectralOverlap compareAudioAwareness(const AudioAwarenessFacts& a,const AudioAwarenessFacts& b){
    // Same FFT and sample rate required; coarse spectral similarity is
    // not evidence of simultaneous masking or phase cancellation.
    if(!validAudioAwareness(a)||!validAudioAwareness(b)||a.silent||b.silent||
       a.rate!=b.rate||a.fftSize!=b.fftSize)return {};
    SpectralOverlap out;
    for(size_t i=0;i<out.shared.size();++i){
        out.shared[i]=std::min(a.bands[i],b.bands[i]);out.similarity+=out.shared[i];
        if(out.dominantBand<0||out.shared[i]>out.shared[size_t(out.dominantBand)])out.dominantBand=int(i);
    }
    out.similarity=std::clamp(out.similarity,0.,1.);out.available=true;return out;
}
struct PrePostReport{
    bool available=false,levelComparable=false,spectrumComparable=false;
    AudioAwarenessFacts pre,post;
    double rmsDeltaDb=0.,peakDeltaDb=0.,crestDeltaDb=0.;
    std::array<double,8> bandShareDeltaPoints{};
    double rmsMatchGainDb=0.,matchedPeakDeltaDb=0.;
    size_t alignmentSamples=0,comparedFrames=0;
    std::array<double,8> matchedBandDeltaDb{};
    std::array<bool,8> matchedBandAvailable{};
};
inline PrePostReport analyzePrePostSnapshot(const PrePostSnapshot& capture,size_t fft=4096,size_t delay=0){
    if(capture.lane<0||capture.lane>=512||capture.frames!=prePostFrames||capture.firstFrame<0||!validAwarenessFFT(fft)||delay>prePostFrames-fft)return {};
    const float* before[]={capture.pre[0].data(),capture.pre[1].data()};
    const float* after[]={capture.post[0].data()+delay,capture.post[1].data()+delay};
    PrePostReport report;report.alignmentSamples=delay;report.comparedFrames=capture.frames-delay;
    report.pre=analyzeAudioAwareness(before,2,report.comparedFrames,capture.rate,fft);
    report.post=analyzeAudioAwareness(after,2,report.comparedFrames,capture.rate,fft);
    if(!validAudioAwareness(report.pre)||!validAudioAwareness(report.post))return {};
    report.available=true;report.levelComparable=!report.pre.silent&&!report.post.silent;
    report.spectrumComparable=report.levelComparable;
    if(report.levelComparable){
        report.rmsDeltaDb=report.post.rmsDb-report.pre.rmsDb;
        report.peakDeltaDb=report.post.peakDb-report.pre.peakDb;
        report.crestDeltaDb=report.post.crestDb-report.pre.crestDb;
        report.rmsMatchGainDb=-report.rmsDeltaDb;
        report.matchedPeakDeltaDb=report.peakDeltaDb+report.rmsMatchGainDb;
        for(size_t k=0;k<8;++k){
            report.bandShareDeltaPoints[k]=100.*(report.post.bands[k]-report.pre.bands[k]);
            // Compare relative spectral powers after removal of broadband gain.
            // Suppress ratios for bins below -60 dB of total band power.
            if(report.pre.bands[k]>=1.e-6&&report.post.bands[k]>=1.e-6){
                report.matchedBandAvailable[k]=true;
                report.matchedBandDeltaDb[k]=10.*std::log10(report.post.bands[k]/report.pre.bands[k]);
            }
        }
    }
    return report;
}
struct PrePostAdvice{
    bool available=false,checkLevel=false,checkDynamics=false,checkSpectrum=false,signalLost=false;
    int changedBand=-1;
};
inline PrePostAdvice suggestPrePostReview(const PrePostReport& report){
    if(!report.available||!validAudioAwareness(report.pre)||!validAudioAwareness(report.post))return {};
    PrePostAdvice result;result.available=true;result.signalLost=!report.pre.silent&&report.post.silent;
    if(report.levelComparable){
        result.checkLevel=std::abs(report.rmsDeltaDb)>=3.||std::abs(report.peakDeltaDb)>=3.;
        result.checkDynamics=std::abs(report.crestDeltaDb)>=2.;
    }
    if(report.spectrumComparable){
        double greatest=0.;
        for(size_t k=0;k<8;++k)if(std::abs(report.bandShareDeltaPoints[k])>greatest){
            greatest=std::abs(report.bandShareDeltaPoints[k]);result.changedBand=int(k);
        }
        result.checkSpectrum=greatest>=10.;
    }
    // Differences describe the complete chain, never attribute a change
    // to an individual EQ/compressor or claim latency compensation.
    return result;
}
struct AudioMixAdvice{
    bool available=false,checkHeadroom=false,checkDynamics=false,checkEQ=false;
    int reviewBand=-1;
    bool checkStereo=false,checkBalance=false,checkDC=false,oneSidedChannel=false;
};
inline AudioMixAdvice suggestAudioMixReview(const AudioAwarenessFacts& target,const AudioAwarenessFacts* other=nullptr){
    if(!validAudioAwareness(target)||target.silent)return {};
    AudioMixAdvice out;out.available=true;
    out.checkHeadroom=target.peakDb>=-1.||target.clippedSamples>0;
    out.checkDynamics=target.crestDb>=15.&&target.transientsPerSecond>=1.;
    if(target.diagnosticsAvailable){
        out.checkStereo=target.correlationAvailable&&target.correlation<-.2;
        out.checkBalance=target.balanceAvailable&&std::abs(target.balanceDb)>=6.;
        out.checkDC=target.maxAbsDC>=.01;
        out.oneSidedChannel=target.stereo&&!target.balanceAvailable&&
            ((target.channelRmsDb[0]>=-100.)!=(target.channelRmsDb[1]>=-100.));
    }
    if(other){
        const auto overlap=compareAudioAwareness(target,*other);
        if(overlap.available&&overlap.similarity>=.5&&overlap.dominantBand>=0&&overlap.shared[size_t(overlap.dominantBand)]>=.2){
            out.checkEQ=true;out.reviewBand=overlap.dominantBand;
        }
    }
    return out;
}
}
