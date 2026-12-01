// unfurl_compare: renders audio through Unfurl offline, and compares processed files with the
// dry file they came from. See tools/compare/README.md.
//
//   unfurl_compare render <in.wav> <out.wav> [--preset <name or file>] [--set id=value]... [--rate <hz>]
//   unfurl_compare compare <dry.wav> <processed.wav>... [--labels A,B,...] [--out report.md]
//   unfurl_compare selftest

#include "CompareCore.h"
#include "PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <iostream>

namespace
{
    using unfurl::compare::Audio;

    bool readAudio (const juce::File& file, Audio& out, juce::String& error)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr)
        {
            error = "can't read " + file.getFullPathName();
            return false;
        }

        const auto length = static_cast<int> (reader->lengthInSamples);
        juce::AudioBuffer<float> buffer (static_cast<int> (reader->numChannels), length);
        reader->read (&buffer, 0, length, 0, true, true);

        out.sampleRate = reader->sampleRate;
        out.channels.assign (static_cast<std::size_t> (buffer.getNumChannels()), {});
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            out.channels[static_cast<std::size_t> (ch)].assign (buffer.getReadPointer (ch), buffer.getReadPointer (ch) + length);
        return true;
    }

    bool writeAudio (const juce::File& file, const Audio& audio, juce::String& error)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        if (stream == nullptr)
        {
            error = "can't write " + file.getFullPathName();
            return false;
        }

        juce::WavAudioFormat wav;
        const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (audio.sampleRate)
                                                             .withNumChannels (static_cast<int> (audio.channels.size()))
                                                             .withBitsPerSample (24);
        auto writer = wav.createWriterFor (stream, options);
        if (writer == nullptr)
        {
            error = "can't create a WAV writer";
            return false;
        }

        juce::AudioBuffer<float> buffer (static_cast<int> (audio.channels.size()), static_cast<int> (audio.length()));
        for (std::size_t ch = 0; ch < audio.channels.size(); ++ch)
            buffer.copyFrom (static_cast<int> (ch), 0, audio.channels[ch].data(), static_cast<int> (audio.length()));
        return writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    }

    /** Sets a parameter by id from text the way a host would type it ("presence=2.5",
        "speed=Slow", "autoGain=1"). */
    bool setParameter (unfurl::UnfurlProcessor& p, const juce::String& assignment, juce::String& error)
    {
        const auto id = assignment.upToFirstOccurrenceOf ("=", false, false).trim();
        const auto text = assignment.fromFirstOccurrenceOf ("=", false, false).trim();
        auto* parameter = p.state().getParameter (id);
        if (parameter == nullptr || text.isEmpty())
        {
            error = "unknown parameter or missing value: " + assignment;
            return false;
        }

        // Choices take their names; everything else a number in the parameter's own units.
        float normalised = 0.0f;
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (parameter))
        {
            const auto index = choice->choices.indexOf (text, true);
            normalised = choice->convertTo0to1 (static_cast<float> (index >= 0 ? index : text.getIntValue()));
        }
        else
        {
            normalised = parameter->convertTo0to1 (text.getFloatValue());
        }

        parameter->setValueNotifyingHost (normalised);
        return true;
    }

    /** Runs the whole plugin over the audio, latency compensated, in 512-sample blocks. */
    Audio render (unfurl::UnfurlProcessor& p, const Audio& in)
    {
        const auto channels = std::min<int> (2, static_cast<int> (in.channels.size()));
        const int block = 512;
        p.setPlayConfigDetails (channels, channels, in.sampleRate, block);
        p.prepareToPlay (in.sampleRate, block);

        const auto latency = static_cast<std::size_t> (p.getLatencySamples());
        const auto total = in.length() + latency;
        juce::AudioBuffer<float> buffer (channels, block);
        juce::MidiBuffer midi;

        Audio out;
        out.sampleRate = in.sampleRate;
        out.channels.assign (static_cast<std::size_t> (channels), std::vector<float> (in.length(), 0.0f));

        for (std::size_t pos = 0; pos < total; pos += block)
        {
            const auto n = static_cast<int> (std::min<std::size_t> (block, total - pos));
            buffer.setSize (channels, n, false, false, true);
            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    const auto src = pos + static_cast<std::size_t> (i);
                    buffer.setSample (ch, i, src < in.length() ? in.channels[static_cast<std::size_t> (ch)][src] : 0.0f);
                }

            p.processBlock (buffer, midi);

            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    const auto at = pos + static_cast<std::size_t> (i);
                    if (at >= latency && at - latency < in.length())
                        out.channels[static_cast<std::size_t> (ch)][at - latency] = buffer.getSample (ch, i);
                }
        }

        p.releaseResources();
        return out;
    }

    int fail (const juce::String& message)
    {
        std::cerr << "unfurl_compare: " << message << std::endl;
        return 1;
    }

    int runRender (const juce::StringArray& args)
    {
        if (args.size() < 3)
            return fail ("render <in.wav> <out.wav> [--preset <name or file>] [--set id=value]...");

        Audio in;
        juce::String error;
        if (! readAudio (juce::File::getCurrentWorkingDirectory().getChildFile (args[1]), in, error))
            return fail (error);

        unfurl::UnfurlProcessor processor;

        for (int i = 3; i < args.size(); ++i)
        {
            if (args[i] == "--preset" && i + 1 < args.size())
            {
                const auto name = args[++i];
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (name);
                auto& pm = processor.presetManager();
                auto found = false;
                for (int f = 0; f < pm.numFactoryPresets(); ++f)
                    if (name.equalsIgnoreCase (unfurl::PresetManager::factoryPresets()[static_cast<std::size_t> (f)].name))
                    {
                        pm.loadFactoryPreset (f);
                        found = true;
                    }
                if (! found && ! (file.existsAsFile() && pm.loadUserPreset (file)))
                    return fail ("no such preset: " + name);
            }
            else if (args[i] == "--set" && i + 1 < args.size())
            {
                if (! setParameter (processor, args[++i], error))
                    return fail (error);
            }
            else
            {
                return fail ("don't understand " + args[i]);
            }
        }

        const auto out = render (processor, in);
        if (! writeAudio (juce::File::getCurrentWorkingDirectory().getChildFile (args[2]), out, error))
            return fail (error);

        std::cout << "Rendered " << args[2] << " (" << out.length() << " samples at " << out.sampleRate << " Hz)" << std::endl;
        return 0;
    }

    int runCompare (const juce::StringArray& args)
    {
        if (args.size() < 3)
            return fail ("compare <dry.wav> <processed.wav>... [--labels A,B,...] [--out report.md]");

        juce::StringArray files, labels;
        juce::File reportFile;

        for (int i = 2; i < args.size(); ++i)
        {
            if (args[i] == "--labels" && i + 1 < args.size())
                labels.addTokens (args[++i], ",", "");
            else if (args[i] == "--out" && i + 1 < args.size())
                reportFile = juce::File::getCurrentWorkingDirectory().getChildFile (args[++i]);
            else
                files.add (args[i]);
        }

        Audio dry;
        juce::String error;
        const auto dryFile = juce::File::getCurrentWorkingDirectory().getChildFile (args[1]);
        if (! readAudio (dryFile, dry, error))
            return fail (error);

        std::vector<unfurl::compare::Analysis> analyses;
        for (int i = 0; i < files.size(); ++i)
        {
            Audio processed;
            if (! readAudio (juce::File::getCurrentWorkingDirectory().getChildFile (files[i]), processed, error))
                return fail (error);
            if (std::abs (processed.sampleRate - dry.sampleRate) > 0.5)
                return fail (files[i] + " is at " + juce::String (processed.sampleRate) + " Hz, the dry file at " + juce::String (dry.sampleRate));

            const auto label = i < labels.size() ? labels[i] : juce::File (files[i]).getFileNameWithoutExtension();
            analyses.push_back (unfurl::compare::analyse (dry, processed, label.toStdString()));
        }

        const auto text = unfurl::compare::report (dryFile.getFileName().toStdString(), analyses);

        if (reportFile != juce::File())
        {
            reportFile.replaceWithText (text);
            reportFile.withFileExtension ("csv").replaceWithText (unfurl::compare::csv (analyses));
            std::cout << "Wrote " << reportFile.getFullPathName() << " and its .csv" << std::endl;
        }
        else
        {
            std::cout << text;
        }

        return 0;
    }

    /** A quick end-to-end run on generated noise, for CI: render twice, compare, check sense. */
    int runSelfTest()
    {
        // Pink-ish noise (white through a gentle low-pass), so Unfurl has a plausible balance.
        juce::Random random (7);
        Audio dry;
        dry.sampleRate = 48000.0;
        dry.channels.assign (2, std::vector<float> (48000 * 4));
        for (auto& ch : dry.channels)
        {
            float state = 0.0f;
            for (auto& s : ch)
            {
                state = 0.9f * state + 0.1f * (random.nextFloat() * 2.0f - 1.0f);
                s = state;
            }
        }

        unfurl::UnfurlProcessor bright, neutral, untouched;
        juce::String error;
        if (! setParameter (bright, "amount=1", error) || ! setParameter (bright, "air=6", error)
            || ! setParameter (neutral, "amount=1", error) || ! setParameter (untouched, "amount=0", error))
            return fail (error);

        const auto a = unfurl::compare::analyse (dry, render (bright, dry), "bright");
        const auto b = unfurl::compare::analyse (dry, render (neutral, dry), "neutral");
        const auto c = unfurl::compare::analyse (dry, render (untouched, dry), "untouched");
        std::cout << unfurl::compare::report ("noise", { a, b, c });

        // Rendering is latency compensated, Amount 0 is transparent, and Air up leaves more top
        // than Air at 0.
        const auto& top = unfurl::compare::regions().back();
        const auto ok = a.lagSamples == 0 && b.lagSamples == 0 && c.lagSamples == 0 && c.nullDepthDb < -80.0
                     && unfurl::compare::regionMean (a, a.balanceChangeDb, top) > unfurl::compare::regionMean (b, b.balanceChangeDb, top) + 1.0;
        return ok ? 0 : fail ("self-test results don't add up");
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));

    if (args.isEmpty())
        return fail ("render | compare | selftest (see tools/compare/README.md)");

    if (args[0] == "render")
        return runRender (args);
    if (args[0] == "compare")
        return runCompare (args);
    if (args[0] == "selftest")
        return runSelfTest();

    return fail ("unknown command " + args[0]);
}
