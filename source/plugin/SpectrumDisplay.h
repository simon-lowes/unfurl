#pragma once

#include "DisplayData.h"

#include <unfurl/TargetCurve.h>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <vector>

namespace unfurl
{
    /** The live display: the input's balance, the target it is pushed towards, and the gain
        Unfurl applies, on one log-frequency axis. Balances are drawn as shapes (level-
        normalised, tilted 3 dB an octave so pink noise is flat); the gain has its own scale
        about the centre line. The four target handles sit on the target curve and drag up and
        down; double-click puts one back to 0. */
    class SpectrumDisplay final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit SpectrumDisplay (juce::AudioProcessorValueTreeState& state,
                                  std::function<juce::String()> capturedTarget = {});
        ~SpectrumDisplay() override;

        void setFrame (const DisplayFrame& frame);

        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;

        static constexpr int numHandles = 4;
        static constexpr std::array<float, numHandles> handleDisplayHz { 45.0f, 350.0f, 3000.0f, 16000.0f };

        /** Where handle i is drawn now. */
        juce::Point<float> handlePosition (int handle) const;

        /** The handle under a point, or -1. */
        int handleAt (juce::Point<float> position) const;

        /** Sets handle i so it sits at height y (what a drag does). */
        void setHandleFromY (int handle, float y);

        float xForHz (float hz) const noexcept;
        float hzForX (float x) const noexcept;

        /** The target curve (copper) as paint() draws it: a point every 3 px across. */
        std::vector<juce::Point<float>> targetCurve() const;

        const DisplayFrame& frame() const noexcept { return latest; }

    private:
        float shapeYForDb (float db) const noexcept;
        float gainYForDb (float db) const noexcept;
        const std::vector<TargetCurve::Point>& targetBase() const;
        float targetShapeAt (const std::vector<TargetCurve::Point>& base, float hz) const;
        float targetShapeMean (const std::vector<TargetCurve::Point>& base) const;
        float handleValue (int handle) const;
        juce::RangedAudioParameter* handleParameter (int handle) const;

        juce::AudioProcessorValueTreeState& state;
        std::function<juce::String()> capturedTargetProvider;
        mutable juce::String cachedCapturedText;
        mutable std::vector<TargetCurve::Point> cachedCapturedPoints;
        DisplayFrame latest;
        std::array<float, DisplayFrame::maxBands> smoothedInput {};
        int hovered = -1, dragging = -1;

        static constexpr float shapeRangeDb = 24.0f;
        static constexpr float gainRangeDb = 15.0f;
    };
} // namespace unfurl
