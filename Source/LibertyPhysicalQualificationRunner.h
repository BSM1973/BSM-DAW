#pragma once
#include "LibertyPhysicalQualification.h"
#include "LibertyDeviceInterval.h"
#include "AudioEngine.h"
#include "../Tests/LibertyCpuPerformanceSmoke.h"
#include <cstdio>
#include <exception>
#include <memory>

// This mode is deliberately separate from the GUI and from headless renders.
// A JUCE timer leaves the driver's message loop running throughout the soak.
namespace LibertyPhysical {
inline juce::File reportFile(const juce::String& path){
    return juce::File::getCurrentWorkingDirectory().getChildFile(path);
}
inline juce::String integer(std::uint64_t x){return juce::String(static_cast<juce::int64>(x));}
inline juce::String lineValue(juce::String s){return s.replaceCharacters("\r\n","  ");}
inline bool writeNew(const juce::File& f,const juce::String& text){
    return !f.exists()&&f.getParentDirectory().isDirectory()&&f.replaceWithText(text);
}
inline bool listDevices(const juce::StringArray& args){
    if(args.size()!=2)return false;
    juce::AudioDeviceManager manager;
    juce::String text="LIBERTY PHYSICAL OUTPUT DEVICES\n";
    for(auto* type:manager.getAvailableDeviceTypes()){
        type->scanForDevices();
        for(const auto& name:type->getDeviceNames(false))
            text+="backend="+lineValue(type->getTypeName())+" | output="+lineValue(name)+"\n";
    }
    return writeNew(reportFile(args[1]),text);
}

class Runner final:private juce::Timer {
    using Clock=LibertyCpu::Clock;
    std::unique_ptr<AudioEngine> engine;
    juce::File report;
    juce::String backend,output,mode,revision;
    int rate=0,frames=0,lanes=0,seconds=0,active=0;
    bool started=false,done=false,installedInsert=false,stable=true,pdcOk=true;
    bool signal=false,continuous=true;
    float peakLeft=0.f,peakRight=0.f;
    std::uint64_t starts=0,stops=0,oversizedStart=0,knownXruns=0;
    int nativeStart=-1,nativeEnd=-1,lastMinute=-1;
    LibertyCpu::XRunTracker xrunTracker;
    Clock::time_point opened,begin;
    bool append(const juce::String& text){
        return report.appendText(text);
    }
    void closeEngine(){
        if(engine){
            engine->setCpuProfiling(false);
            engine->shutdown(); // removes and joins the real hardware callback
            if(installedInsert){
                LibertyPluginHost::instance().unloadEffectForTrackSlot(1,0);
                installedInsert=false;
            }
        }
    }
    void exitWith(int code){
        stopTimer();done=true;
        auto* app=juce::JUCEApplicationBase::getInstance();
        if(app){app->setApplicationReturnValue(code);app->quit();}
    }
    void earlyFailure(const juce::String& reason){
        closeEngine();
        if(report.existsAsFile())append("status=FAIL\nreason="+lineValue(reason)+"\n");
        std::fprintf(stderr,"Physical qualification: %s\n",reason.toRawUTF8());
        exitWith(17);
    }
    bool checkDevice() const{
        if(!engine||!engine->isAudioDeviceRunning()||
           engine->getDeviceStartCount()!=starts||engine->getDeviceStopCount()!=stops||
           std::abs(engine->getSampleRate()-double(rate))>.01||
           engine->getBufferSize()!=frames||engine->getOutputChannels()!=2||
           engine->getPreparedScratchFrames()<frames)return false;
        auto* d=engine->getDeviceManager().getCurrentAudioDevice();
        return d&&d->isOpen()&&d->isPlaying()&&d->getTypeName()==backend&&
            d->getActiveOutputChannels().countNumberOfSetBits()==2&&
            d->getActiveInputChannels().countNumberOfSetBits()==0&&
            engine->getDeviceManager().getAudioDeviceSetup().outputDeviceName==output;
    }
    int readNative() const{
        auto* d=engine->getDeviceManager().getCurrentAudioDevice();
        return d?d->getXRunCount():-1;
    }
    void observeNative(bool first=false){
        const int raw=readNative();
        nativeEnd=xrunTracker.observe(raw,first);
        if(first)nativeStart=raw;
        if(nativeStart>=0&&nativeEnd>=nativeStart)
            knownXruns=std::max(knownXruns,static_cast<std::uint64_t>(nativeEnd-nativeStart));
        else if(xrunTracker.lostContinuity())
            knownXruns=std::max(knownXruns,static_cast<std::uint64_t>(xrunTracker.observedBeforeGap()));
    }
    bool buildFixture(){
        engine=std::make_unique<AudioEngine>();
        engine->setCpuProfiling(false);
        engine->setMasterGain(1.f);
        engine->setMetronomeEnabled(false);
        engine->setInputMonitoring(false);
        while(engine->getAudioTrackCount()<lanes)
            if(engine->addAudioTrack()<0)return false;
        active=mode=="sparse"?4:lanes;
        constexpr int chunkSeconds=60;
        const int sourceFrames=rate*chunkSeconds;
        auto wave=std::make_shared<juce::AudioBuffer<float>>(1,sourceFrames);
        auto* samples=wave->getWritePointer(0);
        // 220 Hz, low level, same source shared by every region and lane.
        // Using complete periods makes consecutive 60-second regions seamless.
        for(int i=0;i<sourceFrames;++i)
            samples[i]=.05f*static_cast<float>(std::sin(2.0*juce::MathConstants<double>::pi*220.*double(i%rate)/rate));
        for(int lane=0;lane<active;++lane){
            std::vector<AudioEngine::AudioClipMetadata> clips;
            for(int t=0;t<seconds+10;t+=chunkSeconds){
                AudioEngine::AudioClipMetadata a;
                a.id="physical-"+juce::String(lane)+"-"+juce::String(t);
                a.sourceBuffer=wave;a.sourceSampleRate=rate;
                a.startSeconds=t;
                a.lengthSeconds=mode=="sparse"&&lane>0?30.:60.;
                clips.push_back(std::move(a));
            }
            if(!engine->replaceAudioClips(lane,clips))return false;
            engine->setTrackGain(lane,1.f/float(active));engine->setTrackPan(lane,0.f);
        }
        if(mode=="pdc"){
            if(engine->addMixerBus()!=0)return false;
            engine->setTrackMixerBus(1,0);
            engine->setMixerBusGain(0,1.f);engine->setMixerBusPan(0,0.f);
            auto fixture=std::make_unique<LibertyPdcTestProcessor>();
            if(!LibertyPluginHost::instance().installAudioEffectForTesting(1,0,std::move(fixture),rate,frames))
                return false;
            installedInsert=true;
            if(!engine->requestExperimentalHardwarePdc(true))return false;
        }
        return true;
    }
    void finish(const juce::String& reason){
        // Freeze the measurement first; shutdown guarantees the counter
        // snapshot cannot race an unfinished callback scope.
        engine->setCpuProfiling(false);
        const auto rendered=engine->getRenderedTransportSamplesForQualification();
        const auto wall=std::chrono::duration<double>(Clock::now()-begin).count();
        const auto oversized=engine->getOversizedCallbackCount()-oversizedStart;
        const auto pdcFallbacks=engine->getExperimentalHardwarePdcFallbacks();
        const auto pdcLatency=engine->getExperimentalHardwarePdcLatency();
        stable=stable&&checkDevice();
        if(stable)observeNative();
        const int xruns=nativeStart>=0&&nativeEnd>=nativeStart?nativeEnd-nativeStart:-1;
        closeEngine();
        const auto perf=engine->getCpuPerformance();
        Evidence e;
        e.rate=rate;e.frames=frames;e.requiredSeconds=seconds;e.wallSeconds=wall;
        e.renderedFrames=rendered>0?static_cast<std::uint64_t>(rendered):0;
        e.oversized=oversized;e.knownXruns=knownXruns;e.nativeXruns=xruns;e.cpu=perf;
        e.stableDevice=stable;e.signalObserved=signal;e.continuousSignal=continuous;
        e.pdcOk=pdcOk&&(mode!="pdc"||(pdcFallbacks==0&&pdcLatency==37));
        const auto result=reason.isEmpty()?classify(e):Result::failed;
        juce::String resultText;
        resultText<<"status="<<name(result)<<"\nreason="<<lineValue(reason)<<"\n"
            <<"wall_seconds="<<juce::String(wall,3)<<"\nrendered_frames="<<integer(e.renderedFrames)
            <<"\nrendered_seconds="<<juce::String(double(e.renderedFrames)/rate,3)
            <<"\ncallback_blocks="<<integer(perf.blocks)<<"\ncallback_budget_ns="<<integer(perf.budgetNs)
            <<"\ncallback_elapsed_ns="<<integer(perf.elapsedNs)
            <<"\ncallback_average_percent="<<juce::String(perf.averagePercent(),4)
            <<"\ncallback_peak_percent="<<juce::String(perf.peakPercent(),4)
            <<"\ncallback_overruns="<<integer(perf.overruns)<<"\noversized_callbacks="<<integer(oversized)
            <<"\nnative_xrun_start="<<nativeStart<<"\nnative_xrun_end="<<nativeEnd
            <<"\nnative_xrun_delta="<<xruns<<"\nknown_xruns_before_gap="<<integer(knownXruns)
            <<"\npeak_left="<<juce::String(peakLeft,6)<<"\npeak_right="<<juce::String(peakRight,6)
            <<"\ncontinuous_signal="<<(continuous?"yes":"no")
            <<"\npdc_latency_samples="<<pdcLatency<<"\npdc_fallbacks="<<integer(pdcFallbacks)
            <<"\nphysical_loopback=NOT_MEASURED\nlistening_review=REQUIRED\nmaster_approval=NOT_GRANTED\n";
        const bool saved=append(resultText);
        exitWith(saved&&result==Result::passedCallback?0:saved&&result==Result::incompleteDriverCounter?18:17);
    }
    void timerCallback() override {
        if(!checkDevice()){
            stable=false;
            if(started)finish("Device stopped, restarted, or changed configuration.");
            else earlyFailure("Device not stable during warm-up.");
            return;
        }
        if(!started){
            if(Clock::now()-opened<std::chrono::seconds(2))return;
            observeNative(true);
            oversizedStart=engine->getOversizedCallbackCount();
            engine->consumeMasterStereoMeterPeaks();
            engine->resetTransport();
            begin=Clock::now();
            engine->setCpuProfiling(true,false);
            engine->setPlaying(true);
            started=true;
            if(!append("measurement=STARTED\n"))finish("Report write failed.");
            return;
        }
        observeNative();
        const auto p=engine->consumeMasterStereoMeterPeaks();
        peakLeft=std::max(peakLeft,p[0]);peakRight=std::max(peakRight,p[1]);
        const bool audible=p[0]>.001f&&p[1]>.001f;
        signal=signal||audible;
        const auto wall=std::chrono::duration<double>(Clock::now()-begin).count();
        if(wall>1.&&!audible)continuous=false;
        if(mode=="pdc"&&(!engine->isExperimentalHardwarePdcActive()||
            engine->getExperimentalHardwarePdcLatency()!=37||engine->getExperimentalHardwarePdcFallbacks()!=0))pdcOk=false;
        if(!engine->isPlaying()){finish("Transport stopped before the end of the measurement.");return;}
        const auto rendered=engine->getRenderedTransportSamplesForQualification();
        if(wall>=seconds&&rendered>=static_cast<std::int64_t>(seconds)*rate){finish({});return;}
        if(wall>seconds+5.){finish("Not enough callback-rendered frames for requested duration.");return;}
        if(knownXruns||engine->getOversizedCallbackCount()!=oversizedStart||!continuous||!pdcOk||
           engine->getCpuPerformance().overruns!=0){
            finish("Realtime failure during measurement.");return;
        }
        const int minute=static_cast<int>(wall/60.);
        if(minute!=lastMinute){
            lastMinute=minute;
            if(!append("progress_seconds="+juce::String(wall,3)+",rendered_frames="+integer(static_cast<std::uint64_t>(rendered))+"\n"))
                finish("Report write failed.");
        }
    }
public:
    ~Runner() override{
        stopTimer();
        if(!done){
            closeEngine();
            if(report.existsAsFile())append("status=ABORTED\nmaster_approval=NOT_GRANTED\n");
            if(auto* app=juce::JUCEApplicationBase::getInstance())app->setApplicationReturnValue(17);
        }
    }
    void start(const juce::StringArray& args){
        // Explicit backend + output name; no silent substitution. The
        // revision is the operator's label, not a binary attestation.
        if(args.size()!=10){earlyFailure("Expected backend, output, rate, frames, lanes, seconds, mode, report, revision.");return;}
        backend=args[1];output=args[2];mode=args[7];revision=args[9];
        report=reportFile(args[8]);
        if(report.exists()){report=juce::File{};earlyFailure("Report path already exists.");return;}
        if(!writeNew(report,"LIBERTY PHYSICAL AUDIO QUALIFICATION v1\nstatus=PREPARING\n")){
            report=juce::File{};earlyFailure("Cannot create report.");return;
        }
        for(int i=3;i<=6;++i)if(args[i].isEmpty()||!args[i].containsOnly("0123456789")||args[i].length()>6){
            earlyFailure("Numeric arguments must be unsigned integers.");return;
        }
        rate=args[3].getIntValue();frames=args[4].getIntValue();lanes=args[5].getIntValue();seconds=args[6].getIntValue();
        if((rate!=44100&&rate!=48000&&rate!=96000&&rate!=192000)||
           (frames!=32&&frames!=64&&frames!=128&&frames!=256&&frames!=512&&frames!=1024)||
           (lanes!=32&&lanes!=64&&lanes!=128)||seconds<10||seconds>3600||
           (mode!="sparse"&&mode!="dense"&&mode!="pdc")||backend.isEmpty()||output.isEmpty()||revision.isEmpty()){
            earlyFailure("Unsupported qualification arguments.");return;
        }
        if(!append("revision_label_unverified="+lineValue(revision)+"\nos="+lineValue(juce::SystemStats::getOperatingSystemName())+
            "\ncpu="+lineValue(juce::SystemStats::getCpuModel())+"\nbackend="+lineValue(backend)+"\nrequested_output="+lineValue(output)+
            "\nrequested_rate="+juce::String(rate)+"\nrequested_frames="+juce::String(frames)+"\nlanes="+juce::String(lanes)+
            "\nmode="+mode+"\nrequested_seconds="+juce::String(seconds)+"\n")){
            earlyFailure("Report write failed.");return;
        }
        try{
            if(!buildFixture()){earlyFailure("Fixture preparation failed.");return;}
            if(!engine->initialiseForPhysicalQualification(backend,output,rate,frames)){
                earlyFailure(engine->getLastError());return;
            }
            starts=engine->getDeviceStartCount();stops=engine->getDeviceStopCount();
            if(!checkDevice()){earlyFailure("Negotiated hardware configuration unavailable.");return;}
            if(!append("actual_output="+lineValue(engine->getDeviceName())+
                "\nactual_rate="+juce::String(engine->getSampleRate(),2)+"\nactual_frames="+juce::String(engine->getBufferSize())+
                "\noutput_channels=2\ninput_channels=0\nreported_output_latency_samples="+juce::String(engine->getOutputLatencySamples())+
                "\nactive_fixture_lanes="+juce::String(active)+"\n")){
                earlyFailure("Report write failed.");return;
            }
            opened=Clock::now();startTimer(250);
        }catch(const std::exception& e){earlyFailure(juce::String::fromUTF8(e.what()));}
        catch(...){earlyFailure("Unknown preparation failure.");}
    }
};
}
