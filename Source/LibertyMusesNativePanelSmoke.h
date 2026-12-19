#pragma once
#include "LibertyMusesPanel.h"
#include "LibertyMusesPreviewRender.h"
#include "LibertyMusesNativeKitRender.h"
#include "LibertyMusesPreviewWorker.h"
#include "LibertyMusesStepGridBridge.h"
#include <thread>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <array>
namespace liberty::muses {
// Offscreen qualification of the actual JUCE panel, not a surrogate model.
// Invoked on the message thread before audio or project initialization.
inline bool runNativePanelSmoke()
{
    // Callback state and kit must outlive the panel, including early-return failures.
    int renderedPreviews=0,stoppedPreviews=0;bool running=false;float lastPeak=0.f;
    LibertyDrumSampler kit;
    int insertionRequests=0;Groove requested;
    Panel panel;
    panel.setPreviewCallbacks([&](const Groove& groove,double bpm){auto pcm=renderPulsePreview(groove,bpm);lastPeak=0.f;for(auto x:pcm){if(!std::isfinite(x))return false;lastPeak=std::max(lastPeak,std::abs(x));}if(pcm.size()!=352800||lastPeak<.01f||lastPeak>.70001f||pcm.back()!=0.f)return false;++renderedPreviews;running=true;return true;},[&]{++stoppedPreviews;running=false;},[&]{return running;});
    panel.setAnimationPreference([] { return false; });
    auto fail=[](const char* reason){std::fprintf(stderr,"MUSES UI: %s\n",reason);return false;};
    auto button=[&](const juce::String& name)->juce::Button* {
        for(int i=0;i<panel.getNumChildComponents();++i)
            if(auto* b=dynamic_cast<juce::Button*>(panel.getChildComponent(i)))
                if(b->getButtonText()==name)return b;
        return nullptr;
    };
    auto click=[&](const juce::String& name){
        auto* b=button(name);
        if(!b||!b->isVisible()||!b->isEnabled()||!b->onClick)return false;
        b->onClick();
        return true;
    };
    auto checkLayout=[&](int expected){
        int visible=0;
        for(int i=0;i<panel.getNumChildComponents();++i){
            auto* a=panel.getChildComponent(i);
            if(!a->isVisible())continue;
            ++visible;
            const auto ar=a->getBounds();
            if(ar.isEmpty()||!panel.getLocalBounds().contains(ar))return false;
            for(int j=i+1;j<panel.getNumChildComponents();++j){
                auto* d=panel.getChildComponent(j);
                if(d->isVisible()&&ar.intersects(d->getBounds()))return false;
            }
        }
        return visible==expected;
    };
    juce::ComboBox* style=nullptr;
    juce::ComboBox* variant=nullptr;
    int sliders=0;
    juce::Slider* previewLevel=nullptr;
    for(int i=0;i<panel.getNumChildComponents();++i){
        auto* child=panel.getChildComponent(i);
        if(auto* combo=dynamic_cast<juce::ComboBox*>(child)){
            if(combo->getNumItems()==8)style=combo;
            else if(combo->getNumItems()==3)variant=combo;
        }
        if(auto* slider=dynamic_cast<juce::Slider*>(child)){
            if(slider->getMinimum()!=0||slider->getMaximum()!=100)return fail("slider range");
            ++sliders;
            if(slider->getTooltip().startsWith(juce::String::fromUTF8("Niveau de préécoute"))){
                if(previewLevel)return fail("duplicate preview level");
                previewLevel=slider;
            }
        }
    }
    if(!style||!variant||sliders!=3||!previewLevel||previewLevel->isVisible()||previewLevel->getValue()!=100.)return fail("PULSE control inventory (energy, humanisation, preview level)");
    constexpr std::array<std::array<int,2>,3> sizes{{{{330,565}},{{440,600}},{{640,820}}}};
    constexpr std::array<float,3> scales{{.75f,1.f,1.25f}};
    const auto start=std::chrono::steady_clock::now();
    const auto cpuStart=std::clock();
    int frames=0, layouts=0, proposals=0;
    std::size_t peakImageBytes=0;
    for(auto size:sizes){
        panel.setSize(size[0],size[1]);
        for(auto id:identities){
            if(!click(juce::String::fromUTF8(id.name.data(),int(id.name.size()))))return fail("assistant selection");
            if(!checkLayout(id.id==Muse::Pulse?15:6))return fail("visible controls overlap or escape panel");
            ++layouts;
            if(id.id==Muse::Pulse){
                for(int v=1;v<=3;++v){
                    variant->setSelectedId(v,juce::dontSendNotification);
                    if(!variant->onChange)return fail("missing variation callback");
                    variant->onChange();
                    // A/B/C now retain the three proposals from the previous generation.
                    if(!click(juce::String::fromUTF8("Générer le groove MIDI")))return fail("generate callback");
                    auto* groove=panel.getCurrentProposal();
                    if(!groove||groove->notes.empty())return fail("no actual MIDI proposal");
                    ++proposals;
                    if(!click(juce::String::fromUTF8("Écouter"))||!running)return fail("preview PCM or callback");
                    if(!click(juce::String::fromUTF8("Arrêter"))||running)return fail("preview stop");
                }
            }else if(panel.getCurrentProposal())return fail("PULSE proposal exposed by other assistant");
            for(float scale:scales){
                auto image=panel.createComponentSnapshot(panel.getLocalBounds(),true,scale);
                if(!image.isValid()||image.getWidth()<=0||image.getHeight()<=0)return fail("invalid rendered image");
                const auto expectedWidth=juce::roundToInt(size[0]*scale);
                const auto expectedHeight=juce::roundToInt(size[1]*scale);
                if(std::abs(image.getWidth()-expectedWidth)>1||std::abs(image.getHeight()-expectedHeight)>1)return fail("snapshot scale");
                const auto corner=image.getPixelAt(0,0);
                if(corner.getAlpha()!=255||corner.getRed()!=0x10||corner.getGreen()!=0x18||corner.getBlue()!=0x21)return fail("OBSIDIAN background");
                // Look for colored foreground within the avatar area.
                int colored=0;
                for(int y=int(88*scale);y<std::min(image.getHeight(),int(192*scale));y+=2)
                    for(int x=std::max(0,int((size[0]/2-52)*scale));x<std::min(image.getWidth(),int((size[0]/2+52)*scale));x+=2){
                        auto pixel=image.getPixelAt(x,y);
                        const int hi=std::max({int(pixel.getRed()),int(pixel.getGreen()),int(pixel.getBlue())});
                        const int lo=std::min({int(pixel.getRed()),int(pixel.getGreen()),int(pixel.getBlue())});
                        if(hi>100&&hi-lo>25)++colored;
                    }
                if(colored<10)return fail("missing avatar foreground");
                peakImageBytes=std::max(peakImageBytes,std::size_t(image.getWidth())*std::size_t(image.getHeight())*4);
                ++frames;
            }
        }
    }
    panel.setSize(299,519);
    if(!checkLayout(0))return fail("undersized fallback");
    ++layouts;
    panel.setWindowActive(false);
    const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    const auto cpuEnd=std::clock();
    const double cpuMs=cpuStart!=std::clock_t(-1)&&cpuEnd!=std::clock_t(-1)?1000.*double(cpuEnd-cpuStart)/CLOCKS_PER_SEC:-1.;
    std::printf("MUSES UI: %d layouts, %d rendered frames, %d PULSE proposals; elapsed_ms=%.3f process_cpu_ms=%.3f max_image_buffer_estimate_bytes=%zu\n",layouts,frames,proposals,ms,cpuMs,peakImageBytes);
    std::printf("MUSES PCM: %d rendered previews, %d stops, last peak=%.4f\n",renderedPreviews,stoppedPreviews,lastPeak);
    kit.prepare(previewRate);
    if(!kit.loadFactoryKit(0))return fail("factory kit fixture");
    kit.setPadPan(0,-.7f);kit.setPadGain(0,.8f);
    auto before=kit.createKitXml()->toString();
    int kitRenders=0;
    for(int v=0;v<3;++v){
        auto groove=generateGroove(Style::Rock,Variation(v),65,20,123);
        auto pcm=renderProjectKitPreview(kit,groove,120.);
        if(pcm.getNumChannels()!=2||pcm.getNumSamples()!=352800||pcm.getMagnitude(0,pcm.getNumSamples())<=.001f||pcm.getMagnitude(0,pcm.getNumSamples())>.70001f)return fail("native kit PCM");
        if(pcm.getSample(0,pcm.getNumSamples()-1)!=0.f||pcm.getSample(1,pcm.getNumSamples()-1)!=0.f)return fail("native kit fade");
        ++kitRenders;
    }
    if(before!=kit.createKitXml()->toString())return fail("source kit mutated");
    bool rejected=false;try{(void)renderProjectKitPreview(kit,generateGroove(Style::Afro,Variation::Essential,65,20,123),120.);}catch(const std::exception&){rejected=true;}
    if(!rejected)return fail("unmapped GM 64");
    float appliedGain=-1.f;
    panel.setKitPreviewCallbacks([&](const Groove& g,double bpm){auto pcm=renderProjectKitPreview(kit,g,bpm);running=pcm.getNumSamples()>0;return juce::String();},[&](float gain){appliedGain=gain;},[]{return .5;});
    panel.setSize(330,610);if(!click("PULSE")||!checkLayout(17)||!previewLevel->isVisible()||!previewLevel->onValueChange)return fail("kit controls layout");
    for(int value:{0,50,100}){
        previewLevel->setValue(value,juce::dontSendNotification);previewLevel->onValueChange();
        if(std::abs(appliedGain-float(value)*.0035f)>1.e-6f)return fail("preview level callback");
    }
    auto* toggle=dynamic_cast<juce::ToggleButton*>(button("Kit du projet"));
    if(!toggle)return fail("kit source toggle");
    toggle->setToggleState(true,juce::dontSendNotification);if(toggle->onClick)toggle->onClick();
    style->setSelectedId(2,juce::dontSendNotification);style->onChange();
    if(!click(juce::String::fromUTF8("Générer le groove MIDI"))||!click(juce::String::fromUTF8("Écouter"))||!running)return fail("kit audition action");
    if(!click(juce::String::fromUTF8("Arrêter"))||running)return fail("kit stop action");
    panel.setInsertRequest([&](Groove groove,juce::Component& anchor){if(anchor.isVisible()){requested=std::move(groove);++insertionRequests;}});
    panel.setSize(330,610);
    auto* insertion=button(juce::String::fromUTF8("Insérer dans l’ARRANGER"));
    if(!insertion||!insertion->isVisible()||!checkLayout(18)||!insertion->isEnabled())return fail("insertion control layout");
    const auto* proposal=panel.getCurrentProposal();
    if(!proposal||!click(juce::String::fromUTF8("Insérer dans l’ARRANGER"))||insertionRequests!=1||requested.notes.size()!=proposal->notes.size())return fail("insertion request snapshot");
    for(size_t i=0;i<requested.notes.size();++i){
        const auto a=requested.notes[i],b=proposal->notes[i];
        if(a.tick!=b.tick||a.duration!=b.duration||a.pitch!=b.pitch||a.velocity!=b.velocity)return fail("insertion snapshot contents");
    }
    variant->setSelectedId(1,juce::dontSendNotification);variant->onChange();
    if(!insertion->isEnabled()||insertionRequests!=1||!panel.getCurrentProposal())return fail("A/B/C retained proposal");
    const auto aCopy=*panel.getCurrentProposal();
    variant->setSelectedId(3,juce::dontSendNotification);variant->onChange();
    variant->setSelectedId(1,juce::dontSendNotification);variant->onChange();
    const auto* restored=panel.getCurrentProposal();
    if(!restored||restored->notes.size()!=aCopy.notes.size())return fail("A/B/C return");
    for(size_t i=0;i<aCopy.notes.size();++i){const auto a=aCopy.notes[i],z=restored->notes[i];if(a.tick!=z.tick||a.pitch!=z.pitch||a.velocity!=z.velocity||a.duration!=z.duration)return fail("A/B/C exact return");}
    style->setSelectedId(3,juce::dontSendNotification);style->onChange();
    if(insertion->isEnabled()||panel.getCurrentProposal())return fail("invalidation after style change");
    if(!click("LUMA")||insertion->isVisible()||!checkLayout(6))return fail("insertion visible outside PULSE");
    std::printf("MUSES KIT: %d independent stereo renders, source state preserved, unmapped GM 64 rejected\n",kitRenders);
    std::printf("MUSES INTERACTIVE ARRANGER: explicit request and snapshot, no automatic insertion, 18 control layout passed\n");
    // Qualify actual native lossless Step Sequencer projection at 64 steps.
    int gridChecks=0,gridAccepted=0,gridRejected=0;
    for(int s=0;s<7;++s)for(int v=0;v<3;++v)for(int seed=1;seed<=8;++seed){
        const auto straight=generateGroove(Style(s),Variation(v),65,0,static_cast<std::uint32_t>(seed));
        const auto plan=prepareProjectKitGroove(kit,straight,120.);
        LibertyPolyphonicGrid projected;
        if(!plan||!projectMusesStepGrid(plan,240,projected)||projected.stepCount!=64||projected.cycleTicks()!=15360)return fail("straight PULSE grid round trip");
        for(const auto& lane:projected.lanes)if(lane.steps!=64)return fail("PULSE lane cycle length");
        ++gridChecks;++gridAccepted;
        auto shifted=straight;shifted.notes.front().tick+=1;
        const auto altered=prepareProjectKitGroove(kit,shifted,120.);
        const auto beforeGrid=projected.render();
        if(!altered||projectMusesStepGrid(altered,240,projected))return fail("lossy grid import accepted");
        const auto afterGrid=projected.render();
        if(afterGrid.size()!=beforeGrid.size())return fail("rejected grid changed");
        for(size_t i=0;i<beforeGrid.size();++i){
            const auto& a=beforeGrid[i];const auto& z=afterGrid[i];
            if(a.startTick!=z.startTick||a.lengthTicks!=z.lengthTicks||a.pitch!=z.pitch||a.velocity!=z.velocity||a.channel!=z.channel)return fail("rejected grid changed notes");
        }
        ++gridChecks;++gridRejected;
    }
    std::printf("MUSES STEP SEQ: %d lossless projections, %d rejected off-grid imports, %d total\\n",gridAccepted,gridRejected,gridChecks);
    // Real JUCE snapshots, all 5 identities and 5 non-voice states.
    // Reduced motion is deterministic: the static expression remains visible.
    panel.setSize(440,650);
    int expressiveFrames=0;
    std::size_t expressionImageBytes=0;
    const auto expressionStart=std::chrono::steady_clock::now();
    const auto expressionCpu=std::clock();
    for(auto id:identities){
        if(!click(juce::String::fromUTF8(id.name.data(),int(id.name.size()))))return fail("expression selection");
        for(float scale:scales){
            panel.setActivity(Activity::Idle);
            auto idle=panel.createComponentSnapshot(panel.getLocalBounds(),true,scale);
            if(!idle.isValid())return fail("idle face snapshot");
            ++expressiveFrames;
            for(auto activity:{Activity::Listening,Activity::Thinking,Activity::Producing,Activity::Satisfied}){
                panel.setActivity(activity);
                auto image=panel.createComponentSnapshot(panel.getLocalBounds(),true,scale);
                if(!image.isValid())return fail("expressive face snapshot");
                int changed=0;
                for(int y=int(123*scale);y<int(158*scale);++y)
                    for(int x=int(196*scale);x<int(244*scale);++x)
                        if(image.getPixelAt(x,y)!=idle.getPixelAt(x,y))++changed;
                if(changed==0)return fail("static expression identical to idle");
                expressionImageBytes=std::max(expressionImageBytes,std::size_t(image.getWidth())*std::size_t(image.getHeight())*4);
                ++expressiveFrames;
            }
        }
        panel.setActivity(Activity::Idle);
    }
    const double expressionMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-expressionStart).count();
    const double expressionCpuMs=1000.*double(std::clock()-expressionCpu)/CLOCKS_PER_SEC;
    std::printf("MUSES EXPRESSIVE: %d native frames, elapsed_ms=%.3f process_cpu_ms=%.3f max_single_image_bytes=%zu\\n",expressiveFrames,expressionMs,expressionCpuMs,expressionImageBytes);
    if(expressiveFrames!=75)return fail("expressive frame inventory");
    PreviewWorker worker;
    auto wait=[&]()->std::optional<PreviewWorker::Result>{
        const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        while(std::chrono::steady_clock::now()<limit){
            if(auto result=worker.poll())return result;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return {};
    };
    const auto groove=generateGroove(Style::Rock,Variation::Essential,65,20,123);
    // Rapid replacement of requests; only the last generation can publish.
    for(int i=0;i<120;++i)
        worker.request(generateGroove(Style::Rock,Variation(i%3),65,20,123),60.+i%120);
    worker.request(groove,180.);
    auto newest=wait();
    if(!newest||!newest->audio||newest->audio->getNumSamples()!=235200||newest->error.isNotEmpty())return fail("latest background render");
    worker.request(groove,120.);
    worker.cancel();
    if(worker.busy())return fail("cancel background render");
    worker.request(groove,120.,kit.cloneForTrack(previewRate));
    auto rendered=wait();
    if(!rendered||!rendered->audio||rendered->audio->getNumSamples()!=352800||rendered->audio->getMagnitude(0,352800)<=.001f)return fail("background native kit render");
    if(kit.createKitXml()->toString()!=before)return fail("background source kit changed");
    const auto renderMs=rendered->elapsedMs;
    const auto renderBytes=static_cast<long long>(rendered->audio->getNumSamples())*rendered->audio->getNumChannels()*sizeof(float);
    worker.request(groove,0.);
    auto invalid=wait();
    if(!invalid||invalid->audio||invalid->error.isEmpty())return fail("background error propagation");
    std::printf("MUSES LIVE: retained A/B/C, newest request only, cancellation, kit PCM and error propagation; kit_render_ms=%.3f output_bytes=%lld\n",renderMs,renderBytes);
    // Each non-PULSE tab routes to its own native tool, not a decorative avatar.
    int specialistCalls=0;Muse lastSpecialist=Muse::Pulse;
    panel.setSpecialistRequest([&](Muse m){++specialistCalls;lastSpecialist=m;});
    panel.setTransportSnapshot({120.,0.,false});panel.setSize(440,760);
    for(auto id:identities){
        if(!click(juce::String::fromUTF8(id.name.data(),int(id.name.size()))))return fail("specialist select");
        if(id.id==Muse::Pulse)continue;
        if(!checkLayout(7)||!click(specialistAction(id.id))||lastSpecialist!=id.id)return fail("native specialist action routing");
    }
    if(specialistCalls!=4)return fail("four specialist actions");
    panel.setSpecialistRequest({});
    ProjectFacts facts;facts.clip.available=true;facts.clip.notes=12;facts.clip.offGrid=3;
    if(!lumaLesson(facts,1).contains("12")||!lumaLesson(facts,1).contains("3")||
       lumaLesson(facts,1)==lumaLesson({},1))return fail("LUMA context lesson");
    std::atomic<bool> cancelPatch{false};std::array<double,4> energy{};
    for(int k=0;k<4;++k){
        auto pcm=renderNexusPatch(k,70,cancelPatch);
        if(!pcm||pcm->getNumSamples()!=88200||pcm->getNumChannels()!=2)return fail("NEXUS patch render");
        for(int n=0;n<pcm->getNumSamples();++n){const auto x=pcm->getSample(0,n);if(!std::isfinite(x)||std::abs(x)>.551f||x!=pcm->getSample(1,n))return fail("NEXUS PCM bounds");energy[size_t(k)]+=x*x;}
        if(energy[size_t(k)]<1.||pcm->getSample(0,0)!=0.f||pcm->getSample(0,88199)!=0.f)return fail("NEXUS silent or envelope");
    }
    for(size_t i=0;i<energy.size();++i)for(size_t j=0;j<i;++j)if(std::abs(energy[i]-energy[j])<.001)return fail("NEXUS distinct patch output");
    cancelPatch.store(true);if(renderNexusPatch(0,60,cancelPatch)||renderNexusPatch(-1,60,cancelPatch))return fail("NEXUS cancellation");
    std::printf("MUSES SPECIALISTS: four native actions, contextual LUMA and four NEXUS PCM patches passed\n");
    return layouts==16&&frames==45&&proposals==9&&renderedPreviews==9&&stoppedPreviews==10&&kitRenders==3;
}
}
