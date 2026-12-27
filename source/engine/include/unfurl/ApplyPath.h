#pragma once

#include <unfurl/AdaptiveCore.h>
#include <unfurl/Realtime.h>

#include <array>
#include <cstddef>

namespace unfurl
{
    /** What the apply paths share: up to two adaptive cores (one when channels are linked,
        one per channel otherwise) and the controls that reach them. */
    class ApplyPath
    {
    public:
        static constexpr std::size_t maxChannels = 2;

        virtual ~ApplyPath() = default;

        virtual void reset() noexcept = 0;
        virtual std::size_t latency() const noexcept = 0;

        /** Shapes the channels in place, analysing the channels themselves. */
        void process (float* const* channels, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING
        {
            run (channels, nullptr, numChannels, numSamples);
        }

        /** Shapes the channels in place, analysing key instead (an external sidechain: one key
            channel per channel, the same length, already in the channels' stereo encoding).
            The key is heard over exactly the same stretch of time as the audio it shapes, so
            the gains line up as they do without one. A null key analyses the channels: the
            same as process() without one, sample for sample. */
        void process (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING
        {
            run (channels, key, numChannels, numSamples);
        }

        void setLinked (bool shouldLink) noexcept { linked = shouldLink; }
        bool isLinked() const noexcept { return linked; }

        /** Stereo link, for channels analysed apart (not linked): 0 (the default, as before)
            leaves each channel's gains its own; 1 gives both the mean of the two, in dB; in
            between, each moves that share of the way to it (AdaptiveCore::link()). Linked
            channels and one channel are unaffected. */
        void setStereoLink (float amount) noexcept { stereoLink = amount; }
        float stereoLinkAmount() const noexcept { return stereoLink; }

        void setTimes (AnalysisTimes times) noexcept { for (auto& c : cores) c.setTimes (times); }
        void setAmount (float amount) noexcept { for (auto& c : cores) c.setAmount (amount); }
        void setHandles (const TargetHandles& handles) noexcept { for (auto& c : cores) c.setHandles (handles); }
        void setProfile (TargetProfile profile) noexcept { for (auto& c : cores) c.setProfile (profile); }
        void setCapturedBase (const TargetCurve::Point* points, std::size_t count) noexcept { for (auto& c : cores) c.setCapturedBase (points, count); }
        void setSquash (float rangeDb, float character) noexcept { for (auto& c : cores) c.setSquash (rangeDb, character); }
        void setFocus (float lowHz, float highHz) noexcept { for (auto& c : cores) c.setFocus (lowHz, highHz); }
        void setSteadyLevel (bool steady) noexcept { for (auto& c : cores) c.setSteadyLevel (steady); }
        void setLongTermMatch (bool on) noexcept { for (auto& c : cores) c.setLongTermMatch (on); }
        void setFullReach (bool on) noexcept { for (auto& c : cores) c.setFullReach (on); }
        void setPreciseMatch (bool on) noexcept { for (auto& c : cores) c.setPreciseMatch (on); }
        void setBandFit (bool on) noexcept { for (auto& c : cores) c.setBandFit (on); }
        /** Look-ahead (AdaptiveCore::setLookAhead()): for the paths that apply a frame's gains
            to the frame they analysed (Normal and High). On by default, as before. */
        void setLookAhead (bool on) noexcept { for (auto& c : cores) c.setLookAhead (on); }

        /** The core channel ch is analysed by (all channels share core 0 when linked). */
        const AdaptiveCore& core (std::size_t ch = 0) const noexcept { return cores[linked ? 0 : ch]; }

        /** Counts frames analysed, so a reader can see something new. */
        std::size_t framesProcessed() const noexcept { return frameCount; }

    protected:
        virtual void run (float* const* channels, const float* const* key, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING = 0;

        AdaptiveCore& coreFor (std::size_t ch) noexcept { return cores[linked ? 0 : ch]; }
        std::size_t numGroups (std::size_t numChannels) const noexcept { return linked ? 1 : numChannels; }

        /** Finishes the frame in each group's core (AdaptiveCore::update()), with the stereo
            link applied between its two halves when two groups are analysed apart. */
        void updateCores (std::size_t groups) noexcept
        {
            for (std::size_t g = 0; g < groups; ++g)
                cores[g].updateBands();

            if (groups == 2 && stereoLink > 0.0f)
                AdaptiveCore::link (cores[0], cores[1], stereoLink);

            for (std::size_t g = 0; g < groups; ++g)
                cores[g].updateBins();
        }

        std::array<AdaptiveCore, maxChannels> cores;
        std::size_t frameCount = 0;
        bool linked = true;
        float stereoLink = 0.0f;
    };
} // namespace unfurl
