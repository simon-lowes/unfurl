#include <unfurl/SpectralProcessor.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace unfurl
{
    void SpectralProcessor::prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands)
    {
        if (! Fft::isValidSize (fftSize))
            throw std::invalid_argument ("SpectralProcessor needs a power-of-two FFT size");

        size = fftSize;
        hop = size / 4;
        fft = std::make_unique<Fft> (size);

        hann.resize (size);
        sqrtHann.resize (size);

        for (std::size_t i = 0; i < size; ++i)
        {
            const auto w = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (size));
            hann[i] = static_cast<float> (w);
            sqrtHann[i] = static_cast<float> (std::sqrt (w));
        }

        for (auto& c : cores)
            c.prepare (sampleRate, size, bands, hann.data());

        raw.assign (size, 0.0f);
        windowed.assign (size, 0.0f);
        analysisSpectrum.assign (size + 2, 0.0f);

        for (std::size_t ch = 0; ch < maxChannels; ++ch)
        {
            inRing[ch].assign (size, 0.0f);
            outRing[ch].assign (size, 0.0f);
            spectrum[ch].assign (size + 2, 0.0f);
        }

        reset();
    }

    void SpectralProcessor::reset() noexcept
    {
        for (auto& c : cores)
            c.reset();

        for (std::size_t ch = 0; ch < maxChannels; ++ch)
        {
            std::fill (inRing[ch].begin(), inRing[ch].end(), 0.0f);
            std::fill (outRing[ch].begin(), outRing[ch].end(), 0.0f);
        }

        pos = 0;
        sinceHop = 0;
    }

    void SpectralProcessor::setTimes (AnalysisTimes times) noexcept
    {
        for (auto& c : cores)
            c.setTimes (times);
    }

    void SpectralProcessor::setAmount (float amount) noexcept
    {
        for (auto& c : cores)
            c.setAmount (amount);
    }

    void SpectralProcessor::setHandles (const TargetHandles& handles) noexcept
    {
        for (auto& c : cores)
            c.setHandles (handles);
    }

    void SpectralProcessor::setSquash (float rangeDb, float character) noexcept
    {
        for (auto& c : cores)
            c.setSquash (rangeDb, character);
    }

    void SpectralProcessor::process (float* const* channels, std::size_t numChannels, std::size_t numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);

        for (std::size_t i = 0; i < numSamples; ++i)
        {
            // The output slot for the sample written now holds what was input size samples ago.
            for (std::size_t ch = 0; ch < numChannels; ++ch)
            {
                auto& in = inRing[ch];
                auto& out = outRing[ch];
                in[pos] = channels[ch][i];
                channels[ch][i] = out[pos];
                out[pos] = 0.0f;
            }

            pos = (pos + 1 == size) ? 0 : pos + 1;

            if (++sinceHop == hop)
            {
                sinceHop = 0;
                processFrame (numChannels);
            }
        }
    }

    void SpectralProcessor::processFrame (std::size_t numChannels) noexcept
    {
        const auto groups = linked ? std::size_t { 1 } : numChannels;

        for (std::size_t g = 0; g < groups; ++g)
            cores[g].beginFrame();

        const auto analysisWeight = linked ? 1.0f / static_cast<float> (numChannels) : 1.0f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            // Unwrap the ring: the oldest sample is at pos.
            const auto& in = inRing[ch];
            const auto first = size - pos;
            std::copy (in.begin() + static_cast<std::ptrdiff_t> (pos), in.end(), raw.begin());
            std::copy (in.begin(), in.begin() + static_cast<std::ptrdiff_t> (pos), raw.begin() + static_cast<std::ptrdiff_t> (first));

            for (std::size_t i = 0; i < size; ++i)
                windowed[i] = raw[i] * hann[i];

            fft->forward (windowed.data(), analysisSpectrum.data());
            cores[linked ? 0 : ch].addSpectrum (analysisSpectrum.data(), analysisWeight);

            for (std::size_t i = 0; i < size; ++i)
                windowed[i] = raw[i] * sqrtHann[i];

            fft->forward (windowed.data(), spectrum[ch].data());
        }

        for (std::size_t g = 0; g < groups; ++g)
            cores[g].update();

        // Square-root Hann twice is Hann, which overlap-adds to 2 at this hop.
        constexpr float overlapGain = 0.5f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            const auto& gains = cores[linked ? 0 : ch].binGains();
            auto& s = spectrum[ch];

            for (std::size_t k = 0; k < gains.size(); ++k)
            {
                s[2 * k] *= gains[k];
                s[2 * k + 1] *= gains[k];
            }

            fft->inverse (s.data(), windowed.data());

            auto& out = outRing[ch];
            for (std::size_t i = 0; i < size; ++i)
            {
                auto j = pos + i;
                if (j >= size)
                    j -= size;
                out[j] += windowed[i] * sqrtHann[i] * overlapGain;
            }
        }

        ++frameCount;
    }
} // namespace unfurl
