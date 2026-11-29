#pragma once

#include <JuceHeader.h>

namespace LeadTimeEffects
{
class DelayLine
{
public:
    void prepare (int size)
    {
        data.assign (static_cast<size_t> (size), 0.0f);
        writePosition = 0;
    }

    float read (float delay) const noexcept
    {
        const auto whole = static_cast<int> (delay);
        const auto fraction = delay - static_cast<float> (whole);
        auto position = writePosition - whole;
        if (position < 0)
            position += static_cast<int> (data.size());
        const auto earlier = position == 0 ? static_cast<int> (data.size()) - 1 : position - 1;
        const auto current = data[static_cast<size_t> (position)];
        return current + fraction * (data[static_cast<size_t> (earlier)] - current);
    }

    void write (float value) noexcept
    {
        data[static_cast<size_t> (writePosition)] = value;
        if (++writePosition == static_cast<int> (data.size()))
            writePosition = 0;
    }

private:
    std::vector<float> data;
    int writePosition = 0;
};

class MovingTap
{
public:
    void prepare (double rate) noexcept
    {
        fadeLength = juce::jmax (1, juce::roundToInt (0.025 * rate));
        position = fadeLength;
        initialised = false;
    }

    void advance (float samples) noexcept
    {
        if (! initialised)
        {
            previous = target = samples;
            initialised = true;
        }
        if (position >= fadeLength && std::abs (samples - target) > 0.5f)
        {
            previous = target;
            target = samples;
            position = 0;
        }
        if (position < fadeLength)
            ++position;
    }

    float read (const DelayLine& line, float modulation = 0.0f) const noexcept
    {
        const auto next = line.read (juce::jmax (1.0f, target + modulation));
        if (position >= fadeLength)
            return next;
        const auto from = line.read (juce::jmax (1.0f, previous + modulation));
        const auto alpha = static_cast<float> (position) / static_cast<float> (fadeLength);
        return from + alpha * (next - from);
    }

private:
    float previous = 1.0f, target = 1.0f;
    int fadeLength = 1, position = 1;
    bool initialised = false;
};

inline float pole (double rate, float cutoff) noexcept
{
    return 1.0f - std::exp (-juce::MathConstants<float>::twoPi * cutoff / static_cast<float> (rate));
}

inline float smooth (float previous, float input, float coefficient) noexcept
{
    return previous + coefficient * (input - previous);
}

inline void advancePhase (float& phase, float step) noexcept
{
    phase += step;
    if (phase >= juce::MathConstants<float>::twoPi)
        phase -= juce::MathConstants<float>::twoPi;
}

class StereoDelay
{
public:
    struct Settings
    {
        float milliseconds, feedback, mix, highPass, lowPass, duck, thresholdDb, releaseMs, modulation;
        bool pingPong, enabled;
    };

    void prepare (double sampleRate)
    {
        rate = sampleRate;
        for (auto& tap : lines)
            tap.prepare (static_cast<int> (1.22 * rate) + 4);
        time.prepare (rate);
        low.fill (0.0f);
        high.fill (0.0f);
        phase = envelope = inputGain = wetMix = modDepth = duckAmount = regeneration = 0.0f;
        tail = 0;
    }

    void process (juce::AudioBuffer<float>& buffer, int channels, const Settings& settings) noexcept
    {
        if (settings.enabled)
        {
            const auto loops = 1.0f + std::log (0.00002f) / std::log (juce::jmax (0.01f, settings.feedback));
            tail = juce::roundToInt ((0.10 + 0.001 * settings.milliseconds * loops) * rate);
        }
        else if (tail <= 0)
            return;
        else
            tail -= buffer.getNumSamples();

        const auto samples = static_cast<float> (rate) * 0.001f * settings.milliseconds;
        const auto lp = pole (rate, settings.lowPass);
        const auto hp = pole (rate, settings.highPass);
        const auto attack = pole (rate, 72.0f);
        const auto release = 1.0f - std::exp (-1000.0f / static_cast<float> (rate * settings.releaseMs));
        const auto smoothing = pole (rate, 70.0f);
        const auto modulationSmoothing = pole (rate, 12.0f);
        const auto threshold = juce::Decibels::decibelsToGain (settings.thresholdDb);
        const auto depth = static_cast<float> (rate) * 0.0012f * settings.modulation;
        const auto phaseStep = juce::MathConstants<float>::twoPi * 0.29f / static_cast<float> (rate);
        auto* left = buffer.getWritePointer (0);
        auto* right = channels > 1 ? buffer.getWritePointer (1) : nullptr;
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto dryL = left[i], dryR = right != nullptr ? right[i] : dryL;
            const auto detector = juce::jmax (std::abs (dryL), std::abs (dryR));
            envelope = smooth (envelope, detector, detector > envelope ? attack : release);
            const auto above = juce::jmax (0.0f, envelope - threshold);
            duckAmount = smooth (duckAmount, settings.duck, smoothing);
            regeneration = smooth (regeneration, settings.feedback, smoothing);
            const auto duck = 1.0f - duckAmount * (1.0f - threshold / (threshold + 0.65f * above));
            inputGain = smooth (inputGain, settings.enabled ? 1.0f : 0.0f, smoothing);
            wetMix = smooth (wetMix, settings.mix, smoothing);
            time.advance (samples);
            modDepth = smooth (modDepth, depth, modulationSmoothing);
            const auto modulation = modDepth * std::sin (phase);
            advancePhase (phase, phaseStep);

            const std::array wet { time.read (lines[0], modulation), time.read (lines[1], -modulation) };
            std::array<float, 2> feedback {};
            for (size_t channel = 0; channel < wet.size(); ++channel)
            {
                high[channel] = smooth (high[channel], wet[channel], hp);
                low[channel] = smooth (low[channel], wet[channel] - high[channel], lp);
                feedback[channel] = low[channel] * regeneration;
            }
            if (settings.pingPong)
            {
                lines[0].write (0.5f * (dryL + dryR) * inputGain + feedback[1]);
                lines[1].write (feedback[0]);
            }
            else
            {
                lines[0].write (dryL * inputGain + feedback[0]);
                lines[1].write (dryR * inputGain + feedback[1]);
            }
            left[i] = dryL + (right != nullptr ? wet[0] : 0.5f * (wet[0] + wet[1])) * wetMix * duck;
            if (right != nullptr)
                right[i] = dryR + wet[1] * wetMix * duck;
        }
    }

private:
    std::array<DelayLine, 2> lines;
    MovingTap time;
    std::array<float, 2> low {}, high {};
    double rate = 48000.0;
    float phase = 0.0f, envelope = 0.0f, inputGain = 0.0f, wetMix = 0.0f;
    float modDepth = 0.0f, duckAmount = 0.0f, regeneration = 0.0f;
    int tail = 0;
};

class StereoPlate
{
public:
    struct Settings
    {
        float size, damping, preDelayMs, mix, width, highPass, lowPass;
        bool enabled;
    };

    void prepare (double sampleRate)
    {
        rate = sampleRate;
        preDelay.prepare (rate);
        for (auto& channel : pre)
            channel.prepare (static_cast<int> (0.102 * rate) + 4);
        constexpr std::array stages { 3.1f, 5.3f, 8.9f };
        for (size_t channel = 0; channel < diffuser.size(); ++channel)
            for (size_t i = 0; i < stages.size(); ++i)
            {
                diffuserDelay[channel][i] = static_cast<float> (rate) * 0.001f * (stages[i] + 0.61f * static_cast<float> (channel));
                diffuser[channel][i].prepare (static_cast<int> (diffuserDelay[channel][i]) + 4);
            }
        for (size_t i = 0; i < tank.size(); ++i)
        {
            lengths[i] = tankMilliseconds[i] * static_cast<float> (rate) * 0.001f;
            tank[i].prepare (static_cast<int> (lengths[i] + 0.002 * rate) + 4);
            phase[i] = static_cast<float> (i) * 0.73f;
        }
        tone.fill (0.0f);
        rumble.fill (0.0f);
        inputBass.fill (0.0f);
        outputBass.fill (0.0f);
        outputTreble.fill (0.0f);
        bassGain.fill (0.0f);
        trebleGain.fill (0.0f);
        feed = wetMix = stereoWidth = 0.0f;
        tankInitialised = false;
        tail = 0;
    }

    void process (juce::AudioBuffer<float>& buffer, int channels, const Settings& settings) noexcept
    {
        const auto t60 = 0.50f + 6.0f * std::pow (settings.size, 1.65f);
        if (settings.enabled)
            tail = juce::roundToInt ((0.24 + 1.55 * t60) * rate);
        else if (tail <= 0)
            return;
        else
            tail -= buffer.getNumSamples();

        const auto highT60 = t60 * (0.84f - 0.62f * settings.damping);
        const auto inputHP = pole (rate, 145.0f);
        const auto tankHP = pole (rate, 95.0f);
        const auto split = pole (rate, 2400.0f);
        const auto wetHP = pole (rate, settings.highPass);
        const auto wetLP = pole (rate, settings.lowPass);
        const auto smoothing = pole (rate, 28.0f);
        const auto preSamples = static_cast<float> (rate) * 0.001f * settings.preDelayMs;
        std::array<float, 8> lowTargets {}, highTargets {};
        for (size_t i = 0; i < tank.size(); ++i)
        {
            const auto seconds = tankMilliseconds[i] * 0.001f;
            lowTargets[i] = std::exp (-6.9077553f * seconds / t60);
            highTargets[i] = std::exp (-6.9077553f * seconds / highT60);
        }
        if (! tankInitialised)
        {
            bassGain = lowTargets;
            trebleGain = highTargets;
            tankInitialised = true;
        }

        auto* left = buffer.getWritePointer (0);
        auto* right = channels > 1 ? buffer.getWritePointer (1) : nullptr;
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
        {
            const auto dryL = left[sample], dryR = right != nullptr ? right[sample] : dryL;
            feed = smooth (feed, settings.enabled ? 1.0f : 0.0f, smoothing);
            wetMix = smooth (wetMix, settings.mix, smoothing);
            stereoWidth = smooth (stereoWidth, settings.width, smoothing);
            preDelay.advance (preSamples);
            const std::array source { dryL, dryR };
            std::array<float, 2> injection {};
            for (size_t channel = 0; channel < source.size(); ++channel)
            {
                inputBass[channel] = smooth (inputBass[channel], source[channel], inputHP);
                auto input = (source[channel] - inputBass[channel]) * feed;
                const auto delayed = preDelay.read (pre[channel]);
                pre[channel].write (input);
                input = delayed;
                for (size_t i = 0; i < diffuser[channel].size(); ++i)
                {
                    auto& line = diffuser[channel][i];
                    const auto past = line.read (diffuserDelay[channel][i]);
                    const auto output = past - 0.62f * input;
                    line.write (input + 0.62f * output);
                    input = output;
                }
                injection[channel] = input;
            }
            std::array<float, 8> wet {}, feedback {};
            for (size_t i = 0; i < tank.size(); ++i)
            {
                const auto variation = static_cast<float> (rate) * 0.00028f * std::sin (phase[i]);
                advancePhase (phase[i], juce::MathConstants<float>::twoPi
                                      * (0.19f + 0.037f * static_cast<float> (i)) / static_cast<float> (rate));
                wet[i] = tank[i].read (lengths[i] + variation);
                rumble[i] = smooth (rumble[i], wet[i], tankHP);
                const auto filtered = wet[i] - rumble[i];
                tone[i] = smooth (tone[i], filtered, split);
                bassGain[i] = smooth (bassGain[i], lowTargets[i], smoothing);
                trebleGain[i] = smooth (trebleGain[i], highTargets[i], smoothing);
                feedback[i] = tone[i] * bassGain[i] + (filtered - tone[i]) * trebleGain[i];
            }
            // Normalised Hadamard matrix keeps feedback energy bounded.
            for (size_t stride = 1; stride < feedback.size(); stride *= 2)
                for (size_t i = 0; i < feedback.size(); i += 2 * stride)
                    for (size_t j = 0; j < stride; ++j)
                    {
                        const auto a = feedback[i + j], b = feedback[i + j + stride];
                        feedback[i + j] = a + b;
                        feedback[i + j + stride] = a - b;
                    }

            float l = 0.0f, r = 0.0f;
            for (size_t i = 0; i < tank.size(); ++i)
            {
                const auto leftSign = (i & 1u) != 0 ? -1.0f : 1.0f;
                const auto rightSign = (i & 2u) != 0 ? -1.0f : 1.0f;
                tank[i].write (feedback[i] * 0.35355339f + 0.19f * (injection[0] * rightSign + injection[1] * leftSign));
                l += wet[i] * leftSign;
                r += wet[i] * rightSign;
            }
            const auto mid = 0.5f * (l + r);
            l = (mid + stereoWidth * (l - mid)) * 0.37f;
            r = (mid + stereoWidth * (r - mid)) * 0.37f;
            const std::array wetOut { l, r };
            for (size_t i = 0; i < wetOut.size(); ++i)
            {
                outputBass[i] = smooth (outputBass[i], wetOut[i], wetHP);
                outputTreble[i] = smooth (outputTreble[i], wetOut[i] - outputBass[i], wetLP);
            }
            left[sample] = dryL + wetMix * (right != nullptr ? outputTreble[0] : 0.5f * (outputTreble[0] + outputTreble[1]));
            if (right != nullptr)
                right[sample] = dryR + wetMix * outputTreble[1];
        }
    }

private:
    static constexpr std::array tankMilliseconds { 23.7f, 29.3f, 31.7f, 37.1f, 41.1f, 43.7f, 47.9f, 53.3f };
    std::array<DelayLine, 2> pre;
    MovingTap preDelay;
    std::array<std::array<DelayLine, 3>, 2> diffuser;
    std::array<std::array<float, 3>, 2> diffuserDelay {};
    std::array<DelayLine, 8> tank;
    std::array<float, 8> lengths {}, phase {}, tone {}, rumble {}, bassGain {}, trebleGain {};
    std::array<float, 2> inputBass {}, outputBass {}, outputTreble {};
    double rate = 48000.0;
    float feed = 0.0f, wetMix = 0.0f, stereoWidth = 0.0f;
    int tail = 0;
    bool tankInitialised = false;
};
}
