#include "PluginProcessor.h"
#include "NAMCaptureReference.h"
#include "NAMCaptureFiles.h"

#include <array>
#include <chrono>
#include <numeric>
#include <cmath>
#include <complex>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace
{
constexpr int sampleRate = 48000;
constexpr int blockSize = 128;

void require (bool condition, const char* message)
{
    if (! condition)
        throw std::runtime_error (message);
}

bool near (double actual, double expected, double tolerance)
{
    return std::abs (actual - expected) <= tolerance;
}

void set (NAMplifiedAudioProcessor& processor, const char* id, float value)
{
    auto* parameter = processor.parameters.getParameter (id);
    require (parameter != nullptr, id);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
}

void looperTests()
{
    using Action = TrackLooper::Action;
    using State = TrackLooper::TrackState;
    TrackLooper looper;
    constexpr int rate = 1000;
    constexpr int beat = rate / 2;
    juce::AudioBuffer<float> buffer (1, beat);
    const auto advance = [&] (int samples, int meter = 4, float tempo = 120.0f)
    {
        while (samples > 0)
        {
            const auto count = juce::jmin (samples, buffer.getNumSamples());
            buffer.clear();
            looper.process (buffer, 1, count, true, false, tempo, meter);
            samples -= count;
        }
    };

    looper.prepare (rate);
    looper.request (0, Action::record);
    advance (1);
    require (looper.getState (0) == State::queued, "Track must be queued during count-in");
    for (int number = 1; number <= 4; ++number)
    {
        require (looper.getCountInBeat() == number, "4/4 should show four beats even with click disabled");
        advance (number == 4 ? beat - 1 : beat);
    }
    require (looper.getState (0) == State::queued, "Recording must wait for the full count-in");
    advance (3 * beat);
    require (looper.getState (0) == State::recording, "Recording should begin after count-in");
    looper.request (0, Action::record);
    advance (1);
    require (looper.isFinishingAtBarEnd(), "An early finish should wait for the bar line");
    advance (beat - 1);
    require (looper.getState (0) == State::playing && near (looper.getLengthSeconds(), 2.0, 0.001),
             "The early finish should produce one full 4/4 bar");

    looper.requestReset();
    advance (1, 3);
    looper.request (0, Action::record);
    advance (6 * beat + 100, 3);
    looper.request (0, Action::record);
    advance (1, 3);
    require (looper.getState (0) == State::playing && near (looper.getLengthSeconds(), 1.5, 0.001),
             "A late finish within half a beat should snap back to the previous 3/4 bar");

    looper.requestReset();
    advance (1, 7, 60.0f);
    looper.request (0, Action::record);
    advance (63000, 7, 60.0f);
    require (looper.getState (0) == State::playing && near (looper.getLengthSeconds(), 56.0, 0.001),
             "The time limit should stop at the last full 7/8 bar under 60 seconds");
}

void looperLengthAndSyncTests()
{
    using Action = TrackLooper::Action;
    using State = TrackLooper::TrackState;
    constexpr int rate = 1000;
    constexpr int bar = 2000;
    TrackLooper looper;
    juce::AudioBuffer<float> buffer (1, 211);
    const auto advance = [&] (int samples, int bars, bool countIn, const TrackLooper::HostTiming* host = nullptr)
    {
        while (samples > 0)
        {
            const auto count = juce::jmin (samples, buffer.getNumSamples());
            buffer.clear();
            juce::FloatVectorOperations::fill (buffer.getWritePointer (0), 0.1f, count);
            looper.process (buffer, 1, count, true, false, 120.0f, 4, bars, countIn, host);
            samples -= count;
        }
    };
    for (const auto bars : { 1, 2, 4 })
    {
        looper.prepare (rate);
        looper.request (0, Action::record);
        advance (1, bars, false);
        require (looper.getState (0) == State::recording, "Count-in off must record from the first sample");
        looper.request (0, Action::record);
        advance (bar * bars - 2, bars, false);
        require (looper.getState (0) == State::recording, "A fixed length must ignore the manual finish command");
        advance (1, bars, false);
        require (looper.getState (0) == State::playing && looper.hasFinishedFixedTake() && ! looper.isPlaying()
                 && near (looper.getLengthSeconds(), bars * 2.0, 0.001),
                 "A fixed take must finish and stop exactly at the requested bar");
        advance (bar * bars + 43, bars, false);
        require (near (buffer.getSample (0, 10), 0.1f, 0.0001) && looper.getElapsedSeconds() == 0.0f,
                 "The finished take must not repeat before Play");
        looper.togglePlayback();
        advance (75, bars, false);
        require (looper.isPlaying() && ! looper.hasFinishedFixedTake() && buffer.getSample (0, 10) > 0.15f,
                 "Play must start the saved fixed take");
    }

    looper.prepare (rate);
    looper.request (0, Action::record);
    advance (bar, 1, true);
    require (looper.getState (0) == State::queued, "An optional count-in must wait a full bar");
    advance (1, 1, true);
    require (looper.getState (0) == State::recording && near (looper.getElapsedSeconds(), 0.001, 0.0001),
             "The count-in must not enter the recorded take");

    looper.prepare (rate);
    looper.request (0, Action::record);
    TrackLooper::HostTiming host { 150.0, 6, 8, 1.5, 0.0, true, false };
    advance (bar, 1, false, &host);
    require (looper.getState (0) == State::queued && looper.isWaitingForHost(),
             "A stopped DAW must keep the take armed");
    host.playing = true;
    advance (600, 1, false, &host); // Half of the host's 6/8 bar at 150 quarter notes per minute.
    require (looper.getState (0) == State::queued, "The take must wait for the host's next downbeat");
    advance (1, 1, false, &host);
    require (looper.getState (0) == State::recording, "Recording must start on the host's downbeat");
    advance (1199, 1, false, &host);
    require (looper.hasFinishedFixedTake() && ! looper.isPlaying()
             && near (looper.getLengthSeconds(), 1.2, 0.001),
             "The take must stop after one host bar at the host BPM and denominator");
    looper.togglePlayback();
    advance (117, 1, false, &host);
    const auto position = looper.getElapsedSeconds();
    host.playing = false;
    advance (800, 1, false, &host);
    require (near (looper.getElapsedSeconds(), position, 0.0001),
             "Stopping the host must pause the loop position");
    host.playing = true;
    advance (83, 1, false, &host);
    require (near (looper.getElapsedSeconds(), 0.2, 0.0001),
             "Starting the host must resume the captured loop");
}

void looperCountInAudioTests()
{
    using State = TrackLooper::TrackState;
    TrackLooper looper;
    constexpr int rate = 8000;
    constexpr int beatSamples = rate / 2;
    looper.prepare (rate);
    juce::AudioBuffer<float> audio (1, beatSamples);
    const auto advanceBeat = [&]
    {
        audio.clear();
        looper.process (audio, 1, beatSamples, true, false, 120.0f, 4, 1, true);
    };

    looper.request (0, TrackLooper::Action::record);
    for (int beat = 1; beat <= 4; ++beat)
    {
        advanceBeat();
        require (looper.getCountInBeat() == beat && looper.getState (0) == State::queued,
                 "The count-in should display the current beat through the whole beat");
        require (audio.getMagnitude (0, 0, beatSamples) > 0.05f,
                 "Every count-in beat must be audible with the playback metronome disabled");
    }

    for (int beat = 1; beat <= 4; ++beat)
    {
        advanceBeat();
        require (audio.getMagnitude (0, 0, beatSamples) == 0.0f,
                 "Click off must keep the output quiet after the count-in");
    }
    require (looper.hasFinishedFixedTake(), "Count-in must not add samples to a fixed take");
    looper.togglePlayback();
    advanceBeat();
    require (audio.getMagnitude (0, 0, beatSamples) == 0.0f,
             "The count-in must not be audible in playback of the recorded take");
}

void looperTrackTests()
{
    using Action = TrackLooper::Action;
    using State = TrackLooper::TrackState;
    constexpr int rate = 8000;
    TrackLooper looper;
    looper.prepare (rate);
    juce::AudioBuffer<float> buffer (1, rate);
    const auto render = [&] (int count, float input = 0.0f, bool click = false)
    {
        juce::FloatVectorOperations::fill (buffer.getWritePointer (0), input, count);
        looper.process (buffer, 1, count, true, click, 120.0f, 2);
    };

    looper.request (0, Action::record);
    render (rate);
    render (rate, 0.1f);
    looper.request (0, Action::record);
    render (rate);
    require (looper.getState (0) == State::playing, "First track should loop after recording");
    const auto first = buffer.getSample (0, 100);
    require (first > 0.05f, "First track should play its recorded input");

    looper.request (1, Action::record);
    render (rate);
    render (rate, 0.2f, true);
    require (looper.getState (1) == State::playing, "Second track should stop at the same loop boundary");
    render (rate);
    for (int i = 80; i < 160; ++i)
        require (near (buffer.getSample (0, i), 3.0f * first, 0.0001),
                 "Second track should record guitar alone, excluding playback and the click");

    looper.setTrackLevel (1, 0.5f);
    render (rate);
    require (near (buffer.getSample (0, rate / 2), 2.0f * first, 0.0001),
             "Track level should change only the selected track");
    looper.request (1, Action::mute);
    render (rate);
    require (near (buffer.getSample (0, 100), first, 0.0001), "Muting should leave the other track audible");
    looper.request (0, Action::clear);
    render (rate);
    require (looper.getState (0) == State::empty && looper.getState (1) == State::muted,
             "Clearing one track should preserve the other");
}

void looperHostTests (NAMplifiedAudioProcessor& processor)
{
    struct PlayHead final : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override { return position; }
        PositionInfo position;
    };
    PlayHead playHead;
    playHead.position.setBpm (150.0);
    playHead.position.setTimeSignature (juce::AudioPlayHead::TimeSignature { 6, 8 });
    playHead.position.setPpqPosition (0.0);
    playHead.position.setPpqPositionOfLastBarStart (0.0);
    processor.setPlayHead (&playHead);
    processor.prepareToPlay (sampleRate, blockSize);
    set (processor, "looperOn", 1);
    set (processor, "looperLength", 1);
    set (processor, "looperCountIn", 0);
    set (processor, "looperHostSync", 1);
    auto& looper = processor.getLooper();
    juce::AudioBuffer<float> audio (2, blockSize);
    juce::MidiBuffer midi;
    const auto advance = [&]
    {
        audio.clear();
        processor.processBlock (audio, midi);
    };
    looper.request (0, TrackLooper::Action::record);
    advance();
    require (looper.getState (0) == TrackLooper::TrackState::queued && looper.isWaitingForHost(),
             "The processor must pass the host's stopped transport to the enabled looper");
    playHead.position.setIsPlaying (true);
    advance();
    require (looper.getState (0) == TrackLooper::TrackState::recording
             && near (looper.getLengthSeconds(), 1.2, 0.001),
             "The looper parameters must use the host's tempo and meter at the downbeat");
    processor.setPlayHead (nullptr);
}

void presetRoundtripTests (std::unique_ptr<NAMplifiedAudioProcessor>& processor)
{
    constexpr auto name = "Regression Roundtrip + FX";
    constexpr std::array order { 3, 1, 0, 2 };
    set (*processor, "delayTime", 320.0f);
    set (*processor, "chorusOn", 1);
    set (*processor, "masterVolume", -6.0f);
    processor->setPreFxOrder (order);
    require (processor->saveUserPreset (name), "Could not save the regression preset");

    processor.reset();
    processor = std::make_unique<NAMplifiedAudioProcessor>();
    set (*processor, "delayTime", 120.0f);
    set (*processor, "chorusOn", 0);
    set (*processor, "masterVolume", -15.0f);
    processor->setPreFxOrder ({ 0, 1, 2, 3 });
    juce::StringArray missingAssets;
    require (processor->loadUserPreset (name, missingAssets) && missingAssets.isEmpty(),
             "Fresh processor should load the saved preset");
    const auto value = [&] (const char* id) { return processor->parameters.getRawParameterValue (id)->load(); };
    require (near (value ("delayTime"), 320.0f, 0.01) && value ("chorusOn") == 1.0f,
             "Loading should restore saved effect parameters");
    require (processor->getPreFxOrder() == order, "Loading should restore the saved effect order");
    require (near (value ("masterVolume"), -15.0f, 0.01), "Loading should preserve the current global master volume");
}

void presetNameTests (NAMplifiedAudioProcessor& processor)
{
    for (const auto* name : { "Lead + Boost (A2)", "Clean_01", "Rhythm-2.0" })
        require (processor.canSavePresetName (name), "A supported name was rejected");
    for (const auto* name : { "", " ", " Lead", "Lead ", ".Lead", "../Lead", "Artist/Sedosa/Lead",
                              "Sub\\Lead", "Lead\nBreak", "Lead;command" })
        require (! processor.canSavePresetName (name), "An invalid preset name was accepted");
    require (processor.canSavePresetName (juce::String::repeatedString ("A", 32)), "32 characters should be allowed");
    require (! processor.canSavePresetName (juce::String::repeatedString ("A", 33)), "New names over 32 characters should be rejected");
}

void routingTests (NAMplifiedAudioProcessor& processor)
{
    auto layout = processor.getBusesLayout();
    layout.getChannelSet (true, 0) = juce::AudioChannelSet::mono();
    layout.getChannelSet (false, 0) = juce::AudioChannelSet::stereo();
    require (processor.setBusesLayout (layout), "Mono input must support stereo output");
    processor.prepareToPlay (sampleRate, blockSize);
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    const auto renderStereo = [&]
    {
        for (int block = 0; block < 12; ++block)
        {
            buffer.clear();
            for (int i = 0; i < blockSize; ++i)
                buffer.setSample (0, i, 0.025f);
            processor.processBlock (buffer, midi);
        }
        return std::array { buffer.getSample (0, 64), buffer.getSample (1, 64) };
    };
    const auto renderLevel = [&]
    {
        const auto stereo = renderStereo();
        require (near (stereo[0], stereo[1], 0.00001),
                 "A mono input must reach both stereo outputs equally");
        return stereo[0];
    };

    set (processor, "ampRouting", 1);
    set (processor, "amp1In", 0);
    set (processor, "amp2In", 6);
    set (processor, "amp1On", 1);
    set (processor, "amp2On", 0);
    const auto ampOne = renderLevel();
    set (processor, "amp1On", 0);
    set (processor, "amp2On", 1);
    const auto ampTwo = renderLevel();
    set (processor, "amp1On", 1);
    const auto blended = renderLevel();
    require (ampOne > 0.005f && near (ampTwo / ampOne, 2.0, 0.025),
             "With one amp enabled its full signal should reach the output");
    require (near (blended, (ampOne + ampTwo) * 0.5, 0.0005), "Two active amps should be mixed equally");

    set (processor, "ampParallelBlend", 0.8f);
    require (near (renderLevel(), ampOne * 0.8f + ampTwo * 0.2f, 0.0005),
             "Parallel blend should weight the two active amps");
    set (processor, "ampParallelBlend", 1.0f);
    require (near (renderLevel(), ampOne, 0.0005), "100/0 should isolate Amp 1");
    set (processor, "ampParallelBlend", 0.0f);
    require (near (renderLevel(), ampTwo, 0.0005), "0/100 should isolate Amp 2");
    set (processor, "amp2On", 0);
    require (near (renderLevel(), ampOne, 0.0005), "The remaining amp should receive 100% regardless of blend");
    set (processor, "amp2On", 1);
    set (processor, "ampParallelBlend", 0.5f);
    set (processor, "parallelOutput", 1);
    const auto split = renderStereo();
    require (near (split[0], ampOne * 0.5f, 0.0005) && near (split[1], ampTwo * 0.5f, 0.0005),
             "Split output must put Amp 1 on the left and Amp 2 on the right");
    set (processor, "ampParallelBlend", 0.0f);
    const auto rightOnly = renderStereo();
    require (std::abs (rightOnly[0]) < 0.0001f && near (rightOnly[1], ampTwo, 0.0005),
             "A muted route must not leak into the opposite channel");
    set (processor, "ampParallelBlend", 0.5f);
    set (processor, "outputMode", 1);
    require (near (renderLevel(), blended, 0.0005), "Mono output must retain the full original blend level");
    set (processor, "outputMode", 0);
    set (processor, "amp2On", 0);
    require (near (renderLevel(), ampOne, 0.0005), "One amp must remain centred in split mode");
    set (processor, "parallelOutput", 0);
    set (processor, "ampParallelBlend", 0.5f);
    set (processor, "amp1On", 0);
    set (processor, "amp2On", 0);
    set (processor, "delayOn", 1);
    set (processor, "delayMode", 2);
    set (processor, "delayType", 0);
    set (processor, "delayTime", 20);
    set (processor, "delayFeedback", 0.7f);
    set (processor, "delayMix", 0.5f);
    std::array<std::array<float, 2>, 4> peaks {};
    for (int offset = 0; offset < 3072; offset += blockSize)
    {
        buffer.clear();
        if (offset == 0)
            buffer.setSample (0, 0, 0.3f);
        processor.processBlock (buffer, midi);
        for (int i = 0; i < blockSize; ++i)
        {
            const auto position = offset + i;
            const auto window = position >= 2850 ? 3u : position >= 1890 ? 2u : position >= 930 ? 1u : 0u;
            for (size_t channel = 0; channel < 2; ++channel)
                peaks[window][channel] = juce::jmax (peaks[window][channel],
                    std::abs (buffer.getSample (static_cast<int> (channel), i)));
        }
    }
    require (peaks[0][0] > 0.01f && near (peaks[0][0], peaks[0][1], 0.00001), "Ping Pong dry signal must remain centered");
    for (size_t echo = 1; echo <= 3; ++echo)
    {
        const auto channel = (echo - 1) % 2;
        require (peaks[echo][channel] > 0.003f && peaks[echo][1 - channel] < 0.001f,
                 "Ping Pong echoes should alternate left, right, left");
    }
}

juce::File makeIR (const juce::File& testHome, const char* filename, float polarity, bool stereo = false)
{
    const auto file = testHome.getChildFile (filename);
    auto stream = std::unique_ptr<juce::OutputStream> (file.createOutputStream());
    require (stream != nullptr, "Could not open the temporary IR file");
    stream->setPosition (0);
    juce::WavAudioFormat format;
    auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions {}
        .withSampleRate (sampleRate).withNumChannels (stereo ? 2 : 1).withBitsPerSample (24));
    require (writer != nullptr, "Could not create the IR fixture");
    juce::AudioBuffer<float> ir (stereo ? 2 : 1, 32);
    ir.clear();
    ir.setSample (0, 0, polarity * 0.5f);
    ir.setSample (0, 8, polarity * 0.25f);
    if (stereo)
    {
        ir.setSample (1, 0, polarity);
        ir.setSample (1, 8, polarity * 0.5f);
    }
    require (writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples()), "Could not write the IR fixture");
    return file;
}

void cabTests (NAMplifiedAudioProcessor& processor, const juce::File& testHome)
{
    processor.loadImpulseResponse (0, makeIR (testHome, "cab-positive.wav", 1.0f));
    processor.loadImpulseResponse (1, makeIR (testHome, "cab-negative.wav", -1.0f));
    require (processor.getImpulseResponseName (0) == "cab-positive.wav"
             && processor.getImpulseResponseName (1) == "cab-negative.wav", "Both fixtures should load");

    processor.prepareToPlay (sampleRate, blockSize);
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    const auto render = [&] (bool cabOne, bool cabTwo)
    {
        set (processor, "ir1On", cabOne ? 1.0f : 0.0f);
        set (processor, "ir2On", cabTwo ? 1.0f : 0.0f);
        for (int block = 0; block < 12; ++block)
        {
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                for (int i = 0; i < blockSize; ++i)
                    buffer.setSample (ch, i, 0.02f);
            processor.processBlock (buffer, midi);
        }
        return buffer.getSample (0, 64);
    };

    const auto dry = render (false, false);
    const auto cabOne = render (true, false);
    const auto cabTwo = render (false, true);
    const auto both = render (true, true);
    require (dry > 0.005f, "Both disabled cabs should pass the signal through");
    require (cabOne > 0.005f && near (cabTwo, -cabOne, 0.0005),
             "Each isolated cab should use its own IR and preserve its polarity");
    require (std::abs (both) < 0.0005f, "The two opposite-polarity IRs should cancel at 50/50");
    set (processor, "irParallelBlend", 0.8f);
    require (near (render (true, true), cabOne * 0.8f + cabTwo * 0.2f, 0.0005),
             "Cabinet blend should weight the two active IRs");
    set (processor, "irParallelBlend", 1.0f);
    require (near (render (true, true), cabOne, 0.0005), "100/0 should isolate Cab 1");
    set (processor, "irParallelBlend", 0.0f);
    require (near (render (true, true), cabTwo, 0.0005), "0/100 should isolate Cab 2");
    require (near (render (true, false), cabOne, 0.0005) && near (render (false, true), cabTwo, 0.0005),
             "Turning either cab off should restore full level on the remaining branch");

    juce::MemoryBlock validState;
    processor.getStateInformation (validState);
    auto invalidState = juce::AudioProcessor::getXmlFromBinary (validState.getData(), static_cast<int> (validState.getSize()));
    require (invalidState != nullptr, "Cabinet test state should be readable");
    const auto unreadableIR = testHome.getChildFile ("unreadable.wav");
    require (unreadableIR.replaceWithText ("Invalid WAV"), "The unreadable IR fixture should be created");
    invalidState->setAttribute ("irFile2", unreadableIR.getFullPathName());
    juce::MemoryBlock invalidStateData;
    juce::AudioProcessor::copyXmlToBinary (*invalidState, invalidStateData);
    processor.setStateInformation (invalidStateData.getData(), static_cast<int> (invalidStateData.getSize()));
    require (processor.getImpulseResponseName (1) == "No IR loaded", "An unreadable IR must not be shown as loaded");
    require (near (render (false, true), dry, 0.0005), "An unreadable IR must not reuse the previous IR");
    processor.setStateInformation (validState.getData(), static_cast<int> (validState.getSize()));
    require (near (render (false, true), cabTwo, 0.0005), "A subsequent valid state should restore its IR");
}

void centeredCabTests (NAMplifiedAudioProcessor& processor, const juce::File& testHome)
{
    processor.setCenteredInput (true);
    processor.loadImpulseResponse (0, makeIR (testHome, "unequal-stereo.wav", 1.0f, true));
    set (processor, "ir1On", 1);
    processor.prepareToPlay (sampleRate, blockSize);
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    for (int block = 0; block < 64; ++block)
    {
        buffer.clear();
        juce::FloatVectorOperations::fill (buffer.getWritePointer (1), 0.05f, blockSize);
        processor.processBlock (buffer, midi);
    }
    require (buffer.getMagnitude (0, blockSize) > 0.001f, "The centered cab must remain audible");
    for (int i = 0; i < blockSize; ++i)
        require (near (buffer.getSample (0, i), buffer.getSample (1, i), 0.00001),
                 "A stereo cabinet IR with unequal channels must keep centered guitar equally loud on both outputs");
}

void leadEffectsTests (NAMplifiedAudioProcessor& processor)
{
    struct TempoHead final : juce::AudioPlayHead
    {
        PositionInfo position;
        juce::Optional<PositionInfo> getPosition() const override { return position; }
    };
    TempoHead host;
    host.position.setBpm (150.0);
    processor.setPlayHead (&host);
    set (processor, "outputMode", 0.0f);
    for (const auto* id : { "gateOn", "compOn", "boostOn", "preEqOn", "postOn", "amp1On", "amp2On",
                            "ir1On", "ir2On", "chorusOn", "looperOn", "reverbOn" })
        set (processor, id, 0.0f);
    set (processor, "outputGain", -12);
    set (processor, "delayOn", 1);
    set (processor, "delayLead", 1);
    set (processor, "delayDivision", 2);
    set (processor, "delayTime", 80);
    set (processor, "delayMode", 2);
    set (processor, "delayFeedback", 0.65f);
    set (processor, "delayMix", 0.70f);
    set (processor, "delayModulation", 0);
    set (processor, "delayDuck", 0);

    for (int rate : { 44100, 48000 })
        for (int block : { 64, 128 })
        {
            processor.prepareToPlay (rate, block);
            const int onset = rate / 4;
            const int delay = juce::roundToInt (rate * 0.3);
            const int length = rate * 2;
            juce::AudioBuffer<float> output (2, length), buffer (2, block);
            juce::MidiBuffer midi;
            for (int offset = 0; offset < length; offset += block)
            {
                buffer.clear();
                if (offset <= onset && onset < offset + block)
                    for (int channel = 0; channel < 2; ++channel)
                        buffer.setSample (channel, onset - offset, 0.5f);
                processor.processBlock (buffer, midi);
                for (int channel = 0; channel < 2; ++channel)
                    output.copyFrom (channel, offset, buffer, channel, 0, juce::jmin (block, length - offset));
            }
            require (output.getMagnitude (0, onset + 16, delay - 32) < 0.00001f,
                     "Host sync must avoid echo before the dotted eighth.");
            require (std::abs (output.getSample (0, onset + delay)) > 0.07f
                         && output.getMagnitude (1, onset + delay - 2, 5) < 0.00001f,
                     "The first dotted eighth must arrive on the left at 150 BPM.");
            require (output.getMagnitude (1, onset + 2 * delay - 1, 6) > 0.02f,
                     "The next ping-pong repeat must arrive on the right.");
        }
    processor.setPlayHead (nullptr);

    for (int rate : { 44100, 48000 })
        for (int block : { 64, 128 })
        {
            LeadTimeEffects::StereoDelay delay;
            LeadTimeEffects::StereoPlate plate;
            delay.prepare (rate);
            plate.prepare (rate);
            LeadTimeEffects::StereoDelay::Settings d { 83.0f, 0.90f, 0.48f, 160.0f, 7300.0f,
                                                       0.82f, -30.0f, 120.0f, 0.18f, true, true };
            LeadTimeEffects::StereoPlate::Settings p { 1.0f, 0.47f, 27.0f, 0.43f, 1.0f,
                                                       125.0f, 6700.0f, true };
            juce::AudioBuffer<float> buffer (2, block);
            float peak = 0.0f, bypassTail = 0.0f;
            double early = 0.0, late = 0.0, side = 0.0, mid = 0.0;
            for (int offset = 0; offset < rate * 11; offset += block)
            {
                buffer.clear();
                if (offset < rate / 4)
                {
                    d.milliseconds = (offset / block) % 2 == 0 ? 83.0f : 239.0f;
                    auto* left = buffer.getWritePointer (0);
                    auto* right = buffer.getWritePointer (1);
                    for (int i = 0; i < block; ++i)
                        left[i] = right[i] = 0.22f * std::sin (0.03f * static_cast<float> (offset + i));
                }
                else
                    d.enabled = p.enabled = false;
                delay.process (buffer, 2, d);
                plate.process (buffer, 2, p);
                for (int i = 0; i < block; ++i)
                {
                    const auto a = buffer.getSample (0, i), b = buffer.getSample (1, i);
                    require (std::isfinite (a) && std::isfinite (b), "Feedback output must stay finite.");
                    peak = juce::jmax (peak, std::abs (a), std::abs (b));
                    if (offset >= rate / 4 && offset < rate)
                    {
                        bypassTail = juce::jmax (bypassTail, std::abs (a), std::abs (b));
                        mid += (a + b) * (a + b);
                        side += (a - b) * (a - b);
                        early += a * a + b * b;
                    }
                    if (offset >= rate * 8)
                        late += a * a + b * b;
                }
            }
            require (peak < 1.0f && bypassTail > 0.001f, "Automation and bypass should retain bounded tails.");
            require (late < early * 0.012 && side > early * 0.005 && mid > early * 0.02,
                     "The tail should decay, have stereo energy, and remain audible in mono.");
        }

    juce::StringArray missing;
    require (processor.loadUserPreset ("Artist/Sedosa/Wide Lead", missing) && missing.isEmpty(),
             "The Wide Lead preset must load with its factory capture.");
    require (processor.parameters.getRawParameterValue ("delayLead")->load() > 0.5f
                 && processor.parameters.getRawParameterValue ("plateLead")->load() > 0.5f,
             "Wide Lead must select both new algorithms.");
    require (processor.loadUserPreset ("Artist/Sedosa/JP2CP KOY Lead", missing)
                 && processor.parameters.getRawParameterValue ("delayLead")->load() < 0.5f
                 && processor.parameters.getRawParameterValue ("plateLead")->load() < 0.5f,
             "Legacy presets must restore legacy engines after a new preset has been used.");
}

void delayTests (NAMplifiedAudioProcessor& processor)
{
    set (processor, "delayOn", 1);
    set (processor, "delayTime", 20);
    set (processor, "delayFeedback", 0);
    set (processor, "delayMix", 1);
    set (processor, "delayMode", 1);
    set (processor, "delayType", 0);
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    const auto render = [&] (bool monoOutput)
    {
        set (processor, "outputMode", monoOutput ? 1.0f : 0.0f);
        processor.prepareToPlay (sampleRate, blockSize);
        std::array<std::array<float, 2>, 3> peaks {};
        for (int offset = 0; offset < 3072; offset += blockSize)
        {
            buffer.clear();
            if (offset == 0)
                buffer.setSample (1, 0, 0.25f);
            processor.processBlock (buffer, midi);
            for (int i = 0; i < blockSize; ++i)
            {
                const auto position = offset + i;
                const auto window = position >= 1890 ? 2u : position >= 930 ? 1u : 0u;
                for (size_t ch = 0; ch < 2; ++ch)
                    peaks[window][ch] = juce::jmax (peaks[window][ch],
                        std::abs (buffer.getSample (static_cast<int> (ch), i)));
            }
        }
        return peaks;
    };

    const auto stereo = render (false);
    require (stereo[0][1] < 0.001f && stereo[1][1] > 0.02f && stereo[1][0] < 0.001f,
             "Fully wet Standard delay should repeat only on the input side after the selected time");
    require (stereo[2][1] < 0.001f, "Zero feedback should not create a second echo");
    const auto mono = render (true);
    require (near (mono[1][0], stereo[1][1] * 0.5, 0.001) && near (mono[1][0], mono[1][1], 0.00001),
             "Global Mono must fold the Standard delay to both outputs");
}

void effectRoutingTests (NAMplifiedAudioProcessor& processor)
{
    using Position = NAMplifiedAudioProcessor::EffectPosition;
    set (processor, "ampRouting", 1);
    set (processor, "amp2On", 1);
    set (processor, "ampParallelBlend", 0.75f);
    set (processor, "delayOn", 1);
    set (processor, "delayTime", 20);
    set (processor, "delayFeedback", 0);
    set (processor, "delayMix", 1);

    const auto render = [&] (Position position)
    {
        set (processor, "delayPosition", static_cast<float> (position));
        processor.prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        float dry = 0.0f;
        float echo = 0.0f;
        for (int block = 0; block < 16; ++block)
        {
            buffer.clear();
            if (block == 0)
                buffer.setSample (1, 0, 0.08f);
            processor.processBlock (buffer, midi);
            require (buffer.getMagnitude (0, 0, blockSize) < 0.0001f,
                     "Routing a stereo delay must preserve channel isolation");
            auto& peak = block < 7 ? dry : echo;
            peak = juce::jmax (peak, buffer.getMagnitude (1, 0, blockSize));
        }
        return std::pair { dry, echo };
    };

    const auto [postDry, postEcho] = render (Position::afterMixer);
    const auto [preDry, preEcho] = render (Position::beforeAmps);
    const auto [aDry, aEcho] = render (Position::pathA);
    const auto [bDry, bEcho] = render (Position::pathB);
    require (postDry < 0.0001f && postEcho > 0.005f
             && preDry < 0.0001f && near (preEcho, postEcho, 0.0001),
             "A fully wet delay before the split or after the mixer must cover both paths");
    require (aDry > 0.005f && near (bDry, 3.0f * aDry, 0.0001)
             && near (aEcho, 0.75f * postEcho, 0.0001) && near (bEcho, 0.25f * postEcho, 0.0001),
             "A branch delay must affect only its own weighted path");

    set (processor, "parallelIRMode", 1);
    const auto [sharedDry, sharedEcho] = render (Position::pathB);
    require (near (sharedDry, bDry, 0.0001) && near (sharedEcho, bEcho, 0.0001),
             "Shared cab routing must keep a path effect ahead of the merge");

    set (processor, "amp1On", 0);
    const auto [inactiveDry, inactiveEcho] = render (Position::pathA);
    const auto [singleDry, singleEcho] = render (Position::pathB);
    require (inactiveDry > 0.005f && inactiveEcho < 0.0001f
             && singleDry < 0.0001f && near (singleEcho, postEcho, 0.0001),
             "An inactive branch must not leak and the sole active branch must play at full level");

    set (processor, "amp2On", 0);
    const auto [noAmpDry, noAmpEcho] = render (Position::pathB);
    require (near (noAmpDry, inactiveDry, 0.0001) && noAmpEcho < 0.0001f,
             "With both amps off, a path effect should leave the direct signal untouched");
    set (processor, "amp2On", 1);

    set (processor, "ampRouting", 0);
    const auto [seriesDry, seriesEcho] = render (Position::pathB);
    require (seriesDry < 0.0001f && near (seriesEcho, postEcho, 0.0001),
             "Series must render a saved branch assignment after the mixer");

    set (processor, "ampRouting", 1);
    set (processor, "parallelIRMode", 0);
    set (processor, "amp1On", 1);
    set (processor, "ampParallelBlend", 0.5f);
    set (processor, "parallelOutput", 1);
    set (processor, "delayPosition", static_cast<float> (Position::pathA));
    processor.prepareToPlay (sampleRate, blockSize);
    juce::AudioBuffer<float> splitBuffer (2, blockSize);
    juce::MidiBuffer splitMidi;
    float leftEcho = 0.0f;
    float rightDry = 0.0f;
    for (int block = 0; block < 16; ++block)
    {
        splitBuffer.clear();
        if (block == 0)
            splitBuffer.setSample (1, 0, 0.08f);
        processor.processBlock (splitBuffer, splitMidi);
        const auto left = splitBuffer.getMagnitude (0, 0, blockSize);
        const auto right = splitBuffer.getMagnitude (1, 0, blockSize);
        if (block < 7)
        {
            require (left < 0.0001f, "The fully wet Amp 1 path must have no dry transient");
            rightDry = juce::jmax (rightDry, right);
        }
        else
        {
            require (right < 0.0001f, "Amp 1's delay must not leak into the dry Amp 2 output");
            leftEcho = juce::jmax (leftEcho, left);
        }
    }
    require (leftEcho > 0.005f && rightDry > 0.005f,
             "Routing must fold Amp 1's stereo delay to the left and preserve the right dry path");
    set (processor, "delayPosition", static_cast<float> (Position::pathB));

    set (processor, "reverbPosition", static_cast<float> (Position::beforeAmps));
    set (processor, "chorusPosition", static_cast<float> (Position::pathA));
    juce::MemoryBlock saved;
    processor.getStateInformation (saved);
    auto legacy = juce::ValueTree::fromXml (*juce::AudioProcessor::getXmlFromBinary (
        saved.getData(), static_cast<int> (saved.getSize())));
    for (const auto* id : { "delayPosition", "reverbPosition", "chorusPosition" })
        legacy.removeChild (legacy.getChildWithProperty ("id", id), nullptr);
    juce::MemoryBlock legacyState;
    juce::AudioProcessor::copyXmlToBinary (*legacy.createXml(), legacyState);
    processor.setStateInformation (legacyState.getData(), static_cast<int> (legacyState.getSize()));
    for (const auto* id : { "delayPosition", "reverbPosition", "chorusPosition" })
        require (processor.parameters.getRawParameterValue (id)->load() == 0.0f,
                 "Loading an older preset must restore the original post-mixer routing");
    processor.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    require (processor.parameters.getRawParameterValue ("delayPosition")->load() == 3.0f
             && processor.parameters.getRawParameterValue ("reverbPosition")->load() == 1.0f
             && processor.parameters.getRawParameterValue ("chorusPosition")->load() == 2.0f,
             "Each effect position must round-trip independently");
}

void chorusTests (NAMplifiedAudioProcessor& processor)
{
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    const auto render = [&] (bool enabled, float mode, float mix)
    {
        set (processor, "chorusOn", enabled ? 1.0f : 0.0f);
        set (processor, "chorusMode", mode);
        set (processor, "chorusMix", mix);
        processor.prepareToPlay (sampleRate, blockSize);
        std::vector<std::array<float, 2>> result;
        for (int offset = 0; offset < sampleRate; offset += blockSize)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const auto time = static_cast<double> (offset + i) / sampleRate;
                const auto signal = 0.05f * static_cast<float> (
                    std::sin (juce::MathConstants<double>::twoPi * 330.0 * time));
                for (int ch = 0; ch < 2; ++ch)
                    buffer.setSample (ch, i, signal);
            }
            processor.processBlock (buffer, midi);
            if (offset >= sampleRate / 2)
                for (int i = 0; i < blockSize; ++i)
                    result.push_back ({ buffer.getSample (0, i), buffer.getSample (1, i) });
        }
        return result;
    };

    const auto dry = render (false, 0, 0);
    for (const auto mode : { 0.0f, 1.0f })
    {
        const auto zeroMix = render (true, mode, 0);
        const auto wet = render (true, mode, 1);
        double wetEnergy = 0.0, changeEnergy = 0.0, sideEnergy = 0.0;
        for (size_t i = 0; i < dry.size(); ++i)
        {
            require (near (zeroMix[i][0], dry[i][0], 0.0001)
                     && near (zeroMix[i][1], dry[i][1], 0.0001),
                     "Zero chorus mix should match the dry signal on both channels");
            const auto output = wet[i][0];
            const auto change = output - dry[i][0];
            const auto side = output - wet[i][1];
            require (std::isfinite (output) && std::isfinite (wet[i][1]), "Chorus output must remain finite");
            wetEnergy += output * output;
            changeEnergy += change * change;
            sideEnergy += side * side;
        }
        const auto samples = static_cast<double> (wet.size());
        require (std::sqrt (wetEnergy / samples) > 0.005, "Fully wet chorus must produce an audible signal");
        require (std::sqrt (changeEnergy / samples) > 0.005, "Fully wet chorus must change the dry signal");
        require (std::sqrt (sideEnergy / samples) > 0.002, "Chorus must create stereo width from centered input");
    }
}

void namCaptureDifferenceTests()
{
    constexpr int rate = 48000;
    constexpr int length = rate * 3;
    constexpr int delay = 241;
    juce::AudioBuffer<float> hardware (1, length + delay), model (1, length);
    hardware.clear();
    model.clear();
    const auto addNote = [] (juce::AudioBuffer<float>& take, int start, int duration,
                             double frequency, float amplitude)
    {
        for (int i = 0; i < duration; ++i)
        {
            const auto time = static_cast<double> (i) / rate;
            const auto envelope = std::exp (-4.0 * time);
            take.addSample (0, start + i, amplitude * static_cast<float> (envelope
                * std::sin (juce::MathConstants<double>::twoPi * frequency * time)));
        }
    };
    addNote (model, rate / 4, rate / 4, 220.0, 0.4f);
    addNote (model, rate, rate / 4, 330.0, 0.4f);
    addNote (model, 2 * rate, rate / 2, 440.0, 0.45f);
    hardware.copyFrom (0, delay, model, 0, 0, length);
    require (NAMCaptureComparison::analyse (model, model, 0, 0, rate).passages.empty(),
             "Identical takes must not produce a difference");
    model.applyGain (0.2f);
    require (NAMCaptureComparison::analyse (hardware, model, delay, 0, rate).passages.empty(),
             "Fixed latency and global playback gain must not produce a difference");
    model.applyGain (5.0f);
    addNote (model, rate, rate / 12, 2400.0, 0.65f);
    model.clear (0, 2 * rate + rate / 4, rate / 4);
    const auto analysis = NAMCaptureComparison::analyse (hardware, model, delay, 0, rate);
    const auto hasHit = [&] (int begin, int end)
    {
        return std::any_of (analysis.passages.begin(), analysis.passages.end(), [&] (const auto& passage)
        {
            return passage.sample >= begin && passage.sample < end;
        });
    };
    require (hasHit (rate - 512, rate + rate / 10), "An altered attack must be detectable");
    require (hasHit (2 * rate + rate / 4 - 512, 2 * rate + rate / 2), "A shorter audible sustain must be detectable");
    require (! hasHit (5 * rate / 2 + 1024, length), "Silence must not produce a hit");

    juce::AudioBuffer<float> adjacentHardware (1, rate), adjacentModel (1, rate);
    adjacentHardware.clear();
    adjacentModel.clear();
    for (const int attack : { rate / 4, rate / 4 + rate / 8 })
    {
        addNote (adjacentHardware, attack, rate / 20, 330.0, 0.35f);
        addNote (adjacentModel, attack, rate / 20, 1200.0, 0.35f);
    }
    const auto neighboring = NAMCaptureComparison::analyse (adjacentHardware, adjacentModel, 0, 0, rate);
    require (neighboring.passages.size() == 2,
             "Neighboring altered attacks must each produce one hit, with no duplicate windows");
}

void namCaptureTests (NAMplifiedAudioProcessor& processor, const juce::File& testHome)
{
    using Session = NAMCaptureSession;
    juce::TemporaryFile stimulusFile (testHome.getNonexistentChildFile ("nam-capture-input", ".wav"));
    const auto inputFile = stimulusFile.getFile();
    juce::AudioBuffer<float> stimulusAudio (1, 5);
    const float inputValues[] { 0.0f, 0.125f, -0.25f, 0.5f, -0.125f };
    stimulusAudio.copyFrom (0, 0, inputValues, 5);
    juce::WavAudioFormat format;
    std::unique_ptr<juce::OutputStream> stream = inputFile.createOutputStream();
    auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions()
        .withSampleRate (Session::sampleRate).withNumChannels (1).withBitsPerSample (24));
    require (writer != nullptr && writer->writeFromAudioSampleBuffer (stimulusAudio, 0, 5),
             "Could not create the stimulus fixture");
    writer.reset();

    NAMCaptureFiles::Stimulus stimulus;
    require (NAMCaptureFiles::readStimulus (inputFile, stimulus).wasOk(), "The capture must accept a valid trainer WAV");
    processor.prepareToPlay (Session::sampleRate, blockSize);
    auto& session = processor.getCaptureSession();
    session.open();
    juce::AudioBuffer<float> audio (2, 3);
    juce::MidiBuffer midi;
    std::array<float, 5> returned { -0.25f, 0.375f, 0.0625f, -0.5f, 0.25f };
    const auto putReturnOnRight = [&] (size_t start)
    {
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        {
            audio.setSample (0, sample, 0.8f);
            const auto index = start + static_cast<size_t> (sample);
            audio.setSample (1, sample, index < returned.size() ? returned[index] : 0.9f);
        }
    };

    putReturnOnRight (0);
    processor.processBlock (audio, midi);
    require (audio.getMagnitude (0, 3) == 0.0f, "Opening capture must mute normal audio monitoring");
    require (! session.start (stimulus.audio, 1, 0, 0.25f, 44100.0, 2, 2),
             "A mismatched device sample rate must be rejected");
    require (! session.start (stimulus.audio, 2, 0, 0.25f, Session::sampleRate, 2, 2),
             "An unavailable return channel must be rejected");
    require (session.start (stimulus.audio, 1, 0, 0.25f, Session::sampleRate, 2, 2),
             "A valid 48 kHz capture must start");

    for (size_t offset = 0; offset < returned.size(); offset += 3)
    {
        putReturnOnRight (offset);
        processor.processBlock (audio, midi);
        require (audio.getMagnitude (1, 0, 3) == 0.0f, "The send must stay on its selected output");
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        {
            const auto index = offset + static_cast<size_t> (sample);
            const auto expected = index < returned.size() ? inputValues[index] * 0.25f : 0.0f;
            require (near (audio.getSample (0, sample), expected, 0.00001),
                     "The stimulus must bypass the rig and stop at the exact last sample");
        }
    }
    require (session.getState() == Session::State::complete && session.getProgress() == 1.0f,
             "Recording must finish when the full stimulus has been sent");
    const auto take = session.takeRecording();
    require (take.getNumSamples() == 5, "The capture and stimulus must have the same length");
    for (size_t sample = 0; sample < returned.size(); ++sample)
        require (take.getSample (0, static_cast<int> (sample)) == returned[sample],
                 "The recorded take must contain only the unprocessed return channel");

    struct ScopedFolder
    {
        juce::File file;
        ~ScopedFolder() { file.deleteRecursively(); }
    };
    const ScopedFolder exportParent { testHome.getNonexistentChildFile ("capture-export", "") };
    const auto& parent = exportParent.file;
    require (parent.createDirectory().wasOk(), "Could not create the export fixture directory");
    juce::File folder;
    require (NAMCaptureFiles::exportPair (parent, stimulus, take, folder).wasOk(), "The WAV pair must export");
    juce::MemoryBlock original, exported;
    require (inputFile.loadFileAsData (original) && folder.getChildFile ("input.wav").loadFileAsData (exported)
             && original == exported, "The trainer's input WAV must be preserved byte-for-byte");
    std::unique_ptr<juce::AudioFormatReader> reader (
        format.createReaderFor (folder.getChildFile ("output.wav").createInputStream().release(), true));
    require (reader != nullptr && reader->sampleRate == Session::sampleRate && reader->bitsPerSample == 24
             && reader->numChannels == 1 && reader->lengthInSamples == 5,
             "The return WAV must match the sample rate, bit depth and length of the original");
    juce::AudioBuffer<float> restored (1, 5);
    require (reader->read (&restored, 0, 5, 0, true, false), "The exported return must reopen");
    for (size_t sample = 0; sample < returned.size(); ++sample)
        require (near (restored.getSample (0, static_cast<int> (sample)), returned[sample], 0.000001),
                 "The return WAV must preserve the capture samples");

    require (session.start (stimulus.audio, 1, 0, 0.25f, Session::sampleRate, 2, 2),
             "A second capture should be possible");
    session.cancel();
    putReturnOnRight (0);
    processor.processBlock (audio, midi);
    require (session.getState() == Session::State::ready && audio.getMagnitude (0, 3) == 0.0f,
             "Cancelling must stop the send and leave the rig muted");
    session.close();
    require (session.getState() == Session::State::closed, "Closing must release the capture routing");
    session.open();
    juce::AudioBuffer<float> hardware (1, 8), model (1, 8);
    for (int i = 0; i < 8; ++i)
    {
        hardware.setSample (0, i, static_cast<float> (i) * 0.05f);
        model.setSample (0, i, static_cast<float> (i) * -0.05f);
    }
    session.setComparison (std::move (hardware), std::move (model));
    session.beginComparison (2, 7, true);
    processor.processBlock (audio, midi);
    require (near (audio.getSample (0, 0), 0.10, 0.00001) && near (audio.getSample (0, 2), 0.20, 0.00001),
             "Comparison must start with the selected loop range");
    session.selectComparisonSource (1);
    processor.processBlock (audio, midi);
    require (near (audio.getSample (0, 0), -0.25, 0.00001)
                 && near (audio.getSample (0, 1), -0.30, 0.00001)
                 && near (audio.getSample (0, 2), -0.10, 0.00001),
             "Blind A/B source changes must preserve timeline position and the loop boundary");
    session.stopComparison();
    processor.processBlock (audio, midi);
    require (audio.getMagnitude (0, 3) == 0.0f && audio.getMagnitude (1, 3) == 0.0f,
             "Stopping the comparison must restore capture silence");
    require (session.start (stimulus.audio, 1, -1, 1.0f, Session::sampleRate, 2, 2, false),
             "Dry recording must not require a hardware send");
    putReturnOnRight (0);
    processor.processBlock (audio, midi);
    require (audio.getMagnitude (0, 3) == 0.0f && audio.getMagnitude (1, 3) == 0.0f,
             "Recording a DI must keep every interface output silent");
    session.finishInputRecording();
    const auto dry = session.takeRecording();
    require (dry.getNumSamples() == 3 && dry.getSample (0, 2) == returned[2],
             "A manually finished DI must preserve the selected dry channel at its recorded length");
    juce::AudioBuffer<float> imported;
    require (NAMCaptureFiles::readReturn (folder.getChildFile ("output.wav"), 5, imported).wasOk()
                 && imported.getNumSamples() == 5,
             "The saved return WAV must reopen for training");
    require (NAMCaptureFiles::readReturn (folder.getChildFile ("output.wav"), 4, imported).failed(),
             "WAV import must reject a mismatched return length");
    session.close();
}

void diExportTests (const juce::File& testHome)
{
    juce::TemporaryFile destination (testHome.getNonexistentChildFile ("dry-take", ".wav"));
    const auto file = destination.getFile();
    juce::AudioBuffer<float> take (1, 4);
    take.setSample (0, 0, -0.375f);
    take.setSample (0, 1, 0.0f);
    take.setSample (0, 2, 1.125f);
    take.setSample (0, 3, 0.001f);
    constexpr double takeRate = 44100.0;
    require (NAMplifiedAudioProcessor::exportDIWav (file, take, takeRate), "The dry take must export");
    const auto savedBytes = file.getSize();
    require (! NAMplifiedAudioProcessor::exportDIWav (file, juce::AudioBuffer<float>(), takeRate)
             && file.getSize() == savedBytes, "An empty take must leave an existing export intact");

    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (file.createInputStream().release(), true));
    require (reader != nullptr && reader->sampleRate == takeRate && reader->numChannels == 1
             && reader->bitsPerSample == 32 && reader->usesFloatingPointData
             && reader->lengthInSamples == take.getNumSamples(), "The export must preserve the DI format and length");

    juce::AudioBuffer<float> restored (1, take.getNumSamples());
    require (reader->read (&restored, 0, restored.getNumSamples(), 0, true, false),
             "The exported WAV must reopen");
    for (int i = 0; i < take.getNumSamples(); ++i)
        require (restored.getSample (0, i) == take.getSample (0, i),
                 "Export must preserve the dry samples without clipping or gain changes");
}

void captureTrainerSmoke (NAMplifiedAudioProcessor& processor, const juce::File& root, bool verify)
{
    using Session = NAMCaptureSession;
    constexpr int rate = Session::sampleRate, block = 128, delay = 241;
    processor.prepareToPlay (rate, block);
    auto& session = processor.getCaptureSession();

    const auto processReference = [&] (const juce::AudioBuffer<float>& input)
    {
        session.open();
        require (session.start (input, 1, 0, 1.0f, rate, 2, 2), "Could not start the virtual hardware path");
        juce::AudioBuffer<float> buffer (2, block);
        juce::MidiBuffer midi;
        std::array<float, delay> delayLine {};
        int read = 0;
        while (session.getState() == Session::State::recording)
        {
            buffer.clear();
            for (int i = 0; i < block; ++i)
                buffer.setSample (1, i, delayLine[static_cast<size_t> ((read + i) % delay)]);
            processor.processBlock (buffer, midi);
            for (int i = 0; i < block; ++i)
                delayLine[static_cast<size_t> ((read + i) % delay)] = 0.7f * std::tanh (2.1f * buffer.getSample (0, i));
            read = (read + block) % delay;
        }
        auto take = session.takeRecording();
        session.close();
        return take;
    };
    if (! verify)
    {
        NAMCaptureFiles::Stimulus input;
        require (NAMCaptureFiles::readStimulus (root.getChildFile ("official.wav"), input).wasOk(),
                 "Could not load the official trainer stimulus");
        auto output = processReference (input.audio);
        juce::File saved;
        require (NAMCaptureFiles::exportPair (root, input, output, saved).wasOk(), "Could not save the hardware capture");
        require (saved == root.getChildFile ("NAM Capture"), "Run the smoke test in a new folder");
        juce::AudioBuffer<float> imported;
        require (NAMCaptureFiles::readReturn (saved.getChildFile ("output.wav"), input.audio.getNumSamples(), imported).wasOk(),
                 "Could not import the virtual hardware WAV");
        return;
    }

    const auto file = root.getChildFile ("run/Capture.nam");
    NAMCaptureComparison::Latency latency;
    require (NAMCaptureComparison::readLatency (file, latency).wasOk() && latency.hardware == delay,
             "The trainer must preserve the measured fixture latency in the exported model");
    juce::AudioBuffer<float> di (1, rate * 3), model;
    di.clear();
    for (int i = rate / 4; i < 2 * rate; ++i)
    {
        const auto time = static_cast<double> (i) / rate;
        const auto attack = 0.28 * std::exp (-4.5 * std::fmod (time - 0.25, 0.38));
        di.setSample (0, i, static_cast<float> (attack * std::sin (juce::MathConstants<double>::twoPi * 196.0 * time)));
    }
    auto hardware = processReference (di);
    require (NAMplifiedAudioProcessor::renderCaptureModel (file, di, model).wasOk(), "NAMplified must render the trained model");
    require (model.getMagnitude (0, model.getNumSamples()) > 0.001f, "The trained model should produce audible output");
    auto analysis = NAMCaptureComparison::analyse (hardware, model, latency.hardware, latency.model, rate);
    require (analysis.hardware.getNumSamples() == di.getNumSamples() - delay,
             "The comparison must align the hardware and model to the DI timeline");
    require (NAMplifiedAudioProcessor::exportDIWav (root.getChildFile ("DI.wav"), di, rate)
             && NAMplifiedAudioProcessor::exportDIWav (root.getChildFile ("Hardware.wav"), hardware, rate)
             && NAMplifiedAudioProcessor::exportDIWav (root.getChildFile ("Model.wav"), model, rate),
             "Could not save the independently rendered listening files");
    const auto savedComparison = root.getChildFile ("Comparison");
    const NAMCaptureReference::Routing routing { 1, 0, 1.0f };
    require (NAMCaptureReference::save (savedComparison, file, di, hardware, latency, routing).wasOk(),
             "The hardware reference and model must be saved together");
    NAMCaptureReference::Comparison restoredComparison;
    require (NAMCaptureReference::read (savedComparison.getChildFile ("Comparison.json"), restoredComparison).wasOk()
                 && restoredComparison.latency.hardware == delay && restoredComparison.routing == routing
                 && restoredComparison.hardware.getNumSamples() == di.getNumSamples()
                 && juce::SHA256 (restoredComparison.model) == juce::SHA256 (file),
             "A saved comparison must reopen without hardware and preserve calibration and the exact model");
    processor.loadNAMCapture (0, file);
    for (int i = 0; i < 300 && processor.getNAMCaptureStatus (0) != "Loaded"; ++i)
        juce::Thread::sleep (20);
    require (processor.getNAMCaptureStatus (0) == "Loaded", "The amp slot must load the trained model");
    juce::MemoryBlock state;
    processor.getStateInformation (state);
    auto restored = std::make_unique<NAMplifiedAudioProcessor>();
    restored->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    require (restored->getNAMCaptureFile (0) == file, "The saved rig must retain the trained model path");
    for (int i = 0; i < 300 && restored->getNAMCaptureStatus (0) != "Loaded"; ++i)
        juce::Thread::sleep (20);
    require (restored->getNAMCaptureStatus (0) == "Loaded", "The trained model must load after restoring the saved rig");
}

void auditionLoopTests (NAMplifiedAudioProcessor& processor)
{
    processor.prepareToPlay (sampleRate, blockSize);
    juce::AudioBuffer<float> output (2, 4);
    juce::MidiBuffer midi;
    const auto play = [&] (float first)
    {
        juce::AudioBuffer<float> clip (2, 3);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 3; ++i)
                clip.setSample (ch, i, first + static_cast<float> (i) * 0.1f);
        processor.playAudition (std::move (clip), sampleRate, true);
        processor.processBlock (output, midi);
    };
    play (0.1f);
    require (near (output.getSample (0, 0), 0.1f, 0.00001)
             && near (output.getSample (0, 3), 0.1f, 0.00001),
             "The audition loop should wrap within the audio block");
    play (0.4f);
    require (near (output.getSample (0, 0), 0.5f, 0.00001)
             && near (output.getSample (1, 0), 0.5f, 0.00001),
             "Switching rigs should keep the current position in the DI");
    const auto processLiveInput = [&]
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 4; ++i)
                output.setSample (ch, i, 0.05f);
        processor.processBlock (output, midi);
    };
    const auto measureLiveOutput = [&]
    {
        for (int block = 0; block < 256; ++block)
            processLiveInput();
        return output.getMagnitude (0, 4);
    };
    processor.setCompareRigGain (0.0f);
    processLiveInput();
    processLiveInput();
    require (output.getMagnitude (0, 4) < 0.00001f,
             "Muting one rig must silence its audition without switching to live input");

    processor.setCompareRigGain (0.25f);
    processor.setCompareVolume (0.5f);
    processLiveInput();
    processLiveInput();
    require (near (output.getMagnitude (0, 4), 0.6f * 0.25f * 0.5f, 0.00001),
             "Rig level and comparison volume must multiply after the gain ramp");

    processor.setCompareVolume (0.0f);
    const auto liveLevel = measureLiveOutput();
    require (liveLevel > 0.001f && liveLevel < 0.1f,
             "Muting the audition should restore live input after the gain ramp");

    processor.setCompareVolume (1.0f);
    play (0.4f);
    processor.stopAudition();
    require (near (measureLiveOutput(), liveLevel, 0.00001), "Stop should restore live input");
}

void comparisonApplyTests (NAMplifiedAudioProcessor& processor, const juce::File& testHome)
{
    using Routing = NAMplifiedAudioProcessor::ComparisonRouting;
    using Rig = NAMplifiedAudioProcessor::ComparisonRig;
    auto captures = testHome.findChildFiles (juce::File::findFiles, true, "*.nam");
    captures.sort();
    require (captures.size() >= 2, "The test home should contain factory captures");
    const auto cabA = makeIR (testHome, "comparison-a.wav", 1.0f);
    const auto cabB = makeIR (testHome, "comparison-b.wav", -1.0f);
    const auto value = [&] (const char* id) { return processor.parameters.getRawParameterValue (id)->load(); };

    Rig a;
    a.routing = Routing::pairedIRs;
    a.captures = { captures[0], captures[1] };
    a.cabinetIRs = { cabA, cabB };
    a.ampsEnabled = { true, true };
    a.cabsEnabled = { true, true };
    set (processor, "parallelIRMode", 1.0f);
    processor.applyComparisonRig (a);
    require (value ("ampRouting") == 1.0f && value ("parallelIRMode") == 0.0f,
             "Applying A should select paired parallel routing");
    require (processor.getNAMCaptureFile (0) == captures[0] && processor.getNAMCaptureFile (1) == captures[1],
             "Applying A should load both captures into their slots");
    require (processor.getImpulseResponseName (0) == cabA.getFileName()
             && processor.getImpulseResponseName (1) == cabB.getFileName(),
             "Applying A should load both cabinet IRs into their slots");

    auto b = a;
    b.routing = Routing::sharedIR;
    b.captures = { captures[1], juce::File() };
    b.cabinetIRs = { cabB, juce::File() };
    b.ampsEnabled = { true, false };
    b.cabsEnabled = { true, false };
    processor.applyComparisonRig (b);
    require (value ("ampRouting") == 1.0f && value ("parallelIRMode") == 1.0f,
             "Applying B should select shared parallel routing");
    require (processor.getNAMCaptureFile (0) == captures[1] && processor.getImpulseResponseName (0) == cabB.getFileName(),
             "Applying B should replace the selected capture and cabinet IR");
    require (value ("amp1On") == 1.0f && value ("amp2On") == 0.0f
             && value ("ir1On") == 1.0f && value ("ir2On") == 0.0f,
             "Applying B should restore the enabled state of each slot");
}

#include "LeadEffectsProbe.h"
#include "PitchRenderProbe.h"

void livePitchLatencyTests (NAMplifiedAudioProcessor& processor)
{
    constexpr int length = sampleRate * 2;
    constexpr int resolution = 32;
    constexpr float hz = 329.6276f;
    std::vector<float> input (length);
    for (int i = 0; i < length; ++i)
    {
        float gain = 0.0f;
        for (const int onset : { 12000, 27500, 38900, 62500, 69800 })
            if (i >= onset && i < onset + 4500)
                gain += juce::jmin (1.0f, (i - onset) / 250.0f, (onset + 4500 - i) / 500.0f);
        input[static_cast<size_t> (i)] = 0.2f * gain * std::sin (juce::MathConstants<float>::twoPi * hz * i / sampleRate);
    }

    const auto envelope = [] (const std::vector<float>& samples)
    {
        std::vector<double> levels (samples.size() / resolution);
        for (size_t i = 0; i < levels.size(); ++i)
        {
            double power = 0.0;
            for (size_t j = 0; j < resolution; ++j)
            {
                const auto sample = samples[i * resolution + j];
                power += sample * sample;
            }
            levels[i] = std::sqrt (power);
        }
        return levels;
    };
    const auto dry = envelope (input);

    for (const int hostBlock : { 64, 128 })
        for (const float shift : { -1.0f, -2.0f })
        {
            set (processor, "pitchSemitones", shift);
            processor.prepareToPlay (sampleRate, hostBlock);
            const auto reported = processor.getLatencySamples();
            require (reported > 0 && reported < 2500, "Small downshifts must expose the shorter latency to the host");
            std::vector<float> rendered (length);
            juce::AudioBuffer<float> buffer (2, hostBlock);
            juce::MidiBuffer midi;
            for (int offset = 0; offset < length; offset += hostBlock)
            {
                for (int channel = 0; channel < 2; ++channel)
                    buffer.copyFrom (channel, 0, input.data() + offset, hostBlock);
                processor.processBlock (buffer, midi);
                std::copy_n (buffer.getReadPointer (0), hostBlock, rendered.begin() + offset);
            }
            const auto wet = envelope (rendered);
            double similarity = -1.0;
            int measured = 0;
            for (int lag = 0; lag <= 100; ++lag)
            {
                double dot = 0.0, dryEnergy = 0.0, wetEnergy = 0.0;
                for (size_t i = 0; i + static_cast<size_t> (lag) < dry.size(); ++i)
                {
                    const auto a = dry[i], b = wet[i + static_cast<size_t> (lag)];
                    dot += a * b;
                    dryEnergy += a * a;
                    wetEnergy += b * b;
                }
                const auto score = dot / std::sqrt (dryEnergy * wetEnergy + 1.0e-20);
                if (score > similarity)
                {
                    similarity = score;
                    measured = lag * resolution;
                }
            }
            require (similarity > 0.8 && std::abs (measured - reported) <= 64,
                     "Measured envelope delay should agree with the host latency within 64 samples");
        }
}

void pitchTests (NAMplifiedAudioProcessor& processor)
{
    processor.prepareToPlay (sampleRate, blockSize);
    constexpr int testBlockSize = 127;
    juce::AudioBuffer<float> buffer (2, testBlockSize);
    juce::MidiBuffer midi;
    constexpr double lowE = 82.4069;
    constexpr double highE = 329.6276;
    constexpr auto twoPi = juce::MathConstants<double>::twoPi;
    struct PitchCase { float shift; double frequency; };
    constexpr PitchCase cases[] { { 0.0f, lowE }, { -12.0f, lowE }, { -2.0f, highE },
                                  { 12.0f, 220.0 }, { 0.0f, lowE } };
    for (const auto [shift, frequency] : cases)
    {
        set (processor, "pitchSemitones", shift);
        const auto ratio = shift == 0.0f ? 0.5 : std::exp2 (static_cast<double> (shift) / 12.0);
        std::complex<double> original {}, transposed {};
        int measured = 0;
        for (int offset = 0; offset < 2 * sampleRate; offset += testBlockSize)
        {
            for (int i = 0; i < testBlockSize; ++i)
            {
                const auto phase = twoPi * frequency * (offset + i) / sampleRate;
                const auto signal = static_cast<float> (0.1 * std::sin (phase));
                buffer.setSample (0, i, signal);
                buffer.setSample (1, i, signal);
            }
            processor.processBlock (buffer, midi);
            if (offset < sampleRate)
                continue;
            measured += testBlockSize;
            for (int i = 0; i < testBlockSize; ++i)
            {
                const auto phase = twoPi * frequency * (offset + i) / sampleRate;
                const auto signal = static_cast<double> (buffer.getSample (0, i));
                original += signal * std::polar (1.0, -phase);
                transposed += signal * std::polar (1.0, -phase * ratio);
            }
        }
        const auto dry = 2.0 * std::abs (original) / measured;
        const auto shifted = 2.0 * std::abs (transposed) / measured;
        if (! (shift == 0 ? dry > 0.08 && shifted < 0.005 : shifted > 0.08 && dry < 0.01))
            throw std::runtime_error ("Pitch response " + std::to_string (shift) + " semitones, dry "
                                      + std::to_string (dry) + ", shifted " + std::to_string (shifted));
    }
}
}

int main (int argc, char** argv)
{
    try
    {
        require (argc >= 2, "A test suite name is required");
        const std::string_view suite = argv[1];
        if (suite == "looper")
        {
            looperTests();
            looperLengthAndSyncTests();
            looperCountInAudioTests();
        }
        else if (suite == "looper_tracks")
        {
            looperTrackTests();
        }
        else
        {
            require (argc == 3, "Processor tests require an isolated test home");
            const juce::File testHome (argv[2]);
            const auto actualHome = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
            require (actualHome == testHome, "Refusing to initialise the processor outside the test home");
            juce::ScopedJuceInitialiser_GUI gui;
            auto processor = std::make_unique<NAMplifiedAudioProcessor>();
            set (*processor, "gateOn", 0);
            set (*processor, "reverbOn", 0);
            set (*processor, "ir1On", 0);
            if (suite == "preset_names")
                presetNameTests (*processor);
            else if (suite == "preset_roundtrip")
                presetRoundtripTests (processor);
            else if (suite == "looper_host")
                looperHostTests (*processor);
            else if (suite == "routing")
                routingTests (*processor);
            else if (suite == "effect_routing")
                effectRoutingTests (*processor);
            else if (suite == "centered_cab")
                centeredCabTests (*processor, testHome);
            else if (suite == "cab")
                cabTests (*processor, testHome);
            else if (suite == "delay")
            {
                delayTests (*processor);
                leadEffectsTests (*processor);
            }
            else if (suite == "chorus")
                chorusTests (*processor);
            else if (suite == "lead_effects_render")
                leadEffectsProbe (*processor);
            else if (suite == "pitch_render")
                pitchRenderProbe (*processor);
            else if (suite == "pitch")
            {
                pitchTests (*processor);
                livePitchLatencyTests (*processor);
            }
            else if (suite == "comparison_apply")
                comparisonApplyTests (*processor, testHome);
            else if (suite == "nam_capture")
            {
                namCaptureTests (*processor, testHome);
                namCaptureDifferenceTests();
            }
            else if (suite == "nam_capture_fixture" || suite == "nam_capture_trained")
            {
                const juce::File smokeRoot (juce::SystemStats::getEnvironmentVariable ("NAM_CAPTURE_SMOKE_ROOT", {}));
                require (smokeRoot.isDirectory(), "NAM_CAPTURE_SMOKE_ROOT must point to the isolated smoke-test folder");
                captureTrainerSmoke (*processor, smokeRoot, suite == "nam_capture_trained");
            }
            else if (suite == "di_export")
                diExportTests (testHome);
            else if (suite == "audition_loop")
                auditionLoopTests (*processor);
            else
                require (false, "Unknown test suite");
        }
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
