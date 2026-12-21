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
                bool finite = true;
                for (std::size_t b = 0; b < bands; ++b)
                {
                    if (! std::isfinite (levels[b]))
                    {
                        finite = false;
                        break;
                    }
                    power += std::pow (10.0, 0.1 * static_cast<double> (levels[b])) * static_cast<double> (layout.bandwidthHz (b));
                }

                if (finite && std::isfinite (power) && power > std::pow (10.0, 0.1 * static_cast<double> (silenceDb)))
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

namespace unfurl
{
    namespace
    {
        // The median as TargetCapture::finish() takes it: the element at count / 2 in order.
        float curveMedian (std::vector<float> values)
        {
            std::nth_element (values.begin(), values.begin() + static_cast<std::ptrdiff_t> (values.size() / 2), values.end());
            return values[values.size() / 2];
        }

        // curve's dB at hz, linear in log frequency between points, flat past the ends.
        float readCurve (const std::vector<TargetCurve::Point>& curve, float hz)
        {
            if (hz <= curve.front().hz)
                return curve.front().db;
            if (hz >= curve.back().hz)
                return curve.back().db;

            const auto upper = std::lower_bound (curve.begin(), curve.end(), hz,
                                                 [] (const TargetCurve::Point& p, float f) { return p.hz < f; });
            const auto lower = upper - 1;
            if (upper->hz == hz)
                return upper->db;

            const auto t = std::log (hz / lower->hz) / std::log (upper->hz / lower->hz);
            return lower->db + static_cast<float> (t) * (upper->db - lower->db);
        }
    } // namespace

    std::size_t averageCapturedCurves (const std::vector<std::vector<TargetCurve::Point>>& curves,
                                       TargetCurve::Point* points, std::size_t maxCount)
    {
        const std::vector<TargetCurve::Point>* grid = nullptr;
        for (const auto& c : curves)
            if (! c.empty() && (grid == nullptr || c.size() > grid->size()))
                grid = &c;

        if (grid == nullptr || maxCount == 0)
            return 0;

        const auto count = std::min (grid->size(), maxCount);
        std::vector<double> sums (count, 0.0);
        std::vector<float> values;
        std::size_t used = 0;

        for (const auto& c : curves)
        {
            if (c.empty())
                continue;

            values.clear();
            for (const auto& p : c)
                values.push_back (p.db);
            const auto median = curveMedian (values);

            for (std::size_t i = 0; i < count; ++i)
                sums[i] += static_cast<double> (readCurve (c, (*grid)[i].hz) - median);
            ++used;
        }

        values.assign (count, 0.0f);
        for (std::size_t i = 0; i < count; ++i)
            values[i] = static_cast<float> (sums[i] / static_cast<double> (used));

        const auto median = curveMedian (values);
        const auto floor = median - TargetCapture::floorBelowMedianDb;
        for (std::size_t i = 0; i < count; ++i)
            points[i] = { (*grid)[i].hz, std::max (values[i], floor) - median };

        return count;
    }
} // namespace unfurl
