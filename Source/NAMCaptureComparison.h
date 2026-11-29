#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <vector>

namespace NAMCaptureComparison
{
struct Passage
{
    int sample = 0;
    float score = 0.0f;
};

struct Analysis
{
    juce::AudioBuffer<float> hardware;
    juce::AudioBuffer<float> model;
    std::vector<Passage> passages;
    float modelGain = 1.0f;
};

struct Latency
{
    int hardware = 0;
    int model = 0;
};

inline juce::Result readLatency (const juce::File& file, Latency& latency)
{
    const auto calibration = juce::JSON::parse (file)["metadata"]["training"]["data"]["latency"]["calibration"];
    const auto* delays = calibration["delays"].getArray();
    // The trainer uses a conservative delay. The residual stays in the model.
    if (delays == nullptr || delays->isEmpty() || ! calibration["recommended"].isInt())
        return juce::Result::fail ("The model does not include a measured hardware delay.");
    int sum = 0;
    for (const auto& sample : *delays)
    {
        if (! sample.isInt() || static_cast<int> (sample) < -48000 || static_cast<int> (sample) > 48000)
            return juce::Result::fail ("The saved hardware delay is invalid.");
        sum += static_cast<int> (sample);
    }
    const auto measured = juce::roundToInt (static_cast<double> (sum) / delays->size());
    const auto residual = measured - static_cast<int> (calibration["recommended"]);
    latency = { measured, residual };
    if (latency.hardware < 0 || latency.model < 0 || latency.model > 48000)
        return juce::Result::fail ("The recorded return leads the test signal. Check interface routing and DAW compensation.");
    return juce::Result::ok();
}

// Each offset is measured from the same DI start. Keep the full common interval
// and apply one gain across the entire model take.
inline Analysis analyse (const juce::AudioBuffer<float>& hardware,
                         const juce::AudioBuffer<float>& model,
                         int hardwareDelay, int modelDelay, double sampleRate)
{
    Analysis result;
    if (hardware.getNumChannels() == 0 || model.getNumChannels() == 0
        || ! std::isfinite (sampleRate) || sampleRate < 8000.0
        || hardwareDelay < 0 || modelDelay < 0)
        return result;
    const auto length = juce::jmin (hardware.getNumSamples() - hardwareDelay, model.getNumSamples() - modelDelay);
    if (length <= 0)
        return result;

    result.hardware.setSize (1, length);
    result.model.setSize (1, length);
    result.hardware.copyFrom (0, 0, hardware, 0, hardwareDelay, length);
    result.model.copyFrom (0, 0, model, 0, modelDelay, length);
    const auto hardwareRms = result.hardware.getRMSLevel (0, 0, length);
    const auto modelRms = result.model.getRMSLevel (0, 0, length);
    if (hardwareRms > 0.00001f && modelRms > 0.00001f)
        result.modelGain = hardwareRms / modelRms;
    result.model.applyGain (result.modelGain);

    const auto peak = juce::jmax (result.hardware.getMagnitude (0, length), result.model.getMagnitude (0, length));
    // Keep audible tails eligible while ignoring relative errors below the
    // noise floor. The level ratio uses the same floor for both signals.
    const auto floor = juce::jmax (0.0001f, peak * 0.001f);
    constexpr int order = 10;
    constexpr int size = 1 << order;
    constexpr int hop = size / 2;
    constexpr double twoPi = juce::MathConstants<double>::twoPi;
    const juce::dsp::FFT fft (order);
    std::array<float, size> window;
    for (int i = 0; i < size; ++i)
        window[static_cast<size_t> (i)] = static_cast<float> (0.5 - 0.5 * std::cos (twoPi * i / (size - 1)));
    std::vector<Passage> candidates;
    const auto* reference = result.hardware.getReadPointer (0);
    const auto* rendered = result.model.getReadPointer (0);
    for (int offset = -hop; offset < length; offset += hop)
    {
        std::array<float, size * 2> a {}, b {};
        float energyA = 0.0f, energyB = 0.0f;
        for (int i = juce::jmax (0, -offset); i < juce::jmin (size, length - offset); ++i)
        {
            const auto index = static_cast<size_t> (i);
            const auto gain = window[index];
            a[index] = reference[offset + i] * gain;
            b[index] = rendered[offset + i] * gain;
            energyA += a[index] * a[index];
            energyB += b[index] * b[index];
        }
        const auto levelA = std::sqrt (energyA / size);
        const auto levelB = std::sqrt (energyB / size);
        const auto level = juce::jmax (levelA, levelB);
        if (level < floor * 2.0f)
            continue;

        fft.performFrequencyOnlyForwardTransform (a.data(), true);
        fft.performFrequencyOnlyForwardTransform (b.data(), true);
        float spectralDistance = 0.0f;
        if (juce::jmin (levelA, levelB) >= floor)
        {
            float sumA = 0.0f, sumB = 0.0f;
            for (int bin = 1; bin <= size / 2; ++bin)
            {
                sumA += a[static_cast<size_t> (bin)];
                sumB += b[static_cast<size_t> (bin)];
            }
            if (sumA > floor && sumB > floor)
                for (int bin = 1; bin <= size / 2; ++bin)
                    spectralDistance += std::abs (a[static_cast<size_t> (bin)] / sumA - b[static_cast<size_t> (bin)] / sumB);
        }
        const auto levelDistance = std::abs (levelA - levelB) / juce::jmax (level, floor);
        const auto salience = juce::jlimit (0.0f, 1.0f, (level - floor) / (floor * 7.0f));
        const auto score = salience * (0.60f * levelDistance + 0.40f * spectralDistance * 0.5f);
        if (score >= 0.12f)
        {
            const auto centre = juce::jmin (length - 1, offset + hop);
            candidates.push_back ({ centre, score });
        }
    }

    // Collapse sustained above-threshold runs before ranking their peaks.
    std::vector<Passage> peaks;
    int previous = -3 * hop;
    for (const auto& frame : candidates)
    {
        if (frame.sample - previous > 2 * hop || peaks.empty())
            peaks.push_back (frame);
        else if (frame.score > peaks.back().score)
            peaks.back() = frame;
        previous = frame.sample;
    }
    std::stable_sort (peaks.begin(), peaks.end(), [] (auto a, auto b) { return a.score > b.score; });
    const auto minimumGap = juce::roundToInt (0.08 * sampleRate);
    for (const auto& candidate : peaks)
    {
        if (std::none_of (result.passages.begin(), result.passages.end(), [&] (const auto& existing)
            { return std::abs (existing.sample - candidate.sample) < minimumGap; }))
            result.passages.push_back (candidate);
        if (result.passages.size() == 3)
            break;
    }
    return result;
}
}
