#include "PluginProcessor.h"
#include "ReferenceFile.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <thread>

namespace
{
    juce::AudioBuffer<float> stereoNoise (int samples)
    {
        juce::AudioBuffer<float> buffer (2, samples);
        const auto left = testing::pinkNoise (static_cast<std::size_t> (samples), 11, 0.25f);
        auto right = testing::pinkNoise (static_cast<std::size_t> (samples), 12, 0.1f);
        // Different channels, so the downmix matters: the right one brighter.
        for (std::size_t i = right.size() - 1; i > 0; --i)
            right[i] -= 0.7f * right[i - 1];
        buffer.copyFrom (0, 0, left.data(), samples);
        buffer.copyFrom (1, 0, right.data(), samples);
        return buffer;
    }

    /** A 32-bit float WAV, so the file holds exactly the samples played through. */
    juce::File writeWav (const juce::AudioBuffer<float>& buffer, double sampleRate, const juce::String& name)
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
        file.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
        REQUIRE (stream != nullptr);
        const auto options = juce::AudioFormatWriterOptions {}
                                 .withSampleRate (sampleRate)
                                 .withNumChannels (buffer.getNumChannels())
                                 .withBitsPerSample (32)
                                 .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        auto writer = wav.createWriterFor (stream, options);
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples()));
        return file;
    }

    void waitForFile (unfurl::UnfurlProcessor& p)
    {
        for (int i = 0; i < 2000 && p.isReadingFile(); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        REQUIRE_FALSE (p.isReadingFile());
        p.syncCapturedTarget();
    }

    float useCaptured (unfurl::UnfurlProcessor& p)
    {
        return p.state().getRawParameterValue (unfurl::ids::useCaptured)->load();
    }

    juce::String sessionCurve (unfurl::UnfurlProcessor& p)
    {
        return p.state().state.getProperty (unfurl::UnfurlProcessor::capturedTargetProperty).toString();
    }
} // namespace

TEST_CASE ("Capture from a file keeps the curve Capture keeps from the same audio played through", "[plugin][capture][file]")
{
    constexpr double rate = 44100.0;
    auto audio = stereoNoise (static_cast<int> (rate * 4.0));
    const auto file = writeWav (audio, rate, "unfurl-reference-test.wav");

    // Played through, captured live.
    unfurl::UnfurlProcessor live;
    live.prepareToPlay (rate, 512);
    live.setCapturing (true);
    juce::MidiBuffer midi;
    auto played = audio;
    for (int start = 0; start < played.getNumSamples(); start += 512)
    {
        juce::AudioBuffer<float> block (played.getArrayOfWritePointers(), 2, start, std::min (512, played.getNumSamples() - start));
        live.processBlock (block, midi);
    }
    live.setCapturing (false);
    juce::AudioBuffer<float> silence (2, 512);
    silence.clear();
    live.processBlock (silence, midi);
    live.syncCapturedTarget();
    REQUIRE (sessionCurve (live).isNotEmpty());

    // From the file, in an instance running at another rate: the file's own rate counts.
    unfurl::UnfurlProcessor fromFile;
    fromFile.prepareToPlay (48000.0, 256);
    REQUIRE (useCaptured (fromFile) < 0.5f);
    REQUIRE (fromFile.captureFromFile (file));
    waitForFile (fromFile);

    REQUIRE (fromFile.takeFileCaptureError().isEmpty());
    REQUIRE (sessionCurve (fromFile) == sessionCurve (live));
    REQUIRE (useCaptured (fromFile) > 0.5f);
    REQUIRE (fromFile.hasCapturedTarget());

    // It reaches the engine as a loaded session's curve does.
    juce::AudioBuffer<float> block (2, 256);
    block.clear();
    fromFile.processBlock (block, midi);
    std::array<unfurl::TargetCurve::Point, unfurl::TargetCurve::maxCapturedPoints> engineCurve {};
    const auto count = fromFile.engine().capturedTarget (engineCurve.data(), engineCurve.size());
    REQUIRE (unfurl::UnfurlProcessor::formatCapturedTarget (engineCurve.data(), count) == sessionCurve (live));

    file.deleteFile();
}

TEST_CASE ("Capture from a file changes nothing when the file makes no curve, and says why", "[plugin][capture][file]")
{
    unfurl::UnfurlProcessor p;
    p.prepareToPlay (48000.0, 512);

    SECTION ("Not audio")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("unfurl-not-audio.wav");
        REQUIRE (file.replaceWithText ("This is not a WAV file."));
        REQUIRE (p.captureFromFile (file));
        waitForFile (p);
        REQUIRE_THAT (p.takeFileCaptureError().toStdString(), Catch::Matchers::ContainsSubstring ("can't read"));
        file.deleteFile();
    }

    SECTION ("Missing")
    {
        REQUIRE (p.captureFromFile (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("unfurl-no-such-file.wav")));
        waitForFile (p);
        REQUIRE (p.takeFileCaptureError().isNotEmpty());
    }

    SECTION ("Too short")
    {
        const auto file = writeWav (stereoNoise (24000), 48000.0, "unfurl-short-reference.wav");
        REQUIRE (p.captureFromFile (file));
        waitForFile (p);
        REQUIRE_THAT (p.takeFileCaptureError().toStdString(), Catch::Matchers::ContainsSubstring ("less than 1 s"));
        file.deleteFile();
    }

    REQUIRE (p.takeFileCaptureError().isEmpty()); // read once
    REQUIRE (sessionCurve (p).isEmpty());
    REQUIRE (useCaptured (p) < 0.5f);
}

TEST_CASE ("Capture from a file waits while Capture listens, and one file at a time", "[plugin][capture][file]")
{
    unfurl::UnfurlProcessor p;
    p.prepareToPlay (48000.0, 512);
    const auto file = writeWav (stereoNoise (48000 * 3), 48000.0, "unfurl-busy-reference.wav");

    p.setCapturing (true);
    REQUIRE_FALSE (p.captureFromFile (file));
    REQUIRE_FALSE (p.isReadingFile());
    p.setCapturing (false);

    REQUIRE (p.captureFromFile (file));
    REQUIRE ((p.isReadingFile() ? ! p.captureFromFile (file) : true));
    waitForFile (p);
    REQUIRE (p.hasCapturedTarget());

    // Closing the plug-in while a file is being read waits for the reader, then is gone.
    {
        unfurl::UnfurlProcessor closing;
        REQUIRE (closing.captureFromFile (file));
    }

    REQUIRE (unfurl::isReferenceFileCandidate (file));
    REQUIRE_FALSE (unfurl::isReferenceFileCandidate (file.withFileExtension ("txt")));
    REQUIRE (unfurl::referenceFileWildcards().contains ("*.wav"));
    file.deleteFile();
}

TEST_CASE ("Capture from several files averages them into one target", "[plugin][capture][file]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("unfurl-reference-folder");
    folder.deleteRecursively();
    REQUIRE (folder.createDirectory());

    // Two references at different rates, levels and lengths: noise, and the same made brighter.
    auto dark = stereoNoise (48000 * 3);
    auto bright = stereoNoise (44100 * 5);
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* x = bright.getWritePointer (ch);
        for (int i = bright.getNumSamples() - 1; i > 0; --i)
            x[i] = 0.2f * (x[i] - 0.9f * x[i - 1]);
    }
    const auto a = writeWav (dark, 48000.0, "unfurl-reference-folder/a.wav");
    const auto b = writeWav (bright, 44100.0, "unfurl-reference-folder/b.wav");
    REQUIRE (folder.getChildFile ("notes.txt").replaceWithText ("not audio"));
    REQUIRE (folder.getChildFile ("._a.wav").replaceWithText ("a macOS companion file"));

    SECTION ("A folder's readable files, in name order; hidden and other files left out")
    {
        const auto found = unfurl::referenceFilesIn ({ folder.getFullPathName() });
        REQUIRE (found.size() == 2);
        REQUIRE (found[0] == a);
        REQUIRE (found[1] == b);
        REQUIRE (unfurl::referenceFilesIn ({ a.getFullPathName(), a.getFullPathName(), folder.getChildFile ("notes.txt").getFullPathName() }).size() == 1);
        REQUIRE (unfurl::referenceFilesIn ({ folder.getChildFile ("notes.txt").getFullPathName() }).isEmpty());
    }

    SECTION ("One file is exactly Capture from a file")
    {
        const auto one = unfurl::captureReferenceFiles ({ a });
        const auto single = unfurl::captureReferenceFile (a);
        REQUIRE (one.points.size() == single.points.size());
        for (std::size_t i = 0; i < one.points.size(); ++i)
            REQUIRE (one.points[i].db == single.points[i].db);
    }

    SECTION ("Two files: the average of their curves, kept in the session")
    {
        const auto ca = unfurl::captureReferenceFile (a), cb = unfurl::captureReferenceFile (b);
        REQUIRE_FALSE (ca.points.empty());
        REQUIRE_FALSE (cb.points.empty());
        std::vector<unfurl::TargetCurve::Point> expected (unfurl::TargetCurve::maxCapturedPoints);
        expected.resize (unfurl::averageCapturedCurves ({ ca.points, cb.points }, expected.data(), expected.size()));

        unfurl::UnfurlProcessor p;
        p.prepareToPlay (48000.0, 512);
        REQUIRE (p.captureFromFiles (unfurl::referenceFilesIn ({ folder.getFullPathName() })));
        waitForFile (p);
        REQUIRE (p.takeFileCaptureError().isEmpty());
        REQUIRE (useCaptured (p) > 0.5f);
        REQUIRE (sessionCurve (p) == unfurl::UnfurlProcessor::formatCapturedTarget (expected.data(), expected.size()));

        // Not either reference's own curve.
        REQUIRE (sessionCurve (p) != unfurl::UnfurlProcessor::formatCapturedTarget (ca.points.data(), ca.points.size()));
        REQUIRE (sessionCurve (p) != unfurl::UnfurlProcessor::formatCapturedTarget (cb.points.data(), cb.points.size()));
    }

    SECTION ("A file that makes no curve stops the lot, and is named")
    {
        unfurl::UnfurlProcessor p;
        p.prepareToPlay (48000.0, 512);
        const auto bad = folder.getChildFile ("c.wav");
        REQUIRE (bad.replaceWithText ("This is not a WAV file."));
        REQUIRE (p.captureFromFiles ({ a, bad, b }));
        waitForFile (p);
        const auto error = p.takeFileCaptureError().toStdString();
        REQUIRE_THAT (error, Catch::Matchers::ContainsSubstring ("c.wav"));
        REQUIRE_THAT (error, Catch::Matchers::ContainsSubstring ("3 files"));
        REQUIRE (sessionCurve (p).isEmpty());
        REQUIRE (useCaptured (p) < 0.5f);
    }

    folder.deleteRecursively();
}
