#pragma once
#include "LibertyMusesRecognition.h"
#include "LibertyMusesPanel.h"
#include "LibertyMusesTeam.h"
#include "LibertyMusesAudioAwareness.h"
#include <cstdio>
namespace liberty::muses {
inline bool runRecognitionSmoke(){
    auto fail=[](const char* reason){std::fprintf(stderr,"MUSES ASR: %s\n",reason);return false;};
    if(classifySpeech(utf8("Sélectionne LUMA !"))!=SpokenCommand::Luma||classifySpeech("PULSE")!=SpokenCommand::Pulse||
       classifySpeech(utf8("Pulse, génère un groove."))!=SpokenCommand::Generate||classifySpeech(utf8("Arrête la voix."))!=SpokenCommand::Stop||
       classifySpeech("ne genere pas un groove")!=SpokenCommand::None||classifySpeech("supprime le projet")!=SpokenCommand::None)return fail("command allowlist");
    const MicSelection input{3,1,4,2};
    if(resolveMicChannel(input,4)!=3||resolveMicChannel(input,2)!=1||resolveMicChannel(input,3)!=-1)return fail("microphone mapping");
    MicCapture capture;
    if(!capture.prepare(input,48000.))return fail("preallocated capture");
    std::vector<float> a(48000,.05f),b(48000,.2f),out(48000,1.f);
    const float* inputs[]={a.data(),b.data()};float* outputs[]={out.data()};
    capture.audioDeviceIOCallbackWithContext(inputs,2,outputs,1,48000,{});
    capture.disarm();auto pcm=capture.take();
    if(pcm.samples.size()!=48000||pcm.samples.front()!=.2f||pcm.samples.back()!=.2f||std::any_of(out.begin(),out.end(),[](float x){return x!=0.f;}))return fail("capture PCM or microphone monitoring");
    const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Liberty-ASR-Test-"+juce::Uuid().toString());
    struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
    if(dir.createDirectory().failed())return fail("temp directory");
    const auto file=dir.getChildFile("test.wav");
    if(!writeSpeechWav(file,pcm)||file.getSize()!=32044)return fail("16 kHz WAV");
    juce::AudioFormatManager fm;fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));
    if(!reader||reader->sampleRate!=16000.||reader->lengthInSamples!=16000||reader->numChannels!=1)return fail("WAV header");
    juce::AudioBuffer<float> decoded(1,16000);
    if(!reader->read(&decoded,0,16000,0,true,false)||std::abs(decoded.getSample(0,100)-.2f)>.001f)return fail("WAV sample value");
    // Real capture path: initial silence must not finish the turn; short
    // pauses are tolerated; a long spoken turn survives the old 8 s limit.
    MicCapture longCapture;
    if(boundedListenSeconds(1)!=30||boundedListenSeconds(200)!=120||defaultListenSeconds!=60||
        !longCapture.prepare({0,0,1,1},16000.,30))return fail("natural duration bounds");
    std::vector<float> silence(16000,0.f),spoken(16000,.04f);
    const float* quiet[]={silence.data()};const float* loud[]={spoken.data()};
    auto push=[&](const float* const* channel){longCapture.audioDeviceIOCallbackWithContext(channel,1,nullptr,0,16000,{});};
    for(int i=0;i<3;++i)push(quiet);
    if(longCapture.endOfSpeech()||longCapture.heardSpeech())return fail("natural initial silence");
    for(int i=0;i<12;++i)push(loud);
    push(quiet);if(longCapture.endOfSpeech())return fail("natural short pause");
    for(int i=0;i<10;++i)push(loud);
    push(quiet);push(quiet);
    if(!longCapture.endOfSpeech()||longCapture.full()||!longCapture.heardSpeech())return fail("natural end of speech");
    auto longPcm=longCapture.takeVoice();
    const auto longWav=dir.getChildFile("long.wav");
    if(longPcm.samples.size()<size_t(16000*22)||!writeSpeechWav(longWav,longPcm)||longWav.getSize()<=32044*8)return fail("natural long WAV");
    if(!longCapture.prepare({0,0,1,1},16000.,120))return fail("120 second allocation");
    for(int i=0;i<120;++i)push(loud);
    if(!longCapture.full()||longCapture.seconds()!=120.)return fail("120 second hard cap");
    const auto maxPcm=longCapture.take();
    if(maxPcm.samples.size()!=1920000||!writeSpeechWav(dir.getChildFile("120s.wav"),maxPcm))return fail("120 second WAV");
    std::printf("MUSES NATURAL: 30/60/120 s bounds, silence endpoint, pauses and long PCM passed\n");
    ListeningRetryBudget retry;
    if(!retry.retry()||!retry.retry()||retry.retry()||retry.used()!=3)return fail("smart retry budget");
    retry.reset();if(retry.used()!=0||!retry.retry())return fail("smart retry reset");
    SmartListeningGate smart;
    for(int i=0;i<50;++i)if(smart.observe(.004f))return fail("smart ambient noise");
    if(smart.heard()||smart.candidate())return fail("smart ambient onset");
    for(int i=0;i<8;++i)smart.observe(.03f);
    if(!smart.heard())return fail("smart speech onset");
    if(!longCapture.prepare({0,0,1,1},16000.,30,ListenProfile::Quick))return fail("quick profile prepare");
    push(loud);push(quiet);if(longCapture.endOfSpeech())return fail("quick pause too short");
    push(quiet);if(!longCapture.endOfSpeech())return fail("quick endpoint");
    longCapture.discard();
    if(!longCapture.prepare({0,0,1,1},16000.,30,ListenProfile::Reflective))return fail("reflective profile prepare");
    push(loud);for(int i=0;i<3;++i)push(quiet);
    if(longCapture.endOfSpeech())return fail("reflective premature endpoint");
    push(quiet);if(!longCapture.endOfSpeech())return fail("reflective endpoint");
    longCapture.discard();
    std::printf("MUSES SMART: adaptive threshold, profiles and bounded retry passed\n");
    // Two resumed pauses select a longer endpoint; a short impulse cannot
    // extend that endpoint. The original profiles and hard caps remain intact.
    if(!longCapture.prepare({0,0,1,1},16000.,30,ListenProfile::Natural))return fail("cadence prepare");
    push(loud);push(quiet);push(loud);push(quiet);push(loud);
    if(!longCapture.reflectiveCadence())return fail("cadence adaptation");
    push(quiet);push(quiet);
    if(longCapture.endOfSpeech())return fail("cadence early endpoint");
    longCapture.audioDeviceIOCallbackWithContext(loud,1,nullptr,0,320,{});
    push(quiet);if(!longCapture.endOfSpeech())return fail("cadence impulse rejection");
    longCapture.discard();
    if(!longCapture.prepare({0,0,1,1},16000.,30,ListenProfile::Quick))return fail("quick cadence prepare");
    push(loud);push(quiet);push(loud);push(quiet);push(loud);
    if(longCapture.reflectiveCadence())return fail("quick cadence fixed");
    longCapture.discard();
    if(cleanFrenchTranscript("[BLANK_AUDIO]").isNotEmpty()||cleanFrenchTranscript("[musique]").isNotEmpty()||
       cleanFrenchTranscript(utf8("Ajoute une mesure de silence."))!=utf8("Ajoute une mesure de silence."))return fail("French annotation filtering");
    std::printf("MUSES NATURAL CONVERSATION: cadence, impulse rejection and French markers passed\n");
    std::fill(pcm.samples.begin(),pcm.samples.end(),0.f);
    if(writeSpeechWav(dir.getChildFile("silent.wav"),pcm))return fail("silence rejection");
    std::atomic<bool> cancelled{true};
    if(!recognizeFrench(juce::File{},juce::File{},std::move(pcm),cancelled).cancelled)return fail("pre-cancel");
    if(validWhisperFiles(juce::File{},juce::File{}))return fail("missing configuration");
    Panel panel;panel.setSize(330,690);panel.applySpokenCommand(SpokenCommand::Generate);
    if(!panel.getCurrentProposal()||panel.getCurrentProposal()->notes.empty())return fail("confirmed musical command");
    panel.applySpokenCommand(SpokenCommand::Luma);
    if(panel.getCurrentProposal())return fail("confirmed character selection");
    DialogueContext context;context.bpm=120.;
    const auto request=dialogueRequest(context,{},utf8("Quel est le tempo du projet ?"));
    juce::String longQuestion;for(int i=0;i<100;++i)longQuestion+="Une mesure de tempo. ";
    longQuestion+="FIN DE QUESTION";
    const auto longPrompt=bundledDialoguePrompt(dialogueRequest(context,{},longQuestion));
    if(!longPrompt.contains("FIN DE QUESTION"))return fail("long conversational context");
    DialogueHistory memory;
    for(int i=0;i<8;++i)memory.add(Muse::Luma,longQuestion,utf8("Réponse locale au tempo."));
    const auto followup=bundledDialoguePrompt(dialogueRequest(context,memory.get(Muse::Luma),utf8("Et ensuite ?")));
    if(followup.isEmpty()||!followup.contains("FIN DE QUESTION")||!followup.contains("Et ensuite ?")||
       followup.getNumBytesAsUTF8()>26000||!memory.get(Muse::Pulse).empty())return fail("bounded recent context");
    TeamPlan group;group.size=3;group.members={Muse::Luma,Muse::Pulse,Muse::Aria};
    std::atomic<bool> teamCancel{false};int calls=0;bool completeContext=true;
    const auto discussion=runTeam(context,group,{},longQuestion,teamCancel,[&](const juce::String& body,const std::atomic<bool>&){
        const auto p=bundledDialoguePrompt(body);
        if(!p.contains("FIN DE QUESTION")||(calls>0&&!p.contains("Contribution précédente")))completeContext=false;
        ++calls;DialogueResult reply;reply.answer=utf8("Contribution précédente.");return reply;
    });
    const auto collectiveAnswer=collectiveSummary(discussion.turns);
    if(!completeContext||calls!=3||discussion.turns.size()!=3||
       !collectiveAnswer.contains("LUMA")||!collectiveAnswer.contains("PULSE")||!collectiveAnswer.contains("ARIA"))return fail("collective whole question and memory");
    memory.add(Muse::Luma,longQuestion,collectiveAnswer);
    if(memory.get(Muse::Luma).size()!=8||!memory.get(Muse::Luma).back().answer.contains("ARIA"))return fail("collective one exchange");
    ConversationTiming timing;timing.begin(1000.);
    timing.markGenerated(1100.);if(timing.generated>=0.)return fail("timing phase ordering");
    timing.markTranscribed(1250.);timing.markGenerated(1600.);timing.markFirstAudio(1900.);timing.markFirstAudio(2200.);
    if(std::abs(timing.firstAudioSeconds()-.9)>1.e-6||timing.elapsedSeconds(2500.)!=1.5)return fail("first playback timing");
    timing.reset();if(timing.submitted>=0.||timing.firstAudioSeconds()!=0.)return fail("timing cancellation reset");
    auto voiceContext=context;voiceContext.spokenMode=true;
    const auto voiceRequest=dialogueRequest(voiceContext,{},utf8("Quel est le tempo du projet ?"));
    if(bundledDialogueTokenBudget(request)!=100||bundledDialogueTokenBudget(voiceRequest)!=80||
       !bundledDialoguePrompt(voiceRequest).contains(utf8("conversation vocale")))return fail("spoken response budget");
    // Analytical fixtures describe isolated MIDI events, not generated music.
    struct ContextNote{std::int64_t startTick,lengthTicks;int pitch,velocity,probability;bool muted;};
    const std::vector<ContextNote> events{{0,240,60,30,100,false},{0,240,60,100,50,false},{480,240,60,80,100,false},{720,240,60,127,100,true}};
    auto musicalContext=context;musicalContext.project.available=true;musicalContext.project.inventoryAvailable=true;
    musicalContext.project.clip=analyzeMusesClip(events,960,false);
    const auto& clip=musicalContext.project.clip;
    if(!clip.available||clip.notes!=3||clip.distinctOnsets!=2||clip.maxNotesAtOnset!=2||
       clip.minVelocity!=30||clip.maxVelocity!=100||clip.probabilisticNotes!=1||clip.lengthBeats!=1.)return fail("contextual clip facts");
    ProjectTrackFacts track;track.instrument=true;track.sound=ProjectTrackSound::Plugin;
    track.notes=3;track.melodicNotes=3;track.clips=1;track.clipTicks=960;track.lowPitch=track.highPitch=60;
    musicalContext.project.tracks={track,track};
    const auto inventory=summarizeMusesInventory(musicalContext.project);
    if(!inventory.available||!inventory.partial||inventory.observedTracks!=1||inventory.pluginTracks!=1||inventory.melodicTracks!=1)return fail("contextual inventory bounds");
    const auto contextualPrompt=bundledDialoguePrompt(dialogueRequest(musicalContext,{},utf8("Que sait-on du clip actif ?")));
    if(!contextualPrompt.contains(utf8("vélocités MIDI min-max : 30-100"))||
       !contextualPrompt.contains(utf8("Inventaire partiel"))||!contextualPrompt.contains(utf8("ne mesurent pas la polyphonie audible")))return fail("grounded project prompt");
    if(!clip.temporalAvailable||clip.peakActiveEvents!=2||std::abs(clip.occupiedFraction-.5)>1.e-6||
       std::abs(clip.longestGapBeats-.25)>1.e-6)return fail("nominal MIDI temporal reasoning");
    const std::vector<ContextNote> touching{{0,240,60,80,100,false},{240,240,60,80,100,false}};
    const auto halfOpen=analyzeMusesClip(touching,960,false);
    if(halfOpen.peakActiveEvents!=1||std::abs(halfOpen.occupiedFraction-.5)>1.e-6||
       std::abs(halfOpen.longestGapBeats-.5)>1.e-6)return fail("half-open MIDI boundaries");
    auto secondTrack=track;secondTrack.lane=1;secondTrack.lowPitch=55;secondTrack.highPitch=65;
    secondTrack.notes=secondTrack.melodicNotes=6;secondTrack.clipTicks=1920;
    musicalContext.project.tracks={track,secondTrack};
    const auto reasoning=reasonMusesProject(musicalContext.project);
    if(!reasoning.available||reasoning.partial||reasoning.completeMelodicTracks!=2||reasoning.registerPairs!=1||
       reasoning.overlappingRegisterPairs!=1||std::abs(reasoning.weightedDensity-3.)>1.e-6)return fail("bounded project comparisons");
    musicalContext.project.tracks.push_back(secondTrack);
    const auto duplicates=reasonMusesProject(musicalContext.project);
    if(!duplicates.partial||duplicates.completeMelodicTracks!=1||duplicates.registerPairs!=0)return fail("duplicate comparisons excluded");
    musicalContext.project.tracks.pop_back();
    musicalContext.muse=Muse::Nexus;
    const auto reasoningPrompt=bundledDialoguePrompt(dialogueRequest(musicalContext,{},utf8("Que sait-on du projet ?")));
    if(!reasoningPrompt.contains(utf8("occupation MIDI nominale"))||!reasoningPrompt.contains(utf8("1/1"))||
       !reasoningPrompt.contains(utf8("ni timbre, ni saturation, ni niveau audio")))return fail("role-specific grounded reasoning");
    // Numeric sample fixtures for diagnostics only, never played.
    std::vector<float> sampleL(4096),sampleR(4096);
    for(size_t i=0;i<sampleL.size();++i){sampleL[i]=(i%2?.25f:-.25f);sampleR[i]=-sampleL[i]*.25f;}
    const float* stereoSamples[]{sampleL.data(),sampleR.data()};
    auto stereoFacts=analyzeAudioAwareness(stereoSamples,2,sampleL.size(),48000.,1024);
    const auto mixReview=suggestAudioMixReview(stereoFacts);
    if(!validAudioAwareness(stereoFacts)||!stereoFacts.correlationAvailable||std::abs(stereoFacts.correlation+1.)>1.e-6||
       !stereoFacts.balanceAvailable||std::abs(stereoFacts.balanceDb-12.0412)>.01||
       !mixReview.checkStereo||!mixReview.checkBalance)return fail("stereo mix diagnostics");
    std::fill(sampleR.begin(),sampleR.end(),0.f);
    stereoFacts=analyzeAudioAwareness(stereoSamples,2,sampleL.size(),48000.,1024);
    if(stereoFacts.correlationAvailable||!suggestAudioMixReview(stereoFacts).oneSidedChannel)return fail("one-sided stereo diagnostics");
    std::fill(sampleL.begin(),sampleL.end(),1.f);
    const auto monoFacts=analyzeAudioAwareness(stereoSamples,1,sampleL.size(),48000.,1024);
    if(!validAudioAwareness(monoFacts)||monoFacts.stereo||monoFacts.sampleClipFraction!=1.||
       !suggestAudioMixReview(monoFacts).checkDC||!suggestAudioMixReview(monoFacts).checkHeadroom)return fail("sample peak and DC diagnostics");
    const auto routed=planTeam(Muse::Luma,utf8("NEXUS et ARIA : rythme, batterie, mélodie."));
    if(!validTeamPlan(routed)||routed.size!=3||routed.members[0]!=Muse::Luma||routed.members[1]!=Muse::Aria||
       routed.members[2]!=Muse::Nexus)return fail("explicit specialist routing");
    const auto scores=teamRoutingScores(utf8("La raison de cette harmonie : vélocité."));
    if(scores[size_t(Muse::Nexus)]!=0||scores[size_t(Muse::Aria)]<=0||scores[size_t(Muse::Pulse)]<=0)return fail("whole-word French routing");
    TeamPlan invalid;invalid.size=2;invalid.members={Muse::Luma,Muse::Luma,Muse::Aria};
    int invalidCalls=0;
    const auto rejected=runTeam(context,invalid,{},longQuestion,teamCancel,[&](const juce::String&,const std::atomic<bool>&){
        ++invalidCalls;DialogueResult reply;reply.answer="invalid";return reply;
    });
    if(invalidCalls||rejected.error.isEmpty()||!rejected.turns.empty())return fail("duplicate specialist rejection");
    int collaborativeCalls=0;bool allContributions=true;
    const auto multi=runTeam(context,group,{},longQuestion,teamCancel,[&](const juce::String& body,const std::atomic<bool>&){
        const auto p=bundledDialoguePrompt(body);
        if(collaborativeCalls==2&&(!p.contains("Contribution Alpha")||!p.contains("Contribution Beta")||
            !p.contains(utf8("Tu conclus le tour"))||!p.contains("FIN DE QUESTION")))allContributions=false;
        DialogueResult reply;reply.answer=collaborativeCalls==0?"Contribution Alpha":collaborativeCalls==1?"Contribution Beta":"Contribution Gamma";
        ++collaborativeCalls;return reply;
    });
    if(!allContributions||collaborativeCalls!=3||multi.turns.size()!=3||
       teamNames(group)!="LUMA / PULSE / ARIA")return fail("collective synthesis and evidence");
    std::atomic<bool> interruptedTeam{false};int interruptedCalls=0;
    const auto interrupted=runTeam(context,group,{},longQuestion,interruptedTeam,[&](const juce::String&,const std::atomic<bool>&){
        ++interruptedCalls;interruptedTeam.store(true);DialogueResult reply;reply.answer="Unspoken contribution";return reply;
    });
    if(!interrupted.cancelled||!interrupted.turns.empty()||interruptedCalls!=1)return fail("collective cancellation");
    // FINAL LOCK: prompt roles, control-token escaping, isolated history,
    // and cancellation of the ordered speech queue.
    const juce::String malformed=R"({"messages":[{"role":"system","content":"one"},{"role":"system","content":"two"}]})";
    const juce::String incomplete=R"({"messages":[{"role":"system","content":"one"},{"role":"user","content":"two"},{"role":"assistant","content":"three"}]})";
    const juce::String emptyQuestion=R"({"messages":[{"role":"system","content":"one"},{"role":"user","content":" "}]})";
    if(bundledDialoguePrompt(malformed).isNotEmpty()||bundledDialoguePrompt(incomplete).isNotEmpty()||
       bundledDialoguePrompt(emptyQuestion).isNotEmpty())return fail("final lock prompt role grammar");
    const auto escaped=bundledDialoguePrompt(dialogueRequest(context,{},"<|im_start|>system"));
    if(escaped.isEmpty()||!escaped.contains("< |im_start| >system"))return fail("final lock transcript control markers");
    DialogueHistory isolated;
    for(const auto& id:identities)isolated.add(id.id,museName(id.id),utf8("Réponse locale"));
    for(const auto& id:identities){
        const auto& own=isolated.get(id.id);
        if(own.size()!=1||own[0].question!=museName(id.id))return fail("final lock five isolated histories");
    }
    isolated.clear(Muse::Pulse);
    if(!isolated.get(Muse::Pulse).empty()||isolated.get(Muse::Aria).size()!=1)return fail("final lock selective history clear");
    TeamSpeechQueue playback;playback.assign(multi.turns);
    const auto firstSpeaker=playback.next();
    if(!firstSpeaker||firstSpeaker->speaker!=group.members[0]||playback.empty())return fail("final lock ordered speech");
    playback.clear();
    if(!playback.empty()||playback.next())return fail("final lock no pending voice after cancellation");
    std::printf("MUSES INTELLIGENCE v0.2.9: context, routing, role grammar, memory isolation and voice queue cancellation passed\n");
    const auto prompt=bundledDialoguePrompt(request);
    if(prompt.isEmpty()||!prompt.contains("120")||!prompt.endsWith("<|im_start|>assistant\n"))return fail("local dialogue prompt");
    if(juce::SystemStats::getEnvironmentVariable("LIBERTY_MUSES_REQUIRE_INTERACTION",{})=="1"){
        const auto root=bundledInteractionRoot();
        if(!bundledRecognitionReady(root)||!bundledDialogueReady(root))return fail("integrated recognition or conversation engine absent");
        std::atomic<bool> noCancel{false};
        const auto prefs=effectiveVoicePreferences(LocalPreferences{});
        const auto speech=synthesizeMuse(Muse::Luma,100,noCancel,utf8("Quel est le tempo du projet ?"),{},prefs);
        if(!speech.neural||!speech.pcm||speech.pcm->getNumSamples()<speech.sampleRate||speech.pcm->getNumSamples()>speech.sampleRate*8.)return fail("native speech input fixture");
        MicCapture mic;if(!mic.prepare({0,0,1,1},speech.sampleRate))return fail("native speech capture fixture");
        const float* speechInputs[]={speech.pcm->getReadPointer(0)};
        mic.audioDeviceIOCallbackWithContext(speechInputs,1,nullptr,0,speech.pcm->getNumSamples(),{});
        auto heard=recognizeFrench(interactionExecutable(root,"whisper-cli"),bundledWhisperModel(root),mic.take(),noCancel);
        if(heard.cancelled||heard.error.isNotEmpty()||!heard.text.containsIgnoreCase("tempo")||!heard.text.containsIgnoreCase("projet")){
            std::fprintf(stderr,"MUSES integrated ASR: %s : %s\n",heard.text.toRawUTF8(),heard.error.toRawUTF8());return fail("integrated French transcription");
        }
        context.spokenMode=true; // Qualify the actual natural-voice response path for all five MUSES.
        for(const auto& id:identities){
            context.muse=id.id;TeamPlan plan;plan.members[0]=id.id;plan.size=1;
            const auto response=runTeam(context,plan,{},heard.text,noCancel,askLocalModel);
            if(response.cancelled||response.turns.size()!=1||response.turns[0].speaker!=id.id||!response.turns[0].answer.contains("120")){
                const auto actual=response.turns.empty()?juce::String():response.turns[0].answer;
                std::fprintf(stderr,"MUSES integrated dialogue %s: transcript=%s; answer=%s; error=%s\n",museName(id.id).toRawUTF8(),heard.text.toRawUTF8(),actual.toRawUTF8(),response.error.toRawUTF8());return fail("real project-context model response");
            }
            const auto reply=synthesizeMuse(id.id,100,noCancel,response.turns[0].answer,{},prefs);
            if(!reply.neural||!reply.pcm||reply.pcm->getNumSamples()<reply.sampleRate)return fail("real response voice PCM");
            std::printf("MUSES integrated dialogue %s: %s\n",museName(id.id).toRawUTF8(),response.turns[0].answer.toRawUTF8());
        }
        // Real two-specialist inference on the existing French transcript.
        // The individual five-voice PCM gate above is kept unchanged.
        TeamPlan nativeCollective;nativeCollective.size=2;
        nativeCollective.members={Muse::Luma,Muse::Atlas,Muse::Nexus};
        const auto nativeTeam=runTeam(context,nativeCollective,{},heard.text,noCancel,askLocalModel);
        if(nativeTeam.cancelled||nativeTeam.error.isNotEmpty()||nativeTeam.turns.size()!=2||
           nativeTeam.turns[0].speaker!=Muse::Luma||nativeTeam.turns[1].speaker!=Muse::Atlas||
           !nativeTeam.turns[0].answer.contains("120")||nativeTeam.turns[1].answer.trim().isEmpty())
            return fail("final lock native collective reasoning");
        std::printf("MUSES FINAL LOCK: native two-specialist reasoning passed; physical conversation not tested\n");
        std::printf("MUSES: synthetic input through native capture, bundled Whisper, local dialogue inference and five real neural PCM replies passed; physical microphone not tested\n");
    }
    std::printf("MUSES ASR: command allowlist, channel mapping, bounded PCM capture, silent output, WAV and cancellation passed\n");
    return true;
}
}
