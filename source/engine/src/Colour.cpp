#include <unfurl/Colour.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    double Colour::saturate (double x, double driveGain, double bias) noexcept
    {
        // tanh (g x + b) - tanh (b), divided by its slope at zero, g (1 - tanh^2 b): quiet
        // signals pass at unity, loud ones round off, and a bias leans the curve for even
        // harmonics.
        const auto tb = std::tanh (bias);
        return (std::tanh (driveGain * x + bias) - tb) / (driveGain * (1.0 - tb * tb));
    }

    double Colour::shape (double x, std::size_t band) const noexcept
    {
        // saturate (x, drive[band], bias[band]) with its constant terms already worked out:
        // the same arithmetic on the same values, so the same result to the bit.
        return (std::tanh (drive[band] * x + bias[band]) - tanhBias[band]) / slope[band];
    }

    void Colour::prepare (double sampleRate)
    {
        const auto safeRate = (std::isfinite (sampleRate) && sampleRate >= 8000.0 && sampleRate <= 768000.0)
                                  ? sampleRate
                                  : 48000.0;
        rate = safeRate;
        const auto high = safeRate * Oversampler4x::factor;

        for (auto& c : channels)
        {
            for (int i = 0; i < 2; ++i)
            {
                const auto k = static_cast<std::size_t> (i);
                c.lp1[k].setCoefficients (Biquad::lowPass (high, lowCrossoverHz));
                c.hp1[k].setCoefficients (Biquad::highPass (high, lowCrossoverHz));
                c.lp2[k].setCoefficients (Biquad::lowPass (high, highCrossoverHz));
                c.hp2[k].setCoefficients (Biquad::highPass (high, highCrossoverHz));
            }

            // A fourth-order Linkwitz-Riley pair sums to this second-order allpass.
            c.lowAllpass.setCoefficients (Biquad::allPass (high, highCrossoverHz));
            c.dryAllpass1.setCoefficients (Biquad::allPass (high, lowCrossoverHz));
            c.dryAllpass2.setCoefficients (Biquad::allPass (high, highCrossoverHz));
        }

        dcCoeff = std::exp (-2.0 * pi * 5.0 / safeRate);
        powerCoeff = std::exp (-1.0 / (0.5 * safeRate));
        blendStep = static_cast<float> (1.0 / (0.02 * safeRate));
        reset();
    }

    void Colour::resetChannel (Channel& c) noexcept
    {
        c.wetOs.reset();
        c.dryOs.reset();
        for (auto* filters : { &c.lp1, &c.hp1, &c.lp2, &c.hp2 })
            for (auto& f : *filters)
                f.reset();
        c.lowAllpass.reset();
        c.dryAllpass1.reset();
        c.dryAllpass2.reset();
        c.wetDc = c.wetDcIn = c.dryDc = c.dryDcIn = c.measureDc = c.measureDcIn = 0.0;
    }

    void Colour::reset() noexcept
    {
        for (auto& c : channels)
            resetChannel (c);

        blend = target;
        // Equal and small, so the match starts at unity until there is signal to go on.
        powerIn = powerOut = 1.0e-7;
        makeUp = 1.0f;
    }

    void Colour::setAmount (float amount) noexcept
    {
        colour = std::clamp (amount, 0.0f, 1.0f);
        target = colour > 0.0f ? 1.0f : 0.0f;

        // Drive runs from -24 dB (the curve is linear to within -58 dB at full scale, so
        // turning Colour up from 0 is seamless) to +24 dB in the low band; the asymmetry
        // grows with it.
        for (std::size_t b = 0; b < 3; ++b)
        {
            drive[b] = std::pow (10.0, (minDriveDb + bandWeights[b] * (maxDriveDb - minDriveDb) * colour) / 20.0);
            bias[b] = bandBias[b] * colour;

            // saturate()'s terms that don't depend on the signal, worked out as it works
            // them out (the same expressions), so each sample needs one tanh, not two.
            const auto tb = std::tanh (bias[b]);
            tanhBias[b] = tb;
            slope[b] = drive[b] * (1.0 - tb * tb);
        }
    }

    float Colour::colourSample (Channel& c, float x) noexcept
    {
        std::array<double, 4> high {};
        c.wetOs.up (x, high);

        for (auto& s : high)
        {
            const auto low = c.lp1[1].process (static_cast<float> (c.lp1[0].process (static_cast<float> (s))));
            const auto rest = c.hp1[1].process (c.hp1[0].process (static_cast<float> (s)));
            const auto mid = c.lp2[1].process (c.lp2[0].process (rest));
            const auto top = c.hp2[1].process (c.hp2[0].process (rest));
            const auto lowAligned = c.lowAllpass.process (low);

            s = shape (lowAligned, 0) + shape (mid, 1) + shape (top, 2);
        }

        // Bias leaves a little DC: a 5 Hz high-pass takes it out.
        const double y = c.wetOs.down (high);
        c.wetDc = y - c.wetDcIn + dcCoeff * c.wetDc;
        c.wetDcIn = y;
        return static_cast<float> (c.wetDc);
    }

    void Colour::colourPair (Channel& c, Channel& d, float x, float w, float& yc, float& yd) noexcept
    {
        // colourSample() on two channels with their steps interleaved: each channel's
        // arithmetic is unchanged, so each result is the same to the bit.
        std::array<double, 4> hc {}, hd {};
        Oversampler4x::upPair (c.wetOs, x, hc, d.wetOs, w, hd);

        for (std::size_t k = 0; k < 4; ++k)
        {
            auto& s = hc[k];
            auto& t = hd[k];
            const auto lowC = c.lp1[1].process (static_cast<float> (c.lp1[0].process (static_cast<float> (s))));
            const auto lowD = d.lp1[1].process (static_cast<float> (d.lp1[0].process (static_cast<float> (t))));
            const auto restC = c.hp1[1].process (c.hp1[0].process (static_cast<float> (s)));
            const auto restD = d.hp1[1].process (d.hp1[0].process (static_cast<float> (t)));
            const auto midC = c.lp2[1].process (c.lp2[0].process (restC));
            const auto midD = d.lp2[1].process (d.lp2[0].process (restD));
            const auto topC = c.hp2[1].process (c.hp2[0].process (restC));
            const auto topD = d.hp2[1].process (d.hp2[0].process (restD));
            const auto alignedC = c.lowAllpass.process (lowC);
            const auto alignedD = d.lowAllpass.process (lowD);

            s = shape (alignedC, 0) + shape (midC, 1) + shape (topC, 2);
            t = shape (alignedD, 0) + shape (midD, 1) + shape (topD, 2);
        }

        float fc = 0.0f, fd = 0.0f;
        Oversampler4x::downPair (c.wetOs, hc, fc, d.wetOs, hd, fd);
        const double y = fc;
        const double z = fd;
        c.wetDc = y - c.wetDcIn + dcCoeff * c.wetDc;
        c.wetDcIn = y;
        d.wetDc = z - d.wetDcIn + dcCoeff * d.wetDc;
        d.wetDcIn = z;
        yc = static_cast<float> (c.wetDc);
        yd = static_cast<float> (d.wetDc);
    }

    void Colour::linearPair (Channel& c, Channel& d, float x, float w, float& yc, float& yd) noexcept
    {
        std::array<double, 4> hc {}, hd {};
        Oversampler4x::upPair (c.dryOs, x, hc, d.dryOs, w, hd);

        for (std::size_t k = 0; k < 4; ++k)
        {
            hc[k] = c.dryAllpass2.process (c.dryAllpass1.process (static_cast<float> (hc[k])));
            hd[k] = d.dryAllpass2.process (d.dryAllpass1.process (static_cast<float> (hd[k])));
        }

        float fc = 0.0f, fd = 0.0f;
        Oversampler4x::downPair (c.dryOs, hc, fc, d.dryOs, hd, fd);
        const double y = fc;
        const double z = fd;
        c.dryDc = y - c.dryDcIn + dcCoeff * c.dryDc;
        c.dryDcIn = y;
        d.dryDc = z - d.dryDcIn + dcCoeff * d.dryDc;
        d.dryDcIn = z;
        yc = static_cast<float> (c.dryDc);
        yd = static_cast<float> (d.dryDc);
    }

    float Colour::linearSample (Channel& c, float x) noexcept
    {
        std::array<double, 4> high {};
        c.dryOs.up (x, high);

        for (auto& s : high)
            s = c.dryAllpass2.process (c.dryAllpass1.process (static_cast<float> (s)));

        const double y = c.dryOs.down (high);
        c.dryDc = y - c.dryDcIn + dcCoeff * c.dryDc;
        c.dryDcIn = y;
        return static_cast<float> (c.dryDc);
    }

    void Colour::process (float* const* wet, float* const* dry, std::size_t numChannels, std::size_t numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);

        if (! isActive())
            return;

        for (std::size_t i = 0; i < numSamples; ++i)
        {
            // Crossfade towards on or off.
            if (blend < target)
                blend = std::min (target, blend + blendStep);
            else if (blend > target)
                blend = std::max (target, blend - blendStep);

            double inPower = 0.0, outPower = 0.0;

            const auto mixWet = [&] (Channel& c, float& sample, float y)
            {
                // The input's power is measured through the same 5 Hz high-pass as the
                // output, so sub-sonic content it removes doesn't count as lost level.
                const auto x = sample;
                c.measureDc = x - c.measureDcIn + dcCoeff * c.measureDc;
                c.measureDcIn = x;
                inPower += c.measureDc * c.measureDc;
                outPower += static_cast<double> (y) * y;
                sample = x + blend * (y * makeUp - x);
            };

            if (numChannels == 2)
            {
                // Both channels at once (colourPair(), linearPair()): the same arithmetic per
                // channel, in the same order, so the same output as one at a time.
                if (wet != nullptr)
                {
                    float y0 = 0.0f, y1 = 0.0f;
                    colourPair (channels[0], channels[1], wet[0][i], wet[1][i], y0, y1);
                    mixWet (channels[0], wet[0][i], y0);
                    mixWet (channels[1], wet[1][i], y1);
                }

                if (dry != nullptr)
                {
                    float y0 = 0.0f, y1 = 0.0f;
                    const auto x0 = dry[0][i];
                    const auto x1 = dry[1][i];
                    linearPair (channels[0], channels[1], x0, x1, y0, y1);
                    dry[0][i] = x0 + blend * (y0 - x0);
                    dry[1][i] = x1 + blend * (y1 - x1);
                }
            }
            else
                for (std::size_t ch = 0; ch < numChannels; ++ch)
                {
                    auto& c = channels[ch];

                    if (wet != nullptr)
                        mixWet (c, wet[ch][i], colourSample (c, wet[ch][i]));

                    if (dry != nullptr)
                    {
                        const auto x = dry[ch][i];
                        dry[ch][i] = x + blend * (linearSample (c, x) - x);
                    }
                }

            // Loudness match over about half a second, held through silence.
            if (std::isfinite (inPower) && std::isfinite (outPower))
            {
                powerIn = inPower + powerCoeff * (powerIn - inPower);
                powerOut = outPower + powerCoeff * (powerOut - outPower);
            }

            if (std::isfinite (powerIn) && std::isfinite (powerOut) && powerIn > 1.0e-12 && powerOut > 1.0e-12)
            {
                const auto ratio = std::sqrt (powerIn / powerOut);
                if (std::isfinite (ratio))
                    makeUp = static_cast<float> (std::clamp (ratio, 0.25, 4.0));
            }
        }

        // Fully off: start clean next time.
        if (blend <= 0.0f && target <= 0.0f)
            reset();
    }
} // namespace unfurl
