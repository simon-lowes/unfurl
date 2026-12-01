#pragma once

#include <unfurl/BandLayout.h>

#include <array>
#include <string_view>
#include <vector>

namespace unfurl
{
    /** The four handles that bend the target: Weight (low shelf), Body (low-mid bell),
        Presence (upper-mid bell) and Air (high shelf), each in dB. */
    struct TargetHandles
    {
        float weight = 0.0f;
        float body = 0.0f;
        float presence = 0.0f;
        float air = 0.0f;
    };

    /** The target tonal balance per band: a data-driven base curve (source/engine/targets)
        plus the handle offsets. */
    class TargetCurve
    {
    public:
        struct Point
        {
            float hz;
            float db;
        };

        static constexpr float handleRangeDb = 6.0f;

        /** Where each handle acts, and how each handle's offset is shaped across frequency:
            1 at its centre (or across its shelf), falling smoothly to 0. */
        static constexpr std::array<float, 4> handleHz { 110.0f, 350.0f, 3000.0f, 10000.0f };
        static float handleShape (int handle, float hz) noexcept;

        /** Parses "hz db" lines ('#' starts a comment); throws std::invalid_argument on
            anything else, or on fewer than two points or frequencies not rising. */
        static std::vector<Point> parse (std::string_view text);

        /** The base curve built into the plugin (targets/default.target). */
        static const std::vector<Point>& defaultBase();

        /** The base curve read at a frequency (log-frequency interpolation, held at the ends). */
        static float readBase (const std::vector<Point>& base, float hz) noexcept;

        void prepare (const BandLayout& layout, std::vector<Point> base = defaultBase());

        /** Recomputes the target; real-time safe. */
        void setHandles (const TargetHandles& handles) noexcept;

        const std::vector<float>& bandsDb() const noexcept { return target; }
        const std::vector<float>& baseBandsDb() const noexcept { return baseBands; }
        const TargetHandles& handles() const noexcept { return current; }

        /** The target at any frequency (for the display), base plus handles. */
        float at (float hz) const noexcept;

    private:
        std::vector<Point> basePoints;
        std::vector<float> baseBands, target, centres;
        std::array<std::vector<float>, 4> shapes;
        TargetHandles current;
    };
} // namespace unfurl
