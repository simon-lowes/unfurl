#pragma once

#include <unfurl/GainComputer.h>

#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Makes the long-term balance land where Amount says.

        The gain computer works on short-term levels in dB, and its gains move with them: a
        band is cut hardest exactly when it is loudest. Averaged over a song, in power (as
        the ear and any analyser average), the result then misses the balance the gains
        aimed for; on drums and mixes Amount 100% can end further from the target than 50%.

        This keeps two running power averages per band over a long window: the input, and
        the input with the gains it was given. Their ratio is the change the gains actually
        made over that window. A second gain computer works out the change Amount asks for
        on the long-term input balance, and the difference between the two is added to the
        gains as a slow trim. Nothing feeds back (the trim is measured against the gains as
        they were before it), so it settles as fast as the averages do and can't oscillate.
        Both changes keep the power, so the trim keeps the long-term level too.

        After a reset it waits warmUpSeconds for the short-term gains to settle (the trim
        stays at 0 dB); then the averages start as plain means and become exponential once
        the window is full, so the trim is useful soon after. Real-time safe after
        prepare(). */
    class LongTermMatch
    {
    public:
        /** How long the short-term gains are given to settle after a reset before the
            averages start: frames from before then would bias them for a long time. */
        static constexpr double warmUpSeconds = 2.0;

        /** Largest trim either way, in dB. */
        static constexpr float maxTrimDb = 9.0f;

        void prepare (const std::vector<float>& bandwidthsHz, double framesPerSecond);
        void reset() noexcept;

        void setWindow (double seconds) noexcept;
        void setAmount (float amount) noexcept { aim.setAmount (amount); }
        void setFocusWeights (const float* weights) noexcept { aim.setFocusWeights (weights); }
        /** Full reach (off by default, as before): the aim uses the gain computer's full reach
            and the trim may go as far as GainComputer::fullReachGuardDb either way, rather
            than maxTrimDb, so the long-term balance can use the whole boost and cut range
            however the power-keeping offset falls. */
        void setFullReach (bool on) noexcept { aim.setFullReach (on); fullReach = on; }

        /** Precise (off by default, as before): the aim isn't smoothed across bands, so each
            band's long-term balance lands on its own target rather than on a blur of its
            neighbours'. The trim moves only over seconds, so this sharpens the long-term
            curve without letting the short-term gains cut narrow notches. */
        void setPrecise (bool on) noexcept { aim.setBandSmoothing (! on); }

        /** One analysed (not gated) frame: its band levels and the balance gains it is given,
            both dB, and the target. Updates trimDb(). */
        void process (const float* frameDb, const float* gainsDb, const float* targetDb) noexcept;

        const std::vector<float>& trimDb() const noexcept { return trim; }

        /** How much each band's long-term balance matters (for BandFit): 1 for a band up to 20
            dB short of where the target would put it, fading to 0 at 30 dB short, past which a
            band is treated as essentially empty (the aim starts withholding its boost there,
            GainComputer, and the measurements stop scoring it). */
        const std::vector<float>& importance() const noexcept { return weight; }

    private:
        GainComputer aim;
        std::vector<double> input, output;
        std::vector<float> longTermDb, trim, weight;
        double frameRate = 100.0;
        double windowFrames = 600.0;
        double frames = 0.0;
        double warmUpFrames = 200.0, warmedUp = 0.0;
        bool fullReach = false;
    };
} // namespace unfurl
