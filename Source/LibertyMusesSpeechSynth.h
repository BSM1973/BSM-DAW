#pragma once
#include "LibertyMusesFace.h"
#include "LibertyMusesLocalPreferences.h"
#include "LibertyMusesNeuralVoice.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <memory>
#include <vector>
namespace liberty::muses {
// Initial utterances are deliberately fixed, not a fictional conversation.
struct VoiceProfile{const char* text;int wpm,rate;};
inline constexpr std::array<VoiceProfile,5> voiceProfiles{{
 {"Bonjour, je suis Luma. Je peux vous accompagner dans votre apprentissage musical.",145,0},
 {"Salut, je suis Pulse. Prêt à explorer un nouveau rythme ?",150,0},
 {"Bonjour, je suis Aria. Explorons ensemble de nouvelles mélodies.",140,-1},
 {"Je suis Atlas. Construisons un arrangement musical clair et cohérent.",145,-1},
 {"Je suis Nexus. Explorons les possibilités de la synthèse sonore.",145,0}
}};
struct SpeechRender {
    std::unique_ptr<juce::AudioBuffer<float>> pcm;
    double sampleRate=0.;
    juce::String voice,error;
    int voiceCount=0;
    bool unavailable=false,cancelled=false,neural=false;
};
inline juce::String utf8(const char* s){return juce::String::fromUTF8(s);}
// Prefer installed high-quality voices over alphabetic selection. A manual
// choice remains authoritative, and no model or network service is downloaded.
inline int frenchVoiceQuality(const juce::String& name) {
    if(name.containsIgnoreCase("premium")||name.containsIgnoreCase("natural")||name.containsIgnoreCase("naturelle")||name.containsIgnoreCase("neural")||name.containsIgnoreCase("siri"))return 3;
    if(name.containsIgnoreCase("enhanced")||name.containsIgnoreCase(utf8("améliorée"))||name.containsIgnoreCase(utf8("supérieure")))return 2;
    if(name.containsIgnoreCase("compact"))return 0;
    return 1;
}
inline juce::String chooseFrenchVoice(juce::StringArray voices,unsigned identity,const juce::String& preferred={}) {
    if(preferred.isNotEmpty())return voices.contains(preferred)?preferred:juce::String();
    voices.sort(true);
    int best=-1;juce::StringArray candidates;
    for(const auto& name:voices) {
        const int quality=frenchVoiceQuality(name);
        if(quality>best){best=quality;candidates.clear();}
        if(quality==best)candidates.addIfNotAlreadyThere(name);
    }
    return candidates.isEmpty()?juce::String():candidates[int(identity%unsigned(candidates.size()))];
}
inline bool waitSpeechProcess(juce::ChildProcess& child,const std::atomic<bool>& cancel,int timeoutMs){
    const auto deadline=juce::Time::getMillisecondCounterHiRes()+timeoutMs;
    while(!cancel.load(std::memory_order_relaxed)&&juce::Time::getMillisecondCounterHiRes()<deadline){
        if(child.waitForProcessToFinish(50))return true;
    }
    child.kill();child.waitForProcessToFinish(1000);return false;
}
inline juce::String speechBase64(const juce::String& s){
    return juce::Base64::toBase64(s.toRawUTF8(),s.getNumBytesAsUTF8());
}
inline juce::String psEncoded(const juce::String& ascii){
    std::vector<unsigned char> bytes;
    for(const char* p=ascii.toRawUTF8();*p;++p){bytes.push_back(static_cast<unsigned char>(*p));bytes.push_back(0);}
    return juce::Base64::toBase64(bytes.data(),bytes.size());
}
// Decode and validate the actual output of either backend, on the worker.
inline SpeechRender decodeSpeechPcm(SpeechRender out,const juce::File& audio,const std::atomic<bool>& cancel){
    if(cancel.load()){out.cancelled=true;return out;}
    // Bounded PCM decode. All allocation and synthesis occurs on the worker.
    juce::AudioFormatManager formats;formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(audio));
    if(!reader||!std::isfinite(reader->sampleRate)||reader->sampleRate<8000.||reader->sampleRate>192000.||
       reader->lengthInSamples<1||reader->lengthInSamples>reader->sampleRate*45.||reader->numChannels<1||reader->numChannels>2){
        out.error=utf8("Fichier vocal PCM invalide.");return out;
    }
    out.sampleRate=reader->sampleRate;
    const auto count=static_cast<int>(reader->lengthInSamples);
    auto pcm=std::make_unique<juce::AudioBuffer<float>>(2,count);pcm->clear();
    if(!reader->read(pcm.get(),0,count,0,true,true)){out.error=utf8("Lecture PCM vocale impossible.");return out;}
    if(reader->numChannels==1)pcm->copyFrom(1,0,*pcm,0,0,count);
    float peak=0.f;
    for(int ch=0;ch<2;++ch)for(int n=0;n<count;++n){
        const float x=pcm->getSample(ch,n);
        if(!std::isfinite(x)){out.error=utf8("PCM vocal non fini.");return out;}
        peak=std::max(peak,std::abs(x));
    }
    if(peak<1.e-6f){out.error=utf8("Le moteur a produit un signal silencieux.");return out;}
    // Bounded gain adjustment, with headroom; do not time-stretch or pitch-shift speech.
    pcm->applyGain(std::min(2.f,.75f/peak));
    const auto fade=std::min(count,64);
    for(int ch=0;ch<2;++ch){pcm->applyGainRamp(ch,0,fade,0.f,1.f);pcm->applyGainRamp(ch,count-fade,fade,1.f,0.f);pcm->setSample(ch,count-1,0.f);}
    out.pcm=std::move(pcm);return out;
}
inline SpeechRender synthesizeMuse(Muse muse,int speed,const std::atomic<bool>& cancel,juce::String spokenText={},juce::String preferredVoice={},const LocalPreferences& neuralPrefs={}){
    SpeechRender out;
    const auto i=static_cast<unsigned>(muse);
    if(i>=voiceProfiles.size()){out.error=utf8("Identité vocale invalide.");return out;}
    const auto profile=voiceProfiles[i];speed=std::clamp(speed,70,130);
    spokenText=spokenText.trim();if(spokenText.isEmpty())spokenText=utf8(profile.text);
    spokenText=spokenText.substring(0,300);
    const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("Liberty-Muses-"+juce::Uuid().toString());
    struct Cleanup{juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
    if(cancel.load()){out.cancelled=true;return out;}
    if(dir.createDirectory().failed()){out.error=utf8("Dossier vocal temporaire indisponible.");return out;}
    juce::ChildProcess child;
    if(neuralPrefs.neuralEnabled){
        if(!neuralExecutableReady(neuralPrefs.piperExe)){out.unavailable=true;out.error=neuralPrefs.useBundledVoice?utf8("MUSES intégré incomplet. Réinstallez le DAW ou choisissez une voix système."):utf8("Moteur vocal personnalisé introuvable. Vérifiez les réglages vocaux.");return out;}
        if(!isNeuralVoiceReady(neuralPrefs.neuralModels[i],neuralPrefs.neuralSpeakers[i])){out.unavailable=true;out.error=utf8("Modèle neuronal français ou identifiant de voix invalide (.onnx et .onnx.json).");return out;}
        const auto input=dir.getChildFile("speech.txt"),audio=dir.getChildFile("speech.wav");
        // Piper's modern CLI explicitly accepts UTF-8 input files.
        const auto phrase=spokenText.replaceCharacter('\r',' ').replaceCharacter('\n',' ').replaceCharacter(0x2019,0x27).trim();
        if(!input.replaceWithText(phrase,false,false)){out.error=utf8("Impossible de préparer le texte neuronal.");return out;}
        if(cancel.load()){out.cancelled=true;return out;}
        const auto args=neuralVoiceArguments(neuralPrefs,i,speed,input,audio);
        if(!child.start(args,0)){out.error=utf8("Impossible de démarrer Piper local.");return out;}
        if(!waitSpeechProcess(child,cancel,45000)){out.cancelled=cancel.load();if(!out.cancelled)out.error=utf8("Synthèse neuronale interrompue (45 secondes maximum).");return out;}
        if(child.getExitCode()!=0||!audio.existsAsFile()){out.error=utf8("Échec du rendu Piper. Vérifiez la version du moteur et le modèle.");return out;}
        out.voice=(neuralPrefs.useBundledVoice?utf8("MUSES intégré — "):utf8("Piper — "))+juce::File(neuralPrefs.neuralModels[i]).getFileNameWithoutExtension()+utf8(" — voix ")+juce::String(neuralPrefs.neuralSpeakers[i]);
        out.voiceCount=distinctNeuralVoices(neuralPrefs);out.neural=true;
        return decodeSpeechPcm(std::move(out),audio,cancel);
    }
    auto failure=[&](const char* reason){out.cancelled=cancel.load();if(!out.cancelled)out.error=utf8(reason);};
#if JUCE_MAC
    if(!child.start(juce::StringArray{"/usr/bin/say","-v","?"},juce::ChildProcess::wantStdOut)){
        out.error=utf8("Synthèse vocale macOS indisponible.");return out;
    }
    // Voice inventories are bounded by the operating system. Never block
    // indefinitely if the child fails to exit or its pipe fills.
    if(!waitSpeechProcess(child,cancel,6000)||child.getExitCode()!=0){failure("Inventaire des voix macOS indisponible.");return out;}
    juce::StringArray lines;lines.addLines(child.readAllProcessOutput());
    juce::StringArray french;
    for(const auto& line:lines){
        const auto head=line.upToFirstOccurrenceOf("#",false,false).trim();
        const int space=head.lastIndexOfChar(' ');
        if(space<0)continue;
        const auto locale=head.substring(space+1).trim();
        if(locale.startsWithIgnoreCase("fr_")||locale.startsWithIgnoreCase("fr-"))
            french.addIfNotAlreadyThere(head.substring(0,space).trim());
    }
    french.sort(true);out.voiceCount=french.size();
    if(french.isEmpty()){out.unavailable=true;out.error=utf8("Installez une voix française dans les réglages macOS.");return out;}
    if(preferredVoice.isNotEmpty()&&!french.contains(preferredVoice)){out.error=utf8("Voix française choisie indisponible.");return out;}
    out.voice=chooseFrenchVoice(french,i,preferredVoice);
    const auto audio=dir.getChildFile("speech.aiff");
    const auto text=dir.getChildFile("speech.txt");
    if(!text.replaceWithText(spokenText)){out.error=utf8("Texte vocal indisponible.");return out;}
    if(!child.start(juce::StringArray{"/usr/bin/say","-v",out.voice,"-r",juce::String(profile.wpm*speed/100),"-o",audio.getFullPathName(),"-f",text.getFullPathName()},0)){
        out.error=utf8("Impossible de lancer la synthèse macOS.");return out;
    }
#elif JUCE_WINDOWS
    const auto audio=dir.getChildFile("speech.wav");
    const auto meta=dir.getChildFile("voice.txt");
    // All dynamic data are base64 UTF-8 literals, never interpolated code.
    // Use only the installed Windows desktop TTS API, no network service.
    const auto root=juce::SystemStats::getEnvironmentVariable("SystemRoot","C:\\Windows");
    const auto exe=juce::File(root).getChildFile("System32/WindowsPowerShell/v1.0/powershell.exe");
    const auto script=juce::String("$ErrorActionPreference='Stop';try { Add-Type -AssemblyName System.Speech; ")
       +"$s=New-Object System.Speech.Synthesis.SpeechSynthesizer; try { "
       +"$v=@($s.GetInstalledVoices() | Where-Object {$_.Enabled -and $_.VoiceInfo.Culture.TwoLetterISOLanguageName -eq 'fr'} | Sort-Object {$_.VoiceInfo.Name}); if($v.Count -eq 0){exit 3}; "
       +"$wanted=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('"+speechBase64(preferredVoice)+"')); $best=@($v | Where-Object {$_.VoiceInfo.Name -match 'premium|natural|neural'}); if($best.Count -eq 0){$best=@($v | Where-Object {$_.VoiceInfo.Name -match 'enhanced'})}; if($best.Count -eq 0){$best=$v}; $n=$best["+juce::String(int(i))+" % $best.Count].VoiceInfo.Name; if($wanted.Length -gt 0){if(-not ($v | Where-Object {$_.VoiceInfo.Name -ceq $wanted})){exit 5}; $n=$wanted}; $s.SelectVoice($n); $s.Rate="+juce::String(std::clamp(profile.rate+(speed-100)/10,-10,10))+"; "
       +"$p=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('"+speechBase64(audio.getFullPathName())+"')); "
       +"$m=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('"+speechBase64(meta.getFullPathName())+"')); "
       +"$t=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('"+speechBase64(spokenText)+"')); "
       +"$s.SetOutputToWaveFile($p); $s.Speak($t); $s.SetOutputToNull(); [IO.File]::WriteAllText($m,([string]$v.Count+[Environment]::NewLine+$n),[Text.Encoding]::UTF8); "
       +"} finally {$s.Dispose()} } catch {exit 4}; exit 0";
    if(!exe.existsAsFile()||!child.start(juce::StringArray{exe.getFullPathName(),"-NoLogo","-NoProfile","-NonInteractive","-EncodedCommand",psEncoded(script)},0)){
        out.error=utf8("Synthèse vocale Windows indisponible.");return out;
    }
#else
    out.unavailable=true;out.error=utf8("Synthèse vocale non prise en charge sur ce système.");return out;
    const auto audio=dir.getChildFile("speech.wav");
#endif
    if(!waitSpeechProcess(child,cancel,45000)){failure("Synthèse vocale interrompue ou trop longue.");return out;}
#if JUCE_WINDOWS
    if(child.getExitCode()==5){out.error=utf8("Voix française choisie indisponible.");return out;}
    if(child.getExitCode()==3){out.unavailable=true;out.error=utf8("Installez une voix française compatible System.Speech dans Windows.");return out;}
    if(child.getExitCode()==0){
        juce::StringArray lines;lines.addLines(meta.loadFileAsString());
        if(lines.size()>=2){out.voiceCount=lines[0].getIntValue();out.voice=lines[1].trim();}
    }
#endif
    if(child.getExitCode()!=0||out.voice.isEmpty()||out.voiceCount<1){failure("Le moteur vocal n'a pas produit de voix française.");return out;}
    return decodeSpeechPcm(std::move(out),audio,cancel);
}
}
