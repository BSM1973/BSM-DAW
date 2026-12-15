#pragma once
#include "LibertyInsertPresence.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include <atomic>
#include <functional>
#include <memory>
#include <array>
#if defined(LIBERTY_NATIVE_PREVIEW)
#include "LibertyNativeDeviceRegistry.h"
#endif

class LibertyPluginHost final
{
public:
    using ScanProgressCallback = std::function<void(const juce::String& formatName,
                                                    const juce::String& pluginName,
                                                    float progress)>;

    static LibertyPluginHost& instance();
    static bool runSingleVST3ScanHelper(const juce::String& pluginIdentifier,
                                        const juce::File& resultFile);

    void initialise(double sampleRate, int blockSize);
#if defined(LIBERTY_NATIVE_PREVIEW)
    void setNativeTempo(double bpm) noexcept;
#endif
    struct NativePreset
    {
        juce::String id, name, category, deviceId;
        int factoryIndex=-1;
    };
    // Detached metadata only: call explicitly on the control/message thread.
    // Never reads or mutates a processor installed in the current project.
    struct ParameterMetadata
    {
        int index=-1, steps=0;
        juce::String name, label, stableId;
        float value=0.f, defaultValue=0.f;
        bool automatable=false, discrete=false, boolean=false;
    };
    struct PluginParameterInventory
    {
        juce::String identifier, format, name, version;
        std::vector<ParameterMetadata> parameters;
    };
    bool inspectDetachedPluginParameters(const juce::PluginDescription&, PluginParameterInventory&, juce::String& error) const;
    std::vector<NativePreset> getNativeFactoryPresets() const;
    bool getNativeFactoryPresetState(const juce::String& deviceId,int index,juce::MemoryBlock& state) const;
    bool validateNativePresetState(const juce::String& deviceId,const juce::MemoryBlock& state) const;
    struct ChainDevice
    {
        int slot=-1; // -1 is the instrument, 0..7 are exact insert positions.
        juce::String deviceId;
        juce::MemoryBlock state;
    };
    using NativeChain = std::vector<ChainDevice>;
    bool captureNativeChain(bool instrument,int lane,NativeChain& out,juce::String& error) const;
    bool insertNativeChain(bool instrument,int lane,const NativeChain& chain,juce::String& error);
    struct AuditionResult
    {
        juce::AudioBuffer<float> dry,wet;
        double sampleRate=48000.,cpuPercent=0.,matchGain=1.;
        int latencySamples=0;
    };
    bool renderNativeAudition(const NativeChain&,const juce::AudioBuffer<float>& source,double rate,double tempo,AuditionResult&,juce::String& error,const std::atomic<bool>& cancel) const;
    void shutdown();
    void clearProjectPlugins();
    void scanInstalledPlugins(const ScanProgressCallback& progressCallback = {});
    const juce::KnownPluginList& getKnownPluginList() const noexcept { return knownPlugins; }
    juce::Array<juce::PluginDescription> getPluginDescriptions() const;
    juce::StringArray getBlacklistedPlugins() const;
    void clearBlacklist();
    juce::File getBlacklistFolder() const;

    static constexpr int effectSlotsPerTrack = 8;
    static_assert(effectSlotsPerTrack==8);
    unsigned realtimeInsertMask(int lane,bool instrument)const noexcept{return insertPresence.read(lane,instrument);}
    bool loadEffectForTrack(int trackIndex, const juce::PluginDescription& description, juce::String& error);
    bool loadEffectForTrackSlot(int trackIndex, int slotIndex, const juce::PluginDescription& description, juce::String& error, const juce::MemoryBlock* presetState = nullptr);
    bool loadInstrument(const juce::PluginDescription& description, juce::String& error);
    bool loadInstrumentForTrack(int instrumentTrack, const juce::PluginDescription& description, juce::String& error, const juce::MemoryBlock* presetState = nullptr);
    void unloadEffectForTrack(int trackIndex);
    void unloadEffectForTrackSlot(int trackIndex, int slotIndex);
    void unloadInstrument();
    void unloadInstrumentForTrack(int instrumentTrack);
    bool hasEffectForTrack(int trackIndex) const;
    bool hasEffectForTrackSlot(int trackIndex, int slotIndex) const;
    bool hasInstrument() const;
    bool hasInstrumentForTrack(int instrumentTrack) const;
    // Audio callback query never waits on the host lock. Cached presence
    // is published by load/unload on the control thread.
    bool hasInstrumentForTrackRealtime(int instrumentTrack) const noexcept;
    std::uint64_t getRealtimeLockMisses() const noexcept {return realtimeLockMisses.load(std::memory_order_relaxed);}
    // Control thread only: sum plugin-reported latencies in one lane.
    int getDeclaredLaneLatency(int track,bool instrument) const;
    // Coherent snapshot under a single nonblocking acquisition.
    bool tryGetLaneLatencies(int audioCount,int instrumentCount,int* output) const noexcept;
    // Dedicated headless tests only. Never replaces an occupied slot.
    bool installAudioEffectForTesting(int track,int slot,std::unique_ptr<juce::AudioProcessor>,double rate,int frames);
    juce::String getEffectName(int trackIndex) const;
    juce::String getEffectNameForTrackSlot(int trackIndex, int slotIndex) const;
    juce::String getInstrumentName() const;
    juce::String getInstrumentNameForTrack(int instrumentTrack) const;
    bool getEffectDescriptionForTrack(int trackIndex, juce::PluginDescription& out) const;
    bool getEffectDescriptionForTrackSlot(int trackIndex, int slotIndex, juce::PluginDescription& out) const;
    bool getEffectDescriptionForInstrumentTrackSlot(int instrumentTrack, int slotIndex, juce::PluginDescription& out) const;
    bool getInstrumentDescriptionForTrack(int instrumentTrack, juce::PluginDescription& out) const;
    bool findKnownPluginByIdentifier(const juce::String& identifier, juce::PluginDescription& out) const;
    bool getEffectStateForTrackSlot(int trackIndex, int slotIndex, juce::MemoryBlock& out) const;
    bool setEffectStateForTrackSlot(int trackIndex, int slotIndex, const juce::MemoryBlock& state);
    bool getEffectStateForInstrumentTrackSlot(int instrumentTrack, int slotIndex, juce::MemoryBlock& out) const;
    bool setEffectStateForInstrumentTrackSlot(int instrumentTrack, int slotIndex, const juce::MemoryBlock& state);
    bool getInstrumentStateForTrack(int instrumentTrack, juce::MemoryBlock& out) const;
    bool setInstrumentStateForTrack(int instrumentTrack, const juce::MemoryBlock& state);


    void beginAudioTrackBlock(int trackIndex, float* const* outputChannelData, int numOutputChannels, int numSamples);
    void endAudioTrackBlock(int trackIndex, float* const* outputChannelData, int numOutputChannels, int numSamples);
    bool processInstrument(float* const* outputChannelData, int numOutputChannels, int numSamples, juce::MidiBuffer& midi);
    bool processInstrumentForTrack(int instrumentTrack, float* const* outputChannelData, int numOutputChannels, int numSamples, juce::MidiBuffer& midi, float gain = 1.0f, float pan = 0.0f);
    bool renderInstrumentForTrack(int instrumentTrack, juce::AudioBuffer<float>& destination, int numSamples, juce::MidiBuffer& midi, float gain = 1.0f, float pan = 0.0f);
    bool loadEffectForInstrumentTrack(int instrumentTrack, const juce::PluginDescription& description, juce::String& error);
    bool loadEffectForInstrumentTrackSlot(int instrumentTrack, int slotIndex, const juce::PluginDescription& description, juce::String& error, const juce::MemoryBlock* presetState = nullptr);
    void unloadEffectForInstrumentTrack(int instrumentTrack);
    void unloadEffectForInstrumentTrackSlot(int instrumentTrack, int slotIndex);
    bool hasEffectForInstrumentTrack(int instrumentTrack) const;
    bool hasEffectForInstrumentTrackSlot(int instrumentTrack, int slotIndex) const;
    juce::String getEffectNameForInstrumentTrack(int instrumentTrack) const;
    juce::String getEffectNameForInstrumentTrackSlot(int instrumentTrack, int slotIndex) const;
    void showEffectEditorForInstrumentTrack(int instrumentTrack);
    void showEffectEditorForInstrumentTrackSlot(int instrumentTrack, int slotIndex);
    void processInstrumentEffect(int instrumentTrack, juce::AudioBuffer<float>& buffer, int numSamples);
    // False means an expected insert did not process this block.
    bool processAudioEffectSlot(int trackIndex, int slotIndex, juce::AudioBuffer<float>& buffer);
    void processInstrumentEffectSlot(int instrumentTrack, int slotIndex, juce::AudioBuffer<float>& buffer);
    void resetInstrumentEffectState(int instrumentTrack);

    // Offline render is exclusive: the realtime audio callback is prevented from
    // driving the same instrument instance while AI Render owns it.
    bool beginOfflineInstrumentRender(int instrumentTrack);
    bool processOfflineInstrument(int instrumentTrack, float* const* outputChannelData, int numOutputChannels, int numSamples, juce::MidiBuffer& midi, float gain = 1.0f, float pan = 0.0f);
    void endOfflineInstrumentRender(int instrumentTrack);

    void showEditorForTrack(int trackIndex);
    void showEditorForTrackSlot(int trackIndex, int slotIndex);
    void toggleEditorForTrackSlot(int trackIndex, int slotIndex);
    void showInstrumentEditor();
    void showInstrumentEditorForTrack(int instrumentTrack);
    void toggleInstrumentEditorForTrack(int instrumentTrack);
    bool isInstrumentEditorVisibleForTrack(int instrumentTrack) const;

private:
    LibertyPluginHost();
    ~LibertyPluginHost();

    struct Slot final : private juce::AudioProcessorListener
    {
        // Registered only on hosted audio inserts, never on instruments.
        // Slots are individually allocated and keep a stable address.
        std::atomic<int> observedLane{-1};
        LibertyAudioInsertRevision::Gestures gestures;
        void observeAudioLane(int lane){
            if(processor&&lane>=0&&lane<512){
                gestures.prepare(processor->getParameters().size());
                observedLane=lane;
                processor->addListener(this);
            }
        }
        void detach(){
            if(processor&&observedLane>=0)processor->removeListener(this);
            gestures.detach(observedLane.exchange(-1));
        }
        ~Slot() override {detach();}
        void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor*,int index) override {
            gestures.begin(observedLane,index);
        }
        void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor*,int index) override {
            gestures.end(observedLane,index);
        }
        void audioProcessorParameterChanged(juce::AudioProcessor*,int,float) override {
            LibertyAudioInsertRevision::changed(observedLane);
        }
        void audioProcessorChanged(juce::AudioProcessor*,const juce::AudioProcessorListener::ChangeDetails&) override {
            LibertyAudioInsertRevision::changed(observedLane);
        }
        std::unique_ptr<juce::AudioProcessor> processor;
        juce::PluginDescription description;
        juce::AudioBuffer<float> baseline;
        juce::AudioBuffer<float> work;
        // Preallocated scratch for audio-only insert calls; never share MIDI between slots.
        juce::MidiBuffer effectMidi;
        std::unique_ptr<juce::DocumentWindow> editorWindow;
    };

    bool loadIntoSlot(Slot& slot, const juce::PluginDescription& description, juce::String& error, bool requireInstrument, const juce::MemoryBlock* presetState = nullptr);
    void prepareSlot(Slot& slot);
    void closeEditor(Slot& slot);
    void showEditor(Slot& slot, const juce::String& title);
    juce::File pluginListFile() const;
    juce::File deadMansPedalFile() const;
    juce::File blacklistFolder() const;
    juce::File blacklistTextFile() const;
    void loadCachedPluginList();
    void saveCachedPluginList();
    void recoverCrashedPluginsFromDeadMansPedal();
    void loadPersistentBlacklist();
    void savePersistentBlacklist();
    bool scanVST3OutOfProcess(const juce::String& identifier, const juce::String& displayName);
    void blacklistPluginIdentifier(const juce::String& identifier);
    bool validTrack(int trackIndex) const noexcept { return trackIndex >= 0; }
    void ensureAudioTrackSlot(int trackIndex);
    void ensureInstrumentSlot(int instrumentTrack);

#if defined(LIBERTY_NATIVE_PREVIEW)
    struct NativePlayHead final : juce::AudioPlayHead
    {
        std::atomic<double> bpm { 120.0 };
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo result;
            result.setBpm(bpm.load(std::memory_order_relaxed));
            return result;
        }
    };
    NativePlayHead nativePlayHead;
    LibertyEditions::NativeDeviceRegistry nativeDevices;
    juce::Array<juce::PluginDescription> nativeDescriptions() const;
#endif
    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;
    std::vector<std::array<std::unique_ptr<Slot>, effectSlotsPerTrack>> trackEffects;
    std::vector<std::unique_ptr<Slot>> instruments;
    std::vector<std::array<std::unique_ptr<Slot>, effectSlotsPerTrack>> instrumentEffects;
    double currentSampleRate = 48000.0;
    int currentBlockSize = 512;
    mutable juce::CriticalSection lock;
    std::atomic<bool> shutdownCompleted { false };
    std::atomic<int> offlineInstrumentTrack { -1 };
    LibertyInsertPresence insertPresence;
    void publishEffectPresence(int lane,bool instrument) noexcept;
    static constexpr int realtimePresenceCapacity=1024;
    std::array<std::atomic<bool>,realtimePresenceCapacity> realtimeInstrumentPresent{};
    mutable std::atomic<std::uint64_t> realtimeLockMisses{0};
    void publishInstrumentPresence(int track) noexcept;
    int declaredLaneLatencyLocked(int track,bool instrument) const noexcept;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LibertyPluginHost)
};
