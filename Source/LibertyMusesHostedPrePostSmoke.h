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
    struct Repeated{std::unique_ptr<PrePostSnapshot> pair=std::make_unique<PrePostSnapshot>();int captures=0;bool valid=true;};
    Repeated repeated;
    if(!tap.arm(0))return fail("arm");
    engine->setCpuProfiling(true,false);engine->resetCpuPerformanceWhileStopped();
    juce::AudioBuffer<float> block(2,128);
    const bool ok=engine->renderOfflineForTesting(block,48000.,128,false,[](AudioEngine& e,int,void* context){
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
            if(energy<1.)r.valid=false;
            if(!t.arm(0))r.valid=false;
        }
    },&repeated,30);
    tap.cancel();const auto meter=engine->getCpuPerformance();
    if(!ok||!repeated.valid||repeated.captures<150||meter.blocks==0)return fail("hosted endurance/parity");
    const auto aligned=analyzePrePostSnapshot(*repeated.pair,4096,256);
    if(!aligned.available||std::abs(aligned.rmsDeltaDb+6.0205999)>.01||std::abs(aligned.matchedPeakDeltaDb)>.01)return fail("hosted analytical alignment");
    std::printf("MUSES HOSTED PRE/POST: format=%s captures=%d seconds=30 latency=256 delta=%.4f budget_avg=%.4f budget_peak=%.4f deadlines=%llu\n",wanted.toRawUTF8(),repeated.captures,aligned.rmsDeltaDb,meter.averagePercent(),meter.peakPercent(),(unsigned long long)meter.overruns);
    // Deadline misses are reported, not silently equated with hardware xruns.
    return true;
}
}
