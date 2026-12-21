#include "ReferenceFile.h"

#include <unfurl/TargetCapture.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace unfurl
{
    namespace
    {
        constexpr double minSampleRate = 8000.0;
        constexpr double maxSampleRate = 768000.0;
        constexpr unsigned int maxReferenceChannels = 64;
        constexpr float maxSampleMagnitude = 1.0e6f;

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

    namespace
    {
        bool readable (juce::AudioFormatManager& formats, const juce::File& file)
        {
            return file.existsAsFile() && formats.findFormatForFileExtension (file.getFileExtension()) != nullptr;
        }
    } // namespace

    bool isReferenceFileCandidate (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        registerFormats (formats);
        return readable (formats, file);
    }

    ReferenceFileCurve captureReferenceFile (const juce::File& file, const std::function<bool()>& shouldStop)
    {
        ReferenceFileCurve result;

        juce::AudioFormatManager formats;
        registerFormats (formats);
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || ! std::isfinite (reader->sampleRate)
            || reader->sampleRate < minSampleRate || reader->sampleRate > maxSampleRate
            || reader->numChannels == 0 || reader->numChannels > maxReferenceChannels
            || reader->lengthInSamples < 0)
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

        juce::int64 start = 0;
        juce::int64 remaining = reader->lengthInSamples;
        while (remaining > 0)
        {
            if (shouldStop && shouldStop())
            {
                result.error = "Stopped.";
                return result;
            }

            const auto n = static_cast<int> (juce::jmin<juce::int64> (piece, remaining));
            if (! reader->read (&buffer, 0, n, start, true, true))
            {
                result.error = "Unfurl couldn't read all of " + file.getFileName() + ".";
                return result;
            }

            // Sanitize non-finite and extreme float samples before analysis (as ToneShaper does).
            for (int ch = 0; ch < channels; ++ch)
            {
                auto* samples = buffer.getWritePointer (ch);
                for (int i = 0; i < n; ++i)
                    samples[i] = std::isfinite (samples[i]) ? std::clamp (samples[i], -maxSampleMagnitude, maxSampleMagnitude) : 0.0f;
            }

            capture.push (buffer.getArrayOfReadPointers(), static_cast<std::size_t> (channels), static_cast<std::size_t> (n));
            start += n;
            remaining -= n;
        }

        result.seconds = capture.secondsHeard();
        result.points.resize (TargetCurve::maxCapturedPoints);
        result.points.resize (capture.finish (result.points.data(), result.points.size()));

        if (result.points.empty())
            result.error = file.getFileName() + " has less than " + juce::String (TargetCapture::minimumSeconds, 0)
                         + " s of sound: Capture needs at least that.";

        return result;
    }

    ReferenceFileCurve captureReferenceFiles (const juce::Array<juce::File>& files, const std::function<bool()>& shouldStop)
    {
        if (files.size() == 1)
            return captureReferenceFile (files.getReference (0), shouldStop);

        ReferenceFileCurve result;
        if (files.isEmpty())
        {
            result.error = "No audio file was chosen.";
            return result;
        }

        std::vector<std::vector<TargetCurve::Point>> curves;
        for (const auto& file : files)
        {
            auto one = captureReferenceFile (file, shouldStop);
            if (one.points.empty())
            {
                result.error = one.error + " Nothing was captured from the " + juce::String (files.size()) + " files.";
                return result;
            }

            result.seconds += one.seconds;
            curves.push_back (std::move (one.points));
        }

        result.points.resize (TargetCurve::maxCapturedPoints);
        result.points.resize (averageCapturedCurves (curves, result.points.data(), result.points.size()));
        if (result.points.empty())
            result.error = "Unfurl couldn't make one curve from these files.";
        return result;
    }

    juce::Array<juce::File> referenceFilesIn (const juce::StringArray& paths)
    {
        juce::AudioFormatManager formats;
        registerFormats (formats);
        juce::Array<juce::File> found;
        for (const auto& path : paths)
        {
            const juce::File item (path);
            if (item.isDirectory())
            {
                auto inside = item.findChildFiles (juce::File::findFiles, false);
                inside.sort();
                for (const auto& f : inside)
                    // Hidden files (macOS's "._" companions among them) are never references.
                    if (! f.isHidden() && ! f.getFileName().startsWithChar ('.') && readable (formats, f))
                        found.addIfNotAlreadyThere (f);
            }
            else if (readable (formats, item))
            {
                found.addIfNotAlreadyThere (item);
            }
        }
        return found;
    }
} // namespace unfurl
