#pragma once
#include "LibertyMusesInteraction.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <future>
#include <chrono>
#include <limits>
namespace liberty::muses {
// Strict command vocabulary: transcript never becomes executable code or an
// automatic project edit. Even recognized commands require a separate click.
enum class SpokenCommand {None,Luma,Pulse,Aria,Atlas,Nexus,Generate,Stop};
inline SpokenCommand classifySpeech(juce::String text){
    text=text.toLowerCase().replaceCharacters(utf8("àâäéèêëîïôöùûüç"),"aaaeeeeiioouuuc");
    for(auto ch:{'.',',','!','?',':',';'})text=text.replaceCharacter(juce::juce_wchar(ch),' ');
    juce::StringArray words;words.addTokens(text," \t\r\n","");words.removeEmptyStrings();
    text=words.joinIntoString(" ");
    const std::array<const char*,5> names{{"luma","pulse","aria","atlas","nexus"}};
    for(size_t i=0;i<names.size();++i)
        if(text==names[i]||text==juce::String("selectionne ")+names[i])return SpokenCommand(int(i)+1);
    if(text=="genere un groove"||text=="genere le groove"||text=="pulse genere un groove")return SpokenCommand::Generate;
    if(text=="stop"||text=="arrete la voix"||text=="arrete la lecture")return SpokenCommand::Stop;
    return SpokenCommand::None;
}
inline juce::String commandLabel(SpokenCommand cmd){
    switch(cmd){
        case SpokenCommand::Luma:return "LUMA";case SpokenCommand::Pulse:return "PULSE";
        case SpokenCommand::Aria:return "ARIA";case SpokenCommand::Atlas:return "ATLAS";case SpokenCommand::Nexus:return "NEXUS";
        case SpokenCommand::Generate:return utf8("Générer une proposition PULSE");
        case SpokenCommand::Stop:return utf8("Arrêter la préécoute MUSES");
        default:return utf8("Aucune commande reconnue");
    }
}
struct MicSelection{int physical=-1,compact=-1,total=0,active=0;};
inline int resolveMicChannel(MicSelection s,int provided)noexcept{
    if(s.physical<0||s.compact<0||s.total<1||s.active<1||s.active>s.total||s.physical>=s.total||s.compact>=s.active)return -1;
    if(provided==s.total)return s.physical;
    if(provided==s.active)return s.compact;
    return -1;
}
inline constexpr int defaultListenSeconds=60, minListenSeconds=30, maxListenSeconds=120;
inline int boundedListenSeconds(int seconds) noexcept{return std::clamp(seconds,minListenSeconds,maxListenSeconds);}
// Smart listening profiles affect only the isolated microphone callback.
enum class ListenProfile { Quick=1, Natural=2, Reflective=3 };
inline ListenProfile listenProfile(int id)noexcept{return id==1?ListenProfile::Quick:id==3?ListenProfile::Reflective:ListenProfile::Natural;}
inline double endpointSeconds(ListenProfile p)noexcept{return p==ListenProfile::Quick?1.2:p==ListenProfile::Reflective?3.2:2.;}
class SmartListeningGate{
public:
    void reset()noexcept{floor=.0015f;voiced=0;streak=0;detected=false;}
    bool observe(float rms)noexcept{
        const float threshold=std::max(.006f,3.f*floor);
        const bool strong=rms>=threshold;
        if(strong){if(streak<8)++streak;if(voiced<8)++voiced;if(voiced>=8)detected=true;}
        else{
            streak=0;
            // Learn low-level ambient noise only outside a confirmed turn.
            // Speech never raises the threshold during an utterance.
            if(!detected){floor=std::clamp(floor*.95f+rms*.05f,.001f,.005f);if(voiced>0)--voiced;}
        }
        return strong;
    }
    bool heard()const noexcept{return detected;}
    bool candidate()const noexcept{return voiced>0;}
    bool sustained()const noexcept{return streak>=3;}
private:
    float floor=.0015f;int voiced=0,streak=0;bool detected=false;
};
// Count genuine intra-turn pauses (20 ms frames). A reflective cadence
// lengthens the final pause only after two resumed hesitations; the fast
// profile never changes. Impulses shorter than 60 ms cannot reset the clock.
class ConversationCadence{
public:
    void reset(ListenProfile p)noexcept{profile=p;gap=0;hesitations=0;started=false;}
    void observe(bool speech)noexcept{
        if(speech){
            if(started&&gap>=25&&gap<=90&&hesitations<2)++hesitations;
            started=true;gap=0;
        }else if(started&&gap<10000)++gap;
    }
    unsigned extensionMs()const noexcept{return profile!=ListenProfile::Quick&&hesitations>=2?600u:0u;}
private:
    ListenProfile profile=ListenProfile::Natural;unsigned gap=0,hesitations=0;bool started=false;
};
// Two automatic retries, then release the microphone after the third empty
// window. Successful recognition resets the budget for the next turn.
class ListeningRetryBudget{
public:
    void reset()noexcept{emptyWindows=0;}
    bool retry()noexcept{return ++emptyWindows<3;}
    int used()const noexcept{return emptyWindows;}
private:int emptyWindows=0;
};
struct CapturedSpeech{std::vector<float> samples;double rate=0.;};
class MicCapture final:public juce::AudioIODeviceCallback{
public:
    bool prepare(MicSelection s,double sampleRate,int duration=defaultListenSeconds,ListenProfile profile=ListenProfile::Natural){
        if(!std::isfinite(sampleRate)||sampleRate<16000.||sampleRate>192000.||resolveMicChannel(s,s.total)<0)return false;
        selection=s;rate=sampleRate;samples.assign(size_t(sampleRate*boundedListenSeconds(duration)),0.f);
        frameSize=size_t(sampleRate/50.);frameCount=0;frameEnergy=0.;gate.reset();cadence.reset(profile);extensionMs.store(0);endSilence=endpointSeconds(profile);firstVoice.store(0);lastVoice.store(0);speechDetected.store(false);level.store(0.f);
        written.store(0);invalid.store(false);armed.store(true,std::memory_order_release);return true;
    }
    void audioDeviceAboutToStart(juce::AudioIODevice* device)override{
        if(!device||device->getCurrentSampleRate()!=rate)invalid.store(true);
    }
    void audioDeviceStopped()override{if(armed.load())invalid.store(true);}
    void audioDeviceError(const juce::String&)override{if(armed.load())invalid.store(true);}
    void audioDeviceIOCallbackWithContext(const float* const* inputs,int nInputs,float* const* outputs,int nOutputs,int count,const juce::AudioIODeviceCallbackContext&)override{
        // AudioDeviceManager mixes independent callbacks. This capture source
        // contributes silence: it must never monitor microphone audio.
        for(int ch=0;outputs&&ch<nOutputs;++ch)if(outputs[ch])juce::FloatVectorOperations::clear(outputs[ch],count);
        if(!armed.load(std::memory_order_acquire)||count<=0||invalid.load())return;
        const int ch=resolveMicChannel(selection,nInputs);
        if(!inputs||ch<0||!inputs[ch]){invalid.store(true);return;}
        const size_t start=written.load(std::memory_order_relaxed),n=std::min(size_t(count),samples.size()-start);
        for(size_t i=0;i<n;++i){
            const float x=inputs[ch][i];const float v=std::isfinite(x)?std::clamp(x,-1.f,1.f):0.f;samples[start+i]=v;
            frameEnergy+=double(v)*v;
            if(++frameCount>=frameSize){
                const float rms=float(std::sqrt(frameEnergy/double(frameCount)));level.store(rms,std::memory_order_relaxed);
                if(gate.observe(rms)){
                    if(!firstVoice.load())firstVoice.store(start+i+1);
                    if(gate.heard()&&gate.sustained())speechDetected.store(true);
                }else if(!gate.heard()&&!gate.candidate())firstVoice.store(0);
                const bool sustained=gate.heard()&&gate.sustained();
                if(sustained)lastVoice.store(start+i+1);
                cadence.observe(sustained);extensionMs.store(cadence.extensionMs(),std::memory_order_relaxed);
                frameEnergy=0.;frameCount=0;
            }
        }
        written.store(start+n,std::memory_order_release);
    }
    bool heardSpeech()const noexcept{return speechDetected.load();}
    float inputLevel()const noexcept{return level.load(std::memory_order_relaxed);}
    // Require 160 ms of speech, then the selected silence duration. No end-of-turn
    // on initial silence; the selected bounded duration remains the hard cap.
    bool endOfSpeech()const noexcept{
        const auto count=written.load(std::memory_order_acquire),last=lastVoice.load();
        return heardSpeech()&&count>=last&&double(count-last)>=rate*(endSilence+double(extensionMs.load(std::memory_order_relaxed))*.001);
    }
    bool reflectiveCadence()const noexcept{return extensionMs.load(std::memory_order_relaxed)!=0;}
    bool full()const noexcept{return written.load(std::memory_order_acquire)>=samples.size();}
    bool failed()const noexcept{return invalid.load();}
    double seconds()const noexcept{return rate>0.?double(written.load())/rate:0.;}
    void disarm()noexcept{armed.store(false,std::memory_order_release);}
    // Call only AFTER removeAudioCallback has synchronized with the device.
    CapturedSpeech take(){disarm();samples.resize(written.load());return {std::move(samples),rate};}
    CapturedSpeech takeVoice(){
        auto audio=take();const auto pad=size_t(rate*.5),first=firstVoice.load(),last=lastVoice.load();
        const auto end=std::min(audio.samples.size(),last+pad),begin=std::min(end,first>pad?first-pad:0);
        audio.samples.resize(end);audio.samples.erase(audio.samples.begin(),audio.samples.begin()+begin);return audio;
    }
    void discard(){disarm();samples.clear();written.store(0);}
private:
    MicSelection selection;double rate=0.;
    std::vector<float> samples;
    std::atomic<size_t> written{0},firstVoice{0},lastVoice{0};
    size_t frameSize=0,frameCount=0;double frameEnergy=0.,endSilence=2.;SmartListeningGate gate;ConversationCadence cadence;std::atomic<unsigned> extensionMs{0};
    std::atomic<bool> speechDetected{false};std::atomic<float> level{0.f};
    std::atomic<bool> armed{false},invalid{false};
};
// Write bounded mono 16 kHz PCM for whisper-cli, with averaging during
// downsampling. Temporary data never enters the song or recording library.
inline bool writeSpeechWav(const juce::File& file,const CapturedSpeech& audio){
    if(!std::isfinite(audio.rate)||audio.rate<16000.||audio.rate>192000.||audio.samples.empty()||audio.samples.size()>size_t(audio.rate*maxListenSeconds))return false;
    const auto frames=static_cast<int>(std::floor(double(audio.samples.size())*16000./audio.rate));
    if(frames<4000||frames>16000*maxListenSeconds)return false;
    double sum=0.;
    for(float x:audio.samples){if(!std::isfinite(x))return false;sum+=double(x)*x;}
    if(std::sqrt(sum/audio.samples.size())<.001)return false;
    auto stream=file.createOutputStream();if(!stream||!stream->openedOk())return false;
    if(!stream->write("RIFF",4)||!stream->writeInt(36+frames*2)||!stream->write("WAVEfmt ",8)||
       !stream->writeInt(16)||!stream->writeShort(1)||!stream->writeShort(1)||!stream->writeInt(16000)||
       !stream->writeInt(32000)||!stream->writeShort(2)||!stream->writeShort(16)||!stream->write("data",4)||!stream->writeInt(frames*2))return false;
    for(int i=0;i<frames;++i){
        const auto start=size_t(double(i)*audio.rate/16000.),end=std::min(audio.samples.size(),size_t(double(i+1)*audio.rate/16000.));
        double value=0.;for(size_t k=start;k<end;++k)value+=audio.samples[k];
        value/=double(std::max(size_t(1),end-start));
        if(!stream->writeShort(static_cast<short>(std::lround(std::clamp(value,-1.,1.)*32767.))))return false;
    }
    stream->flush();return stream->getStatus().wasOk();
}
inline bool validWhisperFiles(const juce::File& exe,const juce::File& model){
    const auto name=exe.getFileName().toLowerCase();
    return exe.existsAsFile()&&(name=="whisper-cli"||name=="whisper-cli.exe")&&model.existsAsFile()&&
        model.hasFileExtension(".bin")&&!model.getFileName().containsIgnoreCase(".en.")&&model.getSize()>1024;
}
inline bool bundledRecognitionReady(const juce::File& root=bundledInteractionRoot()){
    return validWhisperFiles(interactionExecutable(root,"whisper-cli"),bundledWhisperModel(root));
}
// Treat only exact standalone annotation markers as non-speech. Never
// suppress ordinary French words such as "musique" or "silence".
inline juce::String cleanFrenchTranscript(juce::String transcript){
    auto trimmed=transcript.trim();
    const auto lower=trimmed.toLowerCase();
    for(const auto* marker:{"[blank_audio]","[silence]","(silence)","[music]","[musique]","(musique)","[noise]","[bruit]","(bruit)","[inaudible]","(inaudible)"})
        if(lower==marker)return {};
    return trimmed.substring(0,2400);
}
struct RecognitionResult{juce::String text,error;bool cancelled=false,noSpeech=false;};
inline RecognitionResult recognizeFrench(const juce::File& exe,const juce::File& model,CapturedSpeech audio,const std::atomic<bool>& cancel){
    RecognitionResult result;
    if(cancel.load()){result.cancelled=true;return result;}
    if(!validWhisperFiles(exe,model)){result.error=utf8("Sélectionnez whisper-cli et un modèle multilingue .bin.");return result;}
    const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Liberty-Muses-ASR-"+juce::Uuid().toString());
    struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
    if(dir.createDirectory().failed()){result.error=utf8("Dossier temporaire indisponible.");return result;}
    const auto wav=dir.getChildFile("input.wav"),prefix=dir.getChildFile("transcript");
    if(!writeSpeechWav(wav,audio)){result.error=utf8("Signal absent, trop faible ou trop court.");return result;}
    if(cancel.load()){result.cancelled=true;return result;}
    // General production vocabulary, identical for all microphone turns.
    // This is a language prior, not an expected transcript or a test answer.
    // The independent blind listening gate remains unchanged.
    const auto vocabulary=utf8("Vocabulaire musical : tempo, BPM, rythme, mesure, pulsation, accords, mélodie, harmonie, tonalité, arrangement, piste, projet, mixage, compresseur, réverbération, égalisation, MIDI, audio, LUMA, PULSE, ARIA, ATLAS, NEXUS, Liberty DAW.");
    juce::ChildProcess child;
    if(!child.start(juce::StringArray{exe.getFullPathName(),"-m",model.getFullPathName(),"-f",wav.getFullPathName(),"-l","fr","-nt","-otxt","-of",prefix.getFullPathName(),"-t","4","--prompt",vocabulary},0)){
        result.error=utf8("Impossible de lancer whisper-cli.");return result;
    }
    if(!waitSpeechProcess(child,cancel,300000)){
        result.cancelled=cancel.load();if(!result.cancelled)result.error=utf8("Reconnaissance trop longue.");return result;
    }
    if(cancel.load()){result.cancelled=true;return result;}
    const auto transcript=dir.getChildFile("transcript.txt");
    if(child.getExitCode()!=0||!transcript.existsAsFile()||transcript.getSize()>16384){result.error=utf8("Reconnaissance locale impossible : vérifiez le modèle.");return result;}
    result.text=cleanFrenchTranscript(transcript.loadFileAsString());
    if(result.text.isEmpty()){result.noSpeech=true;result.error=utf8("Aucune parole reconnue.");}
    return result;
}
}
