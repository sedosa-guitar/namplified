void leadEffectsProbe (NAMplifiedAudioProcessor& processor)
{
    const juce::File source (juce::SystemStats::getEnvironmentVariable ("NAM_LEAD_DI", {}));
    const juce::File amp (juce::SystemStats::getEnvironmentVariable ("NAM_LEAD_AMP", {}));
    const juce::File destination (juce::SystemStats::getEnvironmentVariable ("NAM_LEAD_RESULTS", {}));
    require (source.existsAsFile() && amp.existsAsFile() && destination.isDirectory(),
             "Set NAM_LEAD_DI, NAM_LEAD_AMP, and NAM_LEAD_RESULTS.");

    juce::WavAudioFormat format;
    auto stream = source.createInputStream();
    std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (stream.release(), true));
    require (reader != nullptr && reader->numChannels == 1 && reader->lengthInSamples > 0
                 && reader->lengthInSamples < 30 * 48000,
             "Use a short mono DI WAV.");
    juce::AudioBuffer<float> input (1, static_cast<int> (reader->lengthInSamples) + 256);
    input.clear();
    require (reader->read (&input, 0, static_cast<int> (reader->lengthInSamples), 0, true, false),
             "Could not read the lead DI.");

    for (const auto* id : { "gateOn", "compOn", "boostOn", "preEqOn", "postOn", "amp2On",
                            "ir1On", "ir2On", "chorusOn", "looperOn" })
        set (processor, id, 0.0f);
    set (processor, "delayTime", 375.0f);
    set (processor, "delayFeedback", 0.38f);
    set (processor, "delayMix", 0.26f);
    set (processor, "delayMode", 2.0f);
    set (processor, "delayDuck", 0.65f);
    set (processor, "delayDuckRelease", 150.0f);
    set (processor, "delayLowPass", 4500.0f);
    set (processor, "delayHighPass", 150.0f);
    set (processor, "reverbMode", 1.0f);
    set (processor, "reverbSize", 0.47f);
    set (processor, "reverbDamping", 0.49f);
    set (processor, "reverbMix", 0.19f);
    set (processor, "reverbPreDelay", 26.0f);
    set (processor, "reverbWidth", 0.85f);
    set (processor, "outputGain", -12.0f);
    processor.setPostFxOrder ({ 0, 1, 2, 3 });
    processor.loadNAMCapture (0, amp);
    for (int i = 0; i < 250 && processor.getNAMCaptureStatus (0) != "Loaded"; ++i)
        juce::Thread::sleep (20);
    require (processor.getNAMCaptureStatus (0) == "Loaded", "Could not load the fixed amp/cab model.");

    const auto enhanced = juce::SystemStats::getEnvironmentVariable ("NAM_LEAD_ENHANCED", {}) == "1";
    if (enhanced)
    {
        set (processor, "delayLead", 1.0f);
        set (processor, "plateLead", 1.0f);
    }
    std::cout << "source,mode,rate,block,mean_us,p99_us,peak\n";
    for (int rate : { 44100, 48000 })
        for (int block : { 64, 128 })
            for (int mode : { 1, 2, 3 })
                for (const bool impulse : { false, true })
                {
                    processor.prepareToPlay (rate, block);
                    set (processor, "amp1On", impulse ? 0.0f : 1.0f);
                    set (processor, "delayOn", static_cast<float> ((mode & 1) != 0));
                    set (processor, "reverbOn", static_cast<float> ((mode & 2) != 0));
                    const auto ratio = reader->sampleRate / rate;
                    const int length = impulse ? rate : static_cast<int> (reader->lengthInSamples / ratio);
                    juce::AudioBuffer<float> dry (1, length);
                    dry.clear();
                    if (impulse)
                        dry.setSample (0, rate / 4, 0.5f);
                    else
                    {
                        juce::WindowedSincInterpolator interpolator;
                        interpolator.process (ratio, input.getReadPointer (0), dry.getWritePointer (0), length);
                    }
                    juce::AudioBuffer<float> rendered (2, length + 8 * rate);
                    juce::AudioBuffer<float> buffer (2, block);
                    juce::MidiBuffer midi;
                    std::vector<double> timings;
                    for (int offset = 0; offset < rendered.getNumSamples(); offset += block)
                    {
                        buffer.clear();
                        const int copy = juce::jlimit (0, block, length - offset);
                        if (copy > 0)
                            for (int ch = 0; ch < 2; ++ch)
                                buffer.copyFrom (ch, 0, dry, 0, offset, copy);
                        const auto start = std::chrono::steady_clock::now();
                        processor.processBlock (buffer, midi);
                        const auto end = std::chrono::steady_clock::now();
                        if (offset >= rate / 4 && (impulse || offset < length))
                            timings.push_back (std::chrono::duration<double, std::micro> (end - start).count());
                        for (int ch = 0; ch < 2; ++ch)
                            rendered.copyFrom (ch, offset, buffer, ch, 0,
                                               juce::jmin (block, rendered.getNumSamples() - offset));
                    }
                    std::sort (timings.begin(), timings.end());
                    const auto mean = std::accumulate (timings.begin(), timings.end(), 0.0) / static_cast<double> (timings.size());
                    const auto* name = mode == 1 ? "delay" : mode == 2 ? "plate" : "both";
                    const auto peak = juce::jmax (rendered.getMagnitude (0, rendered.getNumSamples()),
                                                  rendered.getMagnitude (1, rendered.getNumSamples()));
                    require (std::isfinite (peak) && peak < 1.1f, "Effects must stay bounded.");
                    std::cout << (impulse ? "impulse" : "guitar") << ',' << name << ',' << rate << ',' << block << ','
                              << mean << ',' << timings[(timings.size() - 1) * 99 / 100] << ',' << peak << '\n';
                    if (rate != 48000 || block != 128)
                        continue;
                    const auto stem = juce::String (impulse ? "impulse-" : "guitar-") + name;
                    std::unique_ptr<juce::OutputStream> output (destination.getChildFile (stem + ".wav").createOutputStream());
                    auto writer = format.createWriterFor (output, juce::AudioFormatWriterOptions()
                        .withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
                    require (writer != nullptr && writer->writeFromAudioSampleBuffer (rendered, 0, rendered.getNumSamples()),
                             "Could not save the stereo effect render.");
                }
}
