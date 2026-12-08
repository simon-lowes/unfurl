#pragma once

#include <unfurl/TargetCurve.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <functional>
#include <vector>

namespace unfurl
{
    /** Capture from a file: the long-term balance of an audio file on disk, learned exactly
        as Capture learns it from the same audio played through Unfurl (ReferenceCapture: the
        same downmix, analysis and averaging, at the file's own sample rate).

        Not for the audio thread: it reads the whole file (in pieces) and allocates. */
    struct ReferenceFileCurve
    {
        std::vector<TargetCurve::Point> points; // empty if no curve could be made
        juce::String error;                      // why not, for the interface
        double seconds = 0.0;                    // non-silent audio heard
    };

    /** The audio files Capture from a file reads (JUCE's basic formats: WAV, AIFF, FLAC and
        Ogg Vorbis everywhere, and whatever the operating system decodes on macOS and Windows,
        MP3 and AAC among them), as a wildcard list for a file chooser. */
    juce::String referenceFileWildcards();

    /** Whether the file looks like one Capture from a file can read (by its extension). */
    bool isReferenceFileCandidate (const juce::File& file);

    /** Reads file and learns its curve. shouldStop, if given, is asked between pieces; when it
        answers true the read ends with no curve. */
    ReferenceFileCurve captureReferenceFile (const juce::File& file, const std::function<bool()>& shouldStop = {});
} // namespace unfurl
