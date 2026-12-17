#pragma once
#include "LibertyMusesOrchestration.h"
#include "LibertyMusesCollaboration.h"
#include "LibertyMusesDialogueWindow.h"
#include "PluginHost.h"
#include "OneKnobEffects.h"
#include "LibertyMusesMixAdvisorPanel.h"
#include "LibertyMusesFader.h"
#include "LibertyMusesMonitorProbe.h"
#include <cstdio>
namespace liberty::muses {
inline bool runDialogueSmoke(){
    auto fail=[](const char* reason){std::fprintf(stderr,"MUSES DIALOGUE: %s\n",reason);return false;};
#if defined(LIBERTY_NATIVE_PREVIEW)
    {
        auto& host=LibertyPluginHost::instance();
        for(const auto* id:{"liberty.native.love-eq","liberty.native.freespirit-delay"}){
            juce::PluginDescription description;description.fileOrIdentifier=id;description.pluginFormatName="Liberty Native";
            LibertyPluginHost::PluginParameterInventory inventory;juce::String error;
            if(!host.inspectDetachedPluginParameters(description,inventory,error)||
               inventory.identifier!=description.fileOrIdentifier||inventory.format!="Liberty Native"||
               inventory.parameters.empty())return fail("native detached parameter inventory");
            bool hasId=false;
            for(const auto& parameter:inventory.parameters)
                if(parameter.stableId.isNotEmpty())hasId=true;
            if(!hasId)return fail("native stable parameter IDs");
            std::printf("MUSES PARAMETER INVENTORY: native=%s count=%zu\n",id,inventory.parameters.size());
        }
        juce::PluginDescription unknown;unknown.fileOrIdentifier="liberty.native.unknown";unknown.pluginFormatName="Liberty Native";
        LibertyPluginHost::PluginParameterInventory rejected;juce::String error;
        if(host.inspectDetachedPluginParameters(unknown,rejected,error)||!rejected.parameters.empty())
            return fail("unknown native parameter inventory");
        juce::PluginDescription fx;
        fx.fileOrIdentifier="liberty.native.love-eq";fx.pluginFormatName="Liberty Native";
        auto& knob=LibertyOneKnobManager::instance();
        if(host.realtimeInsertMask(0,false)||host.realtimeInsertMask(0,true)||knob.realtimeInsertMask(0,false))
            return fail("expected empty test inserts");
        if(!host.loadEffectForTrackSlot(0,7,fx,error)||!host.loadEffectForInstrumentTrackSlot(0,2,fx,error))
            return fail("native effect installation");
        knob.setEffect(3,LibertyOneKnobRack::Type::drive);
        if(host.realtimeInsertMask(0,false)!=128u||host.realtimeInsertMask(0,true)!=4u||
           knob.realtimeInsertMask(0,false)!=8u||knob.realtimeInsertMask(0,true)!=0u)
            return fail("sparse insert publication");
        if(host.loadEffectForTrackSlot(0,7,unknown,error)||host.realtimeInsertMask(0,false)!=128u)
            return fail("failed replacement lost active insert");
        host.unloadEffectForTrackSlot(0,7);host.unloadEffectForInstrumentTrackSlot(0,2);knob.clearEffect(3);
        if(host.realtimeInsertMask(0,false)||host.realtimeInsertMask(0,true)||knob.realtimeInsertMask(0,false))
            return fail("insert removal publication");
        std::printf("MUSES INSERTS: sparse audio, instrument, One Knob, rejected replacement and removal passed\n");
    }
#endif
    {
        auto pcm=std::make_unique<PrePostSnapshot>();
        pcm->lane=3;pcm->rate=48000.;pcm->firstFrame=4096;pcm->frames=prePostFrames;
        MixSnapshotKey key{MixSourceKind::audioTrack,1,7,9,3,48000.,2,4096,prePostFrames,0};
        for(std::size_t i=0;i<pcm->frames;++i){
            const float v=i%2==0?1.25f:-1.25f;
            pcm->pre[0][i]=pcm->post[0][i]=v;
            pcm->pre[1][i]=pcm->post[1][i]=-.5f*v;
        }
        auto report=buildMixAdvice(key,key,*pcm);
        auto trial=MixGainTrial::prepare(key,key,*pcm,-4.);
        if(!report||!trial)return fail("mix advisor panel fixture");
        MixAdvisorPanel panel(std::move(*report),key,std::move(trial));
        juce::ComboBox* lang=nullptr;juce::ComboBox* side=nullptr;
        juce::TextEditor* details=nullptr;juce::TextButton* approve=nullptr;juce::TextButton* undo=nullptr;
        for(int i=0;i<panel.getNumChildComponents();++i){
            auto* c=panel.getChildComponent(i);
            if(c->getBounds().isEmpty()||!panel.getLocalBounds().contains(c->getBounds()))return fail("mix advisor panel bounds");
            for(int j=i+1;j<panel.getNumChildComponents();++j)
                if(c->getBounds().intersects(panel.getChildComponent(j)->getBounds()))return fail("mix advisor panel overlap");
            const auto id=c->getComponentID();
            if(id=="muses-mix-language")lang=dynamic_cast<juce::ComboBox*>(c);
            if(id=="muses-mix-side")side=dynamic_cast<juce::ComboBox*>(c);
            if(id=="muses-mix-details")details=dynamic_cast<juce::TextEditor*>(c);
            if(id=="muses-mix-approve")approve=dynamic_cast<juce::TextButton*>(c);
            if(id=="muses-mix-undo")undo=dynamic_cast<juce::TextButton*>(c);
        }
        if(!lang||!side||!details||!approve||!undo||!approve->isEnabled()||undo->isEnabled()||
           lang->getSelectedId()!=1||!details->getText().contains(juce::String::fromUTF8(u8"Échantillons"))||
           !panel.createComponentSnapshot(panel.getLocalBounds(),true,1.f).isValid())
            return fail("mix advisor French controls");
        lang->setSelectedId(2,juce::dontSendNotification);lang->onChange();
        if(!details->getText().contains("Samples at or above full scale")||
           !panel.createComponentSnapshot(panel.getLocalBounds(),true,1.f).isValid())return fail("mix advisor English controls");
        side->setSelectedId(2,juce::dontSendNotification);side->onChange();
        approve->onClick();
        const auto intent=panel.approvedIntent();
        if(!intent||intent->relativeGainDb!=-4.||approve->isEnabled()||!undo->isEnabled())return fail("mix advisor approval");
        undo->onClick();
        if(panel.approvedIntent()||!approve->isEnabled()||undo->isEnabled())return fail("mix advisor approval undo");
        approve->onClick();
        auto stale=key;++stale.revision;panel.updateCurrentKeys(stale);
        if(panel.approvedIntent()||approve->isEnabled()||undo->isEnabled()||side->isEnabled()||
           !details->getText().contains("Stale analysis"))return fail("mix advisor stale UI");
        panel.updateCurrentKeys(key);
        if(approve->isEnabled()||panel.approvedIntent())return fail("mix advisor stale reactivation");
        std::printf("MUSES MIX ADVISOR PANEL: FR/EN, native snapshots, geometry, A/B selection, approval, undo and stale rejection passed\n");
    }
    auto audioFixture=std::make_shared<juce::AudioBuffer<float>>(2,48000);
    for(int i=0;i<48000;++i){const float v=float(.5*std::sin(2.*awarenessPi*1000.*double(i)/48000.));audioFixture->setSample(0,i,v);audioFixture->setSample(1,i,-v);}
    const auto nativeAudio=analyzeNativeAudioSource({0,48000.,audioFixture},4096);
    if(!validAudioAwareness(nativeAudio.facts)||std::abs(nativeAudio.facts.rmsDb+9.0309)>.01||nativeAudio.facts.bands[4]<.9)return fail("native audio PCM bridge");
    std::atomic<bool> audioCancel{true};
    if(!analyzeNativeAudioSources({{0,48000.,audioFixture}},4096,audioCancel).empty())return fail("native audio cancellation");
    AudioAwarenessPanel audioPanel([audioFixture]{return AudioSources{{0,48000.,audioFixture},{1,48000.,audioFixture}};});
    for(int i=0;i<audioPanel.getNumChildComponents();++i){
        auto* child=audioPanel.getChildComponent(i);
        if(child->getBounds().isEmpty()||!audioPanel.getLocalBounds().contains(child->getBounds()))return fail("audio panel bounds");
        for(int j=i+1;j<audioPanel.getNumChildComponents();++j)if(child->getBounds().intersects(audioPanel.getChildComponent(j)->getBounds()))return fail("audio panel overlap");
    }
    juce::TextButton* analyzeButton=nullptr;
    for(int i=0;i<audioPanel.getNumChildComponents();++i)if(audioPanel.getChildComponent(i)->getComponentID()=="muses-audio-analyze")analyzeButton=dynamic_cast<juce::TextButton*>(audioPanel.getChildComponent(i));
    if(!analyzeButton||!analyzeButton->isEnabled())return fail("audio panel analyze control");
    analyzeButton->onClick();
    for(int i=0;i<500&&audioPanel.busy();++i){juce::Thread::sleep(10);audioPanel.pollAnalysis();}
    if(audioPanel.busy()||audioPanel.resultCount()!=2||!audioPanel.createComponentSnapshot(audioPanel.getLocalBounds(),true,1.f).isValid())return fail("audio panel async result");
    if(audioFixture->getSample(0,12)!=.5f||audioFixture->getSample(1,12)!=-.5f)return fail("audio source immutability");
    std::printf("MUSES AUDIO NATIVE: immutable stereo PCM, worker, cancellation, A/B panel geometry and snapshot passed\n");
    // Real 24-bit WAV, imported by Liberty's native track loader, not a
    // mock provider. Detached engine: no hardware or hosted plugins.
    {
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Liberty-Muses-WAV-"+juce::Uuid().toString());
        struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        if(dir.createDirectory().failed())return fail("audio WAV fixture directory");
        const auto wavFile=dir.getChildFile("reference.wav");
        {
            auto stream=wavFile.createOutputStream();if(!stream)return fail("audio WAV stream");
            juce::WavAudioFormat format;
            std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(stream.get(),48000.,2,24,{},0));
            if(!writer)return fail("audio WAV writer");stream.release();
            if(!writer->writeFromAudioSampleBuffer(*audioFixture,0,48000))return fail("audio WAV write");
        }
        AudioEngine engine;juce::String error;
        if(!engine.loadAudioFileIntoTrack(0,wavFile,error))return fail("audio WAV load");
        const auto snapshot=engine.getAudioTrackSnapshot(0);
        if(!snapshot.loaded||!snapshot.valid||snapshot.sampleRate!=48000.||snapshot.numSamples!=48000)return fail("audio WAV snapshot");
        const auto sourceFacts=analyzeNativeAudioSource({0,snapshot.sampleRate,snapshot.buffer},4096);
        if(!validAudioAwareness(sourceFacts.facts)||std::abs(sourceFacts.facts.rmsDb+9.0309)>.01)return fail("audio WAV RMS");
        auto clips=engine.getArrangementAudioClips(0);
        if(clips.size()!=1)return fail("audio WAV native clip");
        auto clip=clips.front();clip.id="muses-wav-clip";clip.startSeconds=1.;clip.lengthSeconds=1.;clip.clipGain=.5f;
        std::atomic<bool> notCancelled{false};
        const auto rendered=engine.renderMusesTimelineWindow({clip},0.,2.,48000.,notCancelled);
        if(!rendered||rendered->getNumSamples()!=96000||rendered->getMagnitude(0,48000)>.00001f||
           std::abs(rendered->getMagnitude(48000,48000)-.25f)>.001f)return fail("audio timeline placement/gain");
        clip.fadeInSeconds=.25;clip.fadeOutSeconds=.25;
        const auto faded=engine.renderMusesTimelineWindow({clip},1.,1.,48000.,notCancelled);
        if(!faded||faded->getMagnitude(0,1200)>.03f||faded->getMagnitude(18000,12000)<.24f||faded->getMagnitude(46800,1200)>.03f)return fail("audio timeline fades");
        clip.fadeInSeconds=clip.fadeOutSeconds=0.;clip.clipGain=1.f;clip.warp.enabled=true;clip.warp.mode=6;clip.warp.count=2;
        clip.warp.source[0]=clip.warp.target[0]=0.;clip.warp.source[1]=1.;clip.warp.target[1]=.5;clip.lengthSeconds=.5;
        const auto warped=engine.renderMusesTimelineWindow({clip},1.,.5,48000.,notCancelled);
        if(!warped||warped->getNumSamples()!=24000||warped->getMagnitude(0,24000)<.1f)return fail("audio timeline repitch");
        int crossings=0;for(int i=1;i<24000;++i)if(warped->getSample(0,i-1)<=0&&warped->getSample(0,i)>0)++crossings;
        if(crossings<990||crossings>1010)return fail("audio timeline repitch frequency");
        auto muted=clip;muted.muted=true;
        if(engine.renderMusesTimelineWindow({muted},1.,.5,48000.,notCancelled))return fail("audio timeline mute");
        notCancelled.store(true);if(engine.renderMusesTimelineWindow({clip},1.,.5,48000.,notCancelled))return fail("audio timeline cancel");
        notCancelled.store(false);
        const auto timed=analyzeNativeAudioSources({{0,48000.,snapshot.buffer,{clip},1.,false}},4096,notCancelled,true);
        if(timed.size()!=1||!validAudioAwareness(timed[0].facts)||timed[0].renderBytes!=3840000u||timed[0].elapsedMs<0.)return fail("audio timeline analysis budget");
        if(engine.getAudioTrackSnapshot(0).buffer!=snapshot.buffer||engine.getArrangementAudioClips(0).front().clipGain!=clips.front().clipGain)return fail("audio timeline source unchanged");
        std::printf("MUSES AUDIO WAV: real 24-bit WAV, native load, timeline placement, gain, fades, REPITCH, mute and cancellation passed; elapsed_ms=%.3f render_bytes=%zu\n",timed[0].elapsedMs,timed[0].renderBytes);
        // Headless driver calls the real callback and channel strip.
        // No third-party effects or hardware device needed for this fixture.
        engine.setTrackGain(0,1.f);engine.setTrackPan(0,0.f);
        engine.setChannelInputGainDb(0,0.f);engine.setChannelEq(0,false,0.f,0.f,0.f);
        engine.setChannelCompressor(0,false,-18.f,4.f);
        juce::AudioBuffer<float> baseline(2,48000),captured(2,48000);
        const auto startDisabled=std::chrono::steady_clock::now();
        if(!engine.renderOfflineForTesting(baseline,48000.,128,false))return fail("pre/post baseline callback");
        const auto disabledMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-startDisabled).count();
        // The imported 1 kHz stereo sine has opposite polarity, peak 0.5
        // and RMS 0.5/sqrt(2) on both sides. Check the actual post-FX meters.
        const auto lanePeaks=engine.consumeTrackStereoMeterPeaks(0);
        const auto laneRms=engine.consumeTrackStereoMeterRms(0);
        const auto lanePhase=engine.consumeTrackStereoCorrelation(0);
        for(int ch=0;ch<2;++ch)
            if(!(std::abs(lanePeaks[ch]-.5f)<1.e-5f && std::abs(laneRms[ch]-.35355339f)<1.e-5f))
                return fail("post-FX stereo peak or RMS");
        if(!lanePhase.valid||!(lanePhase.value<-.99999f))return fail("post-FX stereo correlation");
        std::printf("MUSES STEREO METER: peak=%.6f rms=%.6f correlation=%.6f\n",
                    lanePeaks[0],laneRms[0],lanePhase.value);
        auto& tap=engine.musesPrePostTap();
        auto pair=std::make_unique<PrePostSnapshot>();
        if(!tap.arm(0))return fail("pre/post arm");
        const auto startEnabled=std::chrono::steady_clock::now();
        if(!engine.renderOfflineForTesting(captured,48000.,128,false)||!tap.take(*pair))return fail("pre/post capture callback");
        const auto enabledMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-startEnabled).count();
        for(int ch=0;ch<2;++ch)for(int i=0;i<48000;++i)
            if(std::abs(baseline.getSample(ch,i)-captured.getSample(ch,i))>1.e-6f)return fail("pre/post non-destructive output");
        const auto neutral=analyzePrePostSnapshot(*pair);
        if(!neutral.available||!neutral.levelComparable||std::abs(neutral.rmsDeltaDb)>.01)return fail("pre/post neutral chain");
        engine.setChannelEq(0,true,-9.f,-9.f,-9.f);
        if(!tap.arm(0)||!engine.renderOfflineForTesting(captured,48000.,128,false)||!tap.take(*pair))return fail("pre/post EQ capture");
        const auto eq=analyzePrePostSnapshot(*pair);
        if(!eq.available||!eq.levelComparable||std::abs(eq.rmsDeltaDb+9.)>.1||!suggestPrePostReview(eq).checkLevel)return fail("pre/post EQ level");
        engine.setChannelEq(0,false,0.f,0.f,0.f);
        engine.setChannelCompressor(0,true,-24.f,4.f);
        if(!tap.arm(0)||!engine.renderOfflineForTesting(captured,48000.,128,false)||!tap.take(*pair))return fail("pre/post compressor capture");
        const auto comp=analyzePrePostSnapshot(*pair);
        if(!comp.available||!comp.levelComparable||comp.rmsDeltaDb>-3.||!suggestPrePostReview(comp).checkLevel)return fail("pre/post compressor level");
        std::printf("MUSES PRE/POST FX: real callback, neutral parity, EQ delta=%.3f dB, compressor delta=%.3f dB, disabled_render_ms=%.3f enabled_render_ms=%.3f tap_bytes=%zu\n",eq.rmsDeltaDb,comp.rmsDeltaDb,disabledMs,enabledMs,sizeof(PrePostTap));
        if(std::abs(eq.rmsMatchGainDb-9.)>.1||std::abs(eq.matchedPeakDeltaDb)>.1||!eq.matchedBandAvailable[4]||std::abs(eq.matchedBandDeltaDb[4])>.1)return fail("pre/post RMS match");
        auto preview=std::make_unique<CaptureMonitor>();
        float leftPreview[512]{},rightPreview[512]{};
        float* outputsPreview[]{leftPreview,rightPreview};
        bool panelArmed=false,panelDelivered=false,panelAllowArm=true;
        std::optional<std::uint64_t> topology=0;
        int trackCount=2;
        PrePostPanel livePanel({[&]{return trackCount;},[&](int lane){panelArmed=panelAllowArm&&lane==0;panelDelivered=false;return panelArmed;},
            [&](PrePostSnapshot& out){
                if(!panelArmed||panelDelivered)return false;
                out=*pair;
                out.insertRevision=LibertyAudioInsertRevision::read(out.lane);
                panelDelivered=true;return true;
            },[&]{panelArmed=false;},[&]{return topology;},
            [&](const PrePostSnapshot* pcm,size_t delay,bool match,bool post){
                if(!pcm){preview->stop(1);return true;}
                return preview->listen(1,*pcm,delay,match,post,48000.);
            }});
        juce::TextButton* liveCapture=nullptr;juce::TextButton* liveAdvisor=nullptr;
        juce::ComboBox* liveLane=nullptr;juce::Slider* liveDelay=nullptr;
        for(int i=0;i<livePanel.getNumChildComponents();++i){
            auto* a=livePanel.getChildComponent(i);
            if(a->getComponentID()=="muses-prepost-capture")liveCapture=dynamic_cast<juce::TextButton*>(a);
            if(a->getComponentID()=="muses-prepost-mix-advisor")liveAdvisor=dynamic_cast<juce::TextButton*>(a);
            if(a->getComponentID()=="muses-prepost-lane")liveLane=dynamic_cast<juce::ComboBox*>(a);
            if(a->getComponentID()=="muses-prepost-delay")liveDelay=dynamic_cast<juce::Slider*>(a);
            if(a->getBounds().isEmpty()||!livePanel.getLocalBounds().contains(a->getBounds()))return fail("pre/post UI bounds");
            for(int j=i+1;j<livePanel.getNumChildComponents();++j)if(a->getBounds().intersects(livePanel.getChildComponent(j)->getBounds()))return fail("pre/post UI overlap");
        }
        if(!liveCapture||!liveCapture->isEnabled()||!liveAdvisor||liveAdvisor->isEnabled())return fail("pre/post UI capture");
        liveCapture->onClick();
        for(int i=0;i<500&&livePanel.busy();++i){livePanel.pollCapture();juce::Thread::sleep(10);}
        if(livePanel.busy()||!livePanel.hasResult()||!livePanel.createComponentSnapshot(livePanel.getLocalBounds(),true,1.f).isValid())return fail("pre/post UI result");
        if(!liveAdvisor->isEnabled()||!livePanel.historicalAdvice().report.available||
           livePanel.historicalAdvice().lane!=pair->lane)return fail("captured mix advisor availability");
        {
            MixAdvisorPanel historical(livePanel.historicalAdvice());
            juce::TextEditor* historicalText=nullptr;juce::ComboBox* lang=nullptr;
            for(int i=0;i<historical.getNumChildComponents();++i){
                auto* c=historical.getChildComponent(i);const auto id=c->getComponentID();
                if(id=="muses-mix-details")historicalText=dynamic_cast<juce::TextEditor*>(c);
                if(id=="muses-mix-language")lang=dynamic_cast<juce::ComboBox*>(c);
                if((id=="muses-mix-approve"||id=="muses-mix-undo"||id=="muses-mix-side")&&c->isEnabled())
                    return fail("historical mix advisor write control");
            }
            if(!historicalText||!lang||historical.approvedIntent()||
               !historicalText->getText().contains("Capture historique")||
               !historical.createComponentSnapshot(historical.getLocalBounds(),true,1.f).isValid())
                return fail("historical mix advisor French");
            lang->setSelectedId(2,juce::dontSendNotification);lang->onChange();
            if(!historicalText->getText().contains("Historical read-only capture")||
               historical.approvedIntent())return fail("historical mix advisor English");
        }
        auto* buttonA=dynamic_cast<juce::TextButton*>(livePanel.findChildWithID("muses-preview-a"));
        auto* buttonB=dynamic_cast<juce::TextButton*>(livePanel.findChildWithID("muses-preview-b"));
        auto* buttonStop=dynamic_cast<juce::TextButton*>(livePanel.findChildWithID("muses-preview-stop"));
        if(!buttonA||!buttonB||!buttonStop||!buttonA->isEnabled()||!buttonB->isEnabled())return fail("preview controls");
        buttonA->onClick();
        if(!preview->active())return fail("preview A");
        preview->render(outputsPreview,2,512,48000.,.5f);
        bool heard=false;
        for(int i=128;i<512;++i)heard|=std::abs(leftPreview[i])>1.e-6f||std::abs(rightPreview[i])>1.e-6f;
        if(!heard)return fail("preview A output");
        buttonB->onClick();
        preview->render(outputsPreview,2,512,48000.,.5f);
        if(!preview->active())return fail("preview B");
        buttonStop->onClick();
        if(preview->active())return fail("preview stop");
        if(!liveLane||!liveDelay)return fail("pre/post selection controls");
        liveAdvisor->onClick();liveAdvisor->onClick();
        if(!livePanel.hasAdvisorWindow())return fail("pre/post owned advisor window");
        panelAllowArm=false;liveCapture->onClick();
        if(livePanel.busy()||livePanel.hasResult()||liveAdvisor->isEnabled()||livePanel.hasAdvisorWindow()||
           livePanel.historicalAdvice().report.available)return fail("pre/post failed rearm stale result");
        panelAllowArm=true;
        const auto recapture=[&]{
            liveCapture->onClick();
            for(int i=0;i<500&&livePanel.busy();++i){livePanel.pollCapture();juce::Thread::sleep(10);}
            return !livePanel.busy()&&livePanel.hasResult()&&liveAdvisor->isEnabled();
        };
        if(!recapture())return fail("pre/post recapture");
        liveAdvisor->onClick();
        if(!livePanel.hasAdvisorWindow())return fail("pre/post recaptured advisor window");
        if(!livePanel.selectLane(1)||liveLane->getSelectedId()!=2||livePanel.hasResult()||liveAdvisor->isEnabled()||livePanel.hasAdvisorWindow())return fail("pre/post lane selection stale result");
        if(livePanel.selectLane(-1)||livePanel.selectLane(2)||!livePanel.selectLane(0)||liveLane->getSelectedId()!=1)return fail("pre/post mixer lane selection bounds");
        if(!recapture())return fail("pre/post recapture after lane");
        liveAdvisor->onClick();
        liveDelay->setValue(256,juce::dontSendNotification);liveDelay->onValueChange();
        if(livePanel.hasResult()||liveAdvisor->isEnabled()||livePanel.hasAdvisorWindow())return fail("pre/post delay selection stale result");
        liveDelay->setValue(0,juce::dontSendNotification);liveDelay->onValueChange();
        if(!recapture())return fail("pre/post recapture before cancel");
        liveAdvisor->onClick();livePanel.cancelCapture();
        if(livePanel.hasAdvisorWindow()||livePanel.hasResult())return fail("pre/post advisor cancellation");
        liveCapture->onClick();
        if(!livePanel.busy()||livePanel.selectLane(1)||liveLane->getSelectedId()!=1)return fail("pre/post active capture retarget");
        livePanel.pollCapture();livePanel.cancelCapture();
        for(int i=0;i<500&&livePanel.busy();++i){livePanel.pollCapture();juce::Thread::sleep(10);}
        if(livePanel.busy()||livePanel.hasResult()||liveAdvisor->isEnabled()||
           livePanel.historicalAdvice().report.available)return fail("historical mix advisor cancellation");
        // A change on an unrelated lane must leave the capture available.
        // Parameter notifications invalidate evidence even if the value
        // changes back before the next panel refresh.
        {
            auto& host=LibertyPluginHost::instance();
            auto& knob=LibertyOneKnobManager::instance();
            auto processor=std::make_unique<juce::AudioProcessorGraph>();
            auto* control=new juce::AudioParameterFloat(juce::ParameterID{"testLevel",1},
                                                        "Test level",0.f,1.f,.5f);
            processor->addParameter(control);
            if(!host.installAudioEffectForTesting(0,6,std::move(processor),48000.,128))
                return fail("hosted notification fixture");
            if(!recapture())return fail("hosted parameter capture");
            liveAdvisor->onClick();buttonB->onClick();
            knob.setEffect(8,LibertyOneKnobRack::Type::drive);
            knob.setAmount(8,.72f);knob.clearEffect(8);livePanel.pollCapture();
            if(!livePanel.hasResult()||!livePanel.hasAdvisorWindow()||!preview->active())
                return fail("other lane invalidated capture");
            const auto priorFrames=preview->renderedFrames(true);
            control->setValueNotifyingHost(.25f);control->setValueNotifyingHost(.5f);
            // The UI has not polled yet. Never overwrite the regular idle output.
            std::fill_n(leftPreview,512,.25f);std::fill_n(rightPreview,512,-.25f);
            if(preview->render(outputsPreview,2,512,48000.,.5f)||preview->active()||
               preview->renderedFrames(true)!=priorFrames)return fail("stale render before UI poll");
            for(int i=0;i<512;++i)
                if(leftPreview[i]!=.25f||rightPreview[i]!=-.25f)return fail("stale preview overwrote idle output");
            livePanel.pollCapture();
            if(livePanel.hasResult()||livePanel.hasAdvisorWindow()||preview->active())
                return fail("stale hosted parameter evidence");
            if(!recapture())return fail("gesture capture");
            liveAdvisor->onClick();buttonA->onClick();
            if(!preview->active())return fail("gesture preview start");
            // A gesture can wrap silent writes that never call setValueNotifyingHost.
            juce::AudioProcessorParameter* param=control;
            const auto other=LibertyAudioInsertRevision::read(1);
            param->beginChangeGesture();
            param->setValue(.75f);
            const auto during=LibertyAudioInsertRevision::read(0);
            const bool busyEdit=LibertyAudioInsertRevision::editing(0);
            livePanel.pollCapture();
            const bool cleared=!livePanel.hasResult()&&!livePanel.hasAdvisorWindow()&&!preview->active();
            liveCapture->onClick();
            const bool blocked=!livePanel.busy()&&!tap.arm(0);
            const bool unaffected=tap.arm(1);
            tap.cancel();
            param->endChangeGesture();
            if(!busyEdit||!cleared||!blocked||!unaffected||LibertyAudioInsertRevision::editing(0)||
               LibertyAudioInsertRevision::read(0)==during||LibertyAudioInsertRevision::read(1)!=other||
               !recapture())return fail("gesture boundaries, lane isolation or rearm");
            host.unloadEffectForTrackSlot(0,6);
            livePanel.pollCapture();
            if(livePanel.hasResult())return fail("gesture capture survived removal");
            std::printf("MUSES INSERT GESTURES: silent write, capture exclusion, lane isolation and pre-poll stop passed\n");
            knob.setEffect(2,LibertyOneKnobRack::Type::drive);
            liveCapture->onClick();
            if(!livePanel.busy())return fail("pending knob capture");
            knob.setAmount(2,.31f);livePanel.pollCapture();
            if(livePanel.busy()||panelArmed||livePanel.hasResult())return fail("pending knob edit");
            if(!recapture())return fail("knob replacement capture");
            knob.setEffect(2,LibertyOneKnobRack::Type::punch);
            livePanel.pollCapture();
            if(livePanel.hasResult())return fail("same-slot replacement");
            knob.clearEffect(2);
            if(host.processAudioEffectSlot(0,6,baseline)||knob.processInsertSlot(0,2,baseline))
                return fail("absent insert reported processing");
            std::printf("MUSES INSERT GUARD: notified parameter return, preview stop, lane isolation, knob edit and replacement passed\n");
        }
        // A new project can have exactly the same track count and lane indices.
        if(!recapture())return fail("topology initial capture");
        liveAdvisor->onClick();
        topology=1;livePanel.pollCapture();
        if(livePanel.hasResult()||livePanel.hasAdvisorWindow()||liveAdvisor->isEnabled())
            return fail("same-count project revision invalidation");
        liveCapture->onClick();
        if(!livePanel.busy())return fail("topology pending capture");
        topology=2;livePanel.pollCapture();
        if(livePanel.busy()||panelArmed||livePanel.hasResult())return fail("topology pending invalidation");
        liveCapture->onClick();livePanel.pollCapture();
        topology=3;livePanel.pollCapture();
        for(int i=0;i<500&&livePanel.busy();++i){livePanel.pollCapture();juce::Thread::sleep(10);}
        if(livePanel.busy()||livePanel.hasResult())return fail("topology worker invalidation");
        if(!recapture())return fail("topology valid recapture");
        ++trackCount;livePanel.pollCapture();
        if(livePanel.hasResult())return fail("track count invalidation");
        topology.reset();liveCapture->onClick();
        if(livePanel.busy()||livePanel.hasResult())return fail("missing host topology rejected");
        std::printf("MUSES MIX ADVISOR CAPTURE: asynchronous PRE/POST evidence, read-only FR/EN, owned window, topology and cancellation passed\n");
        if(FaderCapture::read(engine,0,7))return fail("nonlinear strip must remain read-only");
        engine.setChannelCompressor(0,false,-18.f,4.f);
        {
            const auto bound=FaderCapture::read(engine,0,7);
            if(!bound||bound->commit(engine,8,-2.)||bound->commit(engine,7,1.)||
               bound->commit(engine,7,-25.))return fail("guarded fader binding");
            engine.setTrackGain(0,.8f);
            if(bound->commit(engine,7,-2.)||engine.getTrackGain(0)!=.8f)return fail("stale fader");
            engine.setTrackGain(0,1.f);
            engine.setChannelInputGainDb(0,2.f);
            if(bound->commit(engine,7,-2.))return fail("stale channel");
            engine.setChannelInputGainDb(0,0.f);
            auto evidence=analyzeCapturedMixAdvice(*pair);
            evidence.findings.clear();
            MixAdviceFinding item;
            item.kind=MixAdviceKind::headroom;item.evidence=MixAdviceEvidence::measured;
            item.observed=-.1;item.gainRangeAvailable=true;item.gainMinDb=-4.;item.gainMaxDb=-1.;
            evidence.findings.push_back(item);
            int writes=0;
            FaderHistory history;
            MixAdvisorPanel guarded(evidence,[&](double db){++writes;return history.apply(engine,7,*bound,db);});
            auto* reviewButton=dynamic_cast<juce::TextButton*>(guarded.findChildWithID("muses-mix-approve"));
            auto* confirmButton=dynamic_cast<juce::TextButton*>(guarded.findChildWithID("muses-mix-undo"));
            if(!reviewButton||!confirmButton||!reviewButton->isEnabled()||confirmButton->isEnabled())return fail("fader controls");
            confirmButton->onClick();reviewButton->onClick();guarded.cancelReview();
            if(writes||confirmButton->isEnabled()||engine.getTrackGain(0)!=1.f)return fail("cancel fader review");
            reviewButton->onClick();confirmButton->onClick();confirmButton->onClick();
            if(writes!=1||std::abs(engine.getTrackGain(0)-std::pow(10.,-.05))>1.e-6||
               confirmButton->isEnabled()||bound->commit(engine,7,-1.))return fail("single fader commit");
            const float lowered=engine.getTrackGain(0);
            if(history.lane(false,7)!=0||history.lane(true,7)!=-1||history.restore(engine,8,false,0)||
               history.restore(engine,7,false,1)||history.generation()!=1)return fail("history lane and revision");
            engine.setTrackGain(0,.61f);
            if(history.restore(engine,7,false,0)||engine.getTrackGain(0)!=.61f)return fail("history stale gain");
            engine.setTrackGain(0,lowered);
            engine.setChannelInputGainDb(0,1.f);
            if(history.restore(engine,7,false,0))return fail("history stale strip");
            engine.setChannelInputGainDb(0,0.f);
            PrePostControls historyControls;
            historyControls.historyLane=[&](bool redo){return history.lane(redo,7);};
            historyControls.restoreFader=[&](bool redo,int lane){return history.restore(engine,7,redo,lane);};
            PrePostPanel historyPanel(std::move(historyControls));
            auto* undoGain=dynamic_cast<juce::TextButton*>(historyPanel.findChildWithID("muses-fader-undo"));
            auto* redoGain=dynamic_cast<juce::TextButton*>(historyPanel.findChildWithID("muses-fader-redo"));
            if(!undoGain||!redoGain||!undoGain->isEnabled()||redoGain->isEnabled())return fail("history UI");
            undoGain->onClick();
            if(engine.getTrackGain(0)!=1.f||undoGain->isEnabled()||!redoGain->isEnabled())return fail("history exact undo");
            redoGain->onClick();
            if(engine.getTrackGain(0)!=lowered||redoGain->isEnabled())return fail("history exact redo");
            auto second=FaderCapture::read(engine,0,7);
            if(!second||!history.apply(engine,7,*second,-2.)||!history.restore(engine,7,false,0)||
               engine.getTrackGain(0)!=lowered||history.apply(engine,7,*second,1.)||history.lane(true,7)!=0||
               !history.apply(engine,7,*second,-3.)||history.lane(true,7)!=-1||
               !history.restore(engine,7,false,0)||!history.restore(engine,7,false,0)||
               engine.getTrackGain(0)!=1.f)return fail("history chain and redo invalidation");
            std::printf("MUSES fader history: exact undo/redo, stale state, UI buttons and branching passed\n");
            std::printf("MUSES guarded fader: revision, stale input, cancel, confirmation and replay passed\n");
        }
        {
            auto stale=FaderCapture::read(engine,0,7);
            auto& knob=LibertyOneKnobManager::instance();
            knob.setEffect(1,LibertyOneKnobRack::Type::drive);knob.clearEffect(1);
            if(!stale||stale->commit(engine,7,-2.)||engine.getTrackGain(0)!=1.f)
                return fail("temporary insert revived stale fader");
            const auto* inputs=baseline.getArrayOfReadPointers();
            if(!tap.arm(0))return fail("partial insert capture");
            const auto start=tap.begin(0,48000.,0,inputs,2,128);
            tap.end(start,inputs,2,128);
            const auto missed=tap.begin(0,48000.,128,inputs,2,128);
            if(!start||!missed)return fail("no partial insert block");
            tap.discardBlock(missed);
            const auto retry=tap.begin(0,48000.,256,inputs,2,int(prePostFrames));
            tap.end(retry,inputs,2,int(prePostFrames));
            if(!tap.take(*pair)||pair->firstFrame!=256||pair->frames!=prePostFrames)
                return fail("missed insert joined partial capture");
            if(!tap.arm(0))return fail("insert rearm");
            const auto ready=tap.begin(0,48000.,0,inputs,2,int(prePostFrames));
            tap.end(ready,inputs,2,int(prePostFrames));
            knob.setEffect(1,LibertyOneKnobRack::Type::drive);knob.clearEffect(1);
            if(tap.take(*pair)||tap.isBusy()||tap.isReady())return fail("stale ready insert capture");
            std::printf("MUSES INSERT CAPTURE: restart, ready discard and transient fader invalidation passed\n");
        }
        // Use the real strip on just the middle part of one capture.
        // The neutral prefix and tail must be identical to the dry render.
        if(!engine.renderOfflineForTesting(baseline,48000.,32,false)||
           !tap.arm(0)||!engine.renderOfflineForTesting(captured,48000.,32,false,
               [](AudioEngine& e,int offset,void*){
                   if(offset==1024)e.setChannelInputGainDb(0,-6.f);
                   if(offset==4096)e.setChannelInputGainDb(0,0.f);
               },nullptr)||!tap.take(*pair)||pair->firstFrame!=0||pair->frames!=prePostFrames)
            return fail("mid-capture strip transition");
        const auto attenuation=juce::Decibels::decibelsToGain(-6.f);
        if(baseline.getMagnitude(0,1024,3072)<.1f)return fail("silent strip reference");
        for(int ch=0;ch<2;++ch)for(int i=0;i<int(prePostFrames);++i){
            const auto dry=baseline.getSample(ch,i),wet=captured.getSample(ch,i);
            const auto expected=dry*((i>=1024&&i<4096)?attenuation:1.f);
            if(!std::isfinite(dry)||!std::isfinite(wet)||std::abs(wet-expected)>1.e-6f||
               pair->pre[size_t(ch)][size_t(i)]!=dry||pair->post[size_t(ch)][size_t(i)]!=wet)
                return fail("mid-capture PRE/POST PCM");
        }
        std::printf("MUSES CAPTURE: neutral, -6 dB, neutral verified against stereo render across 8192 frames\n");
        engine.setCpuProfiling(true,false);
        std::uint64_t playbackMiss=0,captureMiss=0,idleMiss=0,previewMiss=0;
        for(int rate:{48000,44100,96000,192000})for(int block:{32,64,128,256,512}){
            // The one-second WAV ends at frame 44100 at the lowest rate.
            const int renderFrames=rate==44100?43008:48000;
            baseline.setSize(2,renderFrames);captured.setSize(2,renderFrames);
            engine.resetCpuPerformanceWhileStopped();
            LibertyCpu::DeadlineBreakdown timing[4]{};
            if(!engine.renderOfflineForTesting(baseline,rate,block,false,nullptr,nullptr,0,&timing[0]))return fail("pre/post perf baseline");
            const auto off=engine.getCpuPerformance();
            if(engine.captureActivity().blocks||engine.previewActivity().blocks)return fail("playback counted as analysis");
            struct Repeated{
                PrePostSnapshot* pair;
                const juce::AudioBuffer<float>* reference;
                int count=0;bool valid=true;
            } repeated{pair.get(),&baseline};
            engine.resetCpuPerformanceWhileStopped();
            const auto deliveredBefore=tap.deliveredCount();
            if(!tap.arm(0)||!engine.renderOfflineForTesting(captured,rate,block,false,
                [](AudioEngine& e,int offset,void* context){
                    auto& r=*static_cast<Repeated*>(context);auto& t=e.musesPrePostTap();
                    if(t.take(*r.pair)){
                        ++r.count;
                        if(r.pair->frames!=prePostFrames||r.pair->lane!=0||
                           r.pair->firstFrame+int64_t(prePostFrames)!=offset||r.pair->rate!=e.getSampleRate())r.valid=false;
                        if(offset<int(prePostFrames)||offset>r.reference->getNumSamples()){r.valid=false;return;}
                        for(size_t ch=0;ch<2;++ch)for(size_t i=0;i<prePostFrames;++i){
                            const float ref=r.reference->getSample(int(ch),offset-int(prePostFrames)+int(i));
                            if(!std::isfinite(ref)||ref!=r.pair->pre[ch][i]||ref!=r.pair->post[ch][i])r.valid=false;
                        }
                        if(!t.arm(0))r.valid=false;
                    }
                },&repeated,0,&timing[1]))return fail("pre/post perf repeated capture");
            const auto on=engine.getCpuPerformance();tap.cancel();
            const auto marked=engine.captureActivity();
            if(marked.blocks!=on.blocks||marked.overruns!=on.overruns||engine.previewActivity().blocks)
                return fail("capture callback accounting");
            if(tap.deliveredCount()-deliveredBefore!=std::uint64_t(repeated.count))return fail("delivered capture accounting");
            if(!repeated.valid||repeated.count<5||off.blocks==0||off.blocks!=on.blocks)return fail("pre/post repeated count");
            // With a neutral strip, every captured PCM sample must remain unchanged.
            if(pair->frames!=prePostFrames)return fail("pre/post neutral capture length");
            for(size_t ch=0;ch<2;++ch)for(size_t i=0;i<pair->frames;++i)
                if(!std::isfinite(pair->pre[ch][i])||pair->pre[ch][i]!=pair->post[ch][i])
                    return fail("pre/post neutral exact PCM parity");
            for(int ch=0;ch<2;++ch)for(int i=0;i<renderFrames;++i)if(std::abs(baseline.getSample(ch,i)-captured.getSample(ch,i))>1.e-6f)return fail("pre/post repeated parity");
            LibertyCpu::Snapshot idle,previewStats;
            if(!MonitorCallbackProbe::run(engine,*pair,rate,block,idle,previewStats,timing[2],timing[3]))
                return fail("idle A/B callback, switch ramp, stop, RMS or transport");
            const char* modes[]={"playback","capture","idle","preview"};
            const std::uint64_t misses[]={off.overruns,on.overruns,idle.overruns,previewStats.overruns};
            for(int mode=0;mode<4;++mode){
                const auto& d=timing[mode];
                if(d.total()!=misses[mode])return fail("incomplete deadline accounting");
                for(size_t i=0;i<d.first.size()&&i<d.total();++i){
                    const auto& miss=d.first[i];
                    if(miss.wallNs<=miss.limitNs||miss.frame<0||miss.frame%block)return fail("invalid deadline trace");
                    std::printf("MUSES RT MISS: rate=%d block=%d mode=%s frame=%d elapsed_us=%.3f limit_us=%.3f thread_us=%.3f\n",
                        rate,block,modes[mode],miss.frame,miss.wallNs*.001,miss.limitNs*.001,
                        miss.cpuNs<0?-1.:miss.cpuNs*.001);
                }
                if(d.total())std::printf("MUSES RT CPU: rate=%d block=%d mode=%s cpu_over=%llu cpu_within=%llu cpu_unknown=%llu\n",
                    rate,block,modes[mode],(unsigned long long)d.over,(unsigned long long)d.within,(unsigned long long)d.unknown);
            }
            playbackMiss+=off.overruns;captureMiss+=on.overruns;
            idleMiss+=idle.overruns;previewMiss+=previewStats.overruns;
            std::printf("MUSES RT AB: rate=%d block=%d budget_us=%.3f switches=63 idle_avg=%.4f preview_avg=%.4f idle_peak=%.4f preview_peak=%.4f idle_deadline=%llu preview_deadline=%llu\n",
                rate,block,1.e6*block/rate,idle.averagePercent(),previewStats.averagePercent(),idle.peakPercent(),previewStats.peakPercent(),
                (unsigned long long)idle.overruns,(unsigned long long)previewStats.overruns);
            std::printf("MUSES PRE/POST PERF: block=%d captures=%d off_avg=%.4f on_avg=%.4f off_peak=%.4f on_peak=%.4f off_deadline=%llu on_deadline=%llu rate=%d\n",block,repeated.count,off.averagePercent(),on.averagePercent(),off.peakPercent(),on.peakPercent(),(unsigned long long)off.overruns,(unsigned long long)on.overruns,rate);
        }
        std::printf("MUSES RT SUMMARY: headless=1 cases=20 captures=100 switches=1260 playback_misses=%llu capture_misses=%llu idle_misses=%llu preview_misses=%llu timing=%s hardware=UNTESTED\n",
            (unsigned long long)playbackMiss,(unsigned long long)captureMiss,(unsigned long long)idleMiss,(unsigned long long)previewMiss,
            (playbackMiss||captureMiss||idleMiss||previewMiss)?"OPEN":"NO_MISSES_OBSERVED");
        // A quiet lane must reach PRE and POST unchanged by preceding tracks.
        // Compare both taps and the actual stereo sum at small device blocks.
        engine.setCpuProfiling(false,false);
        if(!engine.loadAudioFileIntoTrack(1,wavFile,error))return fail("quiet lane WAV");
        engine.setTrackGain(1,1.e-4f);engine.setTrackPan(1,0.f);
        engine.setChannelInputGainDb(1,6.f);
        auto isolated=std::make_unique<PrePostSnapshot>();
        juce::AudioBuffer<float> quiet(2,int(prePostFrames));
        baseline.setSize(2,int(prePostFrames));captured.setSize(2,int(prePostFrames));
        for(int hz:{44100,48000,96000,192000}){
            engine.setTrackMuted(0,false);engine.setTrackMuted(1,true);
            if(!engine.renderOfflineForTesting(baseline,hz,32,false))return fail("foreground render");
            engine.setTrackMuted(0,true);engine.setTrackMuted(1,false);
            if(!tap.arm(1)||!engine.renderOfflineForTesting(quiet,hz,32,false)||!tap.take(*isolated))
                return fail("isolated quiet capture");
            engine.setTrackMuted(0,false);
            if(!tap.arm(1)||!engine.renderOfflineForTesting(captured,hz,32,false)||!tap.take(*pair))
                return fail("mixed quiet capture");
            if(pair->lane!=1||isolated->lane!=1||pair->frames!=prePostFrames||isolated->frames!=prePostFrames||
               pair->rate!=hz||isolated->rate!=hz||pair->firstFrame!=0||isolated->firstFrame!=0||
               pair->pre!=isolated->pre||pair->post!=isolated->post||pair->pre==pair->post)
                return fail("quiet lane PRE/POST isolation");
            for(int ch=0;ch<2;++ch){
                if(baseline.getMagnitude(ch,0,int(prePostFrames))<.2f||
                   quiet.getMagnitude(ch,0,int(prePostFrames))<1.e-5f)return fail("quiet lane fixture");
                for(int i=0;i<int(prePostFrames);++i){
                    const float sum=baseline.getSample(ch,i)+quiet.getSample(ch,i);
                    if(!std::isfinite(sum)||captured.getSample(ch,i)!=sum)return fail("independent stereo sum");
                }
            }
            std::printf("MUSES LANE ISOLATION: rate=%d block=32 gain_db=-80 pre=exact post=exact sum=exact\n",hz);
        }
        // Force the general renderer with a unity curve, then verify the
        // curve is actually consumed by changing it to half gain.
        engine.setTrackMuted(1,true);
        auto fixedClip=clips.front();
        fixedClip.id="muses-fixed-level";
        fixedClip.clipGain=.625f;fixedClip.clipPan=-.25f;
        fixedClip.startSeconds=.00025;fixedClip.lengthSeconds=.03;
        fixedClip.offsetSeconds=.003;fixedClip.pitchSemitones=3.;
        for(int hz:{44100,48000,96000,192000}){
            if(!engine.replaceArrangementAudioClips(0,{fixedClip})||
               !engine.renderOfflineForTesting(baseline,hz,32,false)||
               !(baseline.getMagnitude(0,int(prePostFrames))>.01f))return fail("fixed level reference");
            for(float scale:{1.f,.5f}){
                auto automatedClip=fixedClip;
                auto curve=std::make_shared<AudioEngine::ClipAutomationCurve>();
                curve->points={{0.,scale},{1.,scale}};
                automatedClip.gainAutomation=curve;
                if(!engine.replaceArrangementAudioClips(0,{automatedClip})||
                   !engine.renderOfflineForTesting(captured,hz,32,false))return fail("level automation reference");
                for(int ch=0;ch<2;++ch)for(int i=0;i<int(prePostFrames);++i){
                    const float delta=captured.getSample(ch,i)-baseline.getSample(ch,i)*scale;
                    if(!std::isfinite(delta)||std::abs(delta)>1.e-6f)return fail("fixed level PCM parity");
                }
            }
            auto panned=fixedClip;
            auto panCurve=std::make_shared<AudioEngine::ClipAutomationCurve>();
            panCurve->relative=false;
            panCurve->points={{0.,-1.f},{1.,-1.f}};
            panned.panAutomation=panCurve;
            if(!engine.replaceArrangementAudioClips(0,{panned})||
               !engine.renderOfflineForTesting(captured,hz,32,false)||
               captured.getMagnitude(1,0,int(prePostFrames))!=0.f||
               !(captured.getMagnitude(0,0,int(prePostFrames))>.01f))
                return fail("pan-only automation after gain automation");
            if(!engine.replaceArrangementAudioClips(0,{fixedClip})||
               !engine.renderOfflineForTesting(captured,hz,32,false))
                return fail("automation removal render");
            for(int ch=0;ch<2;++ch)for(int i=0;i<int(prePostFrames);++i)
                if(captured.getSample(ch,i)!=baseline.getSample(ch,i))return fail("stale clip automation");
            std::printf("MUSES FIXED LEVEL: rate=%d block=32 unity_and_half_gain=passed\n",hz);
        }
        // Removing the extra region must not leave audible cached voices.
        engine.clearAudioTrack(1);
        auto tail=fixedClip;tail.id="muses-secondary";tail.startSeconds=.05;
        for(int hz:{48000,192000}){
            const int first=hz/20,length=hz/100;
            baseline.setSize(2,hz/10);
            if(!engine.replaceArrangementAudioClips(0,{fixedClip,tail})||
               !engine.renderOfflineForTesting(baseline,hz,32,false)||
               !(baseline.getMagnitude(first,length)>.01f))return fail("delayed secondary region");
            if(!engine.replaceArrangementAudioClips(0,{fixedClip})||
               !engine.renderOfflineForTesting(baseline,hz,32,false)||
               baseline.getMagnitude(first,length)!=0.f||!(baseline.getMagnitude(0,length)>.01f))
                return fail("secondary removal or primary truncation");
        }
        std::printf("MUSES REGIONS: primary, delayed region and removal passed at 48 and 192 kHz\n");
        // 0.05 + 0.01 is one double above 0.06, although these clips
        // meet exactly on a sample at all four supported test rates.
        for(int hz:{44100,48000,96000,192000}){
            const int length=hz/100,join=6*length;
            auto constant=std::make_shared<juce::AudioBuffer<float>>(2,length);
            for(int i=0;i<length;++i){
                constant->setSample(0,i,.125f);
                constant->setSample(1,i,-.25f);
            }
            auto a=clips.front();
            a.id="join-a";a.sourceBuffer=constant;a.sourceSampleRate=hz;
            a.startSeconds=.05;a.lengthSeconds=.01;a.clipGain=1.f;a.clipPan=0.f;
            auto b=a;b.id="join-b";b.startSeconds=.06;
            baseline.setSize(2,8*length);
            if(!engine.replaceArrangementAudioClips(0,{a,b})||
               !engine.renderOfflineForTesting(baseline,hz,32,false))return fail("adjacent clip render");
            for(int i=join-length;i<join+length;++i)
                if(baseline.getSample(0,i)!=.125f||baseline.getSample(1,i)!=-.25f)
                    return fail("dropped stereo frame at adjacent clip join");
            b.startSeconds-=1./hz;
            if(!engine.replaceArrangementAudioClips(0,{a,b}))return fail("one-sample overlap setup");
            const auto joined=engine.getArrangementAudioClips(0);
            if(joined.size()!=2||!(joined[0].autoCrossfadeOutEnd>joined[0].autoCrossfadeOutStart)||
               !(joined[1].autoCrossfadeInEnd>joined[1].autoCrossfadeInStart))
                return fail("one-sample automatic crossfade lost");
        }
        std::printf("MUSES JOINS: adjacent stereo PCM exact, real one-sample crossfades retained at four rates\n");
        // Off-block start, two layers, a partial source tail and a whole
        // block of exhausted PCM. Each sample must survive at native rate.
        for(int hz:{44100,48000,96000,192000})for(int channels:{1,2}){
            constexpr int first=17,length=1031,frames=1408;
            auto data=std::make_shared<juce::AudioBuffer<float>>(channels,length);
            for(int ch=0;ch<channels;++ch)for(int i=0;i<length;++i)
                data->setSample(ch,i,(ch?-.25f:.125f)*(i%3==0?1.e-7f:float((i%31)+1)/31.f));
            auto a=clips.front();
            a.id="native-a";a.sourceBuffer=data;a.sourceSampleRate=hz;
            a.startSeconds=double(first)/hz;a.lengthSeconds=double(frames-first)/hz;
            a.clipGain=1.f;a.clipPan=0.f;
            auto b=a;b.id="native-b";
            baseline.setSize(2,frames);
            if(!engine.replaceArrangementAudioClips(0,{a,b})||
               !engine.renderOfflineForTesting(baseline,hz,128,false))return fail("native PCM layers");
            for(int ch=0;ch<2;++ch)for(int i=0;i<frames;++i){
                const float expected=i>=first&&i<first+length?
                    2.f*data->getSample(channels==1?0:ch,i-first):0.f;
                if(baseline.getSample(ch,i)!=expected)return fail("native PCM summing or source bounds");
            }
            for(float balance:{-1.f,-.5f,.5f,1.f}){
                b.clipGain=.5f;b.clipPan=balance;
                if(!engine.replaceArrangementAudioClips(0,{a,b})||
                   !engine.renderOfflineForTesting(baseline,hz,128,false))return fail("native balance render");
                for(int ch=0;ch<2;++ch){
                    const float scale=.5f*(1.f-std::max(0.f,ch==0?balance:-balance));
                    for(int i=0;i<frames;++i){
                        const float x=i>=first&&i<first+length?
                            data->getSample(channels==1?0:ch,i-first):0.f;
                        if(baseline.getSample(ch,i)!=x+x*scale)return fail("native gain and balance");
                    }
                }
            }
        }
        std::printf("MUSES NATIVE PCM: layered mono/stereo gain and balance exact at four rates, source tails silent\n");
        // Compare indexed playback against a full scan. Swapping two
        // isolated regions disables the index without changing the mix.
        baseline.setSize(2,8192);captured.setSize(2,8192);
        for(int hz:{44100,48000,96000,192000}){
            std::vector<AudioEngine::AudioClipMetadata> regions;
            for(int i=0;i<61;++i){
                auto region=clips.front();
                region.id="region-check-"+juce::String(i);
                region.startSeconds=((i==13?12:i)*128.+.51)/hz;
                region.lengthSeconds=((i%5==1?168.:93.)+.51)/hz;
                region.clipGain=.3f+float(i%7)*.075f;
                region.clipPan=i%2?.25f:-.25f;
                regions.push_back(region);
            }
            if(!engine.replaceArrangementAudioClips(0,regions)||
               !engine.renderOfflineForTesting(baseline,hz,32,false)||
               !(baseline.getMagnitude(60*128+1,90)>.01f))return fail("indexed final region");
            std::swap(regions[4],regions[44]);
            if(!engine.replaceArrangementAudioClips(0,regions)||
               !engine.renderOfflineForTesting(captured,hz,32,false))return fail("unsorted regions");
            for(int ch=0;ch<2;++ch)for(int i=0;i<8192;++i)
                if(captured.getSample(ch,i)!=baseline.getSample(ch,i))
                    return fail("indexed overlap, order or rounding");
            std::printf("MUSES REGION INDEX: rate=%d block=32 clips=61 stereo=exact\n",hz);
        }
        // Exercise the real master path: gain, exact meters, phase and unsafe
        // blocks. No new sample or meter publication may escape the guard.
        {
            constexpr int frames=128,rate=48000;
            baseline.setSize(2,frames);
            engine.setTrackGain(0,1.f);engine.setTrackPan(0,0.f);
            auto clearMaster=[&]{
                engine.consumeMasterStereoMeterPeaks();
                engine.consumeMasterStereoMeterRms();
                engine.consumeMasterStereoCorrelation();
            };
            auto a=clips.front();
            a.id="master-guard";a.sourceSampleRate=rate;a.startSeconds=0.;
            a.lengthSeconds=double(frames)/rate;a.clipGain=1.f;a.clipPan=0.f;
            const auto makeSource=[=](float last){
                auto buffer=std::make_shared<juce::AudioBuffer<float>>(2,frames);
                for(int i=0;i<frames;++i){
                    buffer->setSample(0,i,i==frames-1?last:.125f);
                    buffer->setSample(1,i,i==frames-1?-last:-.125f);
                }
                return buffer;
            };
            a.sourceBuffer=makeSource(.125f);
            if(!engine.replaceArrangementAudioClips(0,{a}))return fail("master source");
            for(float gain:{0.f,.5f,1.f,1.5f,2.f}){
                clearMaster();engine.setMasterGain(gain);
                if(!engine.renderOfflineForTesting(baseline,rate,frames,false))return fail("master gain render");
                const auto peaks=engine.consumeMasterStereoMeterPeaks();
                const auto rms=engine.consumeMasterStereoMeterRms();
                const auto phase=engine.consumeMasterStereoCorrelation();
                for(int ch=0;ch<2;++ch){
                    const float expected=.125f*gain*(ch?-1.f:1.f);
                    for(int i=0;i<frames;++i)if(baseline.getSample(ch,i)!=expected)return fail("master PCM");
                    if(peaks[ch]!=std::abs(expected)||rms[ch]!=std::abs(expected))return fail("master exact meters");
                }
                if(gain>0.f?(!phase.valid||std::abs(phase.value+1.f)>1.e-6f):phase.valid)
                    return fail("master phase");
            }
            engine.setMasterGain(2.f);
            for(float sample:{4.f,4.125f,-4.125f}){
                clearMaster();a.sourceBuffer=makeSource(sample);
                if(!engine.replaceArrangementAudioClips(0,{a})||
                   !engine.renderOfflineForTesting(baseline,rate,frames,false))return fail("master safety render");
                const auto peaks=engine.consumeMasterStereoMeterPeaks();
                const auto rms=engine.consumeMasterStereoMeterRms();
                const auto phase=engine.consumeMasterStereoCorrelation();
                if(sample==4.f){
                    if(baseline.getSample(0,frames-1)!=8.f||baseline.getSample(1,frames-1)!=-8.f||
                       peaks[0]!=8.f||peaks[1]!=8.f||engine.getCurrentTimeSeconds()!=double(frames)/rate)
                        return fail("master inclusive boundary");
                }else if(baseline.getMagnitude(0,0,frames)!=0.f||baseline.getMagnitude(1,0,frames)!=0.f||
                         peaks[0]!=0.f||peaks[1]!=0.f||rms[0]!=0.f||rms[1]!=0.f||phase.valid||
                         engine.getCurrentTimeSeconds()!=0.)
                    return fail("unsafe stereo block leaked");
            }
            engine.setMasterGain(1.f);
            std::printf("MUSES MASTER: PCM, peak/RMS, phase, inclusive limit and unsafe block silence passed\n");
        }
        std::printf("MUSES PRE/POST UI: native controls, RMS matching, asynchronous result, geometry and repeated headless capture parity passed\n");
    }
    DialogueHistory memory;
    for(auto id:identities)for(int i=0;i<12;++i)memory.add(id.id,"question "+juce::String(i),"answer "+juce::String(i));
    for(auto id:identities)if(memory.get(id.id).size()!=8||memory.get(id.id).front().question!="question 4")return fail("bounded memory");
    memory.clear(Muse::Luma);if(!memory.get(Muse::Luma).empty()||memory.get(Muse::Pulse).size()!=8)return fail("isolated memory");
    DialogueContext ctx{Muse::Pulse,137.5,false,true,64,"Metal"};
    const auto body=dialogueRequest(ctx,memory.get(Muse::Pulse),utf8("Quel rythme pour ce morceau ?"));
    juce::var root;if(juce::JSON::parse(body,root).failed())return fail("request JSON");
    const auto messages=root.getProperty("messages",juce::var());const auto* a=messages.getArray();
    if(!a||a->size()!=18||root.getProperty("stream",true)!=juce::var(false))return fail("message inventory");
    const auto system=a->getReference(0).getProperty("content",juce::var()).toString();
    if(!system.contains("137.50")||!system.contains("PULSE")||!system.contains("Metal")||!system.contains("64"))return fail("actual context");
    if(a->getReference(17).getProperty("content",juce::var()).toString()!=utf8("Quel rythme pour ce morceau ?"))return fail("question content");
    const auto good=parseDialogueResponse(utf8("{\"choices\":[{\"message\":{\"content\":\"Essayez un rythme en doubles croches.\"}}]}"));
    if(good.answer!=utf8("Essayez un rythme en doubles croches.")||good.error.isNotEmpty())return fail("model response");
    for(const auto& bad:juce::StringArray{"{}","not json","{\"choices\":[{\"message\":{\"content\":null}}]}","{\"choices\":[{\"message\":{\"content\":\" \"}}]}"})
        if(parseDialogueResponse(bad).error.isEmpty())return fail("invalid model response");
    std::atomic<bool> cancelled{true};if(!askLocalModel(body,cancelled).cancelled)return fail("cancel before request");
    struct TestNote{std::int64_t startTick,lengthTicks;int pitch,velocity;bool muted;int probability;};
    const std::vector<TestNote> notes{{0,240,60,100,false,100},{0,240,64,100,false,100},{0,240,67,100,false,100},{241,120,62,80,false,100},{480,120,61,80,true,100}};
    const auto facts=analyzeMusesClip(notes,960,false);
    if(!facts.available||facts.notes!=4||facts.offGrid!=1||facts.simultaneous!=2||facts.density!=4.||facts.pitchClasses[0]!=1||facts.pitchClasses[4]!=1||facts.pitchClasses[7]!=1)return fail("active clip facts");
    if(facts.lowPitch!=60||facts.highPitch!=67||facts.meanVelocity!=95.||std::abs(facts.meanDurationBeats-.21875)>1.e-9||std::abs(facts.durationWeights[0]-2./7.)>1.e-9)return fail("weighted context metrics");
    const auto drums=analyzeMusesClip(notes,960,true);
    if(!drums.available||!drums.percussion||std::any_of(drums.pitchClasses.begin(),drums.pitchClasses.end(),[](int n){return n!=0;}))return fail("percussion harmonic exclusion");
    if(analyzeMusesClip(notes,0,false).available)return fail("invalid clip");
    auto invalidNotes=notes;invalidNotes[0].lengthTicks=961;if(analyzeMusesClip(invalidNotes,960,false).available)return fail("out of range note duration");
    invalidNotes=notes;invalidNotes[0].pitch=-1;if(analyzeMusesClip(invalidNotes,960,false).available)return fail("negative MIDI pitch");
    ctx.project={true,2,3,4,7,8,3,1,facts};
    ctx.project.inventoryAvailable=true;
    ProjectTrackFacts inventoryTrack;inventoryTrack.instrument=true;inventoryTrack.lane=0;
    inventoryTrack.sound=ProjectTrackSound::Plugin;inventoryTrack.clips=1;inventoryTrack.notes=4;
    inventoryTrack.melodicNotes=4;inventoryTrack.lowPitch=60;inventoryTrack.highPitch=67;inventoryTrack.clipTicks=960;
    ctx.project.tracks.push_back(inventoryTrack);
    const auto enriched=dialogueRequest(ctx,{},utf8("Analyse musicale"));
    juce::var parsedContext;
    if(juce::JSON::parse(enriched,parsedContext).failed())return fail("project context JSON parse");
    const auto inventoryContextMessages=parsedContext.getProperty("messages",juce::var());
    const auto* contextMessages=inventoryContextMessages.getArray();
    if(!contextMessages||contextMessages->isEmpty())return fail("project context messages");
    const auto& systemMessage=contextMessages->getReference(0);
    if(systemMessage.getProperty("role",juce::var()).toString()!="system")return fail("project context system role");
    const auto systemText=systemMessage.getProperty("content",juce::var()).toString();
    if(!systemText.contains("registre=60-67"))return fail("project inventory register");
    if(!systemText.contains(utf8("plugin instrument identifié")))return fail("project inventory instrument UTF-8");
    if(!systemText.contains(utf8("densité par noire de clip=4.00")))return fail("project inventory density UTF-8");
    if(!systemText.contains("7/8")||!systemText.contains("2/3/4")||!systemText.contains("4.00")||!systemText.contains("1/16"))return fail("project context serialization");
    if(!systemText.contains(utf8("inventaire borné de clips MIDI natifs enregistrés")))return fail("project inventory scope UTF-8");
    int routes=0;
    for(auto lead:identities)for(const auto& query:juce::StringArray{"rythme batterie","accord harmonie","arrangement refrain","synth filtre","apprendre","inconnu"}){
        auto plan=planTeam(lead.id,query);
        if(plan.size<2||plan.size>3||plan.members[0]!=lead.id)return fail("team routing");
        for(int i=0;i<plan.size;++i)for(int j=i+1;j<plan.size;++j)if(plan.members[size_t(i)]==plan.members[size_t(j)])return fail("duplicate speaker");
        ++routes;
    }
    std::atomic<bool> teamCancel{false};int calls=0;
    const auto plan=planTeam(Muse::Luma,utf8("rythme et harmonie"));
    auto team=runTeam(ctx,plan,{},utf8("rythme et harmonie"),teamCancel,[&](const juce::String& body,const std::atomic<bool>&){
        ++calls;if(calls>1&&!body.contains("Conseil test"))return DialogueResult{{},"missing preceding reply",false};
        return DialogueResult{utf8("Conseil test ")+juce::String(calls),{},false};
    });
    if(team.turns.size()!=3||calls!=3||team.error.isNotEmpty())return fail("sequential team dialogue");
    TeamSpeechQueue queue;queue.assign(team.turns);
    for(const auto& turn:team.turns){const auto next=queue.next();if(!next||next->speaker!=turn.speaker||next->answer!=turn.answer)return fail("speech order");}
    if(!queue.empty()||queue.next())return fail("speech queue bound");
    queue.assign(team.turns);queue.clear();if(queue.next())return fail("cancel speech queue");
    calls=0;teamCancel.store(false);
    const auto cancelledTeam=runTeam(ctx,plan,{},"test",teamCancel,[&](const juce::String&,const std::atomic<bool>&){++calls;teamCancel.store(true);return DialogueResult{"ignored",{},false};});
    if(!cancelledTeam.cancelled||!cancelledTeam.turns.empty()||calls!=1)return fail("cancel team inference");
    std::printf("MUSES TEAM: %d routes, serial model calls, shared context, playback queue and cancellation; project MIDI pitch/rhythm facts passed (mock inference only)\n",routes);
    const auto phrase=generatePhrase({2,true,PhraseKind::Harmony,1,65});
    juce::MemoryOutputStream midi;
    if(!writeMusesPhraseMidi(phrase,137.5,midi))return fail("phrase MIDI export");
    juce::MemoryInputStream input(midi.getData(),midi.getDataSize(),false);juce::MidiFile parsed;
    if(!parsed.readFrom(input)||parsed.getTimeFormat()!=Phrase::ppq||parsed.getNumTracks()!=1)return fail("phrase MIDI round trip");
    const auto* seq=parsed.getTrack(0);int on=0,off=0;
    for(int i=0;i<seq->getNumEvents();++i){const auto& msg=seq->getEventPointer(i)->message;if(msg.isNoteOn())++on;else if(msg.isNoteOff())++off;}
    if(on!=int(phrase.notes.size())||off!=on)return fail("phrase MIDI note inventory");
    DialogueContext workshopContext=ctx;workshopContext.project.numerator=4;workshopContext.project.denominator=4;
    PhraseWorkshop workshop(workshopContext);workshop.setSize(620,554);workshop.generateNow();
    if(!workshop.hasBank()||!validPhrase(workshop.currentPhrase())||!workshop.createComponentSnapshot(workshop.getLocalBounds(),true,1.f).isValid())return fail("native phrase workshop");
    juce::ComboBox* creativeSelector=nullptr;juce::ComboBox* articulationSelector=nullptr;
    juce::ComboBox* kindSelector=nullptr;juce::ComboBox* variantSelector=nullptr;juce::Slider* intensity=nullptr;
    for(int i=0;i<workshop.getNumChildComponents();++i){
        if(auto* box=dynamic_cast<juce::ComboBox*>(workshop.getChildComponent(i))){
            if(box->getItemText(0)==utf8("Mélodie"))kindSelector=box;
            if(box->getItemText(0)=="Variante 1")variantSelector=box;
            if(box->getItemText(0)=="Progressions classiques")creativeSelector=box;
            if(box->getItemText(0)=="Articulation originale")articulationSelector=box;
        }
        if(auto* slider=dynamic_cast<juce::Slider*>(workshop.getChildComponent(i)))if(slider->getTooltip()==utf8("Intensité des vélocités MIDI"))intensity=slider;
    }
    if(!kindSelector||!variantSelector||!intensity)return fail("bank controls");
    for(int k=1;k<=3;++k)for(int v=1;v<=3;++v){
        kindSelector->setSelectedId(k,juce::dontSendNotification);kindSelector->onChange();
        variantSelector->setSelectedId(v,juce::dontSendNotification);variantSelector->onChange();
        if(!workshop.hasBank()||!validPhrase(workshop.currentPhrase()))return fail("retained bank selection");
    }
    intensity->setValue(90,juce::dontSendNotification);intensity->onValueChange();
    if(workshop.hasBank()||!workshop.currentPhrase().notes.empty())return fail("energy invalidates bank");
    workshop.generateNow();
    if(!workshop.hasBank()||!validPhrase(workshop.currentPhrase()))return fail("bank regeneration");
    if(!creativeSelector||!articulationSelector)return fail("creative controls");
    for(int family=1;family<=9;++family)for(int articulation=1;articulation<=3;++articulation){
        creativeSelector->setSelectedId(family,juce::dontSendNotification);creativeSelector->onChange();
        articulationSelector->setSelectedId(articulation,juce::dontSendNotification);articulationSelector->onChange();
        if(workshop.hasBank())return fail("creative invalidation");
        workshop.generateNow();if(!workshop.hasBank()||!validPhrase(workshop.currentPhrase()))return fail("creative native generation");
    }
    kindSelector->setSelectedId(4,juce::dontSendNotification);kindSelector->onChange();
    if(!validPhrase(workshop.currentPhrase())||workshop.currentPhrase().notes.size()>8)return fail("native counterpoint selection");
    for(bool bridge:{false,true}){
        const auto song=makeMusesSong(2,true,65,1,0,bridge);
        juce::MemoryOutputStream bytes;
        if(!writeMusesSongMidi(song,137.5,bytes))return fail("song MIDI export");
        juce::MemoryInputStream stream(bytes.getData(),bytes.getDataSize(),false);juce::MidiFile file;
        if(!file.readFrom(stream)||file.getNumTracks()!=5||file.getTimeFormat()!=Phrase::ppq)return fail("song MIDI track inventory");
        for(int k=0;k<4;++k){
            const auto* seq=file.getTrack(k+1);size_t on=0,off=0;
            for(int i=0;i<seq->getNumEvents();++i){
                const auto& m=seq->getEventPointer(i)->message;
                if(m.isNoteOn()){
                    if(m.getChannel()!=k+1)return fail("song MIDI channel");
                    const auto& notes=song.tracks[size_t(k)];
                    if(std::none_of(notes.begin(),notes.end(),[&](const auto& n){return n.tick==int(m.getTimeStamp())&&n.pitch==m.getNoteNumber()&&n.velocity==int(m.getVelocity());}))return fail("song MIDI note");
                    ++on;
                }else if(m.isNoteOff())++off;
            }
            if(on!=song.tracks[size_t(k)].size()||off!=on)return fail("song MIDI note count");
        }
    }
    int exportedChoice=-1,previewedChoice=-1,insertedChoice=-1,previewStops=0;
    SongCollaborationOptions exportedProposal,previewedProposal,insertedProposal;
    MusesSongEditor editor(65,true,[&](SongSections,SongMix,SongCollaborationOptions choice){exportedChoice=int(choice.orchestration);exportedProposal=choice;},
        [&](SongSections,SongMix,SongCollaborationOptions choice){previewedChoice=int(choice.orchestration);previewedProposal=choice;return true;},
        [&]{++previewStops;},[]{return true;},
        [&](SongSections,SongMix,SongCollaborationOptions choice,juce::Component&){insertedChoice=int(choice.orchestration);insertedProposal=choice;},
        [](SongSections sections,SongCollaborationOptions){
            ProjectFacts p;p.available=true;p.inventoryAvailable=true;p.instruments=4;
            for(int i=0;i<4;++i){ProjectTrackFacts t;t.instrument=true;t.lane=i;t.sound=ProjectTrackSound::Plugin;t.clips=1;t.notes=1;t.melodicNotes=1;t.lowPitch=48+i*12;t.highPitch=60+i*12;t.clipTicks=960;p.tracks.push_back(t);}
            return suggestProjectSongDestination(makeCustomSong(0,false,0,0,sections),p);
        });
    const auto find=[&](const char* id)->juce::Component*{
        for(int i=0;i<editor.getNumChildComponents();++i)if(editor.getChildComponent(i)->getComponentID()==id)return editor.getChildComponent(i);
        return nullptr;
    };
    auto* sectionSelect=dynamic_cast<juce::ComboBox*>(find("muses-song-section"));
    auto* roleSelect=dynamic_cast<juce::ComboBox*>(find("muses-song-role"));
    auto* add=dynamic_cast<juce::TextButton*>(find("muses-song-add"));
    auto* remove=dynamic_cast<juce::TextButton*>(find("muses-song-remove"));
    auto* up=dynamic_cast<juce::TextButton*>(find("muses-song-up"));
    auto* down=dynamic_cast<juce::TextButton*>(find("muses-song-down"));
    if(!sectionSelect||!roleSelect||!add||!remove||!up||!down)return fail("song edit control inventory");
    sectionSelect->setSelectedId(1,juce::dontSendNotification);sectionSelect->onChange();
    roleSelect->setSelectedId(3,juce::dontSendNotification);roleSelect->onChange();
    if(add->isEnabled()||remove->isEnabled()||up->isEnabled()||down->isEnabled())return fail("song protected intro controls");
    sectionSelect->setSelectedId(2,juce::dontSendNotification);sectionSelect->onChange();
    roleSelect->setSelectedId(1,juce::dontSendNotification);roleSelect->onChange();
    if(!add->isEnabled())return fail("song add disabled");
    add->onClick();
    if(editor.sections().size()!=6||editor.sections()[2].role!=SongRole::Verse)return fail("song add action");
    if(!down->isEnabled())return fail("song move down disabled");
    down->onClick();
    if(editor.sections()[3].role!=SongRole::Verse)return fail("song move down action");
    if(!up->isEnabled())return fail("song move up disabled");
    up->onClick();
    if(editor.sections()[2].role!=SongRole::Verse||!remove->isEnabled())return fail("song move up action");
    remove->onClick();
    if(editor.sections().size()!=5)return fail("song remove action");
    for(int i=0;i<3;++i){
        sectionSelect->setSelectedId(2,juce::dontSendNotification);sectionSelect->onChange();
        if(!add->isEnabled())return fail("song add capacity");
        add->onClick();
    }
    if(editor.sections().size()!=8||add->isEnabled()||customSongBars(editor.sections())!=32)return fail("song eight-section capacity");
    auto* aProfile=dynamic_cast<juce::ComboBox*>(find("muses-song-profile-a"));
    auto* bProfile=dynamic_cast<juce::ComboBox*>(find("muses-song-profile-b"));
    auto* ab=dynamic_cast<juce::ComboBox*>(find("muses-song-ab"));
    auto* songExportControl=dynamic_cast<juce::TextButton*>(find("muses-song-export"));
    auto* songListenControl=dynamic_cast<juce::TextButton*>(find("muses-song-listen"));
    auto* songInsertControl=dynamic_cast<juce::TextButton*>(find("muses-song-insert"));
    if(!aProfile||!bProfile||!ab||!songExportControl||!songListenControl||!songInsertControl||
       editor.orchestration()!=SongOrchestrationChoice::Original)return fail("orchestration UI inventory/default");
    songExportControl->onClick();if(exportedChoice!=0)return fail("orchestration original callback");
    aProfile->setSelectedId(3,juce::dontSendNotification);aProfile->onChange();
    bProfile->setSelectedId(5,juce::dontSendNotification);bProfile->onChange();
    songListenControl->onClick();if(previewedChoice!=2||songExportControl->isEnabled())return fail("orchestration A preview");
    ab->setSelectedId(2,juce::dontSendNotification);ab->onChange();
    if(previewStops!=1||editor.orchestration()!=SongOrchestrationChoice::Cinematic||!songExportControl->isEnabled())return fail("orchestration B cancels A");
    songExportControl->onClick();songInsertControl->onClick();
    if(exportedChoice!=4||insertedChoice!=4)return fail("orchestration B export/insert");
    ab->setSelectedId(1,juce::dontSendNotification);ab->onChange();
    if(editor.orchestration()!=SongOrchestrationChoice::Pop||bProfile->getSelectedId()!=5)return fail("orchestration A/B retention");
    std::printf("MUSES ORCHESTRATION UI: original default, independent A/B, preview cancellation, export and insertion routing passed\n");
    auto* page=dynamic_cast<juce::TextButton*>(find("muses-song-collaboration-page"));
    auto* styleControl=dynamic_cast<juce::ComboBox*>(find("muses-song-collaboration-style"));
    auto* rhythmControl=dynamic_cast<juce::Slider*>(find("muses-song-rhythm"));
    auto* melodyControl=dynamic_cast<juce::Slider*>(find("muses-song-melody"));
    auto* bassAdvice=dynamic_cast<juce::Label*>(find("muses-song-advice-2"));
    if(!page||!styleControl||!rhythmControl||!melodyControl||!bassAdvice||
       editor.proposal().collaboration.rhythm||editor.proposal().collaboration.melody)return fail("collaboration controls/default");
    page->onClick();
    if(sectionSelect->isVisible()||!rhythmControl->isVisible()||!bassAdvice->isVisible())return fail("collaboration page visibility");
    styleControl->setSelectedId(3,juce::dontSendNotification);styleControl->onChange();
    rhythmControl->setValue(73,juce::dontSendNotification);rhythmControl->onValueChange();
    melodyControl->setValue(27,juce::dontSendNotification);melodyControl->onValueChange();
    if(!bassAdvice->getText().contains(juce::String::fromUTF8("Basse électrique")))return fail("collaboration instrument labels");
    songListenControl->onClick();
    if(previewedProposal.collaboration.rhythm!=73||previewedProposal.collaboration.melody!=27||previewedProposal.collaboration.style!=CollaborationStyle::Soul)return fail("collaboration preview A");
    ab->setSelectedId(2,juce::dontSendNotification);ab->onChange();
    if(previewStops!=2||rhythmControl->getValue()!=0.||melodyControl->getValue()!=0.)return fail("collaboration B independent");
    styleControl->setSelectedId(4,juce::dontSendNotification);styleControl->onChange();
    rhythmControl->setValue(19,juce::dontSendNotification);rhythmControl->onValueChange();
    melodyControl->setValue(96,juce::dontSendNotification);melodyControl->onValueChange();
    songExportControl->onClick();songInsertControl->onClick();
    if(exportedProposal.collaboration.rhythm!=19||insertedProposal.collaboration.melody!=96||insertedProposal.collaboration.style!=CollaborationStyle::Cinematic||
       exportedProposal.orchestration!=insertedProposal.orchestration)return fail("collaboration B export/insert");
    ab->setSelectedId(1,juce::dontSendNotification);ab->onChange();
    if(rhythmControl->getValue()!=73.||melodyControl->getValue()!=27.||styleControl->getSelectedId()!=3)return fail("collaboration A recall");
    for(int i=0;i<editor.getNumChildComponents();++i){
        auto* a=editor.getChildComponent(i);if(!a->isVisible())continue;
        if(a->getBounds().isEmpty()||!editor.getLocalBounds().contains(a->getBounds()))return fail("collaboration editor bounds");
        for(int j=i+1;j<editor.getNumChildComponents();++j){auto* b=editor.getChildComponent(j);if(b->isVisible()&&a->getBounds().intersects(b->getBounds()))return fail("collaboration editor overlap");}
    }
    if(!editor.createComponentSnapshot(editor.getLocalBounds(),true,1.f).isValid())return fail("collaboration editor snapshot");
    page->onClick();
    if(!sectionSelect->isVisible()||rhythmControl->isVisible()||editor.sections().size()!=8)return fail("collaboration return structure");
    std::printf("MUSES COLLABORATION UI: separate page, A/B strength and style retention, instrument advice, callback routing, bounds and snapshot passed\n");
    auto* contextPageControl=dynamic_cast<juce::TextButton*>(find("muses-song-context-page"));
    auto* contextToggle=dynamic_cast<juce::ToggleButton*>(find("muses-song-adapt-context"));
    auto* contextRow=dynamic_cast<juce::Label*>(find("muses-song-context-row-0"));
    if(!contextPageControl||!contextToggle||!contextRow||editor.proposal().collaboration.adaptContext)return fail("context controls/default");
    contextPageControl->onClick();
    if(sectionSelect->isVisible()||!contextToggle->isVisible()||!contextToggle->isEnabled()||
       !contextRow->getText().contains("48-60"))return fail("context inventory page");
    contextToggle->setToggleState(true,juce::dontSendNotification);contextToggle->onClick();
    songListenControl->onClick();
    if(!previewedProposal.collaboration.adaptContext)return fail("context preview A");
    ab->setSelectedId(2,juce::dontSendNotification);ab->onChange();
    if(contextToggle->getToggleState()||editor.proposal().collaboration.adaptContext)return fail("context B original");
    ab->setSelectedId(1,juce::dontSendNotification);ab->onChange();
    if(!contextToggle->getToggleState())return fail("context A recall");
    songExportControl->onClick();songInsertControl->onClick();
    if(!exportedProposal.collaboration.adaptContext||!insertedProposal.collaboration.adaptContext)return fail("context export/insert");
    for(int i=0;i<editor.getNumChildComponents();++i){
        auto* a=editor.getChildComponent(i);if(!a->isVisible())continue;
        if(a->getBounds().isEmpty()||!editor.getLocalBounds().contains(a->getBounds()))return fail("context bounds");
        for(int j=i+1;j<editor.getNumChildComponents();++j){auto* b=editor.getChildComponent(j);if(b->isVisible()&&a->getBounds().intersects(b->getBounds()))return fail("context overlap");}
    }
    if(!editor.createComponentSnapshot(editor.getLocalBounds(),true,1.f).isValid())return fail("context snapshot");
    contextPageControl->onClick();
    if(!sectionSelect->isVisible()||contextToggle->isVisible())return fail("context return structure");
    std::printf("MUSES PROJECT AWARENESS UI: page, register display, A/B contextual state and callback routing passed\n");
    auto customPlan=editor.sections();customPlan[0].bars=2;customPlan[1].bars=8;customPlan.back().bars=2;
    const auto custom=makeCustomSong(2,true,1,0,customPlan);
    SongMix customMix;customMix.enabled[1]=false;customMix.gain[2]=50;
    const auto arranged=orchestrateCustomSong(custom,OrchestrationProfile::Cinematic);
    if(!arranged.available||!validCustomSong(arranged.song)||arranged.song.bars!=custom.bars)return fail("orchestration native bridge");
    const auto collaborative=collaborateCustomSong(custom,{2,true,CollaborationStyle::Soul,100,100,42});
    if(!collaborative.available||!coherentCollaboration(custom,collaborative.song,{2,true,CollaborationStyle::Soul,100,100,42}))return fail("collaboration native bridge");
    juce::MemoryOutputStream collaborationBytes;
    if(!writeMusesCustomSongMidi(collaborative.song,customMix,137.5,collaborationBytes))return fail("collaboration native MIDI export");
    juce::MemoryInputStream collaborationStream(collaborationBytes.getData(),collaborationBytes.getDataSize(),false);
    juce::MidiFile collaborationFile;
    if(!collaborationFile.readFrom(collaborationStream)||collaborationFile.getNumTracks()!=5||collaborationFile.getTimeFormat()!=Phrase::ppq)return fail("collaboration native MIDI readback");
    std::printf("MUSES COLLABORATION ENGINE: candidate score and native MIDI export passed\n");
    juce::MemoryOutputStream arrangedBytes;
    if(!writeMusesCustomSongMidi(arranged.song,customMix,137.5,arrangedBytes))return fail("orchestration native MIDI export");
    juce::MemoryInputStream arrangedStream(arrangedBytes.getData(),arrangedBytes.getDataSize(),false);juce::MidiFile arrangedFile;
    if(!arrangedFile.readFrom(arrangedStream)||arrangedFile.getNumTracks()!=5||arrangedFile.getTimeFormat()!=Phrase::ppq)return fail("orchestration MIDI readback");
    juce::MemoryOutputStream customBytes;
    if(!writeMusesCustomSongMidi(custom,customMix,137.5,customBytes))return fail("custom song MIDI write");
    juce::MemoryInputStream customStream(customBytes.getData(),customBytes.getDataSize(),false);juce::MidiFile customFile;
    if(!customFile.readFrom(customStream)||customFile.getNumTracks()!=5||customFile.getTimeFormat()!=Phrase::ppq)return fail("custom song MIDI tracks");
    const auto mixed=renderSongMixMidi(custom,customMix);
    for(int k=0;k<4;++k){
        const auto* seq=customFile.getTrack(k+1);size_t on=0,off=0;
        for(int i=0;i<seq->getNumEvents();++i){
            const auto& m=seq->getEventPointer(i)->message;
            if(m.isNoteOn()){
                const auto& notes=mixed[size_t(k)];
                if(m.getChannel()!=k+1||std::none_of(notes.begin(),notes.end(),[&](const auto& n){return n.tick==int(m.getTimeStamp())&&n.pitch==m.getNoteNumber()&&n.velocity==int(m.getVelocity());}))return fail("custom song mix MIDI event");
                ++on;
            }else if(m.isNoteOff())++off;
        }
        if(on!=mixed[size_t(k)].size()||off!=on)return fail("custom song mix MIDI count");
    }
    for(int i=0;i<editor.getNumChildComponents();++i){
        auto* a=editor.getChildComponent(i);if(!a->isVisible())continue;
        if(a->getBounds().isEmpty()||!editor.getLocalBounds().contains(a->getBounds()))return fail("song editor bounds");
        for(int j=i+1;j<editor.getNumChildComponents();++j){auto* b=editor.getChildComponent(j);if(b->isVisible()&&a->getBounds().intersects(b->getBounds()))return fail("song editor overlap");}
    }
    if(!editor.createComponentSnapshot(editor.getLocalBounds(),true,1.f).isValid())return fail("song editor snapshot");
    std::printf("MUSES SONG: native counterpoint, eight-section edit actions, protected controls, geometry and MIDI export passed\n");
    std::printf("MUSES CREATIVE UI: 27 profile combinations and regeneration passed\n");
    std::printf("MUSES BANK UI: 9 retained selections, intensity invalidation and regeneration passed\n");
    for(int i=0;i<workshop.getNumChildComponents();++i){
        auto* a=workshop.getChildComponent(i);if(!a->isVisible())continue;
        if(a->getBounds().isEmpty()||!workshop.getLocalBounds().contains(a->getBounds()))return fail("phrase workshop bounds");
        for(int j=i+1;j<workshop.getNumChildComponents();++j){auto* b=workshop.getChildComponent(j);if(b->isVisible()&&a->getBounds().intersects(b->getBounds()))return fail("phrase workshop overlap");}
    }
    std::printf("MUSES COLLABORATION: native workshop, MIDI export and round trip passed\n");
    std::atomic<bool> previewCancel{false};
    {
        const auto songAudio=makeCustomSong(0,false,0,0,defaultCustomSongSections(65,false));
        SongMix audioMix;audioMix.enabled={{true,false,false,false}};
        const auto a=renderCustomSongPreview(songAudio,audioMix,400.,previewCancel);
        audioMix.gain[0]=50;
        const auto b=renderCustomSongPreview(songAudio,audioMix,400.,previewCancel);
        if(!a||!b||a->getNumChannels()!=2||a->getNumSamples()!=songPreviewFrames(songAudio.bars,400.))return fail("full song PCM dimensions");
        for(int ch=0;ch<2;++ch)for(int n=0;n<a->getNumSamples();n+=127)
            if(std::abs(a->getSample(ch,n)*.5f-b->getSample(ch,n))>1.e-6f)return fail("full song audio gain");
        const auto reduced=renderCustomSongPreview(songAudio,audioMix,400.,previewCancel,16000);
        if(!reduced||reduced->getNumChannels()!=2||reduced->getNumSamples()!=songPreviewFrames(songAudio.bars,400.,16000)||
           std::abs(double(reduced->getNumSamples())/16000.-double(a->getNumSamples())/44100.)>1./16000.||
           reduced->getMagnitude(0,reduced->getNumSamples())<=0.f)return fail("adaptive native PCM duration");
        previewCancel.store(true);
        if(renderCustomSongPreview(songAudio,audioMix,400.,previewCancel))return fail("full song cancellation");
        previewCancel.store(false);
    }
    std::printf("MUSES SONG AUDIO: native stereo PCM, gain and cancellation passed; physical output not tested\n");
    int previewChecks=0;
    for(int kind=0;kind<3;++kind)for(double bpm:{90.,120.,180.}){
        auto score=generatePhrase({2,true,PhraseKind(kind),1,65});
        auto audio=renderPhrasePreview(score,bpm,previewCancel);
        if(!audio||audio->getNumChannels()!=2||audio->getNumSamples()!=int(std::lround(44100.*960./bpm)))return fail("phrase preview length");
        const auto peak=audio->getMagnitude(0,audio->getNumSamples());
        if(!std::isfinite(peak)||peak<=0.f||peak>.70001f)return fail("phrase preview peak");
        if(audio->getSample(0,0)!=0.f||audio->getSample(0,audio->getNumSamples()-1)!=0.f)return fail("phrase preview edges");
        for(int i=0;i<audio->getNumSamples();i+=97)if(audio->getSample(0,i)!=audio->getSample(1,i))return fail("phrase preview stereo");
        ++previewChecks;
    }
    previewCancel.store(true);
    if(renderPhrasePreview(phrase,120.,previewCancel))return fail("phrase preview cancellation");
    previewCancel.store(false);
    if(renderPhrasePreview(phrase,0.,previewCancel)||renderPhrasePreview(Phrase{},120.,previewCancel))return fail("phrase preview invalid input");
    std::printf("MUSES PHRASE PREVIEW: %d PCM renders, length, peak, stereo, cancellation and invalid inputs passed; physical output not tested\n",previewChecks);
    const auto coordinated=makePhraseBank(2,true,90);
    int ensembleChecks=0;size_t maxBuffer=0;double elapsedMs=0.;
    const auto beginEnsemble=std::chrono::steady_clock::now();
    for(int variant=0;variant<3;++variant){
        std::array<Phrase,3> parts;
        for(int k=0;k<3;++k)parts[size_t(k)]=*coordinated.get(k,variant);
        for(double bpm:{20.,90.,120.,180.,400.}){
            auto mix=renderPhraseEnsemble(parts,7,bpm,previewCancel);
            if(!mix||mix->getNumChannels()!=2||mix->getNumSamples()!=int(std::lround(44100.*960./bpm)))return fail("ensemble duration");
            bool stereo=false;
            for(int ch=0;ch<2;++ch){
                if(mix->getSample(ch,0)!=0.f||mix->getSample(ch,mix->getNumSamples()-1)!=0.f)return fail("ensemble edge");
                const float peak=mix->getMagnitude(ch,0,mix->getNumSamples());
                if(!std::isfinite(peak)||peak<=0.f||peak>.70001f)return fail("ensemble peak");
                for(int n=0;n<mix->getNumSamples();n+=97){
                    if(!std::isfinite(mix->getSample(ch,n)))return fail("ensemble finite PCM");
                    stereo=stereo||std::abs(mix->getSample(0,n)-mix->getSample(1,n))>1.e-5f;
                }
            }
            if(!stereo)return fail("ensemble stereo panorama");
            maxBuffer=std::max(maxBuffer,size_t(mix->getNumSamples())*2*sizeof(float));++ensembleChecks;
        }
        for(unsigned mask=1;mask<=7;++mask){
            auto a=renderPhraseEnsemble(parts,mask,180.,previewCancel,{{1.f,1.f,1.f}});
            auto b=renderPhraseEnsemble(parts,mask,180.,previewCancel,{{.25f,.25f,.25f}});
            if(!a||!b)return fail("preview mixer masks");
            for(int ch=0;ch<2;++ch)for(int n=0;n<a->getNumSamples();n+=127)
                if(std::abs(a->getSample(ch,n)*.25f-b->getSample(ch,n))>1.e-5f)return fail("preview mixer gain");
        }
        if(renderPhraseEnsemble(parts,7,120.,previewCancel,{{0.f,0.f,0.f}}))return fail("silent ensemble accepted");
        if(renderPhraseEnsemble(parts,7,120.,previewCancel,{{1.f,-1.f,1.f}}))return fail("negative ensemble gain accepted");
        if(renderPhraseEnsemble(parts,1,120.,previewCancel,{{0.f,1.f,1.f}}))return fail("masked silent ensemble accepted");
        if(renderPhraseEnsemble(parts,7,120.,previewCancel,{{1.f,1.01f,1.f}}))return fail("excess ensemble gain accepted");
        juce::MemoryOutputStream bytes;if(!writeMusesEnsembleMidi(parts,137.5,bytes))return fail("ensemble MIDI write");
        juce::MemoryInputStream stream(bytes.getData(),bytes.getDataSize(),false);juce::MidiFile file;
        if(!file.readFrom(stream)||file.getNumTracks()!=4||file.getTimeFormat()!=Phrase::ppq)return fail("ensemble MIDI track inventory");
        for(int k=0;k<3;++k){
            const auto* seq=file.getTrack(k+1);int count=0;
            for(int i=0;i<seq->getNumEvents();++i){
                const auto& m=seq->getEventPointer(i)->message;
                if(!m.isNoteOn())continue;
                if(m.getChannel()!=k+1)return fail("ensemble MIDI channel");
                const auto it=std::find_if(parts[size_t(k)].notes.begin(),parts[size_t(k)].notes.end(),[&](const auto& n){return n.tick==int(m.getTimeStamp())&&n.pitch==m.getNoteNumber()&&n.velocity==int(m.getVelocity());});
                if(it==parts[size_t(k)].notes.end())return fail("ensemble MIDI note");++count;
            }
            if(count!=int(parts[size_t(k)].notes.size()))return fail("ensemble MIDI count");
        }
        previewCancel.store(true);if(renderPhraseEnsemble(parts,7,120.,previewCancel))return fail("ensemble cancellation");previewCancel.store(false);
        if(renderPhraseEnsemble(parts,0,120.,previewCancel)||renderPhraseEnsemble(parts,8,120.,previewCancel))return fail("ensemble invalid mask");
        parts[0]={};if(renderPhraseEnsemble(parts,7,120.,previewCancel))return fail("ensemble invalid part");
    }
    elapsedMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-beginEnsemble).count();
    std::printf("MUSES ENSEMBLE: %d PCM renders, 3 multitrack MIDI round trips, cancellation; elapsed_ms=%.3f peak_single_pcm_bytes=%zu; physical playback not tested\n",ensembleChecks,elapsedMs,maxBuffer);
    // Real sample blocks drive acoustic shapes. These are test signals,
    // not phoneme ground truth or a physical playback test.
    juce::AudioBuffer<float> pcm(2,960);
    juce::AudioSourceChannelInfo block(&pcm,0,960);
    const std::array<double,5> levels{{0.,.008,.2,.2,.2}};
    const std::array<double,5> frequencies{{200.,200.,2000.,200.,10000.}};
    const std::array<Viseme,5> expected{{Viseme::Rest,Viseme::Closed,Viseme::Open,Viseme::Rounded,Viseme::Spread}};
    for(size_t n=0;n<expected.size();++n){
        for(int ch=0;ch<2;++ch)for(int i=0;i<960;++i)
            pcm.setSample(ch,i,float(levels[n]*std::sin(6.283185307179586*frequencies[n]*i/48000.)));
        const auto cue=measureSpeechBlock(block);
        if(cue.shape!=expected[n])return fail("acoustic mouth classification");
        const auto packed=unpackMouth(packMouth(cue));
        if(packed.shape!=cue.shape||std::abs(packed.envelope-cue.envelope)>2.e-5f)return fail("atomic cue encoding");
    }
    int freshnessChecks=0;
    for(auto shape:expected)for(bool playing:{false,true})for(bool reduced:{false,true})
        for(double age:{-.01,0.,.1,.25,.251,1.,std::numeric_limits<double>::quiet_NaN()}){
            const auto cue=freshMouth({.65f,shape},playing,age,reduced);
            const bool fresh=playing&&!reduced&&std::isfinite(age)&&age>=0.&&age<=.25;
            if(cue.shape!=(fresh?shape:Viseme::Rest)||cue.envelope!=(fresh?.65f:0.f))return fail("stale cue gate");
            ++freshnessChecks;
        }
    juce::AudioDeviceManager device;VoiceEngine voice(device);
    LocalSettingsPanel localSettings(LocalPreferences{});
    localSettings.setSize(550,490);
    for(int i=0;i<localSettings.getNumChildComponents();++i){
        const auto* child=localSettings.getChildComponent(i);
        if(!localSettings.getLocalBounds().contains(child->getBounds())||child->getBounds().isEmpty())return fail("local settings bounds");
        for(int j=i+1;j<localSettings.getNumChildComponents();++j)
            if(child->getBounds().intersects(localSettings.getChildComponent(j)->getBounds()))return fail("local settings overlap");
    }
    if(!localSettings.createComponentSnapshot(localSettings.getLocalBounds(),true,1.f).isValid())return fail("native local settings render");
    DialoguePanel panel(voice,[&]{return ctx;},[]{return true;},[]{return true;});
    panel.configure(Muse::Pulse,100,utf8("Quel rythme ?"));
    for(auto size:std::array<std::array<int,2>,3>{{{{480,460}},{{560,540}},{{760,650}}}}){
        panel.setSize(size[0],size[1]);
        for(int i=0;i<panel.getNumChildComponents();++i){
            auto* child=panel.getChildComponent(i);if(!child->isVisible())continue;
            if(child->getBounds().isEmpty()||!panel.getLocalBounds().contains(child->getBounds()))return fail("dialogue geometry");
            for(int j=i+1;j<panel.getNumChildComponents();++j){auto* other=panel.getChildComponent(j);if(other->isVisible()&&child->getBounds().intersects(other->getBounds()))return fail("dialogue overlap");}
        }
        if(!panel.createComponentSnapshot(panel.getLocalBounds(),true,1.f).isValid())return fail("native dialogue snapshot");
    }
    juce::ToggleButton* group=nullptr;
    for(int i=0;i<panel.getNumChildComponents();++i)if(auto* b=dynamic_cast<juce::ToggleButton*>(panel.getChildComponent(i)))group=b;
    if(!group)return fail("collective control");
    group->setToggleState(true,juce::dontSendNotification);group->onClick();
    for(auto size:std::array<std::array<int,2>,3>{{{{480,460}},{{560,540}},{{760,650}}}}){
        panel.setSize(size[0],size[1]);
        for(int i=0;i<panel.getNumChildComponents();++i){
            auto* a=panel.getChildComponent(i);if(!a->isVisible())continue;
            if(a->getBounds().isEmpty()||!panel.getLocalBounds().contains(a->getBounds()))return fail("collective geometry");
            for(int j=i+1;j<panel.getNumChildComponents();++j){auto* b=panel.getChildComponent(j);if(b->isVisible()&&a->getBounds().intersects(b->getBounds()))return fail("collective overlap");}
        }
        if(!panel.createComponentSnapshot(panel.getLocalBounds(),true,1.f).isValid())return fail("collective snapshot");
    }
    int avatarFrames=0;
    std::size_t peakImageBytes=0;
    const auto start=std::chrono::steady_clock::now();const auto cpu=std::clock();
    for(auto id:identities)for(float scale:{.75f,1.f,1.25f}){
        juce::Image rest(juce::Image::ARGB,juce::roundToInt(104*scale),juce::roundToInt(104*scale),true);
        {juce::Graphics g(rest);g.addTransform(juce::AffineTransform::scale(scale));
            drawMuseAvatar(g,{0,0,104,104},id.id,{},facePose(id.id,Activity::Idle,{},true));}
        ++avatarFrames;
        for(auto shape:{Viseme::Open,Viseme::Rounded,Viseme::Spread}){
            juce::Image image(juce::Image::ARGB,rest.getWidth(),rest.getHeight(),true);
            {juce::Graphics g(image);g.addTransform(juce::AffineTransform::scale(scale));
                drawMuseAvatar(g,{0,0,104,104},id.id,{},facePose(id.id,Activity::Speaking,{},false,{id.id,true,.8,0.}),{.8f,shape});}
            int changed=0;
            for(int y=int(58*scale);y<int(66*scale);++y)for(int x=int(39*scale);x<int(65*scale);++x)
                if(image.getPixelAt(x,y)!=rest.getPixelAt(x,y))++changed;
            if(changed==0)return fail("visible mouth motion");
            peakImageBytes=std::max(peakImageBytes,size_t(image.getWidth())*size_t(image.getHeight())*4);
            ++avatarFrames;
        }
    }
    // Stop command must not leave the voice/telemetry active even if a
    // synthesis job is unavailable or cancelled before device playback.
    voice.start(Muse::Pulse,100,utf8("Test de la parole."));
    voice.stop();const auto stopped=voice.poll();
    if(stopped.playing||stopped.preparing||stopped.envelope!=0.||stopped.viseme!=Viseme::Rest)return fail("voice stop clears telemetry");
    std::printf("MUSES LIP: 5 PCM shapes, %d freshness cases, %d avatar frames, elapsed_ms=%.3f process_cpu_ms=%.3f max_avatar_image_bytes=%zu; phonetic alignment and physical speech not tested\n",
        freshnessChecks,avatarFrames,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(),1000.*double(std::clock()-cpu)/CLOCKS_PER_SEC,peakImageBytes);
    if(avatarFrames!=60||freshnessChecks!=140)return fail("lip qualification inventory");
    std::printf("MUSES DIALOGUE: 5 isolated histories, 8 turns each, read-only context, JSON response validation, cancellation and 3 native layouts passed; actual local model inference and reply audio not tested\n");
    return true;
}
}
