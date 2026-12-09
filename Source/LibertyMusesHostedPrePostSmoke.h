#pragma once
#include "AudioEngine.h"
#include "PluginHost.h"
#include "LibertyMusesAudioAwareness.h"
#include <cstdio>
#if defined(__APPLE__)
#include <pthread.h>
#include <pthread/qos.h>
#endif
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
    // Explicit test-only environment; existing 30 s qualification unchanged.
    const auto readInt=[](const char* name,int fallback){
        const auto text=juce::SystemStats::getEnvironmentVariable(name,juce::String(fallback));
        if(text.isEmpty()||!text.containsOnly("0123456789")||text.length()>7)return -1;
        return text.getIntValue();
    };
    const int rate=readInt("LIBERTY_MUSES_QA_RATE",48000),blockSize=readInt("LIBERTY_MUSES_QA_BLOCK",128);
    const int duration=readInt("LIBERTY_MUSES_QA_SECONDS",30),paced=readInt("LIBERTY_MUSES_QA_PACED",1);
    if((rate!=44100&&rate!=48000&&rate!=96000&&rate!=192000)||
       (blockSize!=32&&blockSize!=64&&blockSize!=128&&blockSize!=256&&blockSize!=512)||
       duration<1||duration>3600||(paced!=0&&paced!=1)||(!paced&&duration>10))return fail("QA matrix parameters");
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
    auto& host=LibertyPluginHost::instance();host.initialise(double(rate),blockSize);
    struct Unload{LibertyPluginHost& host;~Unload(){host.unloadEffectForTrackSlot(0,0);}} unload{host};
    juce::String error;if(!host.loadEffectForTrackSlot(0,0,description,error)){std::fprintf(stderr,"%s\n",error.toRawUTF8());return fail("real plugin load");}
    if(host.getDeclaredLaneLatency(0,false)!=256)return fail("declared latency");
    const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Liberty-Hosted-"+juce::Uuid().toString());
    struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
    if(dir.createDirectory().failed())return fail("fixture directory");
    const auto wav=dir.getChildFile("reference.wav");
    const int segment=std::min(duration+1,60);
    juce::AudioBuffer<float> pcm(2,rate*segment);std::uint32_t rng=123;
    for(int i=0;i<pcm.getNumSamples();++i){rng=rng*1664525u+1013904223u;float v=float(int((rng>>16)&65535u)-32768)/65536.f;pcm.setSample(0,i,v);pcm.setSample(1,i,-v);}
    {
        auto stream=wav.createOutputStream();if(!stream)return fail("WAV stream");
        juce::WavAudioFormat format;std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(stream.get(),double(rate),2,24,{},0));
        if(!writer)return fail("WAV writer");stream.release();if(!writer->writeFromAudioSampleBuffer(pcm,0,pcm.getNumSamples()))return fail("WAV write");
    }
    auto engine=std::make_unique<AudioEngine>();
    if(!engine->loadAudioFileIntoTrack(0,wav,error))return fail("WAV load");
    if(duration>=segment){
        const auto originals=engine->getArrangementAudioClips(0);
        if(originals.size()!=1||!originals.front().sourceBuffer)return fail("repeat source");
        std::vector<AudioEngine::AudioClipMetadata> clips;
        for(int start=0;start<=duration;start+=segment){
            auto clip=originals.front();clip.id="muses-soak-"+juce::String(start);
            clip.startSeconds=double(start);clip.lengthSeconds=double(segment);
            clips.push_back(std::move(clip));
        }
        if(!engine->replaceArrangementAudioClips(0,clips))return fail("shared source timeline");
    }
    const auto sourceBytes=size_t(pcm.getNumSamples())*2*sizeof(float);
    pcm.setSize(0,0);
    engine->setTrackGain(0,1.f);engine->setTrackPan(0,0.f);engine->setChannelEq(0,false,0.f,0.f,0.f);engine->setChannelCompressor(0,false,-18.f,4.f);
    auto& tap=engine->musesPrePostTap();
    struct Repeated{std::unique_ptr<PrePostSnapshot> pair=std::make_unique<PrePostSnapshot>();int captures=0;bool valid=true;};
    Repeated repeated;
    if(!tap.arm(0))return fail("arm");
    engine->setCpuProfiling(true,false);engine->resetCpuPerformanceWhileStopped();
    juce::AudioBuffer<float> block(2,paced?blockSize:rate*duration);
    // Dedicated hosted QA process only: compare default scheduling against
    // user-interactive QoS without changing the engine or deadline criteria.
    const int interactiveQos=readInt("LIBERTY_MUSES_QA_INTERACTIVE_QOS",0);
    if(interactiveQos<0||interactiveQos>1||(interactiveQos==1&&(!paced||duration!=3600)))return fail("QA QoS parameters");
#if defined(__APPLE__)
    qos_class_t originalQos=QOS_CLASS_UNSPECIFIED;
    int originalPriority=0;
    if(pthread_get_qos_class_np(pthread_self(),&originalQos,&originalPriority)!=0)return fail("QA QoS query");
    if(interactiveQos&&pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0)!=0)return fail("QA QoS request");
    qos_class_t actualQos=QOS_CLASS_UNSPECIFIED;int actualPriority=0;
    if(pthread_get_qos_class_np(pthread_self(),&actualQos,&actualPriority)!=0)return fail("QA QoS verification");
    if(interactiveQos&&actualQos!=QOS_CLASS_USER_INTERACTIVE)return fail("QA QoS not applied");
    std::printf("MUSES QA SCHEDULING: requested=%d original=%u actual=%u relative=%d\n",interactiveQos,unsigned(originalQos),unsigned(actualQos),actualPriority);
    // This command is a one-shot QA process; its requested QoS is never used
    // by the installed DAW or a live hardware callback.
#else
    if(interactiveQos)return fail("QA QoS unsupported on this platform");
#endif
    const auto started=std::chrono::steady_clock::now();
    const auto hostMissesBefore=host.getRealtimeLockMisses();
    std::uint64_t outerOverruns=0;
    const bool ok=engine->renderOfflineForTesting(block,double(rate),blockSize,false,[](AudioEngine& e,int,void* context){
        auto& r=*static_cast<Repeated*>(context);auto& t=e.musesPrePostTap();
        if(t.take(*r.pair)){
            ++r.captures;
            const auto& p=*r.pair;
            double energy=0.;
            for(size_t ch=0;ch<2;++ch)for(size_t i=0;i<prePostFrames-256;++i){
                const float a=p.pre[ch][i],b=p.post[ch][i+256];
                if(!std::isfinite(a)||!std::isfinite(b)||std::abs(a*.5f-b)>1.e-5f)r.valid=false;
                energy+=double(a)*a;
            }
            if(energy<1.)r.valid=false; // no silent capture may pass parity
            if(r.captures%1000==0)std::printf("MUSES HOSTED SOAK: captures=%d valid=%d\n",r.captures,int(r.valid));
            if(!t.arm(0))r.valid=false;
        }
    },&repeated,paced?duration:0,&outerOverruns);
    const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
    tap.cancel();const auto meter=engine->getCpuPerformance();
    const auto minimum=std::max(1,int((double(rate)*duration/prePostFrames)*.90)-1);
    if(!ok||!repeated.valid||repeated.captures<minimum||meter.blocks==0||(paced&&elapsed<double(duration)-.1))return fail("hosted endurance/parity");
    // Emit the full measurements before the strict deadline gate, even on failure.
    const auto aligned=analyzePrePostSnapshot(*repeated.pair,4096,256);
    if(!aligned.available||std::abs(aligned.rmsDeltaDb+6.0205999)>.01||std::abs(aligned.matchedPeakDeltaDb)>.01)return fail("hosted analytical alignment");
    std::printf("MUSES HOSTED PRE/POST: format=%s rate=%d block=%d captures=%d seconds=%d paced=%d elapsed=%.3f latency=256 delta=%.4f budget_avg=%.4f budget_peak=%.4f deadlines=%llu source_pcm_bytes=%zu tap_bytes=%zu\n",wanted.toRawUTF8(),rate,blockSize,repeated.captures,duration,paced,elapsed,aligned.rmsDeltaDb,meter.averagePercent(),meter.peakPercent(),(unsigned long long)meter.overruns,sourceBytes,sizeof(PrePostTap));
    std::printf("MUSES HOSTED DEADLINE COUNTS: inner=%llu outer=%llu\n",(unsigned long long)meter.overruns,(unsigned long long)outerOverruns);
    const auto hostMisses=host.getRealtimeLockMisses()-hostMissesBefore;
    std::printf("MUSES HOSTED LOCK MISSES: %llu\n",(unsigned long long)hostMisses);
    if(duration==3600&&(meter.overruns!=0||outerOverruns!=0))return fail("60-minute callback deadline exceeded");
    if(duration==3600&&hostMisses!=0)return fail("60-minute hosted lock miss");
    // Deadline misses are reported, not silently equated with hardware xruns.
    return true;
}
}
