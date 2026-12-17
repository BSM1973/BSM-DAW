#pragma once
#include "AudioEngine.h"
#include "PluginHost.h"
#include "LibertyMusesAudioAwareness.h"
#include <cstdio>
namespace liberty::muses {
// Dedicated process. Explicitly built QA wrapper, never installed by Liberty.
inline bool runHostedPrePostSmoke(const juce::StringArray& args){
    auto fail=[](const char* reason){std::fprintf(stderr,"MUSES HOSTED PRE/POST: %s\n",reason);return false;};
    if(args.size()<2)return fail("format argument");
    const auto wanted=args[1].unquoted();
    // CTest passes the absolute fixture path through the environment,
    // independent of JUCE's raw command-line tokenisation on each OS.
    juce::String fixturePath=juce::SystemStats::getEnvironmentVariable("LIBERTY_MUSES_QA_VST3_PATH",{}).trim().unquoted();
    if(fixturePath.isEmpty()&&args.size()>=3)fixturePath=args.joinIntoString(" ",2).trim().unquoted();
    if(wanted=="VST3"){
        const juce::File fixture(fixturePath);
        std::printf("MUSES HOSTED DISCOVERY: format=%s argc=%d path=%s exists=%d directory=%d\n",wanted.toRawUTF8(),args.size(),fixturePath.toRawUTF8(),int(fixture.exists()),int(fixture.isDirectory()));
        if(fixturePath.isEmpty()||!fixture.exists()||!fixture.hasFileExtension("vst3"))return fail("VST3 fixture path invalid");
        fixturePath=fixture.getFullPathName();
    }
    juce::AudioPluginFormatManager formats;formats.addDefaultFormats();
    juce::OwnedArray<juce::PluginDescription> found;
    for(int i=0;i<formats.getNumFormats();++i){
        auto* format=formats.getFormat(i);if(!format)continue;
        std::printf("MUSES HOSTED DISCOVERY: registered_format=%s\n",format->getName().toRawUTF8());
        if(format->getName()!=wanted)continue;
        if(wanted=="VST3"){
            juce::KnownPluginList list;
            list.scanAndAddFile(fixturePath,false,found,*format);
        }
        else if(wanted=="AudioUnit"){
            for(const auto& id:format->searchPathsForPlugins(format->getDefaultLocationsToSearch(),true,false)){
                if(format->getNameOfPluginFromIdentifier(id).containsIgnoreCase("Liberty Muses QA"))format->findAllTypesForFile(found,id);
            }
        }
    }
    juce::PluginDescription description;bool located=false;
    std::printf("MUSES HOSTED DISCOVERY: candidates=%d\n",found.size());
    for(auto* candidate:found){
        if(!candidate)continue;
        std::printf("MUSES HOSTED DISCOVERY: name=%s descriptive=%s manufacturer=%s format=%s instrument=%d identifier=%s\n",
            candidate->name.toRawUTF8(),candidate->descriptiveName.toRawUTF8(),candidate->manufacturerName.toRawUTF8(),candidate->pluginFormatName.toRawUTF8(),int(candidate->isInstrument),candidate->fileOrIdentifier.toRawUTF8());
        if(!candidate->isInstrument&&candidate->pluginFormatName==wanted&&
           (candidate->name.containsIgnoreCase("Liberty Muses QA")||candidate->descriptiveName.containsIgnoreCase("Liberty Muses QA"))){
            if(located)return fail("ambiguous QA plugin identity");
            description=*candidate;located=true;
        }
    }
    if(!located)return fail("real QA plugin not discovered");
    auto& host=LibertyPluginHost::instance();host.initialise(48000.,128);
    {
        LibertyPluginHost::PluginParameterInventory inventory;juce::String metadataError;
        if(!host.inspectDetachedPluginParameters(description,inventory,metadataError)||
           inventory.format!=wanted||inventory.identifier!=description.fileOrIdentifier)
            return fail("detached hosted parameter inventory");
        bool gainFound=false;
        for(const auto& parameter:inventory.parameters)
            if(parameter.name=="Gain"&&parameter.automatable&&
               std::abs(parameter.value-.5f)<.001f&&std::abs(parameter.defaultValue-.5f)<.001f)
                gainFound=true;
        if(!gainFound)return fail("real hosted gain metadata");
        std::printf("MUSES PARAMETER INVENTORY: format=%s count=%zu gain=0.5\n",wanted.toRawUTF8(),inventory.parameters.size());
    }
    struct Unload{LibertyPluginHost& host;~Unload(){host.unloadEffectForTrackSlot(0,0);}} unload{host};
    juce::String error;if(!host.loadEffectForTrackSlot(0,0,description,error)){std::fprintf(stderr,"%s\n",error.toRawUTF8());return fail("real plugin load");}
    if(host.getDeclaredLaneLatency(0,false)!=256)return fail("declared latency");
    const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Liberty-Hosted-"+juce::Uuid().toString());
    struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
    if(dir.createDirectory().failed())return fail("fixture directory");
    const auto wav=dir.getChildFile("reference.wav");
    juce::AudioBuffer<float> pcm(2,48000*31);std::uint32_t rng=123;
    for(int i=0;i<pcm.getNumSamples();++i){rng=rng*1664525u+1013904223u;float v=float(int((rng>>16)&65535u)-32768)/65536.f;pcm.setSample(0,i,v);pcm.setSample(1,i,-v);}
    {
        auto stream=wav.createOutputStream();if(!stream)return fail("WAV stream");
        juce::WavAudioFormat format;std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(stream.get(),48000.,2,24,{},0));
        if(!writer)return fail("WAV writer");stream.release();if(!writer->writeFromAudioSampleBuffer(pcm,0,pcm.getNumSamples()))return fail("WAV write");
    }
    auto engine=std::make_unique<AudioEngine>();
    if(!engine->loadAudioFileIntoTrack(0,wav,error))return fail("WAV load");
    engine->setTrackGain(0,1.f);engine->setTrackPan(0,0.f);engine->setChannelEq(0,false,0.f,0.f,0.f);engine->setChannelCompressor(0,false,-18.f,4.f);
    auto& tap=engine->musesPrePostTap();
    // Check every output frame, including the initial latency, the 256
    // samples at each capture boundary and the last partial capture.
    juce::AudioBuffer<float> block(2,128);
    struct Repeated {
        const juce::AudioBuffer<float>& input;
        const juce::AudioBuffer<float>& output;
        std::unique_ptr<PrePostSnapshot> pair=std::make_unique<PrePostSnapshot>();
        int captures=0,checked=0,firstError=-1;
        bool valid=true;
        float expected(int ch,int frame) const {
            return frame<256?0.f:.5f*input.getSample(ch,frame-256);
        }
        void check(int frame,float actual,float reference){
            if(!std::isfinite(actual)||std::abs(actual-reference)>1.e-5f){
                if(firstError<0)firstError=frame;
                valid=false;
            }
        }
        void inspect(int end){
            const auto start=end-output.getNumSamples();
            if(start!=checked||end>input.getNumSamples()){valid=false;return;}
            for(int ch=0;ch<2;++ch){
                const auto* rendered=output.getReadPointer(ch);
                for(int i=0;i<output.getNumSamples();++i)
                    check(start+i,rendered[i],expected(ch,start+i));
            }
            checked=end;
        }
    } repeated{pcm,block};
    if(!tap.arm(0))return fail("arm");
    engine->setCpuProfiling(true,false);engine->resetCpuPerformanceWhileStopped();
    const bool ok=engine->renderOfflineForTesting(block,48000.,128,false,[](AudioEngine& e,int offset,void* context){
        auto& r=*static_cast<Repeated*>(context);auto& t=e.musesPrePostTap();
        if(offset)r.inspect(offset);
        if(t.take(*r.pair)){
            ++r.captures;
            const auto& p=*r.pair;
            const int start=offset-int(prePostFrames);
            if(start<0||p.firstFrame!=start||p.frames!=prePostFrames||p.rate!=48000.||
               p.lane!=0||p.captureId!=t.deliveredCount()||offset>r.input.getNumSamples()){
                r.valid=false;return;
            }
            double energy=0.;
            for(int ch=0;ch<2;++ch)for(int i=0;i<int(prePostFrames);++i){
                const auto a=p.pre[size_t(ch)][size_t(i)],b=p.post[size_t(ch)][size_t(i)];
                r.check(start+i,a,r.input.getSample(ch,start+i));
                r.check(start+i,b,r.expected(ch,start+i));
                if(i>=256)r.check(start+i,b,.5f*p.pre[size_t(ch)][size_t(i-256)]);
                energy+=double(a)*a;
            }
            if(energy<1.||!t.arm(0))r.valid=false;
        }
    },&repeated,30);
    tap.cancel();const auto meter=engine->getCpuPerformance();
    constexpr int frames=48000*30;
    if(ok)repeated.inspect(frames);
    std::printf("MUSES HOSTED PCM: format=%s stereo_frames=%d first_error=%d captures=%d\n",
                wanted.toRawUTF8(),repeated.checked,repeated.firstError,repeated.captures);
#if defined(LIBERTY_MUSES_HOSTED_QA)
    const auto& timing=engine->hostedTimingForTesting();
    for(size_t i=0;i<timing.first.size()&&i<timing.wallMisses;++i){
        const auto& miss=timing.first[i];
        std::printf("MUSES HOSTED MISS: format=%s frame=%d outer_ms=%.6f inner_ms=%.6f insert_ms=%.6f other_ms=%.6f\n",
            wanted.toRawUTF8(),miss.frame,miss.wallNs*1.e-6,miss.innerNs*1.e-6,
            miss.insertNs*1.e-6,(miss.wallNs-miss.insertNs)*1.e-6);
    }
    std::printf("MUSES HOSTED TIMING: format=%s blocks=%llu calls=%llu failed=%llu invalid=%llu insert_avg_us=%.3f insert_max_ms=%.6f outer_misses=%llu inner_misses=%llu insert_only=%llu other_only=%llu both=%llu combined=%llu\n",
        wanted.toRawUTF8(),(unsigned long long)timing.blocks,(unsigned long long)timing.calls,
        (unsigned long long)timing.failed,(unsigned long long)timing.invalid,
        timing.calls?timing.totalInsertNs*1.e-3/timing.calls:0.,timing.maxInsertNs*1.e-6,
        (unsigned long long)timing.wallMisses,(unsigned long long)timing.innerMisses,
        (unsigned long long)timing.insertOnly,(unsigned long long)timing.otherOnly,
        (unsigned long long)timing.both,(unsigned long long)timing.combined);
    if(timing.blocks!=frames/128||timing.calls!=timing.blocks||timing.failed||timing.invalid||
       timing.innerMisses!=meter.overruns||
       timing.wallMisses!=timing.insertOnly+timing.otherOnly+timing.both+timing.combined)
        return fail("hosted insert coverage or timing intervals");
#endif
    if(!ok||!repeated.valid||repeated.captures!=frames/int(prePostFrames)||repeated.checked!=frames||
       meter.blocks!=frames/128||engine->captureActivity().blocks!=meter.blocks||
       engine->captureActivity().overruns!=meter.overruns)return fail("hosted endurance/parity");
    // A hosted insert must still publish POST meters. The neutral strip's
    // fused detector/meter path is forbidden while this insert is present.
    const auto peaks=engine->consumeTrackStereoMeterPeaks(0);
    const auto rms=engine->consumeTrackStereoMeterRms(0);
    const auto masterPeaks=engine->consumeMasterStereoMeterPeaks();
    const auto masterRms=engine->consumeMasterStereoMeterRms();
    const auto masterPhase=engine->consumeMasterStereoCorrelation();
    if(!masterPhase.valid||std::abs(masterPhase.value+1.f)>1.e-5f)return fail("hosted master phase");
    for(int ch=0;ch<2;++ch){
        const float peak=.5f*pcm.getMagnitude(ch,0,frames-256);
        const double level=.5*pcm.getRMSLevel(ch,0,frames-256)*std::sqrt(double(frames-256)/frames);
        if(!std::isfinite(peaks[ch])||!std::isfinite(rms[ch])||
           std::abs(peaks[ch]-peak)>1.e-5||std::abs(rms[ch]-level)>1.e-4)
            return fail("hosted post-insert peak or RMS");
        if(masterPeaks[ch]!=peaks[ch]||masterRms[ch]!=rms[ch])
            return fail("hosted master and post-insert meters differ");
    }
    std::printf("MUSES HOSTED METERS: format=%s peak=%.6f rms=%.6f post_insert=PASS master=PASS\n",
                wanted.toRawUTF8(),peaks[0],rms[0]);
    const auto aligned=analyzePrePostSnapshot(*repeated.pair,4096,256);
    if(!aligned.available||std::abs(aligned.rmsDeltaDb+6.0205999)>.01||std::abs(aligned.matchedPeakDeltaDb)>.01)return fail("hosted analytical alignment");
    std::printf("MUSES HOSTED PRE/POST: format=%s captures=%d seconds=30 latency=256 delta=%.4f budget_avg=%.4f budget_peak=%.4f deadlines=%llu\n",wanted.toRawUTF8(),repeated.captures,aligned.rmsDeltaDb,meter.averagePercent(),meter.peakPercent(),(unsigned long long)meter.overruns);
    // Deadline misses are reported, not silently equated with hardware xruns.
    return true;
}
}
