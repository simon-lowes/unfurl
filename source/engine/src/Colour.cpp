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

    void Colour::prepare (double sampleRate)
    {
        rate = sampleRate;
        const auto high = sampleRate * Oversampler4x::factor;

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

        dcCoeff = std::exp (-2.0 * pi * 5.0 / sampleRate);
        powerCoeff = std::exp (-1.0 / (0.5 * sampleRate));
        blendStep = static_cast<float> (1.0 / (0.02 * sampleRate));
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

            s = saturate (lowAligned, drive[0], bias[0])
              + saturate (mid, drive[1], bias[1])
              + saturate (top, drive[2], bias[2]);
        }

        // Bias leaves a little DC: a 5 Hz high-pass takes it out.
        const double y = c.wetOs.down (high);
        c.wetDc = y - c.wetDcIn + dcCoeff * c.wetDc;
        c.wetDcIn = y;
        return static_cast<float> (c.wetDc);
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

            for (std::size_t ch = 0; ch < numChannels; ++ch)
            {
                auto& c = channels[ch];

                if (wet != nullptr)
                {
                    const auto x = wet[ch][i];
                    const auto y = colourSample (c, x);

                    // The input's power is measured through the same 5 Hz high-pass as the
                    // output, so sub-sonic content it removes doesn't count as lost level.
                    c.measureDc = x - c.measureDcIn + dcCoeff * c.measureDc;
                    c.measureDcIn = x;
                    inPower += c.measureDc * c.measureDc;
                    outPower += static_cast<double> (y) * y;
                    wet[ch][i] = x + blend * (y * makeUp - x);
                }

                if (dry != nullptr)
                {
                    const auto x = dry[ch][i];
                    dry[ch][i] = x + blend * (linearSample (c, x) - x);
                }
            }

            // Loudness match over about half a second, held through silence.
            powerIn = inPower + powerCoeff * (powerIn - inPower);
            powerOut = outPower + powerCoeff * (powerOut - outPower);

            if (powerIn > 1.0e-12 && powerOut > 1.0e-12)
                makeUp = static_cast<float> (std::clamp (std::sqrt (powerIn / powerOut), 0.25, 4.0));
        }

        // Fully off: start clean next time.
        if (blend <= 0.0f && target <= 0.0f)
            reset();
    }
} // namespace unfurl
