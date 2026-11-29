#pragma once

void pitchRenderProbe (NAMplifiedAudioProcessor& processor)
{
    const juce::File inputDir (juce::SystemStats::getEnvironmentVariable ("NAM_PITCH_DI", {}));
    const juce::File outputDir (juce::SystemStats::getEnvironmentVariable ("NAM_PITCH_RESULTS", {}));
    const juce::File ampFile (juce::SystemStats::getEnvironmentVariable ("NAM_PITCH_AMP", {}));
    require (inputDir.isDirectory() && outputDir.isDirectory() && ampFile.existsAsFile(),
             "Set NAM_PITCH_DI, NAM_PITCH_RESULTS, and NAM_PITCH_AMP");
    for (auto* id : { "gateOn", "compOn", "boostOn", "preEqOn", "amp1On", "amp2On", "ir1On", "ir2On",
                     "chorusOn", "delayOn", "reverbOn", "postOn" })
        set (processor, id, 0.0f);
    set (processor, "inputGain", 0.0f);
    set (processor, "masterVolume", 0.0f);
    // Keep the always-on output limiter below its first compressor threshold,
    // then remove its fixed makeup gain and the temporary trim.
    constexpr float outputTrim = -24.0f;
    set (processor, "outputGain", outputTrim);
    const auto unity = 1.0f / (juce::Decibels::decibelsToGain (outputTrim)
                              * std::pow (10.0f, 10.0f * 0.75f / 40.0f));

    const auto render = [&] (const juce::AudioBuffer<float>& input, int shift, int hostBlock,
                             double* meanUs = nullptr, double* p99Us = nullptr)
    {
        set (processor, "pitchSemitones", static_cast<float> (shift));
        processor.prepareToPlay (sampleRate, hostBlock);
        juce::AudioBuffer<float> output (1, input.getNumSamples() + sampleRate / 5);
        juce::AudioBuffer<float> buffer (2, hostBlock);
        juce::MidiBuffer midi;
        std::vector<double> times;
        for (int offset = 0; offset < output.getNumSamples(); offset += hostBlock)
        {
            buffer.clear();
            const int copy = juce::jlimit (0, hostBlock, input.getNumSamples() - offset);
            for (int channel = 0; channel < 2 && copy > 0; ++channel)
                buffer.copyFrom (channel, 0, input, 0, offset, copy);
            const auto start = std::chrono::steady_clock::now();
            processor.processBlock (buffer, midi);
            const auto stop = std::chrono::steady_clock::now();
            if (offset > sampleRate / 4 && meanUs != nullptr)
                times.push_back (std::chrono::duration<double, std::micro> (stop - start).count());
            output.copyFrom (0, offset, buffer, 0, 0, juce::jmin (hostBlock, output.getNumSamples() - offset));
        }
        if (! times.empty())
        {
            *meanUs = std::accumulate (times.begin(), times.end(), 0.0) / static_cast<double> (times.size());
            std::sort (times.begin(), times.end());
            *p99Us = times[(times.size() - 1) * 99 / 100];
        }
        output.applyGain (unity);
        return output;
    };

    std::cout << "clip,shift,block,host_samples,mean_us,p99_us\n";
    for (const auto& file : inputDir.findChildFiles (juce::File::findFiles, false, "*.wav"))
    {
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (file.createInputStream().release(), true));
        require (reader != nullptr && reader->lengthInSamples > 0 && reader->lengthInSamples < 30 * sampleRate,
                 "Invalid DI fixture");
        const auto ratio = reader->sampleRate / sampleRate;
        const auto sourceLength = static_cast<int> (reader->lengthInSamples);
        juce::AudioBuffer<float> source (1, sourceLength + 256);
        source.clear();
        require (reader->read (&source, 0, sourceLength, 0, true, false), "Could not read DI");
        const int count = static_cast<int> (std::floor (sourceLength / ratio));
        constexpr int lead = sampleRate / 4;
        juce::AudioBuffer<float> di (1, count + lead);
        di.clear();
        juce::WindowedSincInterpolator interpolator;
        interpolator.process (ratio, source.getReadPointer (0), di.getWritePointer (0, lead), count);
        const auto name = file.getFileNameWithoutExtension();
        require (NAMplifiedAudioProcessor::exportDIWav (outputDir.getChildFile (name + ".di.wav"), di, sampleRate),
                 "Could not save reference DI");
        for (const int shift : { 0, -1, -2 })
            for (const int hostBlock : { 64, 128 })
            {
                double meanUs = 0.0, p99Us = 0.0;
                auto pitch = render (di, shift, hostBlock, &meanUs, &p99Us);
                if (shift == 0)
                {
                    auto unityError = pitch;
                    unityError.addFrom (0, 0, di, 0, 0, di.getNumSamples(), -1.0f);
                    require (unityError.getMagnitude (0, di.getNumSamples()) < 0.0001f,
                             "The pitch-only probe must bypass at unity");
                }
                std::cout << name << ',' << shift << ',' << hostBlock << ',' << processor.getLatencySamples()
                          << ',' << meanUs << ',' << p99Us << '\n';
                if (hostBlock != 128)
                    continue;
                const auto base = name + "." + juce::String (shift);
                require (NAMplifiedAudioProcessor::exportDIWav (outputDir.getChildFile (base + ".pitch.wav"), pitch, sampleRate),
                         "Could not save the pitch render");
                juce::AudioBuffer<float> amp;
                require (NAMplifiedAudioProcessor::renderCaptureModel (ampFile, pitch, amp).wasOk(),
                         "Could not render the fixed high-gain amp");
                require (NAMplifiedAudioProcessor::exportDIWav (outputDir.getChildFile (base + ".amp.wav"), amp, sampleRate),
                         "Could not save the amp render");
            }
    }
}
