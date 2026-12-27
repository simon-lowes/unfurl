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

    /** Which base curve the target starts from. Universal is the one curve every source used
        before profiles existed (targets/default.target); the others are for a single source
        (targets/vocal.target, targets/bass.target, targets/drums.target) or a full mix
        (targets/mix.target, the published mean spectrum of released popular music). Captured
        is a curve learned from audio (TargetCapture) and kept with the session; until one is
        set it is the Universal curve.
        The values are saved in sessions: append new profiles, never reorder. */
    enum class TargetProfile
    {
        universal = 0,
        vocal = 1,
        bass = 2,
        captured = 3,
        drums = 4,
        mix = 5   // saved values: never reorder
    };

    inline constexpr int numTargetProfiles = 6;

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

        /** The base curve built into the plugin (targets/default.target): the Universal profile. */
        static const std::vector<Point>& defaultBase();

        /** The base curve of a profile (Universal is defaultBase()). */
        static const std::vector<Point>& profileBase (TargetProfile profile);

        /** The base curve read at a frequency (log-frequency interpolation, held at the ends). */
        static float readBase (const std::vector<Point>& base, float hz) noexcept;
        static float readBase (const Point* base, std::size_t count, float hz) noexcept;

        /** Reads every profile's base onto the bands. With a base given, that curve replaces
            the Universal profile's (for tests and tools). */
        void prepare (const BandLayout& layout, std::vector<Point> base = defaultBase());

        /** Recomputes the target; real-time safe. */
        void setHandles (const TargetHandles& handles) noexcept;

        /** The most points a captured curve may have. */
        static constexpr std::size_t maxCapturedPoints = 64;

        /** Sets the Captured profile's curve (frequencies rising, as parse() requires); count 0,
            or anything malformed, puts the Universal curve back. Real-time safe; kept across
            prepare(). */
        void setCapturedBase (const Point* points, std::size_t count) noexcept;
        bool hasCapturedBase() const noexcept { return capturedSet; }

        /** Switches the base curve; real-time safe. Universal until set. */
        void setProfile (TargetProfile profile) noexcept;
        TargetProfile profile() const noexcept { return currentProfile; }

        const std::vector<float>& bandsDb() const noexcept { return target; }
        const std::vector<float>& baseBandsDb() const noexcept { return profileBands[static_cast<std::size_t> (currentProfile)]; }
        const TargetHandles& handles() const noexcept { return current; }

        /** The target at any frequency (for the display), base plus handles. */
        float at (float hz) const noexcept;

    private:
        std::array<std::vector<Point>, numTargetProfiles> profilePoints;
        std::array<std::vector<float>, numTargetProfiles> profileBands;
        std::array<Point, maxCapturedPoints> capturedPoints {};
        std::size_t capturedPointCount = 0;
        std::vector<float> target, centres;
        std::array<std::vector<float>, 4> shapes;
        TargetHandles current;
        TargetProfile currentProfile = TargetProfile::universal;
        bool capturedSet = false;

        static constexpr std::size_t capturedIndex = static_cast<std::size_t> (TargetProfile::captured);
        void readCapturedBands() noexcept;
    };
} // namespace unfurl
