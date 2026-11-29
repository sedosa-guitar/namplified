#pragma once

#include "NAMCaptureComparison.h"
#include "PluginProcessor.h"

namespace NAMCaptureReference
{
struct Routing
{
    int input = -1, output = -1;
    float sendGain = 1.0f;

    bool operator== (const Routing& other) const
    {
        return input == other.input && output == other.output && juce::approximatelyEqual (sendGain, other.sendGain);
    }
};

inline constexpr int maxDISeconds = 20;

inline juce::Result readWav (const juce::File& file, int seconds, juce::AudioBuffer<float>& destination)
{
    juce::WavAudioFormat format;
    auto stream = file.createInputStream();
    std::unique_ptr<juce::AudioFormatReader> reader (stream != nullptr
        ? format.createReaderFor (stream.release(), true) : nullptr);
    if (reader == nullptr || reader->sampleRate != NAMCaptureSession::sampleRate
        || reader->numChannels != 1 || reader->lengthInSamples <= 0
        || reader->lengthInSamples > seconds * NAMCaptureSession::sampleRate)
        return juce::Result::fail ("Choose a mono 48 kHz WAV within the take length limit.");
    juce::AudioBuffer<float> local (1, static_cast<int> (reader->lengthInSamples));
    if (! reader->read (&local, 0, local.getNumSamples(), 0, true, false))
        return juce::Result::fail ("Could not read " + file.getFileName() + ".");
    const auto* samples = local.getReadPointer (0);
    for (int i = 0; i < local.getNumSamples(); ++i)
        if (! std::isfinite (samples[i]))
            return juce::Result::fail (file.getFileName() + " contains invalid audio samples.");
    destination = std::move (local);
    return juce::Result::ok();
}

struct Comparison
{
    juce::File model;
    juce::AudioBuffer<float> dry, hardware;
    NAMCaptureComparison::Latency latency;
    Routing routing;
};

inline juce::Result save (const juce::File& folder, const juce::File& model,
                          const juce::AudioBuffer<float>& dry, const juce::AudioBuffer<float>& hardware,
                          NAMCaptureComparison::Latency latency, Routing routing)
{
    if (const auto result = folder.createDirectory(); result.failed())
        return result;
    constexpr auto rate = NAMCaptureSession::sampleRate;
    if (! NAMplifiedAudioProcessor::exportDIWav (folder.getChildFile ("DI.wav"), dry, rate)
        || ! NAMplifiedAudioProcessor::exportDIWav (folder.getChildFile ("Hardware.wav"), hardware, rate)
        || ! model.copyFileTo (folder.getChildFile ("Model.nam")))
        return juce::Result::fail ("Could not save the comparison audio and model.");
    auto data = std::make_unique<juce::DynamicObject>();
    data->setProperty ("hardwareDelay", latency.hardware);
    data->setProperty ("modelDelay", latency.model);
    data->setProperty ("sendGain", routing.sendGain);
    data->setProperty ("sendChannel", routing.output);
    data->setProperty ("returnChannel", routing.input);
    if (! folder.getChildFile ("Comparison.json").replaceWithText (juce::JSON::toString (juce::var (data.release()))))
        return juce::Result::fail ("Could not save the comparison information.");
    return juce::Result::ok();
}

inline juce::Result read (const juce::File& manifest, Comparison& comparison)
{
    const auto data = juce::JSON::parse (manifest);
    if (! data["hardwareDelay"].isInt() || ! data["modelDelay"].isInt()
        || (! data["sendGain"].isDouble() && ! data["sendGain"].isInt())
        || ! data["sendChannel"].isInt() || ! data["returnChannel"].isInt())
        return juce::Result::fail ("This file does not describe a saved comparison.");

    Comparison loaded;
    loaded.model = manifest.getSiblingFile ("Model.nam");
    if (! loaded.model.existsAsFile())
        return juce::Result::fail ("Model.nam is missing from the comparison folder.");
    auto result = readWav (manifest.getSiblingFile ("DI.wav"), maxDISeconds, loaded.dry);
    if (result.wasOk())
        result = readWav (manifest.getSiblingFile ("Hardware.wav"), maxDISeconds + 2, loaded.hardware);
    if (result.failed())
        return result;

    loaded.latency = { static_cast<int> (data["hardwareDelay"]), static_cast<int> (data["modelDelay"]) };
    loaded.routing = { static_cast<int> (data["returnChannel"]), static_cast<int> (data["sendChannel"]),
                       static_cast<float> (data["sendGain"]) };
    if (loaded.hardware.getNumSamples() < loaded.dry.getNumSamples()
        || loaded.latency.hardware < 0 || loaded.latency.hardware >= loaded.hardware.getNumSamples()
        || loaded.latency.model < 0 || loaded.latency.model >= loaded.hardware.getNumSamples()
        || ! std::isfinite (loaded.routing.sendGain) || loaded.routing.sendGain <= 0.0f || loaded.routing.sendGain > 1.0f)
        return juce::Result::fail ("The saved comparison has invalid timing or calibration.");
    comparison = std::move (loaded);
    return juce::Result::ok();
}
}
