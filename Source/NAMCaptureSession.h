#pragma once

#include <JuceHeader.h>

class NAMCaptureSession
{
public:
    static constexpr int sampleRate = 48000;
    static constexpr int maxSamples = sampleRate * 60 * 5;
    enum class State { closed, ready, recording, complete, interrupted };

    void open()
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        state.store (State::ready);
        progress.store (0.0f);
        playing = false;
    }

    void close()
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        state.store (State::closed);
        input.setSize (0, 0);
        returned.setSize (0, 0);
        playing = false;
        for (auto& take : comparison)
            take.setSize (0, 0);
    }

    void cancel()
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (state.load() == State::recording)
        {
            state.store (State::ready);
            progress.store (0.0f);
        }
    }

    void interrupt()
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (state.load() == State::recording)
            state.store (State::interrupted);
    }

    bool start (const juce::AudioBuffer<float>& stimulus, int inputChannel, int outputChannel, float gain,
                double deviceRate, int inputChannels, int outputChannels, bool sendStimulus = true)
    {
        const auto length = stimulus.getNumSamples();
        if (deviceRate != sampleRate || stimulus.getNumChannels() != 1 || length <= 0 || length > maxSamples
            || ! std::isfinite (gain) || gain <= 0.0f || gain > 1.0f
            || ! juce::isPositiveAndBelow (inputChannel, inputChannels)
            || (sendStimulus && ! juce::isPositiveAndBelow (outputChannel, outputChannels)))
            return false;

        const juce::SpinLock::ScopedLockType guard (lock);
        if (state.load() == State::closed || state.load() == State::recording)
            return false;
        input.makeCopyOf (stimulus);
        returned.setSize (1, length);
        returnChannel = inputChannel;
        sendChannel = sendStimulus ? outputChannel : -1;
        sendGain = gain;
        offset = 0;
        progress.store (0.0f);
        playing = false;
        state.store (State::recording);
        return true;
    }

    bool process (juce::AudioBuffer<float>& buffer, double rate, int inputChannels, int outputChannels)
    {
        if (getState() == State::closed)
            return false;

        const juce::SpinLock::ScopedTryLockType guard (lock);
        if (guard.isLocked() && getState() == State::recording)
        {
            if (rate != sampleRate
                || returnChannel >= juce::jmin (buffer.getNumChannels(), inputChannels)
                || (sendChannel >= 0 && sendChannel >= juce::jmin (buffer.getNumChannels(), outputChannels)))
            {
                state.store (State::interrupted);
                buffer.clear();
                return true;
            }

            const auto length = input.getNumSamples();
            const auto count = juce::jmin (buffer.getNumSamples(), length - offset);
            returned.copyFrom (0, offset, buffer, returnChannel, 0, count);
            buffer.clear();
            if (sendChannel >= 0)
            {
                buffer.copyFrom (sendChannel, 0, input.getReadPointer (0, offset), count);
                buffer.applyGain (sendChannel, 0, count, sendGain);
            }
            offset += count;
            progress.store (static_cast<float> (offset) / static_cast<float> (length));
            if (offset == length)
                state.store (State::complete);
        }
        else
        {
            buffer.clear();
            if (guard.isLocked() && playing)
            {
                if (rate != sampleRate)
                    playing = false;
                else
                    playComparisonBlock (buffer, outputChannels);
            }
        }
        return true;
    }

    juce::AudioBuffer<float> takeRecording()
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        return state.load() == State::complete ? std::move (returned) : juce::AudioBuffer<float>();
    }

    void finishInputRecording()
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        if (state.load() != State::recording || sendChannel >= 0)
            return;
        returned.setSize (1, offset, true, false, true);
        state.store (State::complete);
        progress.store (1.0f);
    }

    void setComparison (juce::AudioBuffer<float> hardware, juce::AudioBuffer<float> model)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        playing = false;
        comparison[0] = std::move (hardware);
        comparison[1] = std::move (model);
        source.store (0);
    }

    void beginComparison (int start, int end, bool loop)
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        firstSample = start;
        position = start;
        endSample = juce::jmin (end, comparison[0].getNumSamples(), comparison[1].getNumSamples());
        repeat = loop;
        playing = start >= 0 && start < endSample && state.load() != State::recording;
    }

    void selectComparisonSource (int index) noexcept { source.store (index == 1 ? 1 : 0); }

    void stopComparison()
    {
        const juce::SpinLock::ScopedLockType guard (lock);
        playing = false;
    }

    State getState() const noexcept { return state.load(); }
    float getProgress() const noexcept { return progress.load(); }

private:
    void playComparisonBlock (juce::AudioBuffer<float>& buffer, int outputChannels)
    {
        const auto& take = comparison[static_cast<size_t> (source.load())];
        int written = 0;
        while (playing && written < buffer.getNumSamples())
        {
            const auto count = juce::jmin (endSample - position, buffer.getNumSamples() - written);
            for (int channel = 0; channel < juce::jmin (buffer.getNumChannels(), outputChannels); ++channel)
                buffer.copyFrom (channel, written, take, 0, position, count);
            written += count;
            position += count;
            if (position == endSample)
            {
                if (repeat)
                    position = firstSample;
                else
                    playing = false;
            }
        }
    }

    juce::SpinLock lock;
    std::atomic<State> state { State::closed };
    std::atomic<float> progress { 0.0f };
    juce::AudioBuffer<float> input, returned;
    int offset = 0, returnChannel = 0, sendChannel = 0;
    float sendGain = 1.0f;
    std::array<juce::AudioBuffer<float>, 2> comparison;
    std::atomic<int> source { 0 };
    int firstSample = 0, position = 0, endSample = 0;
    bool playing = false, repeat = false;
};
