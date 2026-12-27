#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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

TEST_CASE ("Every Target curve but Bass stays on the display, handles and all, at the smallest and largest window", "[editor][profile][display]")
{
    unfurl::UnfurlProcessor processor;
    unfurl::UnfurlEditor editor (processor);
    auto& display = editor.display();

    // Universal, Vocal, Drums and Full mix (whose 46 dB fall from 94 Hz to 20 kHz, against
    // Universal's 27.5, still fits), with the handles anywhere, and the window drawn. Bass
    // doesn't: above about 16 kHz its curve falls below the panel (to 1.17 of its height with
    // Air at -6 dB), and with Air below about -1 dB the Air handle leaves it (scorecard, Next
    // up). A Captured curve is whatever the reference was.
    struct Profile
    {
        const char* name;
        float choice, drums, mix;
    };
    for (const auto& profile : { Profile { "Universal", 0.0f, 0.0f, 0.0f }, Profile { "Vocal", 1.0f, 0.0f, 0.0f },
                                 Profile { "Drums", 0.0f, 1.0f, 0.0f }, Profile { "Full mix", 0.0f, 0.0f, 1.0f } })
    {
        set (processor, unfurl::ids::targetProfile, profile.choice);
        set (processor, unfurl::ids::drumsTarget, profile.drums);
        set (processor, unfurl::ids::mixTarget, profile.mix);

        for (const auto& size : { juce::Point<int> (unfurl::UnfurlEditor::minWidth, unfurl::UnfurlEditor::minHeight),
                                  juce::Point<int> (unfurl::UnfurlEditor::maxWidth, unfurl::UnfurlEditor::maxHeight) })
        {
            editor.setSize (size.x, size.y);
            const auto height = static_cast<float> (display.getHeight());
            REQUIRE (height > 0.0f);

            for (const auto weight : { -6.0f, 0.0f, 6.0f })
                for (const auto body : { -6.0f, 0.0f, 6.0f })
                    for (const auto presence : { -6.0f, 0.0f, 6.0f })
                        for (const auto air : { -6.0f, 0.0f, 6.0f })
                        {
                            set (processor, unfurl::ids::weight, weight);
                            set (processor, unfurl::ids::body, body);
                            set (processor, unfurl::ids::presence, presence);
                            set (processor, unfurl::ids::air, air);
                            const auto curve = display.targetCurve();
                            REQUIRE (curve.size() > 100);
                            float top = height, bottom = 0.0f;
                            for (const auto& p : curve)
                            {
                                top = std::min (top, p.y);
                                bottom = std::max (bottom, p.y);
                            }
                            INFO (profile.name << ", " << size.toString() << ", handles " << weight << " " << body << " " << presence << " " << air);
                            REQUIRE (top >= 0.0f);
                            REQUIRE (bottom <= height);
                            for (int h = 0; h < unfurl::SpectrumDisplay::numHandles; ++h)
                            {
                                const auto y = display.handlePosition (h).y;
                                REQUIRE (y >= 0.0f);
                                REQUIRE (y <= height);
                            }
                        }

            const auto image = editor.createComponentSnapshot (editor.getLocalBounds());
            REQUIRE (image.getWidth() == size.x);
        }
    }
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
