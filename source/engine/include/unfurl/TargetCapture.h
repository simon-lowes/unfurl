#pragma once

#include <unfurl/Realtime.h>
#include <unfurl/SpectralAnalyser.h>
#include <unfurl/TargetCurve.h>

#include <array>
#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Learns a target from audio: the long-term balance of whatever plays while it listens
        (a reference track, or a part that already sounds right), as a curve the Captured
        target profile can use.

        Each analysed frame's band powers are averaged in power, as an analyser over a whole
        song would, so loud passages count for more and silence (frames below silenceDb)
        counts for nothing. finish() turns the averages into one point per band, power
        density in dB like the built-in curves, with bands far below the rest (more than
        floorBelowMedianDb under the median) raised to that floor: the reference had next to
        nothing there, and a curve that asked for a 60 dB hole would only drive the cuts to
        their limit.

        The analysis is fixed (4096 points at 44.1 and 48 kHz, scaled with the rate), so a
        captured curve doesn't depend on the Quality mode that was running.

        prepare() allocates; everything else is real-time safe. */
    class TargetCapture
    {
    public:
        static constexpr std::size_t maxPoints = TargetCurve::maxCapturedPoints;
        static constexpr float silenceDb = -100.0f;
        static constexpr float floorBelowMedianDb = 30.0f;
        /** The least audio, in seconds of non-silent frames, that makes a curve. */
        static constexpr double minimumSeconds = 1.0;

        void prepare (double sampleRate);

        /** Forgets what was heard and starts listening again. */
        void start() noexcept;

        /** Listens to one block (several channels are averaged to mono first by the caller). */
        void push (const float* mono, std::size_t numSamples) noexcept UNFURL_NONBLOCKING;

        /** Seconds of non-silent audio heard since start(). */
        double secondsHeard() const noexcept;

        /** Writes the curve heard since start() into points (one per band, rising in
            frequency) and returns how many; 0 if less than minimumSeconds was heard. */
        std::size_t finish (TargetCurve::Point* points, std::size_t maxCount) const noexcept;

    private:
        SpectralAnalyser analyser;
        std::vector<double> sums;
        mutable std::vector<float> scratch; // finish()'s working space
        double framesPerSecond = 0.0;
        double frames = 0.0;
    };

    /** How Capture hears a block: its channels averaged to mono, in channel order. ToneShaper
        and ReferenceCapture share it, so a file and the same audio played through give the
        same curve. */
    inline void downmixForCapture (const float* const* channels, std::size_t chans, std::size_t numSamples, float* mono) noexcept
    {
        const auto scale = 1.0f / static_cast<float> (chans);
        for (std::size_t i = 0; i < numSamples; ++i)
        {
            auto sum = 0.0f;
            for (std::size_t ch = 0; ch < chans; ++ch)
                sum += channels[ch][i];
            mono[i] = sum * scale;
        }
    }

    /** One target from several captured curves (Capture from several reference files): each
        curve's median is taken out, so every reference counts the same whatever its level
        or length, and the curves are averaged in dB at the band centres of the one with the
        most points (the others read there, interpolated in log frequency and held flat past
        their ends). The result is normalised and floored as TargetCapture::finish() leaves
        a curve: its median at 0 dB, nothing more than floorBelowMedianDb under it.

        Empty curves are skipped; with none left it returns 0. One curve comes back exactly
        as it went in. Not for the audio thread (it allocates). */
    std::size_t averageCapturedCurves (const std::vector<std::vector<TargetCurve::Point>>& curves,
                                       TargetCurve::Point* points, std::size_t maxCount);

    /** Capture from a recording read in pieces of any size (a reference file): the curve
        TargetCapture learns from it, exactly as Capture learns it from the same audio played
        through ToneShaper at that sample rate (the same downmix, analysis and averaging), so
        how big the pieces are makes no difference.

        Not for the audio thread: prepare() allocates, and it is meant for reading a file on a
        worker thread. */
    class ReferenceCapture
    {
    public:
        /** sampleRate: the recording's. maxChannels: the most channels push() is given.
            maxBlock: the size it works in (longer pieces are split, which changes nothing). */
        void prepare (double sampleRate, std::size_t maxChannels, std::size_t maxBlock);

        /** Listens to the next numSamples of chans channels (at most maxChannels). */
        void push (const float* const* channels, std::size_t chans, std::size_t numSamples) noexcept;

        double secondsHeard() const noexcept { return capture.secondsHeard(); }

        /** As TargetCapture::finish(): 0 points if less than minimumSeconds was heard. */
        std::size_t finish (TargetCurve::Point* points, std::size_t maxCount) const noexcept
        {
            return capture.finish (points, maxCount);
        }

    private:
        TargetCapture capture;
        std::vector<float> mono;
        std::vector<const float*> offsets;
    };
} // namespace unfurl
