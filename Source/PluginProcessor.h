/*
  ==============================================================================

    This file contains the basic framework code for a JUCE plugin processor.

  ==============================================================================
*/

#pragma once

#include <JuceHeader.h>
#include <array>
#include <functional>
#include <unordered_map>
#include <vector>
#include "CleanBoost.h"
#include "KPlate140.h"
#include "LeadTimeEffects.h"
#include "Galactic2.h"
#include "DragonflyRoom.h"
#include "TakeCareChorus.h"
#include "TrackLooper.h"
#include "NAMCaptureSession.h"
#include "StereoChorus.h"

#include <complex>
#include "ThirdParty/ChowBBD/chowdsp_SIMDUtils.h"
#include "ThirdParty/ChowBBD/chowdsp_SIMDComplex.h"
#include "ThirdParty/ChowBBD/chowdsp_BBDFilterBank.h"
#include "ThirdParty/ChowBBD/chowdsp_BBDDelayLine.h"

//==============================================================================
/**
*/
class NAMplifiedAudioProcessor  : public juce::AudioProcessor, private juce::Timer
{
public:
    enum class EffectPosition { afterMixer, beforeAmps, pathA, pathB };
    static juce::StringArray effectPositionChoices()
    {
        return { "After Mixer", "Before Amps", "Path A (Amp 1)", "Path B (Amp 2)" };
    }

    using IRParameters = juce::AudioProcessorValueTreeState;
    static constexpr int numIRSlots = 2;
    static constexpr int numAmpSlots = 2;
    static constexpr int boostNAMSlot = numAmpSlots;
    static constexpr int numPreFxStages = 4;
    static constexpr int numPostFxStages = 4;

    //==============================================================================
    NAMplifiedAudioProcessor();
    ~NAMplifiedAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

   #ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
   #endif

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    float getInputPeak() const noexcept { return inputPeak.load (std::memory_order_relaxed); }
    float getOutputPeak() const noexcept { return outputPeak.load (std::memory_order_relaxed); }
    bool consumeInputClip() noexcept { return inputClipped.exchange (false, std::memory_order_relaxed); }
    bool consumeOutputClip() noexcept { return outputClipped.exchange (false, std::memory_order_relaxed); }
    IRParameters parameters;
    bool loadReverbIR (const juce::File& file);
    juce::String getReverbIRName() const;
    bool loadImpulseResponse (int slot, const juce::File& file);
    bool isAmpEnabled (int slot) const;
    bool isCabEnabled (int slot) const;
    void loadNAMCapture (int slot, const juce::File& file);
    bool cycleNAMCapture (int slot, int direction);
    juce::String getImpulseResponseName (int slot) const;
    juce::String getNAMCaptureName (int slot) const;
    juce::File getNAMCaptureFile (int slot) const;
    juce::String getNAMCaptureStatus (int slot) const;
    std::array<int, numPreFxStages> getPreFxOrder() const;
    void setPreFxOrder (const std::array<int, numPreFxStages>& order);
    std::array<int, numAmpSlots> getAmpSlotOrder() const;
    void setAmpSlotOrder (const std::array<int, numAmpSlots>& order);
    std::array<int, numIRSlots> getIRSlotOrder() const;
    void setIRSlotOrder (const std::array<int, numIRSlots>& order);
    std::array<int, numPostFxStages> getPostFxOrder() const;
    void setPostFxOrder (const std::array<int, numPostFxStages>& order);
    void resetToDefaults();
    void capturePresetSnapshot();
    void restorePresetSnapshot();
    void promptToSavePreset (std::function<void()> onSaved);
    bool hasUnsavedParameterChanges() const;
    bool isParameterModified (const juce::String& parameterId) const;
    juce::StringArray getUserPresetNames() const;
    juce::File getUserPresetLibraryDirectory() const;
    NAMCaptureSession& getCaptureSession() noexcept { return hardwareCapture; }
    static juce::Result renderCaptureModel (const juce::File& file, const juce::AudioBuffer<float>& input,
                                           juce::AudioBuffer<float>& output);
    bool startDIRecording (double sampleRate);
    bool isDIRecording() const noexcept { return recordingActive.load(); }
    int stopDIRecording (juce::AudioBuffer<float>& destination);
    static bool exportDIWav (const juce::File& file, const juce::AudioBuffer<float>& di, double sampleRate);

    double getAuditionSampleRate() const noexcept { return modelSampleRate.load(); }
    bool renderAudition (const juce::MemoryBlock& state, const juce::AudioBuffer<float>& input,
                         double sampleRate, juce::AudioBuffer<float>& output,
                         const std::function<bool()>& cancelled);
    void playAudition (juce::AudioBuffer<float> audio, double sampleRate, bool loop = false, float rigGain = 1.0f);
    void stopAudition();

    enum class ComparisonRouting { series, pairedIRs, sharedIR };
    struct ComparisonRig
    {
        ComparisonRouting routing = ComparisonRouting::series;
        std::array<juce::File, numAmpSlots> captures;
        std::array<juce::File, numIRSlots> cabinetIRs;
        std::array<bool, numAmpSlots> ampsEnabled {};
        std::array<bool, numIRSlots> cabsEnabled {};
    };
    void applyComparisonRig (const ComparisonRig& rig);
    void setCompareRigGain (float gain) noexcept { compareRigGain.store (gain, std::memory_order_relaxed); }
    void setCompareVolume (float gain) noexcept { compareVolume.store (gain, std::memory_order_relaxed); }

    static constexpr int maxPresetNameLength = 32;
    static constexpr auto presetNameCharacters =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-+().";
    bool canSavePresetName (const juce::String& name) const;
    bool saveUserPreset (const juce::String& name);
    bool loadUserPreset (const juce::String& name, juce::StringArray& missingAssets);
    bool deleteUserPreset (const juce::String& name);
    juce::String getSelectedUserPresetName() const;
    void setSelectedUserPresetName (const juce::String& name);
    bool setMidiLearnTarget (const juce::String& parameterId);
    void armMidiLearn() noexcept;
    bool isMidiLearnArmed() const noexcept;
    bool hasMidiLearnTarget() const noexcept;

    void cancelMidiLearn() noexcept;

    bool takeMidiLearnResult (int& controller, juce::String& parameterId);

    int getMidiMappingCount() const noexcept;

    bool saveMidiMappings() const;

    void setCenteredInput (bool centered) noexcept { centeredInput.store (centered, std::memory_order_relaxed); }
    void setAudioSettingsCallback (std::function<void()> callback) { audioSettingsCallback = std::move (callback); }
    bool hasAudioSettingsCallback() const noexcept { return static_cast<bool> (audioSettingsCallback); }
    void showAudioSettings() { if (audioSettingsCallback) audioSettingsCallback(); }
    void setAudioStatusCallback (std::function<juce::String()> callback) { audioStatusCallback = std::move (callback); }
    juce::String getAudioStatus() const { return audioStatusCallback ? audioStatusCallback() : juce::String(); }
    using CaptureChannels = std::pair<juce::StringArray, juce::StringArray>;
    void setCaptureChannelsCallback (std::function<CaptureChannels()> callback) { captureChannelsCallback = std::move (callback); }
    CaptureChannels getCaptureChannels() const { return captureChannelsCallback ? captureChannelsCallback() : CaptureChannels {}; }


    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    TrackLooper& getLooper() noexcept { return looper; }

private:
    static IRParameters::ParameterLayout createParameterLayout();
    juce::File getUserPresetDirectory() const;
    juce::File getUserPresetFile (const juce::String& name) const;
    juce::File getMidiMappingsFile() const;

    void loadMidiMappings();

    int findMidiParameterIndex (const juce::String& parameterId) const;

    struct BiquadState
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        void set (float nb0, float nb1, float nb2, float na0, float na1, float na2);
        float process (float input);
    };
    void processEqualizer (juce::AudioBuffer<float>& buffer, int channels, int samples,
                           const juce::String& prefix, bool pre);
    void processIRShapeEqualizer (juce::AudioBuffer<float>& buffer, int channels, int samples, int slot);
    void setEqCoefficients (BiquadState& filter, int band, float frequency, float gainDb,
                            double sampleRate, float q = 1.0f);
    void setCutFilterCoefficients (BiquadState& filter, bool highPass, float frequency, double sampleRate);
    struct NAMModel;
    std::unique_ptr<NAMModel> namModels[numAmpSlots];
    std::unique_ptr<NAMModel> boostNAMModel;
    NAMCaptureSession hardwareCapture;
    juce::SpinLock recordingLock;
    juce::AudioBuffer<float> recordingAudio;
    std::atomic<bool> recordingActive { false };
    double recordingRate = 0.0;
    int recordingPosition = 0;
    juce::SpinLock auditionLock;
    juce::AudioBuffer<float> auditionAudio;
    int auditionPosition = 0;
    double auditionRate = 0.0;
    bool auditionLoop = false;
    std::atomic<float> compareVolume { 1.0f };
    std::atomic<float> compareRigGain { 1.0f };
    float currentCompareVolume = 1.0f;
    juce::ThreadPool modelLoader { 1 };
    juce::dsp::Convolution irConvolvers[numIRSlots];
    juce::SpinLock irConvolutionLocks[numIRSlots];
    juce::AudioBuffer<float> irWorkBuffers[numIRSlots];
    juce::AudioBuffer<float> irInputBuffer;
    juce::AudioBuffer<float> ampInputBuffer;
    juce::AudioBuffer<float> ampMixBuffer;
    juce::AudioBuffer<float> ampWorkBuffers[numAmpSlots];
    juce::String irFilePaths[numIRSlots];
    juce::String namFilePaths[numAmpSlots];
    juce::String namDisplayNames[numAmpSlots];
    juce::String boostNAMFilePath;
    juce::String boostNAMDisplayName;
    std::atomic<bool> irLoaded[numIRSlots] {};
    std::atomic<double> modelSampleRate { 48000.0 };
    std::atomic<int> modelMaxBlockSize { 512 };
    std::array<std::atomic<int>, numPreFxStages> preFxOrder { 0, 1, 2, 3 };
    std::array<std::atomic<int>, numAmpSlots> ampSlotOrder { 0, 1 };
    std::array<std::atomic<int>, numIRSlots> irSlotOrder { 0, 1 };
    static constexpr std::array<int, numPostFxStages> defaultPostFxOrder { 2, 0, 1, 3 };
    // Two bits per stage, stored together so the audio thread sees a complete permutation.
    std::atomic<unsigned int> postFxOrder {
        defaultPostFxOrder[0] | (defaultPostFxOrder[1] << 2)
        | (defaultPostFxOrder[2] << 4) | (defaultPostFxOrder[3] << 6)
    };
    juce::MemoryBlock presetSnapshotState;
    std::array<int, numPreFxStages> presetPreFxOrder {};
    std::array<int, numPostFxStages> presetPostFxOrder {};
    std::array<int, numAmpSlots> presetAmpOrder {};
    std::array<int, numIRSlots> presetIROrder {};
    std::unordered_map<std::string, float> presetSnapshot;
    std::unordered_map<std::string, juce::String> presetFileSnapshot;
    std::vector<juce::String> midiParameterIds;

    std::array<std::atomic<int>, 128> midiCCParameterIndices {};

    std::atomic<int> midiLearnTargetIndex { -1 };
    std::atomic<bool> midiLearningArmed { false };

    std::atomic<int> learnedMidiCC { -1 };

    std::atomic<int> learnedMidiParameterIndex { -1 };
    std::atomic<bool> centeredInput { false };
    std::function<void()> audioSettingsCallback;
    std::function<juce::String()> audioStatusCallback;
    std::function<CaptureChannels()> captureChannelsCallback;

    std::array<float, 2> gateEnvelope {};
    std::array<float, 2> gateGain { 1.0f, 1.0f };
    std::array<float, 2> compressorEnvelope {};
    std::array<chowdsp::BBD::BBDDelayLine<16384>, 2> analogDelay;
    std::array<float, 2> analogDelayInput {};
    std::atomic<float> inputPeak { 0.0f }, outputPeak { 0.0f };
    struct PitchShifter;
    std::unique_ptr<PitchShifter> pitchShifter;
    std::atomic<int> pitchLatencySamples { 0 };
    void timerCallback() override;
    std::atomic<bool> inputClipped { false }, outputClipped { false };
    std::array<std::array<BiquadState, 5>, 2> preEqFilters {};
    std::array<std::array<BiquadState, 9>, 2> postEqFilters {};
    std::array<std::array<std::array<BiquadState, 3>, 2>, numAmpSlots> ampToneEqFilters {};
    std::array<std::array<std::array<BiquadState, 2>, 2>, numAmpSlots> ampCrossoverFilters {};
    std::array<std::array<std::array<BiquadState, 3>, 2>, numIRSlots> irShapeEqFilters {};
    std::array<std::array<BiquadState, 3>, 2> boostEqFilters {};
    std::array<WdfBoostCircuit, 2> boostCircuits {};
    std::array<TubeScreamerCircuit, 2> tubeScreamerCircuits {};
    std::array<BiquadState, 2> compressorToneFilters {};
    std::array<BiquadState, 2> compressorLowEqFilters {};
    std::array<BiquadState, 2> compressorBrightFilters {};
    std::array<BiquadState, 2> delayHighPassFilters {}, delayLowPassFilters {};
    std::array<BiquadState, 2> reverbHighPassFilters {}, reverbLowPassFilters {};
    std::array<float, 2> compressorBrightMix {};
    float delayDuckEnvelope = 0.0f;
    std::array<float, 2> preLowState {};
    std::array<float, 2> preHighState {};
    std::array<float, 2> postLowState {};
    std::array<float, 2> postHighState {};
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> delayLines[2];
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> reverbPreDelayLines[2];
    juce::SpinLock reverbConvolutionLock;
    juce::dsp::Convolution reverbConvolver;
    juce::String reverbIRPath;
    std::atomic<bool> reverbIRLoaded { false };
    juce::AudioBuffer<float> reverbWorkBuffer;
    StereoChorus classicChorus;
    TakeCareChorus chorus;
    TrackLooper looper;
    juce::dsp::Limiter<float> outputSafetyLimiter;
    airwindows::KPlate140 plateReverb;
    LeadTimeEffects::StereoDelay leadDelay;
    LeadTimeEffects::StereoPlate leadPlate;
    DragonflyRoom roomReverb;
    airwindows::Galactic2 cloudReverb;

    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NAMplifiedAudioProcessor)
};
