#pragma once
#include "LibertyMusesNativeKitRender.h"
#include <future>
#include <chrono>
#include <optional>
#include <memory>
#include <cstdint>
namespace liberty::muses {
// Message-thread scheduler. Only one background render may run at a time;
// a new request replaces the pending request, never starts parallel renders.
// The worker owns an independent kit clone, immutable PCM and its result.
class PreviewWorker final {
public:
 struct Result {std::uint64_t id=0;std::unique_ptr<juce::AudioBuffer<float>> audio;juce::String error;double elapsedMs=0.;};
 ~PreviewWorker(){cancel();if(future.valid())future.wait();}
 void cancel() noexcept {++generation;pending.reset();}
 bool busy()const noexcept{return bool(pending)||(future.valid()&&runningId==generation);}
 void request(Groove groove,double bpm,std::shared_ptr<LibertyDrumSampler> snapshot={}){
    ++generation;pending=Job{generation,std::move(groove),bpm,std::move(snapshot)};
    if(!future.valid())launch();
 }
 std::optional<Result> poll(){
    if(future.valid()&&future.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        auto result=future.get();runningId=0;
        if(pending){launch();return {};}
        if(result.id==generation)return std::move(result);
    }
    if(!future.valid()&&pending)launch();
    return {};
 }
private:
 struct Job {std::uint64_t id;Groove groove;double bpm;std::shared_ptr<LibertyDrumSampler> snapshot;};
 std::uint64_t generation=0,runningId=0;
 std::optional<Job> pending;
 std::future<Result> future;
 void launch(){
    auto job=std::move(*pending);pending.reset();runningId=job.id;
    future=std::async(std::launch::async,[job=std::move(job)]()mutable{
        Result result;result.id=job.id;
        const auto start=std::chrono::steady_clock::now();
        try{
            if(job.snapshot)result.audio=std::make_unique<juce::AudioBuffer<float>>(renderProjectKitPreview(*job.snapshot,job.groove,job.bpm));
            else{
                auto pcm=renderPulsePreview(job.groove,job.bpm);
                result.audio=std::make_unique<juce::AudioBuffer<float>>(2,static_cast<int>(pcm.size()));
                for(int c=0;c<2;++c)result.audio->copyFrom(c,0,pcm.data(),static_cast<int>(pcm.size()));
            }
        }catch(const std::exception& e){result.error=juce::String::fromUTF8(e.what());result.audio.reset();}
        catch(...){result.error=juce::String::fromUTF8("Rendu impossible.");result.audio.reset();}
        result.elapsedMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return result;
    });
 }
};
}
