#include "SpectrumDisplay.h"
#include "LookAndFeel.h"
#include "Parameters.h"
#include "PluginProcessor.h"

#include <unfurl/BandLayout.h>
#include <unfurl/TargetCurve.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace unfurl
{
    namespace
    {
        constexpr float minHz = 20.0f, maxHz = 20000.0f;
        const char* const handleIds[] = { ids::weight, ids::body, ids::presence, ids::air };
        const char* const handleNames[] = { "Weight", "Body", "Presence", "Air" };

        // Tilting by +3 dB an octave about 1 kHz draws pink noise flat.
        float tilt (float hz) { return 10.0f * std::log10 (hz / 1000.0f); }

        // The gain lines: a point every this many pixels between band centres.
        constexpr float gainStepPx = 2.0f;

        // How close to the panel's edge a gain may be drawn before the scale widens.
        constexpr float gainMarginPx = 2.0f;

        // The gain scale's labels, either side of 0 dB, per scale (gainScalesDb).
        constexpr std::array<std::array<float, 2>, 3> gainTickDb { { { 6.0f, 12.0f }, { 10.0f, 20.0f }, { 15.0f, 30.0f } } };

        // A shrunk shape scale aims this far inside the panel, so rounding never puts the
        // curve's extreme a hair outside it.
        constexpr float shrinkInsetPx = 0.5f;

        float finiteOrZero (float v) { return std::isfinite (v) ? v : 0.0f; }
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
        setFrame (frame, juce::Time::getMillisecondCounterHiRes() * 0.001);
    }

    void SpectrumDisplay::setFrame (const DisplayFrame& frame, double nowSeconds)
    {
        // Ease the input curve so it reads calmly at the display's frame rate.
        const auto fresh = latest.numBands != frame.numBands;
        latest = frame;

        for (std::size_t b = 0; b < frame.numBands; ++b)
            smoothedInput[b] = fresh ? frame.inputDb[b] : 0.7f * smoothedInput[b] + 0.3f * frame.inputDb[b];

        updateGainScale (frame, nowSeconds);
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

    float SpectrumDisplay::shapePxPerDb() const
    {
        return shapeMapping (targetBase()).pxPerDb;
    }

    SpectrumDisplay::ShapeMapping SpectrumDisplay::shapeMapping (const std::vector<TargetCurve::Point>& base) const
    {
        // The shapes use the upper three quarters, centred a little above the middle: 0.36 of
        // the height per 24 dB, as earlier betas drew them, for every curve that fits. Worked out
        // once per base curve and size (targetBase() has just been asked for base, so
        // capturedVersion is current).
        const auto h = static_cast<float> (getHeight());
        if (shapeFit.base != &base || shapeFit.capturedVersion != capturedVersion || shapeFit.width != getWidth()
            || shapeFit.height != getHeight())
            shapeFit = { &base, capturedVersion, getWidth(), getHeight(), fittedPxPerDb (base) };

        return { h * 0.42f, shapeFit.pxPerDb };
    }

    float SpectrumDisplay::fittedPxPerDb (const std::vector<TargetCurve::Point>& base) const
    {
        // How far the curve can reach, from its base alone: each handle adds between -6 and +6 dB
        // times its shape, which is between 0 and 1, so the base plus or minus 6 dB times the
        // shapes' sum bounds it exactly, at every point drawn (as targetCurve() samples the
        // axis) and at every handle. The current handle values don't enter, so a drag never
        // rescales.
        const auto w = static_cast<float> (getWidth());
        const auto h = static_cast<float> (getHeight());
        const auto mean = targetShapeMean (base);
        const auto reach = [&] (float hz)
        {
            const auto shape = TargetCurve::readBase (base, hz) + tilt (hz) - mean;
            auto handles = 0.0f;
            for (int i = 0; i < numHandles; ++i)
                handles += TargetCurve::handleRangeDb * TargetCurve::handleShape (i, hz);
            return std::pair { shape + handles, shape - handles };
        };

        auto highest = -std::numeric_limits<float>::infinity(), lowest = std::numeric_limits<float>::infinity();
        const auto extend = [&] (float x)
        {
            const auto [up, down] = reach (hzForX (x));
            highest = std::max (highest, up);
            lowest = std::min (lowest, down);
        };
        extend (0.0f);
        for (auto x = 3.0f; x <= w; x += 3.0f)
            extend (x);

        std::array<std::pair<float, float>, numHandles> handleReach {};
        for (int i = 0; i < numHandles; ++i)
            handleReach[static_cast<std::size_t> (i)] = reach (handleDisplayHz[static_cast<std::size_t> (i)]);

        // Today's scale if the curve stays within the panel and each handle a radius inside it.
        const auto centre = h * 0.42f;
        const auto pxPerDb = h * 0.36f / shapeRangeDb;
        if (! (pxPerDb > 0.0f) || ! std::isfinite (highest) || ! std::isfinite (lowest))
            return pxPerDb;

        auto fits = centre - highest * pxPerDb >= 0.0f && centre - lowest * pxPerDb <= h;
        for (const auto& [up, down] : handleReach)
            fits = fits && centre - up * pxPerDb >= handleRadius && centre - down * pxPerDb <= h - handleRadius;
        if (fits)
            return pxPerDb;

        // Otherwise fewer pixels per dB about the same centre, until both fit.
        auto fitted = pxPerDb;
        const auto limit = [&fitted] (float room, float db)
        {
            if (db > 0.0f && room > 0.0f)
                fitted = std::min (fitted, room / db);
        };
        limit (centre - shrinkInsetPx, highest);
        limit (h - centre - shrinkInsetPx, -lowest);
        for (const auto& [up, down] : handleReach)
        {
            limit (centre - handleRadius - shrinkInsetPx, up);
            limit (h - centre - handleRadius - shrinkInsetPx, -down);
        }

        return fitted > 0.0f && std::isfinite (fitted) ? fitted : pxPerDb;
    }

    float SpectrumDisplay::gainYForDb (float db) const noexcept
    {
        const auto h = static_cast<float> (getHeight());
        return h * 0.5f - db / gainRangeDb() * h * 0.42f;
    }

    float SpectrumDisplay::gainEdgeDb (int scale) const noexcept
    {
        // The gain at which a scale's line would come within the margin of the panel's edge.
        const auto h = static_cast<float> (getHeight());
        const auto range = gainScalesDb[static_cast<std::size_t> (scale)];
        if (h <= 0.0f)
            return range * 0.5f / 0.42f;
        return juce::jmax (0.0f, h * 0.5f - gainMarginPx) / (h * 0.42f) * range;
    }

    void SpectrumDisplay::updateGainScale (const DisplayFrame& frame, double nowSeconds)
    {
        // The largest gain either line draws in this frame (none without a signal). Between band
        // centres the lines interpolate, so they never go beyond the band values.
        auto peak = 0.0f;
        if (frame.hasSignal && frame.numBands > 1)
            for (std::size_t b = 0; b < std::min (frame.numBands, DisplayFrame::maxBands); ++b)
                peak = std::max ({ peak, std::abs (finiteOrZero (frame.gainDb[b])), std::abs (finiteOrZero (frame.squashDb[b])) });

        const auto widest = static_cast<int> (gainScalesDb.size()) - 1;
        const auto fits = [&] (int scale) { return peak <= gainEdgeDb (scale); };

        if (! fits (gainScale))
        {
            // Widen at once, as far as this frame needs.
            while (gainScale < widest && ! fits (gainScale))
                ++gainScale;
            narrowerFitSince.reset();
        }
        else if (gainScale > 0 && fits (gainScale - 1))
        {
            // Narrow one step once the frames have fitted it for the hold, timed by the clock
            // rather than counted, since frames come once per host block at most. A clock that
            // seems to run backwards (or isn't a number) starts the hold again.
            if (! std::isfinite (nowSeconds))
            {
                narrowerFitSince.reset();
            }
            else if (! narrowerFitSince.has_value() || nowSeconds < *narrowerFitSince)
            {
                narrowerFitSince = nowSeconds;
            }
            else if (nowSeconds - *narrowerFitSince >= gainScaleHoldSeconds)
            {
                // The next step down waits a whole hold of its own, from here.
                --gainScale;
                narrowerFitSince = nowSeconds;
            }
        }
        else
        {
            narrowerFitSince.reset();
        }
    }

    std::vector<SpectrumDisplay::Tick> SpectrumDisplay::gainTicks() const
    {
        const auto& [inner, outer] = gainTickDb[static_cast<std::size_t> (gainScale)];
        std::vector<Tick> ticks;
        for (const auto db : { -outer, -inner, inner, outer })
            ticks.push_back ({ db, gainYForDb (db), (db > 0 ? "+" : "") + juce::String (db, 0) });
        return ticks;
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
                ++capturedVersion;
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
        const auto map = shapeMapping (base);
        const auto w = static_cast<float> (getWidth());
        std::vector<juce::Point<float>> points;
        points.reserve (static_cast<std::size_t> (std::max (0.0f, w) / 3.0f) + 2);
        points.push_back ({ 0.0f, map.yForDb (targetShapeAt (base, hzForX (0.0f)) - mean) });
        for (auto x = 3.0f; x <= w; x += 3.0f)
            points.push_back ({ x, map.yForDb (targetShapeAt (base, hzForX (x)) - mean) });
        return points;
    }

    std::vector<juce::Point<float>> SpectrumDisplay::appliedCurve (const std::array<float, DisplayFrame::maxBands>& values) const
    {
        std::vector<juce::Point<float>> points;
        const auto bands = std::min (latest.numBands, DisplayFrame::maxBands);
        if (! latest.hasSignal || bands < 2)
            return points;

        // The engine's own band-to-bin rule (BandLayout::bandGainsToBinGains(), interpolate()):
        // linear on the ERB-rate scale between band centres, held flat beyond the first and
        // last, up to Nyquist. Normal and High give each FFT bin exactly this gain. What a
        // steady tone hears is that curve blurred over the bins about a bin and a half either
        // side of it by the frame's windows, and smoothed further with Clean (whose filter is
        // the curve's impulse response held to a quarter of the FFT size either side of zero):
        // the same as the line wherever the curve changes little over a few bins, but at the
        // lowest bands, whose centres are only 1.6 to 3.3 bins apart (Normal at 48 kHz, 23.4 Hz
        // a bin), a steep change between bands comes out shallower than drawn (scorecard row
        // 22, display.gainline.*). Low latency applies its peaking filters' response, solved to
        // land on the band values at the centres, so between them it is close to this but not
        // identical.
        std::array<float, DisplayFrame::maxBands> erb {};
        for (std::size_t b = 0; b < bands; ++b)
            erb[b] = BandLayout::hzToErbRate (latest.centresHz[b]);

        const auto valueAt = [&] (float hz)
        {
            const auto e = BandLayout::hzToErbRate (hz);
            if (! (e > erb[0]))
                return finiteOrZero (values[0]);
            if (e >= erb[bands - 1])
                return finiteOrZero (values[bands - 1]);
            const auto upper = static_cast<std::size_t> (std::upper_bound (erb.begin(), erb.begin() + static_cast<std::ptrdiff_t> (bands), e) - erb.begin());
            const auto lower = upper - 1;
            const auto a = finiteOrZero (values[lower]), b = finiteOrZero (values[upper]);
            const auto span = erb[upper] - erb[lower];
            return span > 0.0f ? a + (e - erb[lower]) / span * (b - a) : a;
        };

        // A point at every band centre, the band's own value (so with a scale of +/-15 dB the
        // line passes exactly where earlier betas drew it), and every gainStepPx between, as
        // far as Nyquist: at rates below about 40.8 kHz the bands stop short of 20 kHz
        // (BandLayout puts the last centre at 0.98 of Nyquist), and above Nyquist there is no
        // audio to apply a gain to.
        const auto w = static_cast<float> (getWidth());
        const auto right = latest.sampleRate > 0.0 && std::isfinite (latest.sampleRate)
                               ? juce::jlimit (0.0f, w, xForHz (static_cast<float> (latest.sampleRate * 0.5)))
                               : w;
        points.reserve (static_cast<std::size_t> (std::max (0.0f, right) / gainStepPx) + bands + 2);
        std::size_t next = 0;
        for (auto x = 0.0f;; x += gainStepPx)
        {
            const auto at = std::min (x, right);
            for (; next < bands && xForHz (latest.centresHz[next]) <= at; ++next)
                points.push_back ({ xForHz (latest.centresHz[next]), gainYForDb (finiteOrZero (values[next])) });

            if (points.empty() || points.back().x < at)
                points.push_back ({ at, gainYForDb (valueAt (hzForX (at))) });

            if (at >= right)
                break;
        }

        for (; next < bands; ++next)
            points.push_back ({ xForHz (latest.centresHz[next]), gainYForDb (finiteOrZero (values[next])) });

        return points;
    }

    std::vector<juce::Point<float>> SpectrumDisplay::gainCurve() const
    {
        return appliedCurve (latest.gainDb);
    }

    std::vector<juce::Point<float>> SpectrumDisplay::squashCurve() const
    {
        return appliedCurve (latest.squashDb);
    }

    std::vector<juce::Point<float>> SpectrumDisplay::inputCurve() const
    {
        std::vector<juce::Point<float>> points;
        const auto bands = std::min (latest.numBands, DisplayFrame::maxBands);
        if (! latest.hasSignal || bands < 2)
            return points;

        float mean = 0.0f;
        for (std::size_t b = 0; b < bands; ++b)
            mean += smoothedInput[b] + tilt (latest.centresHz[b]);
        mean /= static_cast<float> (bands);

        // The balance on the target's scale, as earlier betas drew it, cut off where it leaves
        // the panel: the fill beneath it is exactly what showed of it before.
        const auto map = shapeMapping (targetBase());
        const auto h = static_cast<float> (getHeight());
        std::optional<juce::Point<float>> previous;
        for (std::size_t b = 0; b < bands; ++b)
        {
            const juce::Point<float> p { xForHz (latest.centresHz[b]), map.yForDb (smoothedInput[b] + tilt (latest.centresHz[b]) - mean) };
            if (previous.has_value())
            {
                // Where the segment from the last centre crosses the panel's top or bottom
                // edge, in order along it.
                std::array<float, 2> crossings {};
                std::size_t count = 0;
                for (const auto edge : { 0.0f, h })
                    if ((previous->y < edge && p.y > edge) || (previous->y > edge && p.y < edge))
                        crossings[count++] = (edge - previous->y) / (p.y - previous->y);
                std::sort (crossings.begin(), crossings.begin() + static_cast<std::ptrdiff_t> (count));
                for (std::size_t i = 0; i < count; ++i)
                    points.push_back ({ previous->x + crossings[i] * (p.x - previous->x),
                                        juce::jlimit (0.0f, h, previous->y + crossings[i] * (p.y - previous->y)) });
            }

            points.push_back ({ p.x, juce::jlimit (0.0f, h, p.y) });
            previous = p;
        }
        return points;
    }

    juce::Point<float> SpectrumDisplay::handlePosition (int handle) const
    {
        const auto& base = targetBase();
        const auto hz = handleDisplayHz[static_cast<std::size_t> (handle)];
        return { xForHz (hz), shapeMapping (base).yForDb (targetShapeAt (base, hz) - targetShapeMean (base)) };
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
        // much of the handle shows there, on the scale the curve is drawn with.
        const auto hz = handleDisplayHz[static_cast<std::size_t> (handle)];
        const auto shape = TargetCurve::handleShape (handle, hz);
        const auto& base = targetBase();
        const auto map = shapeMapping (base);
        if (map.pxPerDb <= 0.0f || shape <= 0.0f)
            return;

        const auto withoutHandle = targetShapeAt (base, hz) - handleValue (handle) * shape;
        const auto neutralY = map.yForDb (withoutHandle - targetShapeMean (base));
        const auto rawDb = (neutralY - y) / map.pxPerDb / shape;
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
        for (const auto& tick : gainTicks())
            g.drawText (tick.text, juce::Rectangle<float> (w - 30.0f, tick.y - 7.0f, 26.0f, 14.0f), juce::Justification::right);

        // The input's balance, as a filled shape.
        if (const auto top = inputCurve(); ! top.empty())
        {
            juce::Path input;
            input.startNewSubPath (0.0f, h);
            for (const auto& p : top)
                input.lineTo (p);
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
        {
            const auto line = [] (const std::vector<juce::Point<float>>& points)
            {
                juce::Path path;
                if (! points.empty())
                {
                    path.startNewSubPath (points.front());
                    for (std::size_t i = 1; i < points.size(); ++i)
                        path.lineTo (points[i]);
                }
                return path;
            };

            if (const auto squash = squashCurve(); ! squash.empty())
            {
                g.setColour (colours::squash.withAlpha (0.8f));
                g.strokePath (line (squash), juce::PathStrokeType (1.5f));
            }
            if (const auto gain = gainCurve(); ! gain.empty())
            {
                g.setColour (colours::gain);
                g.strokePath (line (gain), juce::PathStrokeType (2.0f));
            }
        }

        // Handles.
        for (int i = 0; i < numHandles; ++i)
        {
            const auto p = handlePosition (i);
            const auto active = i == hovered || i == dragging;
            const auto r = active ? handleRadius : 6.5f;
            g.setColour (colours::background);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 3.0f, r * 2.0f + 3.0f).withCentre (p));
            g.setColour (colours::accent);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (p));

            if (active)
            {
                // Its value above it, or below it where above would leave the panel.
                const auto v = handleValue (i);
                const auto labelY = p.y - 26.0f >= 0.0f ? p.y - 18.0f : p.y + 18.0f;
                g.setColour (colours::text);
                g.drawText (juce::String (handleNames[i]) + " " + (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB",
                            juce::Rectangle<float> (130.0f, 16.0f).withCentre ({ juce::jlimit (65.0f, w - 65.0f, p.x), labelY }),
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
