#pragma once
#include "LibertyMusesRecognition.h"
#include "LibertyMusesPanel.h"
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
    std::fill(pcm.samples.begin(),pcm.samples.end(),0.f);
    if(writeSpeechWav(dir.getChildFile("silent.wav"),pcm))return fail("silence rejection");
    std::atomic<bool> cancelled{true};
    if(!recognizeFrench(juce::File{},juce::File{},std::move(pcm),cancelled).cancelled)return fail("pre-cancel");
    if(validWhisperFiles(juce::File{},juce::File{}))return fail("missing configuration");
    Panel panel;panel.setSize(330,690);panel.applySpokenCommand(SpokenCommand::Generate);
    if(!panel.getCurrentProposal()||panel.getCurrentProposal()->notes.empty())return fail("confirmed musical command");
    panel.applySpokenCommand(SpokenCommand::Luma);
    if(panel.getCurrentProposal())return fail("confirmed character selection");
    std::printf("MUSES ASR: command allowlist, channel mapping, bounded PCM capture, silent output, WAV and cancellation passed; actual Whisper inference and physical mic require installed model and device\n");
    return true;
}
}
