#include "SpectrumDisplay.h"
#include "LookAndFeel.h"
#include "Parameters.h"
#include "PluginProcessor.h"

#include <unfurl/TargetCurve.h>

#include <cmath>

namespace unfurl
{
    namespace
    {
        constexpr float minHz = 20.0f, maxHz = 20000.0f;
        const char* const handleIds[] = { ids::weight, ids::body, ids::presence, ids::air };
        const char* const handleNames[] = { "Weight", "Body", "Presence", "Air" };

        // Tilting by +3 dB an octave about 1 kHz draws pink noise flat.
        float tilt (float hz) { return 10.0f * std::log10 (hz / 1000.0f); }
    }

    SpectrumDisplay::SpectrumDisplay (juce::AudioProcessorValueTreeState& s, std::function<juce::String()> capturedTarget)
        : state (s), capturedTargetProvider (std::move (capturedTarget))
    {
        setOpaque (true);
        setRepaintsOnMouseActivity (true);
    }

    SpectrumDisplay::~SpectrumDisplay() = default;

    void SpectrumDisplay::setFrame (const DisplayFrame& frame)
    {
        // Ease the input curve so it reads calmly at the display's frame rate.
        const auto fresh = latest.numBands != frame.numBands;
        latest = frame;

        for (std::size_t b = 0; b < frame.numBands; ++b)
            smoothedInput[b] = fresh ? frame.inputDb[b] : 0.7f * smoothedInput[b] + 0.3f * frame.inputDb[b];

        repaint();
    }

    float SpectrumDisplay::xForHz (float hz) const noexcept
    {
        return static_cast<float> (getWidth()) * std::log (juce::jlimit (minHz, maxHz, hz) / minHz) / std::log (maxHz / minHz);
    }

    float SpectrumDisplay::hzForX (float x) const noexcept
    {
        return minHz * std::pow (maxHz / minHz, juce::jlimit (0.0f, 1.0f, x / static_cast<float> (juce::jmax (1, getWidth()))));
    }

    float SpectrumDisplay::shapeYForDb (float db) const noexcept
    {
        // The shapes use the upper three quarters, centred a little above the middle.
        const auto h = static_cast<float> (getHeight());
        return h * 0.42f - db / shapeRangeDb * h * 0.36f;
    }

    float SpectrumDisplay::gainYForDb (float db) const noexcept
    {
        const auto h = static_cast<float> (getHeight());
        return h * 0.5f - db / gainRangeDb * h * 0.42f;
    }

    juce::RangedAudioParameter* SpectrumDisplay::handleParameter (int handle) const
    {
        return state.getParameter (handleIds[handle]);
    }

    float SpectrumDisplay::handleValue (int handle) const
    {
        return state.getRawParameterValue (handleIds[handle])->load();
    }

    const std::vector<TargetCurve::Point>& SpectrumDisplay::targetBase() const
    {
        if (state.getRawParameterValue (ids::useCaptured)->load() > 0.5f)
        {
            const auto text = capturedTargetProvider
                                  ? capturedTargetProvider()
                                  : state.copyState().getProperty (UnfurlProcessor::capturedTargetProperty).toString();
            if (text != cachedCapturedText)
            {
                cachedCapturedText = text;
                cachedCapturedPoints = UnfurlProcessor::parseCapturedTarget (text);
            }

            if (! cachedCapturedPoints.empty())
                return cachedCapturedPoints;

            return TargetCurve::defaultBase();
        }

        // As the engine reads them: Captured (above), Drums, Full mix, then the Target choice.
        if (state.getRawParameterValue (ids::drumsTarget)->load() > 0.5f)
            return TargetCurve::profileBase (TargetProfile::drums);

        if (state.getRawParameterValue (ids::mixTarget)->load() > 0.5f)
            return TargetCurve::profileBase (TargetProfile::mix);

        const auto profile = juce::jlimit (0, numTargetProfiles - 1, juce::roundToInt (state.getRawParameterValue (ids::targetProfile)->load()));
        return TargetCurve::profileBase (static_cast<TargetProfile> (profile));
    }

    float SpectrumDisplay::targetShapeAt (const std::vector<TargetCurve::Point>& base, float hz) const
    {
        auto t = TargetCurve::readBase (base, hz) + tilt (hz);
        for (int h = 0; h < numHandles; ++h)
            t += handleValue (h) * TargetCurve::handleShape (h, hz);
        return t;
    }

    float SpectrumDisplay::targetShapeMean (const std::vector<TargetCurve::Point>& base) const
    {
        // The base curve's own mean (tilted) over the axis, without handles, so the curve
        // doesn't shift as a whole when one handle moves.
        double sum = 0.0;
        int n = 0;
        for (auto hz = minHz; hz <= maxHz; hz *= 1.1f, ++n)
            sum += TargetCurve::readBase (base, hz) + tilt (hz);
        return static_cast<float> (sum / n);
    }

    std::vector<juce::Point<float>> SpectrumDisplay::targetCurve() const
    {
        const auto& base = targetBase();
        const auto mean = targetShapeMean (base);
        const auto w = static_cast<float> (getWidth());
        std::vector<juce::Point<float>> points;
        points.reserve (static_cast<std::size_t> (std::max (0.0f, w) / 3.0f) + 2);
        points.push_back ({ 0.0f, shapeYForDb (targetShapeAt (base, hzForX (0.0f)) - mean) });
        for (auto x = 3.0f; x <= w; x += 3.0f)
            points.push_back ({ x, shapeYForDb (targetShapeAt (base, hzForX (x)) - mean) });
        return points;
    }

    juce::Point<float> SpectrumDisplay::handlePosition (int handle) const
    {
        const auto& base = targetBase();
        const auto hz = handleDisplayHz[static_cast<std::size_t> (handle)];
        return { xForHz (hz), shapeYForDb (targetShapeAt (base, hz) - targetShapeMean (base)) };
    }

    int SpectrumDisplay::handleAt (juce::Point<float> position) const
    {
        for (int h = 0; h < numHandles; ++h)
            if (handlePosition (h).getDistanceFrom (position) < 14.0f)
                return h;
        return -1;
    }

    void SpectrumDisplay::setHandleFromY (int handle, float y)
    {
        if (handle < 0 || handle >= numHandles)
            return;

        // Where the curve would sit at this handle's frequency with the handle at 0, and how
        // much of the handle shows there.
        const auto hz = handleDisplayHz[static_cast<std::size_t> (handle)];
        const auto shape = TargetCurve::handleShape (handle, hz);
        const auto pxPerDb = static_cast<float> (getHeight()) * 0.36f / shapeRangeDb;
        if (pxPerDb <= 0.0f || shape <= 0.0f)
            return;

        const auto& base = targetBase();
        const auto withoutHandle = targetShapeAt (base, hz) - handleValue (handle) * shape;
        const auto neutralY = shapeYForDb (withoutHandle - targetShapeMean (base));
        const auto rawDb = (neutralY - y) / pxPerDb / shape;
        if (! std::isfinite (rawDb))
            return;

        const auto db = juce::jlimit (-TargetCurve::handleRangeDb, TargetCurve::handleRangeDb, rawDb);

        if (auto* p = handleParameter (handle))
            p->setValueNotifyingHost (p->convertTo0to1 (db));
    }

    void SpectrumDisplay::paint (juce::Graphics& g)
    {
        const auto w = static_cast<float> (getWidth());
        const auto h = static_cast<float> (getHeight());

        g.fillAll (colours::panel);

        // Frequency grid.
        g.setFont (juce::FontOptions (11.0f));
        for (const auto hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
        {
            const auto x = xForHz (hz);
            g.setColour (colours::outline);
            g.drawVerticalLine (juce::roundToInt (x), 0.0f, h);
            g.setColour (colours::dimText);
            g.drawText (hz >= 1000.0f ? juce::String (hz / 1000.0f, 0) + "k" : juce::String (hz, 0),
                        juce::Rectangle<float> (x + 3.0f, h - 16.0f, 40.0f, 14.0f), juce::Justification::left);
        }

        // Outside Focus: shaded.
        {
            const auto low = state.getRawParameterValue (ids::focusLow)->load();
            const auto high = state.getRawParameterValue (ids::focusHigh)->load();
            g.setColour (colours::background.withAlpha (0.55f));
            if (low > minHz * 1.01f)
                g.fillRect (juce::Rectangle<float> (0.0f, 0.0f, xForHz (low), h));
            if (high < maxHz * 0.99f)
                g.fillRect (juce::Rectangle<float> (xForHz (high), 0.0f, w - xForHz (high), h));
        }

        // The gain's 0 dB line and its scale.
        g.setColour (colours::outline.brighter (0.15f));
        g.drawHorizontalLine (juce::roundToInt (gainYForDb (0.0f)), 0.0f, w);
        g.setColour (colours::dimText);
        for (const auto db : { -12.0f, -6.0f, 6.0f, 12.0f })
            g.drawText ((db > 0 ? "+" : "") + juce::String (db, 0), juce::Rectangle<float> (w - 30.0f, gainYForDb (db) - 7.0f, 26.0f, 14.0f),
                        juce::Justification::right);

        const auto bands = latest.numBands;

        // The input's balance, as a filled shape.
        if (latest.hasSignal && bands > 1)
        {
            float mean = 0.0f;
            for (std::size_t b = 0; b < bands; ++b)
                mean += smoothedInput[b] + tilt (latest.centresHz[b]);
            mean /= static_cast<float> (bands);

            juce::Path input;
            input.startNewSubPath (0.0f, h);
            for (std::size_t b = 0; b < bands; ++b)
                input.lineTo (xForHz (latest.centresHz[b]), shapeYForDb (smoothedInput[b] + tilt (latest.centresHz[b]) - mean));
            input.lineTo (w, h);
            input.closeSubPath();

            g.setGradientFill (juce::ColourGradient (colours::spectrum.withAlpha (0.55f), 0.0f, 0.0f,
                                                     colours::spectrum.withAlpha (0.08f), 0.0f, h, false));
            g.fillPath (input);
        }

        // The target, from the parameters (so it shows with no audio running).
        {
            const auto points = targetCurve();
            juce::Path target;
            target.startNewSubPath (points.front());
            for (std::size_t i = 1; i < points.size(); ++i)
                target.lineTo (points[i]);
            g.setColour (colours::accent);
            g.strokePath (target, juce::PathStrokeType (2.0f));
        }

        // What Unfurl applies, and Squash's share of it.
        if (latest.hasSignal && bands > 1)
        {
            juce::Path gain, squash;
            for (std::size_t b = 0; b < bands; ++b)
            {
                const auto x = xForHz (latest.centresHz[b]);
                b == 0 ? gain.startNewSubPath (x, gainYForDb (latest.gainDb[b])) : gain.lineTo (x, gainYForDb (latest.gainDb[b]));
                b == 0 ? squash.startNewSubPath (x, gainYForDb (latest.squashDb[b])) : squash.lineTo (x, gainYForDb (latest.squashDb[b]));
            }

            g.setColour (colours::squash.withAlpha (0.8f));
            g.strokePath (squash, juce::PathStrokeType (1.5f));
            g.setColour (colours::gain);
            g.strokePath (gain, juce::PathStrokeType (2.0f));
        }

        // Handles.
        for (int i = 0; i < numHandles; ++i)
        {
            const auto p = handlePosition (i);
            const auto active = i == hovered || i == dragging;
            const auto r = active ? 8.0f : 6.5f;
            g.setColour (colours::background);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 3.0f, r * 2.0f + 3.0f).withCentre (p));
            g.setColour (colours::accent);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (p));

            if (active)
            {
                const auto v = handleValue (i);
                g.setColour (colours::text);
                g.drawText (juce::String (handleNames[i]) + " " + (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB",
                            juce::Rectangle<float> (130.0f, 16.0f).withCentre ({ juce::jlimit (65.0f, w - 65.0f, p.x), p.y - 18.0f }),
                            juce::Justification::centred);
            }
        }

        // Legend.
        g.setFont (juce::FontOptions (11.5f));
        auto legend = juce::Rectangle<float> (10.0f, 8.0f, 320.0f, 14.0f);
        for (const auto& [name, colour] : { std::pair { "Input", colours::spectrum }, std::pair { "Target", colours::accent },
                                            std::pair { "Gain", colours::gain }, std::pair { "Squash", colours::squash } })
        {
            g.setColour (colour);
            g.fillRect (legend.removeFromLeft (10.0f).reduced (0.0f, 4.0f));
            g.setColour (colours::dimText);
            g.drawText (name, legend.removeFromLeft (64.0f).withTrimmedLeft (5.0f), juce::Justification::left);
        }

        g.setColour (colours::outline);
        g.drawRect (getLocalBounds());
    }

    void SpectrumDisplay::mouseMove (const juce::MouseEvent& e)
    {
        const auto h = handleAt (e.position);
        if (h != hovered)
        {
            hovered = h;
            setMouseCursor (h >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void SpectrumDisplay::mouseExit (const juce::MouseEvent&)
    {
        hovered = -1;
        repaint();
    }

    void SpectrumDisplay::mouseDown (const juce::MouseEvent& e)
    {
        dragging = handleAt (e.position);
        if (dragging >= 0)
            if (auto* p = handleParameter (dragging))
            {
                p->beginChangeGesture();
            }
    }

    void SpectrumDisplay::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragging >= 0)
        {
            setHandleFromY (dragging, e.position.y);
            repaint();
        }
    }

    void SpectrumDisplay::mouseUp (const juce::MouseEvent&)
    {
        if (dragging >= 0)
            if (auto* p = handleParameter (dragging))
                p->endChangeGesture();
        dragging = -1;
    }

    void SpectrumDisplay::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto h = handleAt (e.position);
        if (h >= 0)
            if (auto* p = handleParameter (h))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (p->getDefaultValue());
                p->endChangeGesture();
                repaint();
            }
    }
} // namespace unfurl
