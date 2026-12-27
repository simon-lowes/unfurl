#pragma once

#include "DisplayData.h"

#include <unfurl/TargetCurve.h>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace unfurl
{
    /** The live display: the input's balance, the target it is pushed towards, and the gain
        Unfurl applies, on one log-frequency axis. Balances are drawn as shapes (level-
        normalised, tilted 3 dB an octave so pink noise is flat); the gain has its own scale
        about the centre line. The four target handles sit on the target curve and drag up and
        down; double-click puts one back to 0.

        Everything stays on the panel. The shapes use 0.36 of the height per 24 dB about 0.42
        of it, unless the target curve (Bass, say, or a captured curve), with its handles
        anywhere in their range, wouldn't fit: then fewer pixels per dB, chosen from the curve
        alone, so a drag never rescales (the input's balance is drawn to the same scale). The
        gain's scale widens from +/-15 dB to +/-24 or +/-36 dB as soon as a frame needs it, and
        narrows again a step at a time once the frames have fitted the narrower scale for
        gainScaleHoldSeconds. */
    class SpectrumDisplay final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit SpectrumDisplay (juce::AudioProcessorValueTreeState& state,
                                  std::function<juce::String()> capturedTarget = {});
        ~SpectrumDisplay() override;

        /** A new frame from the audio thread, arriving now. */
        void setFrame (const DisplayFrame& frame);

        /** The same, at a given time in seconds on any steady clock (setFrame() uses the
            system's), which only the gain scale's hold reads. */
        void setFrame (const DisplayFrame& frame, double nowSeconds);

        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;

        static constexpr int numHandles = 4;
        static constexpr std::array<float, numHandles> handleDisplayHz { 45.0f, 350.0f, 3000.0f, 16000.0f };

        /** A handle's radius while hovered or dragged (6.5 px otherwise). Handles keep at least
            this far inside the panel, at any value. */
        static constexpr float handleRadius = 8.0f;

        /** The gain's scales: each maps that many dB to 0.42 of the height either side of the
            middle. The first is the one scale earlier betas had. */
        static constexpr std::array<float, 3> gainScalesDb { 15.0f, 24.0f, 36.0f };

        /** How long the frames (given to setFrame()) must keep fitting the next narrower scale
            before the gain scale narrows to it, in seconds of the clock setFrame() reads, however
            often frames arrive (once per host block at most, so less often than the editor's
            30 Hz with long host buffers). */
        static constexpr double gainScaleHoldSeconds = 3.0;

        /** Where handle i is drawn now. */
        juce::Point<float> handlePosition (int handle) const;

        /** The handle under a point, or -1. */
        int handleAt (juce::Point<float> position) const;

        /** Sets handle i so it sits at height y (what a drag does). */
        void setHandleFromY (int handle, float y);

        float xForHz (float hz) const noexcept;
        float hzForX (float x) const noexcept;

        /** Pixels per dB of the shapes (the target, its handles and the input's balance):
            0.36 of the height per 24 dB, or less where the target wouldn't fit that. */
        float shapePxPerDb() const;

        /** The gain scale in use (one of gainScalesDb), and where a gain in dB is drawn on it. */
        float gainRangeDb() const noexcept { return gainScalesDb[static_cast<std::size_t> (gainScale)]; }
        float gainYForDb (float db) const noexcept;

        /** A label on the gain scale. */
        struct Tick
        {
            float db;
            float y;
            juce::String text;
        };
        std::vector<Tick> gainTicks() const;

        /** The target curve (copper) as paint() draws it: a point every 3 px across. */
        std::vector<juce::Point<float>> targetCurve() const;

        /** The Gain (green) and Squash lines as paint() draws them (empty with no signal): a
            point at every band centre and every 2 px between, up to Nyquist (or the axis's
            end), the band values interpolated by the engine's own band-to-bin rule
            (BandLayout::interpolate()). That is the gain each FFT bin is given in Normal and
            High; what a steady tone hears is that curve blurred over a few bins (more with
            Clean), which differs from it only where the curve changes a lot within a few bins,
            at the lowest bands (scorecard row 22, display.gainline.*). */
        std::vector<juce::Point<float>> gainCurve() const;
        std::vector<juce::Point<float>> squashCurve() const;

        /** The top edge of the input's balance as paint() fills it (empty with no signal): a
            point at every band centre, and where it meets the panel's edge. */
        std::vector<juce::Point<float>> inputCurve() const;

        const DisplayFrame& frame() const noexcept { return latest; }

    private:
        // Where the shapes are drawn: one mapping for the target, its handles and the input.
        struct ShapeMapping
        {
            float centre = 0.0f, pxPerDb = 0.0f;
            float yForDb (float db) const noexcept { return centre - db * pxPerDb; }
        };
        ShapeMapping shapeMapping (const std::vector<TargetCurve::Point>& base) const;
        float fittedPxPerDb (const std::vector<TargetCurve::Point>& base) const;
        void updateGainScale (const DisplayFrame& frame, double nowSeconds);
        float gainEdgeDb (int scale) const noexcept;
        std::vector<juce::Point<float>> appliedCurve (const std::array<float, DisplayFrame::maxBands>& values) const;
        const std::vector<TargetCurve::Point>& targetBase() const;
        float targetShapeAt (const std::vector<TargetCurve::Point>& base, float hz) const;
        float targetShapeMean (const std::vector<TargetCurve::Point>& base) const;
        float handleValue (int handle) const;
        juce::RangedAudioParameter* handleParameter (int handle) const;

        juce::AudioProcessorValueTreeState& state;
        std::function<juce::String()> capturedTargetProvider;
        mutable juce::String cachedCapturedText;
        mutable std::vector<TargetCurve::Point> cachedCapturedPoints;
        mutable int capturedVersion = 0;
        DisplayFrame latest;
        std::array<float, DisplayFrame::maxBands> smoothedInput {};
        int hovered = -1, dragging = -1;

        // The shapes' pixels per dB for one base curve at one size (from the curve alone).
        struct ShapeFit
        {
            const void* base = nullptr;
            int capturedVersion = -1, width = -1, height = -1;
            float pxPerDb = 0.0f;
        };
        mutable ShapeFit shapeFit;

        int gainScale = 0;                       // index into gainScalesDb
        std::optional<double> narrowerFitSince;  // when the frames began fitting the next narrower scale

        static constexpr float shapeRangeDb = 24.0f;
    };
} // namespace unfurl
