#include <unfurl/TargetCapture.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    void TargetCapture::prepare (double sampleRate)
    {
        // The High mode's resolution at every rate: about 12 Hz bins.
        const auto octaves = std::round (std::log2 (std::max (sampleRate, 8000.0) / 48000.0));
        const auto scale = std::pow (2.0, std::clamp (octaves, -2.0, 3.0));

        SpectralAnalyser::Config c;
        c.sampleRate = sampleRate;
        c.fftSize = static_cast<std::size_t> (4096.0 * scale);
        analyser.prepare (c);

        sums.assign (analyser.layout().numBands(), 0.0);
        scratch.assign (analyser.layout().numBands(), 0.0f);
        framesPerSecond = sampleRate / static_cast<double> (analyser.hopSize());
        start();
    }

    void TargetCapture::start() noexcept
    {
        analyser.reset();
        std::fill (sums.begin(), sums.end(), 0.0);
        frames = 0.0;
    }

    void TargetCapture::push (const float* mono, std::size_t numSamples) noexcept
    {
        const auto& layout = analyser.layout();
        const auto bands = layout.numBands();
        std::size_t done = 0;

        // One frame at a time, so every frame is read before the next replaces it.
        while (done < numSamples)
        {
            const auto n = std::min (analyser.hopSize(), numSamples - done);
            if (analyser.push (mono + done, n) > 0)
            {
                const auto& levels = analyser.frameLevels();
                double power = 0.0;
                for (std::size_t b = 0; b < bands; ++b)
                    power += std::pow (10.0, 0.1 * static_cast<double> (levels[b])) * static_cast<double> (layout.bandwidthHz (b));

                if (power > std::pow (10.0, 0.1 * static_cast<double> (silenceDb)))
                {
                    for (std::size_t b = 0; b < bands; ++b)
                        sums[b] += std::pow (10.0, 0.1 * static_cast<double> (levels[b]));
                    frames += 1.0;
                }
            }

            done += n;
        }
    }

    double TargetCapture::secondsHeard() const noexcept
    {
        return framesPerSecond > 0.0 ? frames / framesPerSecond : 0.0;
    }

    std::size_t TargetCapture::finish (TargetCurve::Point* points, std::size_t maxCount) const noexcept
    {
        const auto& layout = analyser.layout();
        const auto bands = std::min (layout.numBands(), maxCount);

        if (bands < 2 || secondsHeard() < minimumSeconds)
            return 0;

        auto* levels = scratch.data();
        for (std::size_t b = 0; b < bands; ++b)
            levels[b] = static_cast<float> (10.0 * std::log10 (std::max (sums[b] / frames, 1.0e-30)));

        // The median, without disturbing the order of the levels: copy into the points'
        // dB fields, which are overwritten below.
        for (std::size_t b = 0; b < bands; ++b)
            points[b].db = levels[b];
        std::nth_element (points, points + bands / 2, points + bands, [] (const TargetCurve::Point& x, const TargetCurve::Point& y) { return x.db < y.db; });
        const auto median = points[bands / 2].db;
        const auto floor = median - floorBelowMedianDb;

        for (std::size_t b = 0; b < bands; ++b)
            points[b] = { layout.centreHz (b), std::max (levels[b], floor) - median };

        return bands;
    }

    void ReferenceCapture::prepare (double sampleRate, std::size_t maxChannels, std::size_t maxBlock)
    {
        capture.prepare (sampleRate);
        mono.assign (std::max<std::size_t> (maxBlock, 1), 0.0f);
        offsets.assign (std::max<std::size_t> (maxChannels, 1), nullptr);
    }

    void ReferenceCapture::push (const float* const* channels, std::size_t chans, std::size_t numSamples) noexcept
    {
        chans = std::min (chans, offsets.size());
        if (chans == 0 || mono.empty())
            return;

        for (std::size_t done = 0; done < numSamples;)
        {
            const auto n = std::min (mono.size(), numSamples - done);
            for (std::size_t ch = 0; ch < chans; ++ch)
                offsets[ch] = channels[ch] + done;

            downmixForCapture (offsets.data(), chans, n, mono.data());
            capture.push (mono.data(), n);
            done += n;
        }
    }
} // namespace unfurl
