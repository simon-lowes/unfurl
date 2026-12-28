#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "ReferenceFile.h"
#include "TestHelpers.h"

#include <unfurl/BandLayout.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace
{
    float value (unfurl::UnfurlProcessor& p, const char* id) { return p.state().getRawParameterValue (id)->load(); }

    void set (unfurl::UnfurlProcessor& p, const char* id, float v)
    {
        auto* parameter = p.state().getParameter (id);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (v));
    }

    /** As the interface does it: one gesture. */
    void gesture (unfurl::UnfurlProcessor& p, const char* id, float v)
    {
        auto* parameter = p.state().getParameter (id);
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (v));
        parameter->endChangeGesture();
    }

    /** Runs some audio through so the display has frames. */
    void play (unfurl::UnfurlProcessor& p, double seconds)
    {
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        const auto noise = testing::pinkNoise (static_cast<std::size_t> (48000.0 * seconds), 3, 0.2f);
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;

        for (std::size_t i = 0; i + 512 <= noise.size(); i += 512)
        {
            buffer.copyFrom (0, 0, noise.data() + i, 512);
            buffer.copyFrom (1, 0, noise.data() + i, 512);
            p.processBlock (buffer, midi);
        }
    }

    bool overlaps (const juce::Component& a, const juce::Component& b)
    {
        return a.isVisible() && b.isVisible() && a.getBounds().intersects (b.getBounds());
    }

    constexpr std::array<const char*, 4> handleIds { unfurl::ids::weight, unfurl::ids::body, unfurl::ids::presence, unfurl::ids::air };

    const std::array<juce::Point<int>, 2> windowExtremes { juce::Point<int> (unfurl::UnfurlEditor::minWidth, unfurl::UnfurlEditor::minHeight),
                                                           juce::Point<int> (unfurl::UnfurlEditor::maxWidth, unfurl::UnfurlEditor::maxHeight) };

    /** Every combination of the four handles at -6, 0 and +6 dB (81). */
    std::vector<std::array<float, 4>> handleCorners()
    {
        std::vector<std::array<float, 4>> corners;
        for (const auto weight : { -6.0f, 0.0f, 6.0f })
            for (const auto body : { -6.0f, 0.0f, 6.0f })
                for (const auto presence : { -6.0f, 0.0f, 6.0f })
                    for (const auto air : { -6.0f, 0.0f, 6.0f })
                        corners.push_back ({ weight, body, presence, air });
        return corners;
    }

    /** Where the display put a shape before it fitted curves to the panel: 0.36 of the height
        per 24 dB about 0.42 of it, the base curve tilted 3 dB an octave less its own mean. */
    struct TodaysShape
    {
        explicit TodaysShape (const std::vector<unfurl::TargetCurve::Point>& b) : base (b)
        {
            double sum = 0.0;
            int n = 0;
            for (auto hz = 20.0f; hz <= 20000.0f; hz *= 1.1f, ++n)
                sum += unfurl::TargetCurve::readBase (base, hz) + tilt (hz);
            mean = static_cast<float> (sum / n);
        }

        static float tilt (float hz) { return 10.0f * std::log10 (hz / 1000.0f); }

        float y (const std::array<float, 4>& handles, float hz, float height) const
        {
            auto t = unfurl::TargetCurve::readBase (base, hz) + tilt (hz);
            for (int i = 0; i < 4; ++i)
                t += handles[static_cast<std::size_t> (i)] * unfurl::TargetCurve::handleShape (i, hz);
            return height * 0.42f - (t - mean) / 24.0f * height * 0.36f;
        }

        std::vector<unfurl::TargetCurve::Point> base;
        float mean = 0.0f;
    };

    /** The handles as the display reads them (the parameters' own values). */
    std::array<float, 4> handlesNow (unfurl::UnfurlProcessor& p)
    {
        return { value (p, handleIds[0]), value (p, handleIds[1]), value (p, handleIds[2]), value (p, handleIds[3]) };
    }

    void setHandles (unfurl::UnfurlProcessor& p, const std::array<float, 4>& handles)
    {
        for (std::size_t i = 0; i < handles.size(); ++i)
            set (p, handleIds[i], handles[i]);
    }

    /** What the scorecard's display row asks of a target curve at one setting of the handles:
        the curve within the panel, each handle at least its radius inside it and found where
        it is drawn. Returns how far the curve and handles were from where the display drew
        them before it fitted curves to the panel (the largest difference in pixels), and
        whether they would have fitted then. */
    struct PanelCheck
    {
        float largestChange = 0.0f;
        bool fittedBefore = true;
    };

    PanelCheck checkOnPanel (const unfurl::SpectrumDisplay& display, const TodaysShape& today, const std::array<float, 4>& handles)
    {
        PanelCheck result;
        const auto height = static_cast<float> (display.getHeight());
        const auto r = unfurl::SpectrumDisplay::handleRadius;

        const auto curve = display.targetCurve();
        REQUIRE (curve.size() > 100);
        for (const auto& p : curve)
        {
            REQUIRE (p.y >= 0.0f);
            REQUIRE (p.y <= height);
            const auto before = today.y (handles, display.hzForX (p.x), height);
            result.largestChange = std::max (result.largestChange, std::abs (p.y - before));
            result.fittedBefore = result.fittedBefore && before >= 0.0f && before <= height;
        }

        const auto width = static_cast<float> (display.getWidth());
        for (int h = 0; h < unfurl::SpectrumDisplay::numHandles; ++h)
        {
            const auto p = display.handlePosition (h);
            INFO ("handle " << h << " at " << p.y << " of " << height);
            REQUIRE (p.y >= r);
            REQUIRE (p.y <= height - r);

            // Grabbed anywhere on its dot (as drawn while hovered) that the mouse can reach on
            // the panel, and by no other handle.
            for (const auto dx : { -r, 0.0f, r })
                for (const auto dy : { -r, 0.0f, r })
                {
                    const juce::Point<float> at { juce::jlimit (0.0f, width, p.x + dx), juce::jlimit (0.0f, height, p.y + dy) };
                    INFO ("mouse at (" << at.x << ", " << at.y << ")");
                    REQUIRE (display.handleAt (at) == h);
                }

            const auto hz = unfurl::SpectrumDisplay::handleDisplayHz[static_cast<std::size_t> (h)];
            REQUIRE_THAT (p.x, WithinAbs (display.xForHz (hz), 1.0e-4));
            const auto before = today.y (handles, hz, height);
            result.largestChange = std::max (result.largestChange, std::abs (p.y - before));
            result.fittedBefore = result.fittedBefore && before >= r && before <= height - r;
        }
        return result;
    }

    /** UNFURL_SNAPSHOT=/path/to/file.png saves the editor test's picture there, and these
        beside it, as file-<name>.png, to look at. */
    void saveSnapshot (const juce::Image& image, const juce::String& name)
    {
        const auto path = juce::SystemStats::getEnvironmentVariable ("UNFURL_SNAPSHOT", {});
        if (path.isEmpty())
            return;

        const juce::File first { path };
        const auto file = first.getSiblingFile (first.getFileNameWithoutExtension() + "-" + name + ".png");
        juce::FileOutputStream out { file };
        out.setPosition (0);
        out.truncate();
        juce::PNGImageFormat().writeImageToStream (image, out);
    }

    juce::MouseEvent mouseAt (juce::Component& c, juce::Point<float> p, int clicks = 1)
    {
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys(),
                 juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                 juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                 juce::MouseInputSource::defaultTiltY, &c, &c, now, p, now, clicks, false };
    }

    /** The engine's band layout at 48 kHz (Normal's 2048-point frames, 32 bands from 20 Hz to
        20 kHz), whose centres a frame carries. */
    unfurl::BandLayout displayLayout()
    {
        unfurl::BandLayout layout;
        layout.prepare (48000.0, 2048, {});
        return layout;
    }

    /** A display frame with a signal, the input flat, and these gains and Squash per band, at
        the layout's sample rate. */
    unfurl::DisplayFrame frameWith (const unfurl::BandLayout& layout, const std::function<float (std::size_t)>& gain,
                                    const std::function<float (std::size_t)>& squash = {})
    {
        unfurl::DisplayFrame f;
        f.numBands = layout.numBands();
        f.sampleRate = layout.sampleRate();
        f.hasSignal = true;
        for (std::size_t b = 0; b < f.numBands; ++b)
        {
            f.centresHz[b] = layout.centreHz (b);
            f.inputDb[b] = -40.0f - 10.0f * std::log10 (f.centresHz[b] / 1000.0f);
            f.gainDb[b] = gain (b);
            f.squashDb[b] = squash ? squash (b) : 0.0f;
        }
        return f;
    }

    /** The gain a drawn point stands for, on the display's current gain scale. */
    float drawnGainDb (const unfurl::SpectrumDisplay& display, juce::Point<float> p)
    {
        const auto h = static_cast<float> (display.getHeight());
        return (h * 0.5f - p.y) / (h * 0.42f) * display.gainRangeDb();
    }

    /** The shapes' scale a display of this one's size works out from scratch, with the handles
        where they are now (a new display has nothing cached): what the curve alone gives. */
    float freshPxPerDb (unfurl::UnfurlProcessor& p, const unfurl::SpectrumDisplay& display)
    {
        unfurl::SpectrumDisplay fresh (p.state(), [&p] { return p.capturedTargetText(); });
        fresh.setSize (display.getWidth(), display.getHeight());
        return fresh.shapePxPerDb();
    }
}

TEST_CASE ("The editor opens at its default size and resizes within its limits", "[editor]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE (editor.getWidth() == unfurl::UnfurlEditor::defaultWidth);
    REQUIRE (editor.getHeight() == unfurl::UnfurlEditor::defaultHeight);
    REQUIRE (editor.isResizable());

    for (const auto& size : { juce::Point<int> (unfurl::UnfurlEditor::minWidth, unfurl::UnfurlEditor::minHeight),
                              juce::Point<int> (1280, 800),
                              juce::Point<int> (unfurl::UnfurlEditor::maxWidth, unfurl::UnfurlEditor::maxHeight) })
    {
        editor.setSize (size.x, size.y);

        // Every control inside the window, and no two overlapping.
        const auto children = editor.getChildren();
        for (auto* c : children)
        {
            if (! c->isVisible() || dynamic_cast<juce::TooltipWindow*> (c) != nullptr)
                continue;
            INFO (c->getName() << " " << c->getBounds().toString() << " at " << size.toString());
            REQUIRE (editor.getLocalBounds().contains (c->getBounds()));
            REQUIRE (c->getWidth() > 0);
            REQUIRE (c->getHeight() > 0);
        }

        for (int i = 0; i < children.size(); ++i)
            for (int j = i + 1; j < children.size(); ++j)
            {
                INFO (children[i]->getBounds().toString() << " and " << children[j]->getBounds().toString() << " at " << size.toString());
                REQUIRE_FALSE (overlaps (*children[i], *children[j]));
            }
    }
}

TEST_CASE ("Every knob drives its parameter", "[editor]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    for (const auto* id : { unfurl::ids::amount, unfurl::ids::squash, unfurl::ids::squashCharacter, unfurl::ids::colour,
                            unfurl::ids::speedFine, unfurl::ids::mix, unfurl::ids::output })
    {
        auto* k = editor.knob (id);
        REQUIRE (k != nullptr);
        const auto range = k->slider.getRange();
        const auto target = range.getStart() + 0.3 * range.getLength();
        k->slider.setValue (target, juce::sendNotificationSync);
        INFO (id);
        REQUIRE_THAT (value (processor, id), WithinAbs (target, 1.0e-3 * range.getLength()));
    }
}

TEST_CASE ("Link sits by Stereo, drives Stereo link and is live only for Left/Right and Mid/Side", "[editor][link]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    auto* link = editor.knob (unfurl::ids::stereoLink);
    REQUIRE (link != nullptr);
    REQUIRE_THAT (value (processor, unfurl::ids::stereoLink), WithinAbs (0.0, 1.0e-6));

    link->slider.setValue (0.6, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::stereoLink), WithinAbs (0.6, 1.0e-3));

    // Linked (a new instance's mode) has no use for it.
    REQUIRE_FALSE (link->slider.isEnabled());

    auto* stereo = processor.state().getParameter (unfurl::ids::stereo);
    for (const auto& [mode, live] : { std::pair { 1, true }, std::pair { 2, true }, std::pair { 3, false }, std::pair { 4, false }, std::pair { 0, false } })
    {
        stereo->setValueNotifyingHost (stereo->convertTo0to1 (static_cast<float> (mode)));
        INFO ("mode " << mode);
        REQUIRE (link->slider.isEnabled() == live);
    }
}

TEST_CASE ("The Steady switch drives its parameter and starts on", "[editor][steady]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE (editor.steadyButton().getToggleState());
    REQUIRE_THAT (value (processor, unfurl::ids::steadyLevel), WithinAbs (1.0, 1.0e-6));

    editor.steadyButton().setToggleState (false, juce::sendNotificationSync);
    REQUIRE_FALSE (editor.steadyButton().getToggleState());
    REQUIRE_THAT (value (processor, unfurl::ids::steadyLevel), WithinAbs (0.0, 1.0e-6));
}

TEST_CASE ("Long-term is one switch: it starts on and takes Full reach, Precise and Band fit with it", "[editor][longterm]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    const auto all = { unfurl::ids::longTermMatch, unfurl::ids::fullReach, unfurl::ids::preciseMatch, unfurl::ids::bandFit };

    REQUIRE (editor.longTermButton().getToggleState());
    for (const auto* id : all)
        REQUIRE_THAT (value (processor, id), WithinAbs (1.0, 1.0e-6));

    // The three ride with Long-term: no buttons of their own.
    REQUIRE_FALSE (editor.fullReachButton().isVisible());
    REQUIRE_FALSE (editor.preciseButton().isVisible());
    REQUIRE_FALSE (editor.bandFitButton().isVisible());

    editor.longTermButton().setToggleState (false, juce::sendNotificationSync);   // as a click does
    REQUIRE_FALSE (editor.longTermButton().getToggleState());
    for (const auto* id : all)
        REQUIRE_THAT (value (processor, id), WithinAbs (0.0, 1.0e-6));

    // One click, one undo step.
    processor.undoHistory().undo();
    for (const auto* id : all)
        REQUIRE_THAT (value (processor, id), WithinAbs (1.0, 1.0e-6));
    REQUIRE (editor.longTermButton().getToggleState());

    // A host (or an older session) turning Long-term off alone shows on the switch.
    set (processor, unfurl::ids::longTermMatch, 0.0f);
    REQUIRE_FALSE (editor.longTermButton().getToggleState());
    REQUIRE_THAT (value (processor, unfurl::ids::fullReach), WithinAbs (1.0, 1.0e-6));
}

TEST_CASE ("The Clean switch drives its parameter, starts on and fits beside Phase at every width", "[editor][clean]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE (editor.cleanButton().getToggleState());
    REQUIRE_THAT (value (processor, unfurl::ids::clean), WithinAbs (1.0, 1.0e-6));

    editor.cleanButton().setToggleState (false, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::clean), WithinAbs (0.0, 1.0e-6));
    unfurl::ParameterReader reader (processor.state());
    REQUIRE_FALSE (reader.read().clean);

    for (const auto width : { unfurl::UnfurlEditor::minWidth, unfurl::UnfurlEditor::defaultWidth })
    {
        editor.setSize (width, unfurl::UnfurlEditor::defaultHeight);
        const auto bounds = editor.cleanButton().getBounds();
        REQUIRE (editor.cleanButton().isVisible());
        REQUIRE (bounds.getWidth() > 0);
        REQUIRE (bounds.getX() >= 0);
        REQUIRE (bounds.getRight() <= width);
        for (auto* other : { static_cast<juce::Component*> (&editor.phaseBox()), static_cast<juce::Component*> (&editor.fullReachButton()),
                             static_cast<juce::Component*> (&editor.sidechainButton()), static_cast<juce::Component*> (&editor.targetBox()) })
            REQUIRE_FALSE (bounds.intersects (other->getBounds()));
        REQUIRE (editor.sidechainButton().getX() >= 0);
    }
}

TEST_CASE ("The Look-ahead switch drives its parameter, starts on, reaches the engine and fits beside Clean at every width", "[editor][lookahead]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& button = editor.lookAheadButton();

    // On: Normal and High apply each frame's gains to that frame, as every earlier build did.
    REQUIRE (button.getToggleState());
    REQUIRE (button.getClickingTogglesState());
    REQUIRE (button.getTooltip().isNotEmpty());
    REQUIRE_THAT (value (processor, unfurl::ids::lookAhead), WithinAbs (1.0, 1.0e-6));

    button.setToggleState (false, juce::sendNotificationSync);   // as a click does
    REQUIRE_THAT (value (processor, unfurl::ids::lookAhead), WithinAbs (0.0, 1.0e-6));
    REQUIRE_FALSE (unfurl::ParameterReader (processor.state()).read().lookAhead);
    play (processor, 0.1);
    REQUIRE_FALSE (processor.engine().parameters().lookAhead);

    // A host or a session setting it shows on the switch.
    set (processor, unfurl::ids::lookAhead, 1.0f);
    REQUIRE (button.getToggleState());
    set (processor, unfurl::ids::lookAhead, 0.0f);
    REQUIRE_FALSE (button.getToggleState());

    for (const auto width : { unfurl::UnfurlEditor::minWidth, unfurl::UnfurlEditor::defaultWidth })
    {
        editor.setSize (width, unfurl::UnfurlEditor::defaultHeight);
        const auto bounds = button.getBounds();
        INFO (width);
        REQUIRE (button.isVisible());
        REQUIRE (bounds.getWidth() > 0);
        REQUIRE (bounds.getX() >= 0);
        REQUIRE (bounds.getRight() <= width);
        for (auto* other : { static_cast<juce::Component*> (&editor.phaseBox()), static_cast<juce::Component*> (&editor.cleanButton()),
                             static_cast<juce::Component*> (&editor.sidechainButton()), static_cast<juce::Component*> (&editor.targetBox()) })
        {
            REQUIRE (other->isVisible());
            REQUIRE_FALSE (bounds.intersects (other->getBounds()));
        }
        REQUIRE (editor.sidechainButton().getX() >= 0);

        // Each at its full width, and room to spare at the strip's left-hand end (the window's
        // 12 px margin): a strip too long for the window squeezes the controls taken off it last
        // instead (JUCE clips what's taken off a rectangle to what is left of it).
        REQUIRE (bounds.getWidth() == 80);
        REQUIRE (editor.cleanButton().getWidth() == 44);
        REQUIRE (editor.sidechainButton().getWidth() == 64);
        REQUIRE (editor.sidechainButton().getX() > 12);
        REQUIRE (editor.sidechainButton().getRight() < bounds.getX());
        REQUIRE (bounds.getRight() < editor.cleanButton().getX());
    }

    // A factory preset leaves it as it is (how Normal and High apply the EQ, like Phase and Clean).
    processor.presetManager().loadFactoryPreset (2);
    REQUIRE_THAT (value (processor, unfurl::ids::lookAhead), WithinAbs (0.0, 1.0e-6));
    REQUIRE_FALSE (button.getToggleState());
}

TEST_CASE ("The Sidechain switch drives its parameter and starts off", "[editor][sidechain]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE_FALSE (editor.sidechainButton().getToggleState());
    REQUIRE_THAT (value (processor, unfurl::ids::sidechain), WithinAbs (0.0, 1.0e-6));

    editor.sidechainButton().setToggleState (true, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::sidechain), WithinAbs (1.0, 1.0e-6));
}

TEST_CASE ("The Target choice drives its parameter, starts at Universal and reaches the engine", "[editor][profile]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE (editor.targetBox().getSelectedItemIndex() == 0);
    REQUIRE (editor.targetBox().getText() == "Universal");
    REQUIRE_THAT (value (processor, unfurl::ids::targetProfile), WithinAbs (0.0, 1.0e-6));

    editor.targetBox().setSelectedItemIndex (2, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::targetProfile), WithinAbs (2.0, 1.0e-6));

    unfurl::ParameterReader reader (processor.state());
    REQUIRE (reader.read().profile == unfurl::TargetProfile::bass);

    REQUIRE (editor.targetBox().isVisible());
    REQUIRE (editor.targetBox().getWidth() > 0);
}

TEST_CASE ("Drums in the Target menu is its own switch, so the Target parameter's steps stay as they were", "[editor][profile]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    unfurl::ParameterReader reader (processor.state());

    // The Target parameter still has its three steps; the menu adds Drums (and Full mix).
    auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processor.state().getParameter (unfurl::ids::targetProfile));
    REQUIRE (choice != nullptr);
    REQUIRE (choice->choices.size() == 3);
    REQUIRE (editor.targetBox().getNumItems() == 5);
    REQUIRE (editor.targetBox().getItemText (3) == "Drums");

    editor.targetBox().setSelectedItemIndex (1, juce::sendNotificationSync);
    editor.targetBox().setSelectedItemIndex (3, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::drumsTarget), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (value (processor, unfurl::ids::targetProfile), WithinAbs (1.0, 1.0e-6));   // left as it was
    REQUIRE (reader.read().profile == unfurl::TargetProfile::drums);

    // Any other item turns Drums off and sets the Target choice.
    editor.targetBox().setSelectedItemIndex (2, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::drumsTarget), WithinAbs (0.0, 1.0e-6));
    REQUIRE (reader.read().profile == unfurl::TargetProfile::bass);

    // The menu follows the parameters when the host or a preset changes them.
    processor.state().getParameter (unfurl::ids::drumsTarget)->setValueNotifyingHost (1.0f);
    editor.updateTargetBox();
    REQUIRE (editor.targetBox().getText() == "Drums");
    processor.state().getParameter (unfurl::ids::drumsTarget)->setValueNotifyingHost (0.0f);
    editor.updateTargetBox();
    REQUIRE (editor.targetBox().getText() == "Bass");
}

TEST_CASE ("Full mix in the Target menu is its own switch, and each Target choice is one undo step", "[editor][profile][undo]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    unfurl::ParameterReader reader (processor.state());
    auto& box = editor.targetBox();
    auto& undo = processor.undoHistory();
    const auto drums = [&] { return value (processor, unfurl::ids::drumsTarget); };
    const auto mix = [&] { return value (processor, unfurl::ids::mixTarget); };

    // The three Target choices, then the two switches; Full mix starts off.
    const juce::StringArray items { "Universal", "Vocal", "Bass", "Drums", "Full mix" };
    REQUIRE (box.getNumItems() == items.size());
    for (int i = 0; i < items.size(); ++i)
        REQUIRE (box.getItemText (i) == items[i]);
    REQUIRE_THAT (mix(), WithinAbs (0.0, 1.0e-6));

    // Full mix: on, Drums off, the Target choice left as it was.
    box.setSelectedItemIndex (1, juce::sendNotificationSync);
    box.setSelectedItemIndex (3, juce::sendNotificationSync);
    box.setSelectedItemIndex (4, juce::sendNotificationSync);
    REQUIRE_THAT (mix(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (drums(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (value (processor, unfurl::ids::targetProfile), WithinAbs (1.0, 1.0e-6));
    REQUIRE (reader.read().profile == unfurl::TargetProfile::mix);

    // One step, though it changed two switches: undo gives Drums with Full mix off, redo
    // Full mix with Drums off.
    REQUIRE (undo.undo());
    REQUIRE_THAT (drums(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (mix(), WithinAbs (0.0, 1.0e-6));
    editor.updateTargetBox();
    REQUIRE (box.getText() == "Drums");
    REQUIRE (undo.redo());
    REQUIRE_THAT (mix(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (drums(), WithinAbs (0.0, 1.0e-6));
    editor.updateTargetBox();
    REQUIRE (box.getText() == "Full mix");

    // Drums from Full mix: Drums on, Full mix off, also one step.
    box.setSelectedItemIndex (3, juce::sendNotificationSync);
    REQUIRE_THAT (drums(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (mix(), WithinAbs (0.0, 1.0e-6));
    REQUIRE (undo.undo());
    REQUIRE_THAT (mix(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (drums(), WithinAbs (0.0, 1.0e-6));
    editor.updateTargetBox();

    // Universal from Full mix turns both switches off and sets the choice, in one step.
    box.setSelectedItemIndex (0, juce::sendNotificationSync);
    REQUIRE_THAT (mix(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (drums(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (value (processor, unfurl::ids::targetProfile), WithinAbs (0.0, 1.0e-6));
    REQUIRE (reader.read().profile == unfurl::TargetProfile::universal);
    REQUIRE (undo.undo());
    REQUIRE_THAT (mix(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (value (processor, unfurl::ids::targetProfile), WithinAbs (1.0, 1.0e-6));
    REQUIRE (undo.redo());
    REQUIRE_THAT (mix(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (value (processor, unfurl::ids::targetProfile), WithinAbs (0.0, 1.0e-6));

    // A choice that changes nothing adds no step: Full mix already on by automation (which
    // the history never records), chosen in a menu that hasn't caught up yet.
    undo.clear();
    set (processor, unfurl::ids::mixTarget, 1.0f);
    REQUIRE (box.getText() == "Universal");
    box.setSelectedItemIndex (4, juce::sendNotificationSync);
    REQUIRE_FALSE (undo.canUndo());

    // With both switches turned on by automation, Drums wins, in the menu as in the engine.
    set (processor, unfurl::ids::drumsTarget, 1.0f);
    editor.updateTargetBox();
    REQUIRE (box.getText() == "Drums");
    REQUIRE (reader.read().profile == unfurl::TargetProfile::drums);
    set (processor, unfurl::ids::drumsTarget, 0.0f);
    editor.updateTargetBox();
    REQUIRE (box.getText() == "Full mix");
    REQUIRE (reader.read().profile == unfurl::TargetProfile::mix);
}

TEST_CASE ("Choosing a Target, undoing it and redoing it never passes through a third curve", "[editor][profile][undo]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& box = editor.targetBox();
    auto& undo = processor.undoHistory();

    // The curve the engine would aim at after every single parameter change on the way, read
    // as the audio thread reads it (an APVTS listener runs once the raw value is updated).
    struct Log final : juce::AudioProcessorValueTreeState::Listener
    {
        explicit Log (juce::AudioProcessorValueTreeState& s) : state (s), reader (s)
        {
            for (const auto* id : ids)
                state.addParameterListener (id, this);
        }

        ~Log() override
        {
            for (const auto* id : ids)
                state.removeParameterListener (id, this);
        }

        void parameterChanged (const juce::String&, float) override { seen.push_back (reader.read().profile); }

        const std::array<const char*, 3> ids { unfurl::ids::targetProfile, unfurl::ids::drumsTarget, unfurl::ids::mixTarget };
        juce::AudioProcessorValueTreeState& state;
        unfurl::ParameterReader reader;
        std::vector<unfurl::TargetProfile> seen;
    } log (processor.state());

    const auto profile = [&] { return unfurl::ParameterReader (processor.state()).read().profile; };
    const auto onlyThese = [&] (unfurl::TargetProfile a, unfurl::TargetProfile b)
    {
        return std::all_of (log.seen.begin(), log.seen.end(), [&] (auto p) { return p == a || p == b; });
    };

    // Every starting state, both switches on together (automation) included, and every item.
    int steps = 0;
    for (int choice = 0; choice < 3; ++choice)
        for (const auto drums : { 0.0f, 1.0f })
            for (const auto mix : { 0.0f, 1.0f })
                for (int item = 0; item < box.getNumItems(); ++item)
                {
                    set (processor, unfurl::ids::targetProfile, static_cast<float> (choice));
                    set (processor, unfurl::ids::drumsTarget, drums);
                    set (processor, unfurl::ids::mixTarget, mix);
                    editor.updateTargetBox();
                    undo.clear();
                    const auto from = profile();
                    INFO ("Target " << choice << ", Drums " << drums << ", Full mix " << mix << ", chose " << box.getItemText (item));

                    log.seen.clear();
                    box.setSelectedItemIndex (item, juce::sendNotificationSync);
                    const auto to = profile();
                    REQUIRE (onlyThese (from, to));
                    if (! undo.canUndo())
                    {
                        REQUIRE (to == from);
                        continue;
                    }

                    log.seen.clear();
                    REQUIRE (undo.undo());
                    REQUIRE (profile() == from);
                    REQUIRE (onlyThese (from, to));

                    log.seen.clear();
                    REQUIRE (undo.redo());
                    REQUIRE (profile() == to);
                    REQUIRE (onlyThese (from, to));
                    ++steps;
                }

    // 48 of the 60 change something (the other 12 choose what the menu already shows). Replayed
    // by parameter index, as steps were before, undo or redo of 27 of them passed through a
    // third curve: Universal chosen over Full mix with Vocal under it played Vocal on the way
    // back, say, and redoing Full mix over Drums played the Target choice.
    REQUIRE (steps == 48);
}

TEST_CASE ("Every Target curve stays on the display, handles and all, at the smallest and largest window", "[editor][profile][display]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& display = editor.display();

    // Each Target with the handles at every corner of their range, and the window drawn. Bass,
    // which rolls away steeply above 2.5 kHz, used to leave the panel above about 16 kHz, to
    // 1.17 of its height with Air at -6 dB, which took the Air handle out of reach (scorecard
    // row 22). Now its curve is drawn to a scale that fits; the four that always fitted draw
    // exactly as before.
    struct Profile
    {
        const char* name;
        float choice, drums, mix;
        unfurl::TargetProfile profile;
        bool fitted;   // fitted the panel before
    };
    for (const auto& profile : { Profile { "Universal", 0.0f, 0.0f, 0.0f, unfurl::TargetProfile::universal, true },
                                 Profile { "Vocal", 1.0f, 0.0f, 0.0f, unfurl::TargetProfile::vocal, true },
                                 Profile { "Bass", 2.0f, 0.0f, 0.0f, unfurl::TargetProfile::bass, false },
                                 Profile { "Drums", 0.0f, 1.0f, 0.0f, unfurl::TargetProfile::drums, true },
                                 Profile { "Full mix", 0.0f, 0.0f, 1.0f, unfurl::TargetProfile::mix, true } })
    {
        set (processor, unfurl::ids::targetProfile, profile.choice);
        set (processor, unfurl::ids::drumsTarget, profile.drums);
        set (processor, unfurl::ids::mixTarget, profile.mix);
        const TodaysShape today (unfurl::TargetCurve::profileBase (profile.profile));

        for (const auto& size : windowExtremes)
        {
            editor.setSize (size.x, size.y);
            const auto height = static_cast<float> (display.getHeight());
            REQUIRE (height > 0.0f);

            const auto pxPerDb = display.shapePxPerDb();
            const auto todaysPxPerDb = height * 0.36f / 24.0f;
            auto fittedBefore = true;
            for (const auto& corner : handleCorners())
            {
                setHandles (processor, corner);
                INFO (profile.name << ", " << size.toString() << ", handles " << corner[0] << " " << corner[1] << " " << corner[2] << " " << corner[3]);
                const auto check = checkOnPanel (display, today, handlesNow (processor));
                fittedBefore = fittedBefore && check.fittedBefore;

                // The ones that fitted draw exactly where they did.
                if (profile.fitted)
                    REQUIRE (check.largestChange <= 0.01f);

                // The scale comes from the curve alone, never from where the handles are: a
                // display made now, with the handles here, works out the same one.
                REQUIRE (juce::exactlyEqual (freshPxPerDb (processor, display), pxPerDb));
                REQUIRE (juce::exactlyEqual (display.shapePxPerDb(), pxPerDb));
            }

            INFO (profile.name << ", " << size.toString() << ": " << pxPerDb << " px per dB, " << todaysPxPerDb << " before");
            CHECK (fittedBefore == profile.fitted);
            if (profile.fitted)
                CHECK_THAT (pxPerDb, WithinAbs (todaysPxPerDb, 1.0e-5));
            else
                CHECK (pxPerDb < todaysPxPerDb);

            const auto image = editor.createComponentSnapshot (editor.getLocalBounds());
            REQUIRE (image.getWidth() == size.x);
        }
    }

    setHandles (processor, { 0.0f, 0.0f, 0.0f, 0.0f });
}

TEST_CASE ("Every Captured curve stays on the display, handles and all: the corpus's four recordings and the extremes", "[editor][capture][display]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& display = editor.display();

    // A capture is whatever the reference was, floored 30 dB under its median with no ceiling
    // above it (a session's text may hold up to 200 dB either way). The corpus's raw bass DI
    // fell off the panel at both ends; the vocal, drums and mix fitted (and still draw exactly
    // as they did). The synthetic ones go further: tilted 30 dB either way across the bands, on
    // the floor at either end, a narrow peak 50 dB up, the lowest 15 bands (a sub-heavy
    // reference) 40 dB up, and one band at the 200 dB a session can hold.
    struct Curve
    {
        juce::String name;
        std::vector<unfurl::TargetCurve::Point> points;
        int fittedBefore;   // 1 yes, 0 no, -1 not pinned
    };
    std::vector<Curve> curves;

    const juce::File corpus { UNFURL_CORPUS_DIR };
    for (const auto& [file, fitted] : { std::pair { "real_vocal.wav", 1 }, std::pair { "real_drums.wav", 1 },
                                        std::pair { "real_bass.wav", 0 }, std::pair { "real_mix.wav", 1 } })
    {
        const auto learned = unfurl::captureReferenceFile (corpus.getChildFile (file));
        INFO (file << ": " << learned.error);
        REQUIRE (learned.points.size() >= 2);
        curves.push_back ({ file, learned.points, fitted });
    }

    unfurl::BandLayout bands;
    bands.prepare (48000.0, 4096, {});
    const auto synthetic = [&] (const char* name, const std::function<float (float)>& db)
    {
        Curve c { name, {}, -1 };
        for (std::size_t b = 0; b < bands.numBands(); ++b)
            c.points.push_back ({ bands.centreHz (b), db (bands.centreHz (b)) });
        curves.push_back (c);
    };
    const auto across = [] (float hz) { return std::log (hz / 20.0f) / std::log (1000.0f); };   // 0 at 20 Hz, 1 at 20 kHz
    synthetic ("tilted down 30 dB", [&] (float hz) { return 30.0f - 60.0f * across (hz); });
    synthetic ("tilted up 30 dB", [&] (float hz) { return -30.0f + 60.0f * across (hz); });
    synthetic ("on the floor below 100 Hz", [] (float hz) { return hz < 100.0f ? -30.0f : 0.0f; });
    synthetic ("on the floor above 5 kHz", [] (float hz) { return hz > 5000.0f ? -30.0f : 0.0f; });
    synthetic ("on the floor at both ends", [] (float hz) { return hz < 100.0f || hz > 5000.0f ? -30.0f : 0.0f; });
    const auto band = [&] (std::size_t b) { return bands.centreHz (b); };
    synthetic ("a narrow peak 50 dB up", [&] (float hz) { return juce::exactlyEqual (hz, band (16)) ? 50.0f : 0.0f; });
    synthetic ("the lowest 15 bands 40 dB up", [&] (float hz) { return hz <= band (14) ? 40.0f : 0.0f; });
    synthetic ("one band 200 dB up", [&] (float hz) { return juce::exactlyEqual (hz, band (3)) ? 200.0f : 0.0f; });

    set (processor, unfurl::ids::useCaptured, 1.0f);
    for (const auto& curve : curves)
    {
        const auto text = unfurl::UnfurlProcessor::formatCapturedTarget (curve.points.data(), curve.points.size());
        processor.state().state.setProperty (unfurl::UnfurlProcessor::capturedTargetProperty, text, nullptr);
        const TodaysShape today (unfurl::UnfurlProcessor::parseCapturedTarget (text));
        REQUIRE (today.base.size() == curve.points.size());

        for (const auto& size : windowExtremes)
        {
            editor.setSize (size.x, size.y);
            const auto pxPerDb = display.shapePxPerDb();
            auto fittedBefore = true;
            auto largestChange = 0.0f;
            for (const auto& corner : handleCorners())
            {
                setHandles (processor, corner);
                INFO (curve.name << ", " << size.toString() << ", handles " << corner[0] << " " << corner[1] << " " << corner[2] << " " << corner[3]);
                const auto check = checkOnPanel (display, today, handlesNow (processor));
                fittedBefore = fittedBefore && check.fittedBefore;
                largestChange = std::max (largestChange, check.largestChange);
                REQUIRE (juce::exactlyEqual (freshPxPerDb (processor, display), pxPerDb));
                REQUIRE (juce::exactlyEqual (display.shapePxPerDb(), pxPerDb));
            }

            INFO (curve.name << ", " << size.toString() << ": " << pxPerDb << " px per dB; fitted before: " << (fittedBefore ? "yes" : "no"));
            if (curve.fittedBefore >= 0)
                CHECK (fittedBefore == (curve.fittedBefore == 1));
            if (fittedBefore)
                CHECK (largestChange <= 0.01f);

            const auto image = display.createComponentSnapshot (display.getLocalBounds());
            REQUIRE (image.getHeight() == display.getHeight());
        }
    }

    setHandles (processor, { 0.0f, 0.0f, 0.0f, 0.0f });
}

TEST_CASE ("Bass with Air at -6 dB: the Air handle grabs, drags where dragged, clamps, resets, one undo step each", "[editor][profile][handles][display]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& display = editor.display();
    auto& undo = processor.undoHistory();
    constexpr int air = 3;

    set (processor, unfurl::ids::targetProfile, 2.0f);   // Bass
    editor.updateTargetBox();
    for (const auto& size : windowExtremes)
    {
        editor.setSize (size.x, size.y);
        set (processor, unfurl::ids::air, -6.0f);
        undo.clear();
        const auto height = static_cast<float> (display.getHeight());
        const auto pxPerDb = display.shapePxPerDb();
        INFO (size.toString() << ", " << pxPerDb << " px per dB");

        // On the panel, a radius in, and a mouse down there takes it.
        const auto start = display.handlePosition (air);
        REQUIRE (start.y >= unfurl::SpectrumDisplay::handleRadius);
        REQUIRE (start.y <= height - unfurl::SpectrumDisplay::handleRadius);
        REQUIRE (display.handleAt (start) == air);

        // Up 15 px: the handle lands where it was dragged, and the scale holds, here and in a
        // display made afresh with the handle where the drag left it (the editor reopened).
        display.mouseDown (mouseAt (display, start));
        display.mouseDrag (mouseAt (display, start.translated (0.0f, -15.0f)));
        REQUIRE (juce::exactlyEqual (display.shapePxPerDb(), pxPerDb));
        REQUIRE (juce::exactlyEqual (freshPxPerDb (processor, display), pxPerDb));
        display.mouseUp (mouseAt (display, start.translated (0.0f, -15.0f)));
        const auto dragged = value (processor, unfurl::ids::air);
        CHECK (dragged > -6.0f + 0.3f);
        CHECK_THAT (display.handlePosition (air).y, WithinAbs (start.y - 15.0f, 0.05));

        // Far up clamps at +6 dB, far down at -6 dB.
        auto at = display.handlePosition (air);
        display.mouseDown (mouseAt (display, at));
        display.mouseDrag (mouseAt (display, at.translated (0.0f, -1000.0f)));
        display.mouseUp (mouseAt (display, at.translated (0.0f, -1000.0f)));
        CHECK_THAT (value (processor, unfurl::ids::air), WithinAbs (6.0, 1.0e-3));
        REQUIRE (juce::exactlyEqual (display.shapePxPerDb(), pxPerDb));
        REQUIRE (juce::exactlyEqual (freshPxPerDb (processor, display), pxPerDb));

        at = display.handlePosition (air);
        REQUIRE (display.handleAt (at) == air);
        display.mouseDown (mouseAt (display, at));
        display.mouseDrag (mouseAt (display, at.translated (0.0f, 1000.0f)));
        display.mouseUp (mouseAt (display, at.translated (0.0f, 1000.0f)));
        CHECK_THAT (value (processor, unfurl::ids::air), WithinAbs (-6.0, 1.0e-3));
        REQUIRE (juce::exactlyEqual (display.shapePxPerDb(), pxPerDb));
        REQUIRE (juce::exactlyEqual (freshPxPerDb (processor, display), pxPerDb));

        // At -6 dB again it can still be grabbed: a double-click (as the mouse delivers one)
        // puts it back to 0.
        at = display.handlePosition (air);
        REQUIRE (at.y <= height - unfurl::SpectrumDisplay::handleRadius);
        REQUIRE (display.handleAt (at) == air);
        display.mouseDown (mouseAt (display, at));
        display.mouseUp (mouseAt (display, at));
        display.mouseDown (mouseAt (display, at, 2));
        display.mouseUp (mouseAt (display, at, 2));
        display.mouseDoubleClick (mouseAt (display, at, 2));
        CHECK_THAT (value (processor, unfurl::ids::air), WithinAbs (0.0, 1.0e-3));

        // Each gesture was one step.
        for (const auto expected : { -6.0f, 6.0f, dragged, -6.0f })
        {
            REQUIRE (undo.undo());
            CHECK_THAT (value (processor, unfurl::ids::air), WithinAbs (expected, 1.0e-3));
        }
        CHECK_FALSE (undo.canUndo());

        // Air at -6 dB, to look at (UNFURL_SNAPSHOT).
        set (processor, unfurl::ids::air, -6.0f);
        saveSnapshot (editor.createComponentSnapshot (editor.getLocalBounds()),
                      size.x == unfurl::UnfurlEditor::minWidth ? "bass-air-6-smallest" : "bass-air-6-largest");
    }

    set (processor, unfurl::ids::air, 0.0f);
    set (processor, unfurl::ids::targetProfile, 0.0f);
}

TEST_CASE ("The Captured switch drives its parameter and starts off; Capture listens until clicked again", "[editor][capture]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE_FALSE (editor.capturedButton().getToggleState());
    REQUIRE_THAT (value (processor, unfurl::ids::useCaptured), WithinAbs (0.0, 1.0e-6));
    editor.capturedButton().setToggleState (true, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::useCaptured), WithinAbs (1.0, 1.0e-6));

    REQUIRE_FALSE (processor.isCapturing());
    editor.captureButton().onClick();
    REQUIRE (processor.isCapturing());
    REQUIRE (editor.captureButton().getToggleState());
    editor.captureButton().onClick();
    REQUIRE_FALSE (processor.isCapturing());

    for (auto* b : { &editor.captureButton(), &editor.capturedButton() })
    {
        REQUIRE (b->isVisible());
        REQUIRE (b->getWidth() > 0);
    }
}

TEST_CASE ("The Phase choice drives its parameter, starts at Linear and reaches the engine", "[editor][phase]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE (editor.phaseBox().getSelectedItemIndex() == 0);
    REQUIRE (editor.phaseBox().getText() == "Linear");
    REQUIRE_THAT (value (processor, unfurl::ids::phase), WithinAbs (0.0, 1.0e-6));

    editor.phaseBox().setSelectedItemIndex (1, juce::sendNotificationSync);
    REQUIRE_THAT (value (processor, unfurl::ids::phase), WithinAbs (1.0, 1.0e-6));

    unfurl::ParameterReader reader (processor.state());
    REQUIRE (reader.read().phase == unfurl::Phase::minimum);

    REQUIRE (editor.phaseBox().isVisible());
    REQUIRE (editor.phaseBox().getWidth() > 0);
    REQUIRE_FALSE (editor.phaseBox().getBounds().intersects (editor.targetBox().getBounds()));
}

TEST_CASE ("Dragging a target handle sets its parameter and the handle follows", "[editor][handles]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& display = editor.display();

    const char* ids[] = { unfurl::ids::weight, unfurl::ids::body, unfurl::ids::presence, unfurl::ids::air };

    for (int h = 0; h < unfurl::SpectrumDisplay::numHandles; ++h)
    {
        const auto start = display.handlePosition (h);
        REQUIRE (display.handleAt (start) == h);

        // Up 15 pixels raises the handle's value, and the handle lands where it was dragged.
        display.setHandleFromY (h, start.y - 15.0f);
        INFO ("handle " << h);
        REQUIRE (value (processor, ids[h]) > 0.3f);
        REQUIRE_THAT (display.handlePosition (h).y, WithinAbs (start.y - 15.0f, 1.0));

        // Far down clamps at the bottom of the range.
        display.setHandleFromY (h, start.y + 1000.0f);
        REQUIRE_THAT (value (processor, ids[h]), WithinAbs (-6.0, 1.0e-3));
    }
}

TEST_CASE ("Dragging a handle on a zero-height display never writes NaN", "[editor][handles]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& display = editor.display();
    display.setBounds (0, 0, 400, 0);

    for (int h = 0; h < unfurl::SpectrumDisplay::numHandles; ++h)
    {
        display.setHandleFromY (h, 0.0f);
        display.setHandleFromY (h, std::numeric_limits<float>::quiet_NaN());
    }

    for (const auto* id : { unfurl::ids::weight, unfurl::ids::body, unfurl::ids::presence, unfurl::ids::air })
    {
        const auto v = value (processor, id);
        REQUIRE (std::isfinite (v));
        REQUIRE_THAT (v, WithinAbs (0.0, 1.0e-6));
    }
}

TEST_CASE ("The display follows the Captured target when Captured is on", "[editor][capture]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& display = editor.display();

    const auto defaultPos = display.handlePosition (0);

    const unfurl::TargetCurve::Point tilted[] { { 20.0f, 24.0f }, { 20000.0f, -24.0f } };
    processor.state().state.setProperty (unfurl::UnfurlProcessor::capturedTargetProperty,
                                         unfurl::UnfurlProcessor::formatCapturedTarget (tilted, 2),
                                         nullptr);
    set (processor, unfurl::ids::useCaptured, 1.0f);

    const auto capturedPos = display.handlePosition (0);
    REQUIRE (std::isfinite (capturedPos.y));
    REQUIRE (capturedPos.y < defaultPos.y - 5.0f);

    set (processor, unfurl::ids::useCaptured, 0.0f);
    REQUIRE_THAT (display.handlePosition (0).y, WithinAbs (defaultPos.y, 1.0e-3));
}

TEST_CASE ("The display gets frames from the audio thread", "[editor][display]")
{
    unfurl::UnfurlProcessor processor;
    set (processor, unfurl::ids::amount, 0.8f);
    play (processor, 2.0);

    unfurl::DisplayFrame frame;
    REQUIRE (processor.readDisplay (frame));
    REQUIRE (frame.hasSignal);
    REQUIRE (frame.numBands == 32);
    REQUIRE (frame.centresHz[0] > 15.0f);
    REQUIRE (frame.centresHz[31] > 15000.0f);

    bool anyGain = false;
    for (std::size_t b = 0; b < frame.numBands; ++b)
        anyGain |= std::abs (frame.gainDb[b]) > 0.1f;
    REQUIRE (anyGain);

    // Nothing new until more audio runs.
    REQUIRE_FALSE (processor.readDisplay (frame));
}

TEST_CASE ("The Squash line is Squash's part of the gain: none where Focus leaves a band alone", "[editor][display][gain]")
{
    // The engine adds Squash's reduction weighted by Focus (AdaptiveCore::updateBands()). The
    // display used to be sent the reduction alone, so outside Focus the rose line showed a cut
    // that was never applied, under a green line rightly at 0 dB.
    unfurl::UnfurlProcessor processor;
    set (processor, unfurl::ids::squash, 12.0f);
    set (processor, unfurl::ids::focusLow, 250.0f);
    set (processor, unfurl::ids::focusHigh, 2000.0f);

    // Pink noise with bursts for Squash to catch, outside Focus (60 Hz, 6 kHz) and inside (700
    // Hz): 40 ms of each every half second.
    constexpr double rate = 48000.0;
    const auto length = static_cast<std::size_t> (rate * 4.0);
    auto audio = testing::pinkNoise (length, 5, 0.05f);
    for (const auto hz : { 60.0, 700.0, 6000.0 })
    {
        const auto tone = testing::sine (length, hz, rate, 0.4f);
        for (std::size_t i = 0; i < length; ++i)
            if (std::fmod (static_cast<double> (i) / rate, 0.5) < 0.04)
                audio[i] += tone[i];
    }
    processor.setPlayConfigDetails (2, 2, rate, 512);
    processor.prepareToPlay (rate, 512);
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    // In every frame, half an octave beyond Focus's edges a band is left alone: no gain, and no
    // Squash in it. Inside, Squash is at work on the 700 Hz bursts.
    auto frames = 0;
    auto squashInside = 0.0f;
    unfurl::DisplayFrame frame;
    for (std::size_t i = 0; i + 512 <= length; i += 512)
    {
        buffer.copyFrom (0, 0, audio.data() + i, 512);
        buffer.copyFrom (1, 0, audio.data() + i, 512);
        processor.processBlock (buffer, midi);
        if (! processor.readDisplay (frame) || ! frame.hasSignal)
            continue;

        ++frames;
        REQUIRE (juce::exactlyEqual (frame.sampleRate, rate));
        auto outside = 0;
        for (std::size_t b = 0; b < frame.numBands; ++b)
        {
            const auto hz = frame.centresHz[b];
            INFO ("band " << b << " at " << hz << " Hz: gain " << frame.gainDb[b] << " dB, Squash " << frame.squashDb[b]);
            if (hz < 250.0f / std::sqrt (2.0f) * 0.99f || hz > 2000.0f * std::sqrt (2.0f) * 1.01f)
            {
                ++outside;
                REQUIRE (std::abs (frame.squashDb[b]) < 1.0e-6f);
                REQUIRE (std::abs (frame.gainDb[b]) < 1.0e-6f);
            }
            else if (hz >= 250.0f && hz <= 2000.0f)
            {
                squashInside = std::min (squashInside, frame.squashDb[b]);
            }
        }
        REQUIRE (outside >= 15);
    }
    CHECK (frames > 100);
    CHECK (squashInside < -1.0f);
}

namespace
{
    /** The display's size in the editor at each window extreme. */
    std::vector<juce::Point<int>> displaySizes()
    {
        unfurl::UnfurlProcessor processor;
        unfurl::UnfurlEditor editor (processor);
        std::vector<juce::Point<int>> sizes;
        for (const auto& size : windowExtremes)
        {
            editor.setSize (size.x, size.y);
            sizes.push_back ({ editor.display().getWidth(), editor.display().getHeight() });
        }
        return sizes;
    }

    void requireOnPanel (const std::vector<juce::Point<float>>& line, float width, float height)
    {
        REQUIRE (! line.empty());
        for (const auto& p : line)
        {
            INFO ("(" << p.x << ", " << p.y << ") on " << width << " x " << height);
            REQUIRE (p.x >= 0.0f);
            REQUIRE (p.x <= width);
            REQUIRE (p.y >= 0.0f);
            REQUIRE (p.y <= height);
        }
    }
}

TEST_CASE ("Frames within +/-15 dB draw the Gain line and its scale exactly as before, at the band centres", "[editor][display][gain]")
{
    unfurl::UnfurlProcessor processor;
    const auto layout = displayLayout();

    // Gains and Squash within +/-15 dB, which every session on the defaults earlier betas had
    // stays within (their gains reach +9 and -12 dB).
    const auto frame = frameWith (layout, [] (std::size_t b) { return 15.0f * std::sin (0.7f * static_cast<float> (b)); },
                                  [] (std::size_t b) { return b % 4 == 0 ? -3.0f : 0.0f; });

    for (const auto& size : displaySizes())
    {
        unfurl::SpectrumDisplay display (processor.state());
        display.setSize (size.x, size.y);
        const auto h = static_cast<float> (size.y);
        // Three holds' worth of frames at the editor's rate.
        for (int i = 0; i < 3 * 90; ++i)
        {
            display.setFrame (frame, i / 30.0);
            REQUIRE (juce::exactlyEqual (display.gainRangeDb(), 15.0f));
        }

        // At every band centre, the point earlier betas drew there (to float rounding).
        for (const auto& [line, values] : { std::pair { display.gainCurve(), frame.gainDb }, std::pair { display.squashCurve(), frame.squashDb } })
            for (std::size_t b = 0; b < frame.numBands; ++b)
            {
                const auto x = display.xForHz (frame.centresHz[b]);
                const auto before = h * 0.5f - values[b] / 15.0f * h * 0.42f;
                const auto at = std::find_if (line.begin(), line.end(), [x] (auto p) { return std::abs (p.x - x) < 1.0e-4f; });
                INFO ("band " << b << " at " << x);
                REQUIRE (at != line.end());
                CHECK_THAT (at->y, WithinAbs (before, 1.0e-3));
            }

        // The scale's labels too: +12, +6, -6 and -12 where they were.
        const auto ticks = display.gainTicks();
        REQUIRE (ticks.size() == 4);
        const std::array<std::pair<float, const char*>, 4> before { { { -12.0f, "-12" }, { -6.0f, "-6" }, { 6.0f, "+6" }, { 12.0f, "+12" } } };
        for (std::size_t i = 0; i < ticks.size(); ++i)
        {
            CHECK (juce::exactlyEqual (ticks[i].db, before[i].first));
            CHECK (ticks[i].text == before[i].second);
            CHECK_THAT (ticks[i].y, WithinAbs (h * 0.5f - before[i].first / 15.0f * h * 0.42f, 1.0e-3));
        }
    }
}

TEST_CASE ("The gain scale shows the engine's whole range, widening on the frame that needs it and narrowing only after the hold", "[editor][display][gain]")
{
    unfurl::UnfurlProcessor processor;
    const auto layout = displayLayout();
    constexpr auto hold = unfurl::SpectrumDisplay::gainScaleHoldSeconds;

    // The engine's extremes: Full reach lets the balance go to +/-21 dB and Squash takes up to 12
    // dB more off (GainComputer::fullReachGuardDb, Squash::maxRangeDb).
    const auto quiet = frameWith (layout, [] (std::size_t b) { return b % 2 == 0 ? 5.0f : -5.0f; });
    const auto lifted = frameWith (layout, [] (std::size_t b) { return b == 30 ? 21.0f : 3.0f; });
    const auto extremes = frameWith (layout, [] (std::size_t b) { return b == 30 ? 21.0f : (b == 3 ? -33.0f : -12.0f); },
                                     [] (std::size_t b) { return b == 3 || b == 10 ? -12.0f : 0.0f; });

    // Frames come once per host block at most, and the editor reads them 30 times a second: as
    // often as that (here 32 a second, so the times add up exactly), and as rarely as 4096-sample
    // host buffers bring them (11.7 a second at 48 kHz; here 8). The hold is the same 3 s either
    // way (it was 90 frames: 7.7 s per step with 4096-sample buffers).
    for (const auto step : { 1.0 / 32.0, 1.0 / 8.0 })
        for (const auto& size : displaySizes())
        {
            unfurl::SpectrumDisplay display (processor.state());
            display.setSize (size.x, size.y);
            const auto w = static_cast<float> (size.x), h = static_cast<float> (size.y);
            INFO (size.toString() << ", a frame every " << step << " s");
            auto now = 0.0;
            const auto next = [&] (const unfurl::DisplayFrame& f)
            {
                now += step;
                display.setFrame (f, now);
            };
            const auto framesPerHold = static_cast<int> (hold / step);   // exactly: both steps divide 3 s
            REQUIRE (juce::exactlyEqual (framesPerHold * step, hold));

            next (quiet);
            REQUIRE (juce::exactlyEqual (display.gainRangeDb(), 15.0f));

            // On the frame that needs it: +21 dB takes +/-24, and everything is drawn inside.
            next (lifted);
            REQUIRE (juce::exactlyEqual (display.gainRangeDb(), 24.0f));
            requireOnPanel (display.gainCurve(), w, h);

            // +21 and -33 dB, with Squash at -12 dB, take +/-36 at once.
            next (extremes);
            REQUIRE (juce::exactlyEqual (display.gainRangeDb(), 36.0f));
            requireOnPanel (display.gainCurve(), w, h);
            requireOnPanel (display.squashCurve(), w, h);
            const auto ticks = display.gainTicks();
            REQUIRE (ticks.size() == 4);
            CHECK (ticks.back().text == "+30");
            CHECK (ticks.front().text == "-30");
            for (const auto& t : ticks)
            {
                CHECK (t.y >= 0.0f);
                CHECK (t.y <= h);
            }

            // Narrowing waits for the hold, timed from the first frame that fits, one step at a
            // time: frames that fit +/-15 from now on take +/-36 to +/-24 after 3 s, then to
            // +/-15 after 3 s more.
            const auto firstFit = now + step;
            for (int i = 0; i <= 2 * framesPerHold; ++i)
            {
                next (quiet);
                const auto since = now - firstFit;
                INFO (since << " s after the first frame that fitted");
                REQUIRE (juce::exactlyEqual (display.gainRangeDb(), since < hold ? 36.0f : (since < 2.0 * hold ? 24.0f : 15.0f)));
            }

            // Frames that keep needing a scale hold it, however the others between them fit: no
            // breathing from frame to frame.
            for (const auto& [loud, range] : { std::pair { &lifted, 24.0f }, std::pair { &extremes, 36.0f } })
            {
                next (*loud);
                for (int i = 0; i < 10 * framesPerHold; ++i)
                {
                    next (i % 2 == 0 ? quiet : *loud);
                    REQUIRE (juce::exactlyEqual (display.gainRangeDb(), range));
                }
                for (int i = 0; i <= 2 * framesPerHold; ++i)
                    next (quiet);
                REQUIRE (juce::exactlyEqual (display.gainRangeDb(), 15.0f));
            }

            // +/-36 held through frames that need only +/-24, until they have fitted it for the hold.
            next (extremes);
            for (int i = 0; i < 10 * framesPerHold; ++i)
            {
                next (i % 3 == 0 ? extremes : lifted);
                REQUIRE (juce::exactlyEqual (display.gainRangeDb(), 36.0f));
            }

            // A frame with no signal draws no line, and counts as fitting.
            auto silent = extremes;
            silent.hasSignal = false;
            for (int i = 0; i <= 2 * framesPerHold + 1; ++i)
                next (silent);
            CHECK (juce::exactlyEqual (display.gainRangeDb(), 15.0f));
            CHECK (display.gainCurve().empty());
            CHECK (display.squashCurve().empty());
            CHECK (display.inputCurve().empty());

            const auto image = display.createComponentSnapshot (display.getLocalBounds());
            REQUIRE (image.getWidth() == size.x);
        }

    // However rarely frames come: two fitting frames 3 s apart narrow a step, and a clock that
    // runs backwards starts the hold again rather than narrowing early.
    unfurl::SpectrumDisplay display (processor.state());
    display.setSize (800, 300);
    display.setFrame (extremes, 100.0);
    REQUIRE (juce::exactlyEqual (display.gainRangeDb(), 36.0f));
    display.setFrame (lifted, 100.5);
    display.setFrame (lifted, 103.5);
    CHECK (juce::exactlyEqual (display.gainRangeDb(), 24.0f));
    display.setFrame (quiet, 104.0);
    display.setFrame (quiet, 90.0);
    display.setFrame (quiet, 92.9);
    CHECK (juce::exactlyEqual (display.gainRangeDb(), 24.0f));
    display.setFrame (quiet, 93.0);
    CHECK (juce::exactlyEqual (display.gainRangeDb(), 15.0f));
}

TEST_CASE ("The Gain and Squash lines follow the engine's band-to-bin rule between band centres, up to Nyquist", "[editor][display][gain]")
{
    unfurl::UnfurlProcessor processor;
    const auto layout = displayLayout();

    // A step from band 0 to band 1, and gains all over the place, on each scale.
    const auto step = frameWith (layout, [] (std::size_t b) { return b == 0 ? 0.0f : 10.0f; });
    const auto busy = frameWith (layout, [] (std::size_t b) { return 14.0f * std::sin (1.3f * static_cast<float> (b)) + (b % 5 == 0 ? 4.0f : 0.0f); },
                                 [] (std::size_t b) { return b % 3 == 0 ? -9.0f : -1.0f; });
    const auto wide = frameWith (layout, [] (std::size_t b) { return b % 2 == 0 ? 21.0f : -20.0f; },
                                 [] (std::size_t b) { return b % 2 == 0 ? 0.0f : -12.0f; });

    // The same gains at 22.05 kHz, where the bands stop at 0.98 of Nyquist (10.8 kHz): the lines
    // end at Nyquist, held flat from the last centre as the engine holds its bins, with nothing
    // drawn above it (earlier betas ended them at the last centre). A frame that doesn't say its
    // rate draws to the axis's end.
    unfurl::BandLayout low;
    low.prepare (22050.0, 1024, {});
    const auto lowBusy = frameWith (low, [] (std::size_t b) { return 14.0f * std::sin (1.3f * static_cast<float> (b)) + (b % 5 == 0 ? 4.0f : 0.0f); },
                                    [] (std::size_t b) { return b % 3 == 0 ? -9.0f : -1.0f; });
    auto unknownRate = busy;
    unknownRate.sampleRate = 0.0;

    struct Case
    {
        const unfurl::DisplayFrame* frame;
        const unfurl::BandLayout* bands;
        double nyquistHz;   // where the lines should end (20 kHz or above: the axis's end)
    };
    for (const auto& size : displaySizes())
    {
        unfurl::SpectrumDisplay display (processor.state());
        display.setSize (size.x, size.y);
        INFO (size.toString());

        for (const auto& c : { Case { &step, &layout, 24000.0 }, Case { &busy, &layout, 24000.0 }, Case { &wide, &layout, 24000.0 },
                               Case { &lowBusy, &low, 11025.0 }, Case { &unknownRate, &layout, 24000.0 } })
        {
            const auto& frame = *c.frame;
            display.setFrame (frame);
            const auto end = c.nyquistHz >= 20000.0 ? static_cast<float> (size.x) : display.xForHz (static_cast<float> (c.nyquistHz));
            INFO (frame.sampleRate << " Hz frame, lines to " << end << " px");
            if (c.nyquistHz < 20000.0)
                REQUIRE (end < 0.95f * static_cast<float> (size.x));

            for (const auto& [line, values] : { std::pair { display.gainCurve(), frame.gainDb }, std::pair { display.squashCurve(), frame.squashDb } })
            {
                REQUIRE (line.size() > static_cast<std::size_t> (end) / 3);
                CHECK (juce::exactlyEqual (line.front().x, 0.0f));
                CHECK_THAT (line.back().x, WithinAbs (end, 1.0e-3));

                // Every point is the bands' values interpolated at its frequency by the engine's
                // band-to-bin rule (BandLayout::interpolate(), the gain bandGainsToBinGains()
                // gives each FFT bin in Normal and High), within 0.01 dB; a point every 2 px, and
                // one at every band centre. (What a steady tone hears is that rule blurred over a
                // few bins: tools/measure's display.gainline.*.)
                for (std::size_t i = 0; i < line.size(); ++i)
                {
                    const auto rule = c.bands->interpolate (values.data(), display.hzForX (line[i].x));
                    INFO ("point " << i << " at " << line[i].x << " px (" << display.hzForX (line[i].x) << " Hz): drawn "
                                   << drawnGainDb (display, line[i]) << " dB, the rule " << rule);
                    REQUIRE_THAT (drawnGainDb (display, line[i]), WithinAbs (rule, 0.01));
                    REQUIRE (line[i].x <= end + 1.0e-3f);
                    if (i > 0)
                    {
                        REQUIRE (line[i].x > line[i - 1].x);
                        REQUIRE (line[i].x - line[i - 1].x <= 2.0f + 1.0e-3f);
                    }
                }
                for (std::size_t b = 0; b < frame.numBands; ++b)
                {
                    const auto x = display.xForHz (frame.centresHz[b]);
                    CHECK (std::any_of (line.begin(), line.end(), [x] (auto p) { return std::abs (p.x - x) < 1.0e-4f; }));
                }
            }
        }

        // Before, the lines ran straight between band centres on the log-frequency axis: from 20 Hz
        // to the next band centre that put a step's middle at 34 Hz, where the rule gives only 38%
        // of it (0.11 of the step off the rule; scorecard row 22).
        display.setFrame (step);
        const auto x0 = display.xForHz (step.centresHz[0]), x1 = display.xForHz (step.centresHz[1]);
        auto worst = 0.0f, worstHz = 0.0f;
        for (auto x = x0; x <= x1; x += 0.25f)
        {
            const auto straight = 10.0f * (x - x0) / (x1 - x0);
            const auto rule = layout.interpolate (step.gainDb.data(), display.hzForX (x));
            if (std::abs (straight - rule) > worst)
            {
                worst = std::abs (straight - rule);
                worstHz = display.hzForX (x);
            }
        }
        INFO ("straight lines were up to " << worst / 10.0f << " of the step off the rule, at " << worstHz << " Hz");
        CHECK (worst / 10.0f > 0.10f);
        CHECK (worst / 10.0f < 0.13f);
        CHECK (worstHz > 30.0f);
        CHECK (worstHz < 40.0f);
    }
}

TEST_CASE ("A +21 dB frame at a new instance's settings draws inside the panel", "[editor][display][gain]")
{
    // The raw bass DI through a new instance (Long-term match with Full reach lifts its nearly
    // empty top to Full reach's +21 dB guard), as the audio thread hands the display its frames.
    unfurl::UnfurlProcessor processor;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juce::File (UNFURL_CORPUS_DIR).getChildFile ("real_bass.wav")));
    REQUIRE (reader != nullptr);
    const auto length = static_cast<int> (reader->lengthInSamples);
    juce::AudioBuffer<float> audio (1, length);
    REQUIRE (reader->read (&audio, 0, length, 0, true, false));

    processor.setPlayConfigDetails (2, 2, reader->sampleRate, 512);
    processor.prepareToPlay (reader->sampleRate, 512);
    juce::AudioBuffer<float> block (2, 512);
    juce::MidiBuffer midi;
    unfurl::DisplayFrame frame, highest;
    auto peak = -100.0f;
    for (int start = 0; start + 512 <= length; start += 512)
    {
        block.copyFrom (0, 0, audio, 0, start, 512);
        block.copyFrom (1, 0, audio, 0, start, 512);
        processor.processBlock (block, midi);
        if (processor.readDisplay (frame) && frame.hasSignal)
            for (std::size_t b = 0; b < frame.numBands; ++b)
                if (frame.gainDb[b] > peak)
                {
                    peak = frame.gainDb[b];
                    highest = frame;
                }
    }
    INFO ("highest gain " << peak << " dB");
    REQUIRE (peak > 20.5f);

    unfurl::UnfurlEditor editor (processor);
    for (const auto& size : windowExtremes)
    {
        editor.setSize (size.x, size.y);
        auto& display = editor.display();
        display.setFrame (highest);
        CHECK (display.gainRangeDb() > 15.0f);
        requireOnPanel (display.gainCurve(), static_cast<float> (display.getWidth()), static_cast<float> (display.getHeight()));
    }

    editor.setSize (unfurl::UnfurlEditor::defaultWidth, unfurl::UnfurlEditor::defaultHeight);
    editor.display().setFrame (highest);
    saveSnapshot (editor.createComponentSnapshot (editor.getLocalBounds()), "gain-21-newinstance");
}

TEST_CASE ("The input's balance is drawn as before, and cut off at the panel's edge", "[editor][display]")
{
    unfurl::UnfurlProcessor processor;
    const auto layout = displayLayout();

    for (const auto& size : displaySizes())
    {
        const auto w = static_cast<float> (size.x), h = static_cast<float> (size.y);
        INFO (size.toString());

        // A balance within 6 dB of pink: every centre where it was drawn (on Universal, whose
        // scale is as it was).
        {
            unfurl::SpectrumDisplay display (processor.state());
            display.setSize (size.x, size.y);
            auto frame = frameWith (layout, [] (std::size_t) { return 0.0f; });
            for (std::size_t b = 0; b < frame.numBands; ++b)
                frame.inputDb[b] += 6.0f * std::sin (0.9f * static_cast<float> (b));
            display.setFrame (frame);
            float mean = 0.0f;
            for (std::size_t b = 0; b < frame.numBands; ++b)
                mean += frame.inputDb[b] + TodaysShape::tilt (frame.centresHz[b]);
            mean /= static_cast<float> (frame.numBands);

            const auto line = display.inputCurve();
            REQUIRE (line.size() == frame.numBands);
            for (std::size_t b = 0; b < frame.numBands; ++b)
            {
                CHECK (juce::exactlyEqual (line[b].x, display.xForHz (frame.centresHz[b])));
                const auto before = h * 0.42f - (frame.inputDb[b] + TodaysShape::tilt (frame.centresHz[b]) - mean) / 24.0f * h * 0.36f;
                CHECK_THAT (line[b].y, WithinAbs (before, 0.01));
            }
        }

        // A balance far from pink (next to nothing above 10 kHz, loud below 60 Hz): cut off at
        // the bottom and the top of the panel, which it would have run past.
        {
            unfurl::SpectrumDisplay display (processor.state());
            display.setSize (size.x, size.y);
            auto frame = frameWith (layout, [] (std::size_t) { return 0.0f; });
            for (std::size_t b = 0; b < frame.numBands; ++b)
            {
                const auto hz = frame.centresHz[b];
                frame.inputDb[b] = hz > 10000.0f ? -150.0f : (hz > 2000.0f ? -60.0f : (hz < 60.0f ? 20.0f : -30.0f));
            }
            display.setFrame (frame);
            const auto line = display.inputCurve();
            requireOnPanel (line, w, h);
            CHECK (std::any_of (line.begin(), line.end(), [h] (auto p) { return juce::exactlyEqual (p.y, h); }));
            CHECK (std::any_of (line.begin(), line.end(), [] (auto p) { return juce::exactlyEqual (p.y, 0.0f); }));
            for (std::size_t i = 1; i < line.size(); ++i)
                REQUIRE (line[i].x >= line[i - 1].x);

            const auto image = display.createComponentSnapshot (display.getLocalBounds());
            REQUIRE (image.getHeight() == size.y);
        }
    }
}

TEST_CASE ("Factory presets load their values, reset the rest, and keep how you're working", "[editor][presets]")
{
    unfurl::UnfurlProcessor processor;
    auto& pm = processor.presetManager();

    set (processor, unfurl::ids::output, 5.0f);
    set (processor, unfurl::ids::quality, 0.0f);
    set (processor, unfurl::ids::stereo, 2.0f);
    set (processor, unfurl::ids::phase, 1.0f);
    set (processor, unfurl::ids::clean, 1.0f);
    set (processor, unfurl::ids::mix, 0.4f);
    const auto& factory = unfurl::PresetManager::factoryPresets();
    REQUIRE (factory.size() >= 8);
    REQUIRE (processor.getNumPrograms() == static_cast<int> (factory.size()));

    for (int i = 0; i < pm.numFactoryPresets(); ++i)
    {
        processor.setCurrentProgram (i);
        REQUIRE (processor.getCurrentProgram() == i);
        REQUIRE (processor.getProgramName (i) == juce::String (factory[static_cast<std::size_t> (i)].name));

        for (const auto& [id, v] : factory[static_cast<std::size_t> (i)].values)
            REQUIRE_THAT (value (processor, id), WithinAbs (v, 1.0e-3));

        // Mix isn't in any preset, so it went back to 100 %; Output, Quality, Phase, Clean and Stereo stay.
        REQUIRE_THAT (value (processor, unfurl::ids::mix), WithinAbs (1.0, 1.0e-3));
        REQUIRE_THAT (value (processor, unfurl::ids::output), WithinAbs (5.0, 1.0e-3));
        REQUIRE_THAT (value (processor, unfurl::ids::quality), WithinAbs (0.0, 1.0e-3));
        REQUIRE_THAT (value (processor, unfurl::ids::stereo), WithinAbs (2.0, 1.0e-3));
        REQUIRE_THAT (value (processor, unfurl::ids::phase), WithinAbs (1.0, 1.0e-3));
        REQUIRE_THAT (value (processor, unfurl::ids::clean), WithinAbs (1.0, 1.0e-3));
    }
}

TEST_CASE ("User presets save and load", "[editor][presets]")
{
    unfurl::UnfurlProcessor processor;
    auto& pm = processor.presetManager();
    const juce::TemporaryFile temp (unfurl::PresetManager::fileExtension);

    set (processor, unfurl::ids::amount, 0.73f);
    set (processor, unfurl::ids::air, -2.5f);
    REQUIRE (pm.saveUserPreset (temp.getFile()));

    set (processor, unfurl::ids::amount, 0.1f);
    set (processor, unfurl::ids::air, 4.0f);
    REQUIRE (pm.loadUserPreset (temp.getFile()));

    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.73, 1.0e-3));
    REQUIRE_THAT (value (processor, unfurl::ids::air), WithinAbs (-2.5, 1.0e-3));
    REQUIRE (pm.currentName() == temp.getFile().getFileNameWithoutExtension());

    // Not a preset: refused, nothing changes.
    const juce::TemporaryFile junk (".txt");
    junk.getFile().replaceWithText ("not xml");
    REQUIRE_FALSE (pm.loadUserPreset (junk.getFile()));
    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.73, 1.0e-3));
}

TEST_CASE ("A/B flips between two sets of settings, and copies one to the other", "[editor][ab]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& pm = processor.presetManager();

    set (processor, unfurl::ids::amount, 0.2f);
    editor.slotButton (true).onClick();
    REQUIRE (pm.activeSlot() == unfurl::PresetManager::Slot::b);
    REQUIRE (editor.slotButton (true).getToggleState());

    // B starts as a copy of A.
    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.2, 1.0e-3));
    set (processor, unfurl::ids::amount, 0.9f);

    pm.selectSlot (unfurl::PresetManager::Slot::a);
    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.2, 1.0e-3));

    pm.selectSlot (unfurl::PresetManager::Slot::b);
    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.9, 1.0e-3));

    pm.copyActiveToOther();
    pm.selectSlot (unfurl::PresetManager::Slot::a);
    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.9, 1.0e-3));
}

TEST_CASE ("Undo and redo step through changes", "[editor][undo]")
{
    unfurl::UnfurlProcessor processor;
    auto& undo = processor.undoHistory();
    REQUIRE_FALSE (undo.canUndo());

    gesture (processor, unfurl::ids::presence, 3.0f);
    gesture (processor, unfurl::ids::presence, -2.0f);

    REQUIRE (undo.canUndo());
    undo.undo();
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (3.0, 1.0e-3));
    undo.undo();
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (0.0, 1.0e-3));
    REQUIRE_FALSE (undo.canUndo());
    undo.redo();
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (3.0, 1.0e-3));
}

TEST_CASE ("Host automation never reaches the undo history", "[editor][undo]")
{
    unfurl::UnfurlProcessor processor;
    auto& undo = processor.undoHistory();

    gesture (processor, unfurl::ids::amount, 0.8f);

    // Automation: values with no gesture, a lot of them.
    for (int i = 0; i < 1000; ++i)
    {
        set (processor, unfurl::ids::presence, static_cast<float> (i % 12) - 6.0f);
        set (processor, unfurl::ids::squash, static_cast<float> (i % 7));
    }

    // One undo takes back the knob move only (automation will put its own values back).
    set (processor, unfurl::ids::presence, 1.0f);
    undo.undo();
    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.5, 1.0e-3));
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (1.0, 1.0e-3));
    REQUIRE_FALSE (undo.canUndo());
}

TEST_CASE ("A preset or an A/B flip is one undo step", "[editor][undo]")
{
    unfurl::UnfurlProcessor processor;
    auto& undo = processor.undoHistory();
    auto& pm = processor.presetManager();

    gesture (processor, unfurl::ids::amount, 0.9f);
    pm.loadFactoryPreset (2);
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (2.5, 1.0e-3));

    undo.undo();
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (0.0, 1.0e-3));
    REQUIRE_THAT (value (processor, unfurl::ids::amount), WithinAbs (0.9, 1.0e-3));
    REQUIRE (pm.currentFactoryPreset() == 0);
    REQUIRE (pm.currentName() == "Default");
    undo.redo();
    REQUIRE (pm.currentFactoryPreset() == 2);
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (2.5, 1.0e-3));
    undo.undo();

    // A to B and back by undo: the slots come back too, so B's settings aren't lost.
    pm.selectSlot (unfurl::PresetManager::Slot::b);   // B starts as a copy of A
    gesture (processor, unfurl::ids::weight, -3.0f);  // B now differs
    pm.selectSlot (unfurl::PresetManager::Slot::a);
    gesture (processor, unfurl::ids::air, 4.0f);
    pm.selectSlot (unfurl::PresetManager::Slot::b);
    REQUIRE_THAT (value (processor, unfurl::ids::weight), WithinAbs (-3.0, 1.0e-3));

    undo.undo();
    REQUIRE (pm.activeSlot() == unfurl::PresetManager::Slot::a);
    REQUIRE_THAT (value (processor, unfurl::ids::air), WithinAbs (4.0, 1.0e-3));
    REQUIRE_THAT (value (processor, unfurl::ids::weight), WithinAbs (0.0, 1.0e-3));

    pm.selectSlot (unfurl::PresetManager::Slot::b);
    REQUIRE_THAT (value (processor, unfurl::ids::weight), WithinAbs (-3.0, 1.0e-3));
    REQUIRE_THAT (value (processor, unfurl::ids::air), WithinAbs (0.0, 1.0e-3));
}

TEST_CASE ("A drag cut short by the window closing doesn't stop undo for good", "[editor][undo]")
{
    unfurl::UnfurlProcessor processor;
    auto& undo = processor.undoHistory();
    auto* amount = processor.state().getParameter (unfurl::ids::amount);

    {
        unfurl::UnfurlEditor editor (processor);
        amount->beginChangeGesture();   // a drag in progress...
        amount->setValueNotifyingHost (0.8f);
    }                                    // ...when the window closes

    REQUIRE (undo.canUndo());
    gesture (processor, unfurl::ids::presence, 2.0f);
    undo.undo();
    REQUIRE_THAT (value (processor, unfurl::ids::presence), WithinAbs (0.0, 1.0e-3));
    undo.undo();
    REQUIRE_THAT (amount->getValue(), WithinAbs (0.5, 1.0e-3));

    // And a gesture left open with no editor at all is forgotten when a session loads.
    amount->beginChangeGesture();
    juce::MemoryBlock state;
    processor.getStateInformation (state);
    processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    gesture (processor, unfurl::ids::air, 3.0f);
    REQUIRE (undo.canUndo());

    // Its end, arriving late, changes nothing.
    amount->endChangeGesture();
    undo.undo();
    REQUIRE_THAT (value (processor, unfurl::ids::air), WithinAbs (0.0, 1.0e-3));
}

TEST_CASE ("The editor shows which build it is and follows the host's preset changes", "[editor]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE (editor.buildLabel().getText().startsWith ("Unfurl "));
    REQUIRE (editor.buildLabel().getText().contains ("beta"));
    REQUIRE (editor.buildLabel().isVisible());

    processor.setCurrentProgram (4);
    editor.refreshPresetBox();
    REQUIRE (editor.presetBox().getSelectedId() == 5);
}

TEST_CASE ("The editor draws (and can be looked at)", "[editor][snapshot]")
{
    unfurl::UnfurlProcessor processor;
    set (processor, unfurl::ids::amount, 0.7f);
    set (processor, unfurl::ids::squash, 4.0f);
    set (processor, unfurl::ids::presence, 2.0f);
    play (processor, 3.0);

    unfurl::UnfurlEditor editor (processor);
    unfurl::DisplayFrame frame;
    REQUIRE (processor.readDisplay (frame));
    editor.display().setFrame (frame);

    const auto image = editor.createComponentSnapshot (editor.getLocalBounds());
    REQUIRE (image.getWidth() == editor.getWidth());

    // UNFURL_SNAPSHOT=/path/to/file.png saves it, to look at the layout.
    if (const auto path = juce::SystemStats::getEnvironmentVariable ("UNFURL_SNAPSHOT", {}); path.isNotEmpty())
    {
        const juce::File file { path };
        juce::FileOutputStream out { file };
        out.setPosition (0);
        out.truncate();
        juce::PNGImageFormat().writeImageToStream (image, out);
    }
}

TEST_CASE ("Capture from a file: the File button and a dropped file, never while Capture listens", "[editor][capture][file]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);

    REQUIRE (editor.captureFileButton().isVisible());
    REQUIRE (editor.captureFileButton().isEnabled());
    REQUIRE (editor.getLocalBounds().contains (editor.captureFileButton().getBoundsInParent()));

    // An audio file is taken; a text file isn't.
    auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("unfurl-drop-test.wav");
    {
        juce::WavAudioFormat format;
        std::unique_ptr<juce::OutputStream> stream (wav.createOutputStream().release());
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        const auto noise = testing::pinkNoise (48000 * 2, 4, 0.2f);
        const float* channels[] { noise.data() };
        REQUIRE (writer->writeFromFloatArrays (channels, 1, static_cast<int> (noise.size())));
    }
    const auto text = wav.withFileExtension ("txt");
    REQUIRE (text.replaceWithText ("not audio"));
    REQUIRE (editor.isInterestedInFileDrag ({ wav.getFullPathName() }));
    REQUIRE_FALSE (editor.isInterestedInFileDrag ({ text.getFullPathName() }));
    // Several files, or a folder holding one, are taken too (averaged into one target);
    // nothing readable is refused.
    REQUIRE (editor.isInterestedInFileDrag ({ wav.getFullPathName(), text.getFullPathName() }));
    REQUIRE (editor.isInterestedInFileDrag ({ wav.getParentDirectory().getFullPathName() }));
    REQUIRE_FALSE (editor.isInterestedInFileDrag ({ text.getFullPathName(), text.getFullPathName() }));

    // While Capture listens the File button is off and a drop is refused.
    editor.captureButton().onClick();
    REQUIRE (processor.isCapturing());
    REQUIRE_FALSE (editor.captureFileButton().isEnabled());
    REQUIRE_FALSE (editor.captureFromFile (wav));
    editor.captureButton().onClick();
    REQUIRE (editor.captureFileButton().isEnabled());

    editor.filesDropped ({ wav.getFullPathName() }, 10, 10);
    for (int i = 0; i < 2000 && processor.isReadingFile(); ++i)
        juce::Thread::sleep (5);
    processor.syncCapturedTarget();
    REQUIRE (processor.hasCapturedTarget());
    REQUIRE (value (processor, unfurl::ids::useCaptured) > 0.5f);

    wav.deleteFile();
    text.deleteFile();
}
