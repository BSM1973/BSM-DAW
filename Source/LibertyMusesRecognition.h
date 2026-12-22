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
struct CapturedSpeech{std::vector<float> samples;double rate=0.;};
class MicCapture final:public juce::AudioIODeviceCallback{
public:
    bool prepare(MicSelection s,double sampleRate){
        if(!std::isfinite(sampleRate)||sampleRate<16000.||sampleRate>192000.||resolveMicChannel(s,s.total)<0)return false;
        selection=s;rate=sampleRate;samples.assign(size_t(sampleRate*8.),0.f);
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
        for(size_t i=0;i<n;++i){const float x=inputs[ch][i];samples[start+i]=std::isfinite(x)?std::clamp(x,-1.f,1.f):0.f;}
        written.store(start+n,std::memory_order_release);
    }
    bool full()const noexcept{return written.load(std::memory_order_acquire)>=samples.size();}
    bool failed()const noexcept{return invalid.load();}
    double seconds()const noexcept{return rate>0.?double(written.load())/rate:0.;}
    void disarm()noexcept{armed.store(false,std::memory_order_release);}
    // Call only AFTER removeAudioCallback has synchronized with the device.
    CapturedSpeech take(){disarm();samples.resize(written.load());return {std::move(samples),rate};}
    void discard(){disarm();samples.clear();written.store(0);}
private:
    MicSelection selection;double rate=0.;
    std::vector<float> samples;
    std::atomic<size_t> written{0};
    std::atomic<bool> armed{false},invalid{false};
};
// Write bounded mono 16 kHz PCM for whisper-cli, with averaging during
// downsampling. Temporary data never enters the song or recording library.
inline bool writeSpeechWav(const juce::File& file,const CapturedSpeech& audio){
    if(!std::isfinite(audio.rate)||audio.rate<16000.||audio.rate>192000.||audio.samples.empty()||audio.samples.size()>size_t(audio.rate*8.))return false;
    const auto frames=static_cast<int>(std::floor(double(audio.samples.size())*16000./audio.rate));
    if(frames<4000||frames>128000)return false;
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
struct RecognitionResult{juce::String text,error;bool cancelled=false;};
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
    juce::ChildProcess child;
    if(!child.start(juce::StringArray{exe.getFullPathName(),"-m",model.getFullPathName(),"-f",wav.getFullPathName(),"-l","fr","-nt","-otxt","-of",prefix.getFullPathName(),"-t","4"},0)){
        result.error=utf8("Impossible de lancer whisper-cli.");return result;
    }
    if(!waitSpeechProcess(child,cancel,60000)){
        result.cancelled=cancel.load();if(!result.cancelled)result.error=utf8("Reconnaissance trop longue.");return result;
    }
    if(cancel.load()){result.cancelled=true;return result;}
    const auto transcript=dir.getChildFile("transcript.txt");
    if(child.getExitCode()!=0||!transcript.existsAsFile()||transcript.getSize()>16384){result.error=utf8("Reconnaissance locale impossible : vérifiez le modèle.");return result;}
    result.text=transcript.loadFileAsString().trim().substring(0,1000);
    if(result.text.isEmpty())result.error=utf8("Aucune parole reconnue.");
    return result;
}
}
