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

        // Clean: a periodic Hann of half the FFT size (overlap-adds to 2 at an eighth of the
        // FFT size per hop), and the impulse-response tapers. The linear-phase response may
        // reach a quarter of the FFT size either side of zero, the minimum-phase one half the
        // FFT size after it: either way a half-length frame convolved with it fills the FFT
        // without wrapping round. Both are flat for the first half of that reach and fall
        // to zero over the second as a raised cosine.
        const auto half = size / 2;
        hannHalf.resize (half);
        for (std::size_t i = 0; i < half; ++i)
            hannHalf[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (half)));

        const auto taper = [] (std::size_t n, std::size_t reach)
        {
            // A Tukey taper: of the three tried (Tukey, Hann, none) it kept the long-term
            // target figures closest to the standard frame's (a Hann taper smooths the curve
            // more; none leaves Gibbs ripple), with the same THD+N.
            if (n >= reach)
                return 0.0f;
            const auto x = static_cast<double> (n) / static_cast<double> (reach);
            if (x <= 0.5)
                return 1.0f;
            return static_cast<float> (0.5 + 0.5 * std::cos (2.0 * pi * (x - 0.5)));
        };
        taperLinear.resize (half + 1);
        for (std::size_t d = 0; d <= half; ++d)
            taperLinear[d] = taper (d, size / 4);
        taperMinimum.resize (size);
        for (std::size_t n = 0; n < size; ++n)
            taperMinimum[n] = taper (n, half);
        irSpectrum.assign (size + 2, 0.0f);
        ir.assign (size, 0.0f);

        raw.assign (size, 0.0f);
        rawKey.assign (size, 0.0f);
        windowed.assign (size, 0.0f);
        analysisSpectrum.assign (size + 2, 0.0f);
        logMagnitude.assign (size + 2, 0.0f);
        cepstrum.assign (size, 0.0f);

        for (std::size_t ch = 0; ch < maxChannels; ++ch)
        {
            inRing[ch].assign (size, 0.0f);
            keyRing[ch].assign (size, 0.0f);
            outRing[ch].assign (2 * size, 0.0f);
            spectrum[ch].assign (size + 2, 0.0f);
            complexGains[ch].assign (size + 2, 0.0f);
            cleanGains[ch].assign (size + 2, 0.0f);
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
            std::fill (keyRing[ch].begin(), keyRing[ch].end(), 0.0f);
            std::fill (outRing[ch].begin(), outRing[ch].end(), 0.0f);
        }

        // Until the first analysis a clean frame passes the audio unchanged, as the standard
        // frame does (the cores' gains start at 0 dB).
        for (auto& g : cleanGains)
            for (std::size_t k = 0; k < g.size(); k += 2)
            {
                g[k] = 1.0f;
                g[k + 1] = 0.0f;
            }
        cleanMinimum.fill (false);

        pos = 0;
        outPos = 0;
        sinceHop = 0;
        tick = 0;
    }

    void SpectralProcessor::setClean (bool shouldBeClean) noexcept
    {
        if (shouldBeClean == clean)
            return;

        clean = shouldBeClean;
        reset();
    }

    void SpectralProcessor::run (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept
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
                keyRing[ch][pos] = key != nullptr ? key[ch][i] : in[pos];
                channels[ch][i] = out[outPos];
                out[outPos] = 0.0f;
            }

            pos = (pos + 1 == size) ? 0 : pos + 1;
            outPos = (outPos + 1 == 2 * size) ? 0 : outPos + 1;

            if (++sinceHop == (clean ? hop / 2 : hop))
            {
                sinceHop = 0;

                if (clean)
                    cleanTick (numChannels);
                else
                    processFrame (numChannels);
            }
        }
    }

    void SpectralProcessor::processFrame (std::size_t numChannels) noexcept
    {
        const auto groups = numGroups (numChannels);

        for (std::size_t g = 0; g < groups; ++g)
            cores[g].beginFrame();

        const auto analysisWeight = linked ? 1.0f / static_cast<float> (numChannels) : 1.0f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            // Unwrap the rings: the oldest sample is at pos. The analysis hears the key ring
            // (the input itself without a key), over the same stretch as the audio shaped.
            unwrapInto (inRing[ch], raw);
            unwrapInto (keyRing[ch], rawKey);

            for (std::size_t i = 0; i < size; ++i)
                windowed[i] = rawKey[i] * hann[i];

            fft->forward (windowed.data(), analysisSpectrum.data());
            coreFor (ch).addSpectrum (analysisSpectrum.data(), analysisWeight);

            for (std::size_t i = 0; i < size; ++i)
                windowed[i] = raw[i] * sqrtHann[i];

            fft->forward (windowed.data(), spectrum[ch].data());
        }

        for (std::size_t g = 0; g < groups; ++g)
        {
            cores[g].update();

            if (minimumPhase)
                makeMinimumPhase (cores[g].binGainsInDb(), complexGains[g]);
        }

        // Square-root Hann twice is Hann, which overlap-adds to 2 at this hop.
        constexpr float overlapGain = 0.5f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            auto& s = spectrum[ch];

            if (minimumPhase)
            {
                const auto& g = complexGains[linked ? 0 : ch];

                for (std::size_t k = 0; k <= size / 2; ++k)
                {
                    const auto re = s[2 * k], im = s[2 * k + 1];
                    s[2 * k] = re * g[2 * k] - im * g[2 * k + 1];
                    s[2 * k + 1] = re * g[2 * k + 1] + im * g[2 * k];
                }
            }
            else
            {
                const auto& gains = coreFor (ch).binGains();

                for (std::size_t k = 0; k < gains.size(); ++k)
                {
                    s[2 * k] *= gains[k];
                    s[2 * k + 1] *= gains[k];
                }
            }

            fft->inverse (s.data(), windowed.data());

            auto& out = outRing[ch];
            for (std::size_t i = 0; i < size; ++i)
            {
                auto j = outPos + i;
                if (j >= 2 * size)
                    j -= 2 * size;
                out[j] += windowed[i] * sqrtHann[i] * overlapGain;
            }
        }

        ++frameCount;
    }

    void SpectralProcessor::unwrapInto (const std::vector<float>& ring, std::vector<float>& into) const noexcept
    {
        const auto first = size - pos;
        std::copy (ring.begin() + static_cast<std::ptrdiff_t> (pos), ring.end(), into.begin());
        std::copy (ring.begin(), ring.begin() + static_cast<std::ptrdiff_t> (pos), into.begin() + static_cast<std::ptrdiff_t> (first));
    }

    void SpectralProcessor::analyse (std::size_t numChannels) noexcept
    {
        // The analysis exactly as the standard frame does it: the whole FFT size, Hann
        // windowed, at a quarter of the FFT size per hop.
        const auto groups = numGroups (numChannels);

        for (std::size_t g = 0; g < groups; ++g)
            cores[g].beginFrame();

        const auto analysisWeight = linked ? 1.0f / static_cast<float> (numChannels) : 1.0f;

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            unwrapInto (keyRing[ch], rawKey);

            for (std::size_t i = 0; i < size; ++i)
                windowed[i] = rawKey[i] * hann[i];

            fft->forward (windowed.data(), analysisSpectrum.data());
            coreFor (ch).addSpectrum (analysisSpectrum.data(), analysisWeight);
        }

        for (std::size_t g = 0; g < groups; ++g)
        {
            cores[g].update();
            prepareCleanFilter (g);
        }

        ++frameCount;
    }

    void SpectralProcessor::prepareCleanFilter (std::size_t group) noexcept
    {
        // The frame's gain curve as an impulse response, held to the reach that fits the
        // padding (see prepare()), and back to a spectrum. Where its output lands depends on
        // the phase it was made for, so that is kept with it (Phase may change between).
        cleanMinimum[group] = minimumPhase;

        if (minimumPhase)
        {
            makeMinimumPhase (cores[group].binGainsInDb(), irSpectrum);
            fft->inverse (irSpectrum.data(), ir.data());

            for (std::size_t n = 0; n < size; ++n)
                ir[n] *= taperMinimum[n];
        }
        else
        {
            const auto& gains = cores[group].binGains();
            for (std::size_t k = 0; k < gains.size(); ++k)
            {
                irSpectrum[2 * k] = gains[k];
                irSpectrum[2 * k + 1] = 0.0f;
            }

            fft->inverse (irSpectrum.data(), ir.data());

            for (std::size_t n = 0; n < size; ++n)
                ir[n] *= taperLinear[std::min (n, size - n)];
        }

        fft->forward (ir.data(), cleanGains[group].data());
    }

    void SpectralProcessor::cleanTick (std::size_t numChannels) noexcept
    {
        // Every other tick falls where the standard frame would: analyse there.
        if (++tick % 2 == 0)
            analyse (numChannels);

        // The half-length frame sits in the middle of the FFT buffer, centred where the
        // analysis window is. Its linear-phase output fills the buffer exactly; the minimum-
        // phase output runs a quarter of the buffer past its end, which the FFT wraps to the
        // start and is put back after the end here.
        const auto quarter = size / 4, half = size / 2;
        constexpr float overlapGain = 0.5f; // a Hann overlap-adds to 2 at a quarter of its length

        for (std::size_t ch = 0; ch < numChannels; ++ch)
        {
            unwrapInto (inRing[ch], raw);

            std::fill (windowed.begin(), windowed.end(), 0.0f);
            for (std::size_t i = 0; i < half; ++i)
                windowed[quarter + i] = raw[quarter + i] * hannHalf[i];

            auto& s = spectrum[ch];
            fft->forward (windowed.data(), s.data());

            const auto group = linked ? std::size_t { 0 } : ch;
            const auto& g = cleanGains[group];
            const auto wraps = cleanMinimum[group];
            for (std::size_t k = 0; k <= half; ++k)
            {
                const auto re = s[2 * k], im = s[2 * k + 1];
                s[2 * k] = re * g[2 * k] - im * g[2 * k + 1];
                s[2 * k + 1] = re * g[2 * k + 1] + im * g[2 * k];
            }

            fft->inverse (s.data(), windowed.data());

            auto& out = outRing[ch];
            for (std::size_t i = 0; i < size; ++i)
            {
                auto j = outPos + i + ((wraps && i < quarter) ? size : std::size_t { 0 });
                if (j >= 2 * size)
                    j -= 2 * size;
                out[j] += windowed[i] * overlapGain;
            }
        }
    }

    void SpectralProcessor::makeMinimumPhase (const std::vector<float>& gainsDb, std::vector<float>& out) noexcept
    {
        // The real cepstrum of the log magnitude, folded onto positive quefrencies, is the
        // log spectrum of the minimum-phase filter with that magnitude (Oppenheim and Schafer,
        // "Discrete-Time Signal Processing", the homomorphic method).
        constexpr float dbToNeper = 0.11512925464970229f; // ln (10) / 20
        const auto bins = size / 2 + 1;

        for (std::size_t k = 0; k < bins; ++k)
        {
            logMagnitude[2 * k] = gainsDb[k] * dbToNeper;
            logMagnitude[2 * k + 1] = 0.0f;
        }

        fft->inverse (logMagnitude.data(), cepstrum.data());

        for (std::size_t n = 1; n < size / 2; ++n)
            cepstrum[n] *= 2.0f;
        std::fill (cepstrum.begin() + static_cast<std::ptrdiff_t> (size / 2 + 1), cepstrum.end(), 0.0f);

        fft->forward (cepstrum.data(), logMagnitude.data());

        for (std::size_t k = 0; k < bins; ++k)
        {
            const auto magnitude = std::exp (logMagnitude[2 * k]);
            const auto phase = logMagnitude[2 * k + 1];
            out[2 * k] = magnitude * std::cos (phase);
            out[2 * k + 1] = magnitude * std::sin (phase);
        }
    }
} // namespace unfurl
