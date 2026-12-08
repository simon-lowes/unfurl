#include "ReferenceFile.h"

#include <unfurl/TargetCapture.h>

namespace unfurl
{
    namespace
    {
        void registerFormats (juce::AudioFormatManager& formats)
        {
            formats.registerBasicFormats();
        }
    } // namespace

    juce::String referenceFileWildcards()
    {
        juce::AudioFormatManager formats;
        registerFormats (formats);
        return formats.getWildcardForAllFormats();
    }

    bool isReferenceFileCandidate (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        registerFormats (formats);
        return file.existsAsFile() && formats.findFormatForFileExtension (file.getFileExtension()) != nullptr;
    }

    ReferenceFileCurve captureReferenceFile (const juce::File& file, const std::function<bool()>& shouldStop)
    {
        ReferenceFileCurve result;

        juce::AudioFormatManager formats;
        registerFormats (formats);
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0)
        {
            result.error = "Unfurl can't read " + file.getFileName() + " as audio.";
            return result;
        }

        // Pieces of about a second and a half, so a whole song never sits in memory.
        constexpr int piece = 65536;
        const auto channels = static_cast<int> (reader->numChannels);
        juce::AudioBuffer<float> buffer (channels, piece);

        ReferenceCapture capture;
        capture.prepare (reader->sampleRate, static_cast<std::size_t> (channels), static_cast<std::size_t> (piece));

        for (juce::int64 start = 0; start < reader->lengthInSamples; start += piece)
        {
            if (shouldStop && shouldStop())
            {
                result.error = "Stopped.";
                return result;
            }

            const auto n = static_cast<int> (juce::jmin<juce::int64> (piece, reader->lengthInSamples - start));
            if (! reader->read (&buffer, 0, n, start, true, true))
            {
                result.error = "Unfurl couldn't read all of " + file.getFileName() + ".";
                return result;
            }

            capture.push (buffer.getArrayOfReadPointers(), static_cast<std::size_t> (channels), static_cast<std::size_t> (n));
        }

        result.seconds = capture.secondsHeard();
        result.points.resize (TargetCurve::maxCapturedPoints);
        result.points.resize (capture.finish (result.points.data(), result.points.size()));

        if (result.points.empty())
            result.error = file.getFileName() + " has less than " + juce::String (TargetCapture::minimumSeconds, 0)
                         + " s of sound: Capture needs at least that.";

        return result;
    }
} // namespace unfurl
