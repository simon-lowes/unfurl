#include <unfurl/SpectralAnalyser.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace unfurl
{
    AnalysisTimes analysisTimes (Speed speed, float fine) noexcept
    {
        AnalysisTimes t { 0.2f, 0.6f };

        switch (speed)
        {
            case Speed::fast:   t = { 0.06f, 0.18f }; break;
            case Speed::medium: t = { 0.25f, 0.75f }; break;
            case Speed::slow:   t = { 0.9f, 2.7f }; break;
        }

        const auto scale = std::pow (2.0f, -1.5f * std::clamp (fine, -1.0f, 1.0f));
        return { t.attackSeconds * scale, t.releaseSeconds * scale };
    }

    void BandAnalysis::prepare (const BandLayout& layout, const float* window)
    {
        bands = &layout;
        const auto n = layout.fftSize();
        powers.assign (layout.numBins(), 0.0f);
        densities.assign (layout.numBands(), 0.0f);
        scratch.assign (layout.numBands(), 0.0f);

        double sumSquares = 0.0;
        for (std::size_t i = 0; i < n; ++i)
            sumSquares += static_cast<double> (window[i]) * window[i];

        // |X_k|^2 * 2 / (N * sum w^2) is the power in bin k (once for DC and Nyquist):
        // a sine of amplitude A then shows A^2 / 2 across its bins, white noise of
        // variance s^2 shows 2 s^2 / N in each bin.
        normalisation = static_cast<float> (2.0 / (static_cast<double> (n) * sumSquares));
    }

    void BandAnalysis::clear() noexcept
    {
        std::fill (powers.begin(), powers.end(), 0.0f);
    }

    void BandAnalysis::addSpectrum (const float* spectrum, float channelWeight) noexcept
    {
        const auto bins = powers.size();
        const auto scale = normalisation * channelWeight;

        for (std::size_t k = 0; k < bins; ++k)
        {
            const auto re = spectrum[2 * k];
            const auto im = spectrum[2 * k + 1];
            powers[k] += (re * re + im * im) * scale;
        }

        // DC and Nyquist appear once in the spectrum, not as a pair of frequencies.
        powers[0] -= 0.5f * spectrum[0] * spectrum[0] * scale;
        powers[bins - 1] -= 0.5f * spectrum[2 * (bins - 1)] * spectrum[2 * (bins - 1)] * scale;
    }

    void BandAnalysis::finish (float* bandDb) noexcept
    {
        bands->binPowersToBandDensities (powers.data(), densities.data());
        const auto count = densities.size();

        for (std::size_t b = 0; b < count; ++b)
            scratch[b] = powerToDb (densities[b]);

        if (smoothing <= 0.0f)
        {
            std::copy (scratch.begin(), scratch.end(), bandDb);
            return;
        }

        const auto side = std::clamp (smoothing, 0.0f, 1.0f) / 3.0f;

        for (std::size_t b = 0; b < count; ++b)
        {
            const auto below = scratch[b > 0 ? b - 1 : b];
            const auto above = scratch[b + 1 < count ? b + 1 : b];
            bandDb[b] = scratch[b] * (1.0f - 2.0f * side) + (below + above) * side;
        }
    }

    void SpectralAnalyser::prepare (const Config& config)
    {
        if (! Fft::isValidSize (config.fftSize))
            throw std::invalid_argument ("SpectralAnalyser needs a power-of-two FFT size");

        size = config.fftSize;
        hop = size / 4;
        bands.prepare (config.sampleRate, size, config.bands);
        fft = std::make_unique<Fft> (size);

        // Periodic Hann: overlap-adds to a constant at a hop of a quarter.
        window.resize (size);
        for (std::size_t i = 0; i < size; ++i)
            window[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (size)));

        analysis.prepare (bands, window.data());
        follower.prepare (bands.numBands(), config.sampleRate / static_cast<double> (hop));

        frame.assign (size, 0.0f);
        spectrum.assign (size + 2, 0.0f);
        frameDb.assign (bands.numBands(), -150.0f);
        history.assign (maxChannels, std::vector<float> (size, 0.0f));
        reset();
    }

    void SpectralAnalyser::reset() noexcept
    {
        for (auto& h : history)
            std::fill (h.begin(), h.end(), 0.0f);

        std::fill (frameDb.begin(), frameDb.end(), -150.0f);
        follower.reset();
        filled = 0;
        sinceFrame = 0;
        writePos = 0;
    }

    int SpectralAnalyser::push (const float* mono, std::size_t numSamples) noexcept
    {
        const float* channels[] = { mono };
        return push (channels, 1, numSamples);
    }

    int SpectralAnalyser::push (const float* const* channels, std::size_t numChannels, std::size_t numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);
        int frames = 0;
        std::size_t done = 0;

        while (done < numSamples)
        {
            // Write into the ring up to the next hop boundary.
            const auto chunk = std::min ({ numSamples - done, hop - sinceFrame, size - writePos });

            for (std::size_t ch = 0; ch < numChannels; ++ch)
                std::memcpy (history[ch].data() + writePos, channels[ch] + done, chunk * sizeof (float));

            done += chunk;
            sinceFrame += chunk;
            writePos = (writePos + chunk) % size;
            filled = std::min (size, filled + chunk);

            if (sinceFrame == hop)
            {
                sinceFrame = 0;

                if (filled == size)
                {
                    analyseFrame (numChannels);
                    ++frames;
                }
            }
        }

        return frames;
    }

    void SpectralAnalyser::analyseFrame (std::size_t numChannels) noexcept
    {
        analysis.clear();

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            // The oldest sample is at writePos.
            const auto& h = history[ch];
            const auto first = size - writePos;

            for (std::size_t i = 0; i < first; ++i)
                frame[i] = h[writePos + i] * window[i];

            for (std::size_t i = first; i < size; ++i)
                frame[i] = h[i - first] * window[i];

            fft->forward (frame.data(), spectrum.data());
            analysis.addSpectrum (spectrum.data(), 1.0f / static_cast<float> (numChannels));
        }

        analysis.finish (frameDb.data());
        follower.process (frameDb.data());
    }
} // namespace unfurl
