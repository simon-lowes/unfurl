#pragma once

#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Works out each band's gain from the measured balance and the target.

        Both are compared as shapes: deviation = (target - measured) less its mean across
        the bands, so the input's level never matters, only its balance. The gain is that
        deviation scaled by Amount, clamped (cuts go further than boosts, and a band far
        below where the target would put it isn't boosted at all, so empty bands aren't
        dragged up into noise), and smoothed across neighbouring bands so it never cuts a
        narrow notch. Finally the whole curve is offset so it keeps the signal's power: the
        balance changes, the level doesn't.

        By default that offset is worked out afresh every frame, so a loud moment in one
        region (a kick under a steady mix) moves the whole curve, bands it never touched
        included. With level smoothing the offset follows the power over seconds instead,
        and only the bands the moment is in move with it. Real-time safe after prepare(). */
    class GainComputer
    {
    public:
        static constexpr float maxBoostDb = 9.0f;
        static constexpr float maxCutDb = 12.0f;

        /** bandwidthsHz: each band's width, so band power = density x width (BandLayout). */
        void prepare (const std::vector<float>& bandwidthsHz);
        void reset() noexcept;

        /** 0 leaves every band at 0 dB; 1 moves fully to the target (within the clamps). */
        void setAmount (float amount) noexcept { amountValue = amount; }
        float amount() const noexcept { return amountValue; }

        /** How much each band may be worked on (Focus): 1 inside, fading to 0 outside. All 1
            unless set. */
        void setFocusWeights (const float* weights) noexcept;

        /** How the power-keeping offset follows the signal: 0 (the default, as before) works
            it out every frame; otherwise it is smoothed by this one-pole coefficient per
            frame (see onePoleCoefficient()). */
        void setLevelSmoothing (float coefficient) noexcept { levelSmoothing = coefficient; }

        /** Updates the gains from one frame of measured levels and the target, both in dB. */
        void process (const float* measuredDb, const float* targetDb) noexcept;

        const std::vector<float>& gainsDb() const noexcept { return gains; }
        const std::vector<float>& deviationDb() const noexcept { return deviation; }

    private:
        void smoothAcrossBands() noexcept;

        std::vector<float> gains, deviation, scratch, bandwidths, focus;
        float amountValue = 0.5f;
        float levelSmoothing = 0.0f;
        double heldMakeUp = 0.0;
        bool makeUpPrimed = false;
    };
} // namespace unfurl
