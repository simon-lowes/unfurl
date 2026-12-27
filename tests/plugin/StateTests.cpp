#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <random>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace
{
    juce::MemoryBlock save (unfurl::UnfurlProcessor& p)
    {
        juce::MemoryBlock block;
        p.getStateInformation (block);
        return block;
    }

    void load (unfurl::UnfurlProcessor& p, const juce::MemoryBlock& block)
    {
        p.setStateInformation (block.getData(), static_cast<int> (block.getSize()));
    }

    juce::MemoryBlock fromXml (const juce::String& text)
    {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*juce::parseXML (text), block);
        return block;
    }
}

TEST_CASE ("Every parameter is saved", "[state]")
{
    unfurl::UnfurlProcessor a;
    std::mt19937 rng (12);
    const auto dist = [] (std::mt19937& r) { return static_cast<float> (r() % 1001u) / 1000.0f; };   // the same everywhere

    // Random values for every parameter, normalised.
    std::map<juce::String, juce::String> wanted;
    for (auto* p : a.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        REQUIRE (ranged != nullptr);
        ranged->setValueNotifyingHost (dist (rng));
        wanted[ranged->getParameterID()] = ranged->getCurrentValueAsText();
    }

    REQUIRE (wanted.size() >= 18);

    unfurl::UnfurlProcessor b;
    load (b, save (a));

    for (auto* p : b.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        INFO (ranged->getParameterID());
        REQUIRE (ranged->getCurrentValueAsText() == wanted[ranged->getParameterID()]);
    }
}

TEST_CASE ("The session keeps A/B and the editor's size", "[state]")
{
    unfurl::UnfurlProcessor a;
    auto& pm = a.presetManager();
    a.state().getParameter (unfurl::ids::amount)->setValueNotifyingHost (0.2f);
    pm.selectSlot (unfurl::PresetManager::Slot::b);
    a.state().getParameter (unfurl::ids::amount)->setValueNotifyingHost (0.9f);

    {
        unfurl::UnfurlEditor editor (a);
        editor.setSize (1100, 700);
    }

    unfurl::UnfurlProcessor b;
    load (b, save (a));

    REQUIRE (b.presetManager().activeSlot() == unfurl::PresetManager::Slot::b);
    REQUIRE_THAT (b.state().getRawParameterValue (unfurl::ids::amount)->load(), WithinAbs (0.9, 1.0e-4));
    b.presetManager().selectSlot (unfurl::PresetManager::Slot::a);
    REQUIRE_THAT (b.state().getRawParameterValue (unfurl::ids::amount)->load(), WithinAbs (0.2, 1.0e-4));

    unfurl::UnfurlEditor editor (b);
    REQUIRE (editor.getWidth() == 1100);
    REQUIRE (editor.getHeight() == 700);
}

TEST_CASE ("Sessions missing newer parameters load them as the plug-in played before them", "[state][compatibility]")
{
    unfurl::UnfurlProcessor p;
    p.state().getParameter (unfurl::ids::delta)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::focusLow)->setValueNotifyingHost (0.7f);
    p.state().getParameter (unfurl::ids::steadyLevel)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::longTermMatch)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::targetProfile)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::phase)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::fullReach)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::useCaptured)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::sidechain)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::preciseMatch)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::bandFit)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::clean)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::drumsTarget)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::stereoLink)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::mixTarget)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::lookAhead)->setValueNotifyingHost (0.0f);   // on by default: turned off here

    // An early session: just the parameter tree, with a few of today's parameters.
    load (p, fromXml (R"(<Unfurl><PARAM id="amount" value="0.25"/><PARAM id="presence" value="2.0"/></Unfurl>)"));

    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::amount)->load(), WithinAbs (0.25, 1.0e-4));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::presence)->load(), WithinAbs (2.0, 1.0e-4));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::delta)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::focusLow)->load(), WithinAbs (20.0, 1.0e-3));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::stereo)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::steadyLevel)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::longTermMatch)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::targetProfile)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::phase)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::fullReach)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::useCaptured)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::sidechain)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::preciseMatch)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::bandFit)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::clean)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::drumsTarget)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::stereoLink)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::mixTarget)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::lookAhead)->load(), WithinAbs (1.0, 1.0e-6));   // on, as before it
    REQUIRE_FALSE (p.hasCapturedTarget());
}

TEST_CASE ("Damaged or foreign state is ignored, not trusted", "[state]")
{
    unfurl::UnfurlProcessor p;
    p.state().getParameter (unfurl::ids::amount)->setValueNotifyingHost (0.66f);

    const char junk[] = "this is not a session";
    p.setStateInformation (junk, sizeof (junk));
    p.setStateInformation (nullptr, 0);
    load (p, fromXml ("<SomethingElse a=\"1\"/>"));
    load (p, fromXml ("<UnfurlState version=\"99\"><Nope/></UnfurlState>"));

    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::amount)->load(), WithinAbs (0.66, 1.0e-4));
}

TEST_CASE ("A rejected session leaves A/B and the editor's size alone", "[state]")
{
    unfurl::UnfurlProcessor p;
    auto& pm = p.presetManager();
    pm.selectSlot (unfurl::PresetManager::Slot::b);
    p.editorSize = { 900, 560 };

    load (p, fromXml ("<UnfurlState version=\"1\" slot=\"a\" editorWidth=\"1200\" editorHeight=\"700\"><Nope/></UnfurlState>"));

    REQUIRE (pm.activeSlot() == unfurl::PresetManager::Slot::b);
    REQUIRE (pm.otherSlotState().isValid());
    REQUIRE (p.editorSize == juce::Point<int> (900, 560));
}

TEST_CASE ("Values in a session that aren't numbers, or are out of range, are made safe", "[state]")
{
    unfurl::UnfurlProcessor p;
    load (p, fromXml (R"(<UnfurlState version="1"><Unfurl>
                           <PARAM id="output" value="nan"/>
                           <PARAM id="amount" value="inf"/>
                           <PARAM id="focusLow" value="-50"/>
                           <PARAM id="focusHigh" value="1e9"/>
                           <PARAM id="presence" value="banana"/>
                           <PARAM id="mix" value="7"/>
                         </Unfurl></UnfurlState>)"));

    const auto value = [&p] (const char* id) { return p.state().getRawParameterValue (id)->load(); };
    REQUIRE_THAT (value (unfurl::ids::output), WithinAbs (0.0, 1.0e-6));      // its default
    REQUIRE_THAT (value (unfurl::ids::amount), WithinAbs (0.5, 1.0e-6));      // its default
    REQUIRE_THAT (value (unfurl::ids::focusLow), WithinAbs (20.0, 1.0e-3));   // the bottom of its range
    REQUIRE_THAT (value (unfurl::ids::focusHigh), WithinAbs (20000.0, 1.0)); // the top
    REQUIRE_THAT (value (unfurl::ids::presence), WithinAbs (0.0, 1.0e-6));    // text reads as 0
    REQUIRE_THAT (value (unfurl::ids::mix), WithinAbs (1.0, 1.0e-6));

    // And it plays.
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    const auto noise = testing::pinkNoise (48000, 4, 0.2f);
    juce::AudioBuffer<float> buffer (2, 48000);
    for (int ch = 0; ch < 2; ++ch)
        buffer.copyFrom (ch, 0, noise.data(), 48000);
    juce::MidiBuffer midi;
    for (int start = 0; start < buffer.getNumSamples(); start += 512)
    {
        juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), 2, start, std::min (512, buffer.getNumSamples() - start));
        p.processBlock (block, midi);
    }
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            REQUIRE (std::isfinite (buffer.getSample (ch, i)));
}

TEST_CASE ("The session keeps the preset's name", "[state][presets]")
{
    unfurl::UnfurlProcessor a;
    a.presetManager().loadFactoryPreset (3);
    const auto name = a.presetManager().currentName();

    unfurl::UnfurlProcessor b;
    load (b, save (a));
    REQUIRE (b.presetManager().currentFactoryPreset() == 3);
    REQUIRE (b.presetManager().currentName() == name);
    REQUIRE (b.getLatencySamples() == a.getLatencySamples());
}

TEST_CASE ("A loaded session plays as it was saved", "[state][audio]")
{
    const auto render = [] (unfurl::UnfurlProcessor& p)
    {
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        const auto noise = testing::pinkNoise (48000 * 2, 4, 0.2f);
        juce::AudioBuffer<float> buffer (2, static_cast<int> (noise.size()));
        buffer.copyFrom (0, 0, noise.data(), buffer.getNumSamples());
        buffer.copyFrom (1, 0, noise.data(), buffer.getNumSamples());
        juce::MidiBuffer midi;
        for (int i = 0; i < buffer.getNumSamples(); i += 512)
        {
            juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), 2, i, std::min (512, buffer.getNumSamples() - i));
            p.processBlock (block, midi);
        }
        return buffer;
    };

    unfurl::UnfurlProcessor a;
    for (const auto& [id, v] : { std::pair { unfurl::ids::amount, 0.8f }, std::pair { unfurl::ids::squash, 5.0f },
                                 std::pair { unfurl::ids::colour, 0.4f }, std::pair { unfurl::ids::stereo, 2.0f },
                                 std::pair { unfurl::ids::focusHigh, 8000.0f }, std::pair { unfurl::ids::autoGain, 1.0f } })
    {
        auto* p = a.state().getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    }

    unfurl::UnfurlProcessor b;
    load (b, save (a));

    const auto x = render (a), y = render (b);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < x.getNumSamples(); ++i)
            REQUIRE_THAT (x.getSample (ch, i), WithinAbs (y.getSample (ch, i), 0.0));
}

TEST_CASE ("Loading a session sets every parameter's value exactly, switches included", "[state]")
{
    // What pluginval does: save, move every parameter to an in-between value, load, compare.
    unfurl::UnfurlProcessor p;
    std::map<juce::String, float> saved;

    for (auto* param : p.getParameters())
    {
        param->setValueNotifyingHost (0.0f);
        saved[dynamic_cast<juce::RangedAudioParameter*> (param)->getParameterID()] = param->getValue();
    }

    const auto block = save (p);

    for (auto* param : p.getParameters())
        param->setValueNotifyingHost (0.279f);

    load (p, block);

    for (auto* param : p.getParameters())
    {
        const auto id = dynamic_cast<juce::RangedAudioParameter*> (param)->getParameterID();
        INFO (id);
        REQUIRE_THAT (param->getValue(), WithinAbs (saved[id], 1.0e-3));
    }
}

TEST_CASE ("Sessions saved by the first beta still load", "[state][compatibility]")
{
    // Parameter IDs, ranges and choice lists must never change under a saved session.
    const juce::File file (juce::String (UNFURL_SESSIONS_DIR) + "/beta-1.xml");
    REQUIRE (file.existsAsFile());
    const auto xml = juce::parseXML (file);
    REQUIRE (xml != nullptr);
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (*xml, block);

    unfurl::UnfurlProcessor p;
    load (p, block);

    const std::map<juce::String, float> expected {
        { unfurl::ids::amount, 0.7f }, { unfurl::ids::weight, -1.5f }, { unfurl::ids::body, 1.0f },
        { unfurl::ids::presence, 2.5f }, { unfurl::ids::air, -3.0f }, { unfurl::ids::squash, 4.0f },
        { unfurl::ids::squashCharacter, 0.3f }, { unfurl::ids::colour, 0.25f }, { unfurl::ids::speed, 2.0f },
        { unfurl::ids::speedFine, -0.4f }, { unfurl::ids::quality, 2.0f }, { unfurl::ids::stereo, 2.0f },
        { unfurl::ids::focusLow, 80.0f }, { unfurl::ids::focusHigh, 12000.0f }, { unfurl::ids::mix, 0.8f },
        { unfurl::ids::output, -2.0f }, { unfurl::ids::autoGain, 1.0f }, { unfurl::ids::delta, 0.0f },
        // Added after the first beta: absent from its sessions, so it loads off (as they played).
        { unfurl::ids::steadyLevel, 0.0f },
        { unfurl::ids::longTermMatch, 0.0f },
        { unfurl::ids::targetProfile, 0.0f },   // Universal: the one target the first beta had
        { unfurl::ids::phase, 0.0f },           // Linear: how Normal and High played in the first beta
        { unfurl::ids::fullReach, 0.0f },       // off: how Long-term match played before it
        { unfurl::ids::useCaptured, 0.0f },     // off: the Target choice, as the first beta had
        { unfurl::ids::sidechain, 0.0f },       // off: the input analysed, as the first beta did
        { unfurl::ids::preciseMatch, 0.0f },       // off: how Long-term match played before it
        { unfurl::ids::bandFit, 0.0f },            // off: how Long-term match played before it
        { unfurl::ids::clean, 0.0f },              // off: how Normal and High applied their gains before it
        { unfurl::ids::drumsTarget, 0.0f },        // off: the Target choice, as the first beta had
        { unfurl::ids::stereoLink, 0.0f },         // 0 %: each channel's gains its own, as the first beta had
        { unfurl::ids::mixTarget, 0.0f },          // off: the Target choice, as the first beta had
        { unfurl::ids::lookAhead, 1.0f },          // on: Normal and High apply each frame's gains to that frame, as in the first beta
    };

    REQUIRE (expected.size() == static_cast<std::size_t> (p.getParameters().size()));
    for (const auto& [id, v] : expected)
    {
        INFO (id);
        REQUIRE_THAT (p.state().getRawParameterValue (id)->load(), WithinAbs (v, std::abs (v) * 1.0e-4 + 1.0e-4));
    }

    // The choices mean what they meant.
    REQUIRE (p.state().getParameter (unfurl::ids::speed)->getCurrentValueAsText() == "Slow");
    REQUIRE (p.state().getParameter (unfurl::ids::quality)->getCurrentValueAsText() == "High");
    REQUIRE (p.state().getParameter (unfurl::ids::stereo)->getCurrentValueAsText() == "Mid/Side");
    REQUIRE (p.state().getParameter (unfurl::ids::targetProfile)->getCurrentValueAsText() == "Universal");
    REQUIRE (p.state().getParameter (unfurl::ids::phase)->getCurrentValueAsText() == "Linear");

    REQUIRE (p.presetManager().activeSlot() == unfurl::PresetManager::Slot::b);
    REQUIRE (p.presetManager().currentName() == "Vocal presence");
    REQUIRE (p.editorSize == juce::Point<int> (1100, 680));
    REQUIRE (p.getLatencySamples() == 4096);
}

TEST_CASE ("Each control reaches the engine as the setting it names", "[state][parameters]")
{
    unfurl::UnfurlProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
    juce::AudioBuffer<float> buffer (2, 256);
    juce::MidiBuffer midi;

    const auto engineAfter = [&] (const char* id, float value) {
        auto* parameter = p.state().getParameter (id);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        buffer.clear();
        p.processBlock (buffer, midi);
        return p.engine().parameters();
    };

    REQUIRE (engineAfter (unfurl::ids::speed, 0.0f).speed == unfurl::Speed::fast);
    REQUIRE (engineAfter (unfurl::ids::speed, 2.0f).speed == unfurl::Speed::slow);
    REQUIRE (engineAfter (unfurl::ids::quality, 0.0f).quality == unfurl::Quality::lowLatency);
    REQUIRE (engineAfter (unfurl::ids::quality, 2.0f).quality == unfurl::Quality::high);
    REQUIRE (engineAfter (unfurl::ids::stereo, 1.0f).stereo == unfurl::StereoMode::leftRight);
    REQUIRE (engineAfter (unfurl::ids::stereo, 3.0f).stereo == unfurl::StereoMode::midOnly);
    REQUIRE (engineAfter (unfurl::ids::stereo, 4.0f).stereo == unfurl::StereoMode::sideOnly);
    REQUIRE_THAT (engineAfter (unfurl::ids::weight, -2.0f).handles.weight, WithinAbs (-2.0, 1.0e-4));
    REQUIRE_THAT (engineAfter (unfurl::ids::body, 1.5f).handles.body, WithinAbs (1.5, 1.0e-4));
    REQUIRE_THAT (engineAfter (unfurl::ids::presence, 3.0f).handles.presence, WithinAbs (3.0, 1.0e-4));
    REQUIRE_THAT (engineAfter (unfurl::ids::air, -4.0f).handles.air, WithinAbs (-4.0, 1.0e-4));
    REQUIRE_THAT (engineAfter (unfurl::ids::squash, 5.0f).squashDb, WithinAbs (5.0, 1.0e-4));
    REQUIRE_THAT (engineAfter (unfurl::ids::output, -6.0f).outputDb, WithinAbs (-6.0, 1.0e-4));
    REQUIRE (engineAfter (unfurl::ids::autoGain, 1.0f).autoGain);
    REQUIRE (engineAfter (unfurl::ids::delta, 1.0f).delta);
    REQUIRE (engineAfter (unfurl::ids::steadyLevel, 1.0f).steadyLevel);
    REQUIRE (engineAfter (unfurl::ids::longTermMatch, 1.0f).longTermMatch);
    REQUIRE (engineAfter (unfurl::ids::fullReach, 1.0f).fullReach);
    REQUIRE (engineAfter (unfurl::ids::preciseMatch, 1.0f).preciseMatch);
    REQUIRE_FALSE (engineAfter (unfurl::ids::preciseMatch, 0.0f).preciseMatch);
    REQUIRE (engineAfter (unfurl::ids::bandFit, 1.0f).bandFit);
    REQUIRE_FALSE (engineAfter (unfurl::ids::bandFit, 0.0f).bandFit);
    REQUIRE (engineAfter (unfurl::ids::clean, 1.0f).clean);
    REQUIRE_FALSE (engineAfter (unfurl::ids::clean, 0.0f).clean);
    REQUIRE_FALSE (engineAfter (unfurl::ids::lookAhead, 0.0f).lookAhead);
    REQUIRE (engineAfter (unfurl::ids::lookAhead, 1.0f).lookAhead);
    REQUIRE_THAT (engineAfter (unfurl::ids::stereoLink, 0.4f).stereoLink, WithinAbs (0.4, 1.0e-6));
    REQUIRE_THAT (engineAfter (unfurl::ids::stereoLink, 0.0f).stereoLink, WithinAbs (0.0, 1.0e-6));
    REQUIRE (engineAfter (unfurl::ids::sidechain, 1.0f).sidechain);
    REQUIRE_FALSE (engineAfter (unfurl::ids::sidechain, 0.0f).sidechain);
    REQUIRE (engineAfter (unfurl::ids::phase, 0.0f).phase == unfurl::Phase::linear);
    REQUIRE (engineAfter (unfurl::ids::phase, 1.0f).phase == unfurl::Phase::minimum);
    REQUIRE (engineAfter (unfurl::ids::targetProfile, 1.0f).profile == unfurl::TargetProfile::vocal);
    REQUIRE (engineAfter (unfurl::ids::useCaptured, 1.0f).profile == unfurl::TargetProfile::captured);
    REQUIRE (engineAfter (unfurl::ids::useCaptured, 0.0f).profile == unfurl::TargetProfile::vocal);
    // Drums overrides the Target choice; Captured wins over both.
    REQUIRE (engineAfter (unfurl::ids::drumsTarget, 1.0f).profile == unfurl::TargetProfile::drums);
    REQUIRE (engineAfter (unfurl::ids::useCaptured, 1.0f).profile == unfurl::TargetProfile::captured);
    REQUIRE (engineAfter (unfurl::ids::useCaptured, 0.0f).profile == unfurl::TargetProfile::drums);
    REQUIRE (engineAfter (unfurl::ids::drumsTarget, 0.0f).profile == unfurl::TargetProfile::vocal);
    // Full mix overrides the Target choice; Drums wins over Full mix, Captured over both.
    REQUIRE (engineAfter (unfurl::ids::mixTarget, 1.0f).profile == unfurl::TargetProfile::mix);
    REQUIRE (engineAfter (unfurl::ids::drumsTarget, 1.0f).profile == unfurl::TargetProfile::drums);
    REQUIRE (engineAfter (unfurl::ids::useCaptured, 1.0f).profile == unfurl::TargetProfile::captured);
    REQUIRE (engineAfter (unfurl::ids::drumsTarget, 0.0f).profile == unfurl::TargetProfile::captured);
    REQUIRE (engineAfter (unfurl::ids::useCaptured, 0.0f).profile == unfurl::TargetProfile::mix);
    REQUIRE (engineAfter (unfurl::ids::mixTarget, 0.0f).profile == unfurl::TargetProfile::vocal);

    // Focus high stays at least half an octave above Focus low.
    engineAfter (unfurl::ids::focusHigh, 600.0f);
    const auto focus = engineAfter (unfurl::ids::focusLow, 1000.0f);
    REQUIRE_THAT (focus.focusLowHz, WithinAbs (1000.0, 0.5));
    REQUIRE_THAT (focus.focusHighHz, WithinAbs (1500.0, 0.5));
}

namespace
{
    void play (unfurl::UnfurlProcessor& p, const std::vector<float>& signal)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        for (std::size_t i = 0; i + 512 <= signal.size(); i += 512)
        {
            for (int ch = 0; ch < 2; ++ch)
                buffer.copyFrom (ch, 0, signal.data() + i, 512);
            p.processBlock (buffer, midi);
        }
    }
}

TEST_CASE ("Capture learns a target, turns it on, and the session keeps it", "[state][capture]")
{
    unfurl::UnfurlProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    REQUIRE_FALSE (p.hasCapturedTarget());
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::useCaptured)->load(), WithinAbs (0.0, 1.0e-6));

    // Too short: nothing changes.
    p.setCapturing (true);
    play (p, testing::pinkNoise (24000, 3, 0.3f));
    p.setCapturing (false);
    play (p, std::vector<float> (1024, 0.0f));
    p.syncCapturedTarget();
    REQUIRE_FALSE (p.hasCapturedTarget());
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::useCaptured)->load(), WithinAbs (0.0, 1.0e-6));

    // Three seconds of a bright reference (white noise: density flat, so far brighter than pink).
    p.setCapturing (true);
    play (p, testing::whiteNoise (144000, 4, 0.3f));
    REQUIRE (p.secondsCaptured() > 2.5f);
    p.setCapturing (false);
    play (p, std::vector<float> (1024, 0.0f));
    p.syncCapturedTarget();

    REQUIRE (p.hasCapturedTarget());
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::useCaptured)->load(), WithinAbs (1.0, 1.0e-6));
    play (p, std::vector<float> (512, 0.0f));
    REQUIRE (p.engine().parameters().profile == unfurl::TargetProfile::captured);

    const auto curve = unfurl::UnfurlProcessor::parseCapturedTarget (p.state().state.getProperty (unfurl::UnfurlProcessor::capturedTargetProperty).toString());
    REQUIRE (curve.size() == 32);
    REQUIRE (std::abs (unfurl::TargetCurve::readBase (curve, 10000.0f) - unfurl::TargetCurve::readBase (curve, 100.0f)) < 2.0f);

    // Saved and loaded into a new instance: the curve reaches its engine.
    const auto session = save (p);
    unfurl::UnfurlProcessor q;
    q.setPlayConfigDetails (2, 2, 48000.0, 512);
    q.prepareToPlay (48000.0, 512);
    load (q, session);
    REQUIRE (q.hasCapturedTarget());
    play (q, std::vector<float> (1024, 0.0f));

    std::array<unfurl::TargetCurve::Point, unfurl::TargetCurve::maxCapturedPoints> inEngine {};
    const auto count = q.engine().capturedTarget (inEngine.data(), inEngine.size());
    REQUIRE (count == curve.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        REQUIRE_THAT (inEngine[i].hz, WithinAbs (curve[i].hz, 0.01));
        REQUIRE_THAT (inEngine[i].db, WithinAbs (curve[i].db, 0.001));
    }
    REQUIRE (q.engine().parameters().profile == unfurl::TargetProfile::captured);

    // A session without a curve clears it.
    load (q, fromXml (R"(<Unfurl><PARAM id="amount" value="0.25"/></Unfurl>)"));
    REQUIRE_FALSE (q.hasCapturedTarget());
    play (q, std::vector<float> (1024, 0.0f));
    REQUIRE (q.engine().capturedTarget (inEngine.data(), inEngine.size()) == 0);
}

TEST_CASE ("Captured curves in a session are read with care", "[state][capture]")
{
    using P = unfurl::UnfurlProcessor;
    REQUIRE (P::parseCapturedTarget ("").empty());
    REQUIRE (P::parseCapturedTarget ("100:1").empty());                    // one point
    REQUIRE (P::parseCapturedTarget ("100:1 50:2").empty());               // not rising
    REQUIRE (P::parseCapturedTarget ("100:1 200:x").empty());              // not a number
    REQUIRE (P::parseCapturedTarget ("100:1 200:1e9").empty());            // absurd
    REQUIRE (P::parseCapturedTarget ("-100:1 200:1").empty());             // negative frequency
    REQUIRE (P::parseCapturedTarget ("100 1 200 2").empty());              // wrong shape

    const unfurl::TargetCurve::Point points[] { { 20.5f, -3.25f }, { 1000.0f, 0.0f }, { 20000.0f, 1.5f } };
    const auto back = P::parseCapturedTarget (P::formatCapturedTarget (points, 3));
    REQUIRE (back.size() == 3);
    for (std::size_t i = 0; i < 3; ++i)
    {
        REQUIRE_THAT (back[i].hz, WithinAbs (points[i].hz, 0.01));
        REQUIRE_THAT (back[i].db, WithinAbs (points[i].db, 0.001));
    }

    juce::String tooMany;
    for (int i = 1; i <= 65; ++i)
        tooMany << i * 100 << ":0 ";
    REQUIRE (P::parseCapturedTarget (tooMany).empty());
}

TEST_CASE ("New instances get the improvements; sessions saved before them keep their sound", "[state][compatibility]")
{
    const auto on = { unfurl::ids::steadyLevel, unfurl::ids::longTermMatch, unfurl::ids::fullReach,
                      unfurl::ids::preciseMatch, unfurl::ids::bandFit, unfurl::ids::clean };

    // A new instance: all on.
    unfurl::UnfurlProcessor fresh;
    for (const auto* id : on)
    {
        INFO (id);
        REQUIRE_THAT (fresh.state().getRawParameterValue (id)->load(), WithinAbs (1.0, 1.0e-6));
    }

    // The first beta's session (none of them saved): all off, as it played.
    const juce::File file (juce::String (UNFURL_SESSIONS_DIR) + "/beta-1.xml");
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (*juce::parseXML (file), block);
    unfurl::UnfurlProcessor old;
    load (old, block);
    for (const auto* id : on)
    {
        INFO (id);
        REQUIRE_THAT (old.state().getRawParameterValue (id)->load(), WithinAbs (0.0, 1.0e-6));
    }

    // A session that saved them, either way, keeps what it saved.
    fresh.state().getParameter (unfurl::ids::clean)->setValueNotifyingHost (0.0f);
    unfurl::UnfurlProcessor reloaded;
    load (reloaded, save (fresh));
    REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::clean)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::steadyLevel)->load(), WithinAbs (1.0, 1.0e-6));

    // A user preset from before them plays them off too; the Default factory preset turns them on.
    old.presetManager().loadFactoryPreset (0);
    for (const auto* id : { unfurl::ids::steadyLevel, unfurl::ids::longTermMatch, unfurl::ids::fullReach,
                            unfurl::ids::preciseMatch, unfurl::ids::bandFit })
    {
        INFO (id);
        REQUIRE_THAT (old.state().getRawParameterValue (id)->load(), WithinAbs (1.0, 1.0e-6));
    }
}

TEST_CASE ("Full mix target: added last, off unless a session saved it on, and off after any factory preset", "[state][compatibility][profile]")
{
    // Appended after every earlier parameter (and Look-ahead after it), so none of their places
    // in this list moved (the order VST3 and CLAP hosts list them in; those save automation by
    // ID). Audio Units list them in another order, which the next test checks.
    unfurl::UnfurlProcessor p;
    const char* const order[] {
        unfurl::ids::amount, unfurl::ids::weight, unfurl::ids::body, unfurl::ids::presence, unfurl::ids::air,
        unfurl::ids::squash, unfurl::ids::squashCharacter, unfurl::ids::colour, unfurl::ids::speed, unfurl::ids::speedFine,
        unfurl::ids::quality, unfurl::ids::stereo, unfurl::ids::focusLow, unfurl::ids::focusHigh, unfurl::ids::mix,
        unfurl::ids::output, unfurl::ids::autoGain, unfurl::ids::delta, unfurl::ids::steadyLevel, unfurl::ids::longTermMatch,
        unfurl::ids::targetProfile, unfurl::ids::phase, unfurl::ids::fullReach, unfurl::ids::useCaptured, unfurl::ids::sidechain,
        unfurl::ids::preciseMatch, unfurl::ids::bandFit, unfurl::ids::clean, unfurl::ids::drumsTarget, unfurl::ids::stereoLink,
        unfurl::ids::mixTarget, unfurl::ids::lookAhead
    };
    REQUIRE (p.getParameters().size() == static_cast<int> (std::size (order)));
    for (int i = 0; i < p.getParameters().size(); ++i)
    {
        INFO (i);
        REQUIRE (dynamic_cast<juce::RangedAudioParameter*> (p.getParameters()[i])->getParameterID() == order[i]);
    }

    // Off in a new instance: the Target choice plays, as before.
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::mixTarget)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE (unfurl::ParameterReader (p.state()).read().profile == unfurl::TargetProfile::universal);

    // Saved on, it loads on and the engine aims at the Full mix curve; the Target choice under
    // it is kept as it was.
    auto* choice = p.state().getParameter (unfurl::ids::targetProfile);
    choice->setValueNotifyingHost (choice->convertTo0to1 (2.0f));
    p.state().getParameter (unfurl::ids::mixTarget)->setValueNotifyingHost (1.0f);
    unfurl::UnfurlProcessor reloaded;
    load (reloaded, save (p));
    REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::mixTarget)->load(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::targetProfile)->load(), WithinAbs (2.0, 1.0e-6));
    REQUIRE (unfurl::ParameterReader (reloaded.state()).read().profile == unfurl::TargetProfile::mix);

    // Saved off, it loads off.
    p.state().getParameter (unfurl::ids::mixTarget)->setValueNotifyingHost (0.0f);
    load (reloaded, save (p));
    REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::mixTarget)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE (unfurl::ParameterReader (reloaded.state()).read().profile == unfurl::TargetProfile::bass);

    // A factory preset sets every parameter it doesn't name to its default, so each of them
    // turns Full mix off, as they played before it existed.
    auto& pm = reloaded.presetManager();
    for (int i = 0; i < pm.numFactoryPresets(); ++i)
    {
        reloaded.state().getParameter (unfurl::ids::mixTarget)->setValueNotifyingHost (1.0f);
        pm.loadFactoryPreset (i);
        INFO (unfurl::PresetManager::factoryPresets()[static_cast<std::size_t> (i)].name);
        REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::mixTarget)->load(), WithinAbs (0.0, 1.0e-6));
    }
}

TEST_CASE ("Look-ahead: added last, on unless a session saved it off, and left as it is by a factory preset", "[state][compatibility][lookahead]")
{
    unfurl::UnfurlProcessor p;
    const auto& parameters = p.getParameters();
    REQUIRE (dynamic_cast<juce::RangedAudioParameter*> (parameters.getLast())->getParameterID() == unfurl::ids::lookAhead);

    // On in a new instance and in every session saved before it (the order test above and
    // "Sessions missing newer parameters" check those): Normal and High play as before.
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::lookAhead)->load(), WithinAbs (1.0, 1.0e-6));
    REQUIRE (unfurl::ParameterReader (p.state()).read().lookAhead);

    // Saved off, it loads off, and the engine gets it.
    p.state().getParameter (unfurl::ids::lookAhead)->setValueNotifyingHost (0.0f);
    unfurl::UnfurlProcessor reloaded;
    load (reloaded, save (p));
    REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::lookAhead)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_FALSE (unfurl::ParameterReader (reloaded.state()).read().lookAhead);

    // Saved on, it loads on.
    p.state().getParameter (unfurl::ids::lookAhead)->setValueNotifyingHost (1.0f);
    load (reloaded, save (p));
    REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::lookAhead)->load(), WithinAbs (1.0, 1.0e-6));

    // How Normal and High apply the EQ is the user's, as Phase and Clean are: no factory preset
    // changes it, whichever way it is set.
    auto& pm = reloaded.presetManager();
    for (const auto setting : { 0.0f, 1.0f })
        for (int i = 0; i < pm.numFactoryPresets(); ++i)
        {
            reloaded.state().getParameter (unfurl::ids::lookAhead)->setValueNotifyingHost (setting);
            pm.loadFactoryPreset (i);
            INFO (unfurl::PresetManager::factoryPresets()[static_cast<std::size_t> (i)].name << ", Look-ahead " << setting);
            REQUIRE_THAT (reloaded.state().getRawParameterValue (unfurl::ids::lookAhead)->load(), WithinAbs (setting, 1.0e-6));
        }
}

TEST_CASE ("Audio Unit parameter order: every earlier parameter keeps its place, new ones come after", "[state][compatibility]")
{
    // JUCE's AU wrapper (GetParameterList) lists the parameters sorted by version hint, then by
    // AU ID, the ID string's hash with its top bit cleared. Logic Pro and GarageBand keep AU
    // automation by a parameter's place in that list, not by its ID, so a parameter added
    // later must sort after every earlier one: a version hint above theirs (Parameters.cpp).
    unfurl::UnfurlProcessor p;
    struct Entry
    {
        int hint;
        juce::uint32 auId;
        juce::String id;
    };
    std::vector<Entry> list;
    for (auto* parameter : p.getParameters())
    {
        const auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*> (parameter);
        REQUIRE (withId != nullptr);
        REQUIRE (parameter->getVersionHint() > 0);
        const auto id = withId->getParameterID();
        list.push_back ({ parameter->getVersionHint(), static_cast<juce::uint32> (id.hashCode()) & 0x7fffffffu, id });
    }
    std::sort (list.begin(), list.end(), [] (const Entry& a, const Entry& b) { return a.auId < b.auId; });
    std::stable_sort (list.begin(), list.end(), [] (const Entry& a, const Entry& b) { return a.hint < b.hint; });

    // No two parameters share an AU ID.
    for (std::size_t i = 1; i < list.size(); ++i)
        REQUIRE (list[i].auId != list[i - 1].auId);

    // The order every build from Stereo link (32aeae2) to main at 997463d gave Logic. Earlier
    // builds put some of these elsewhere (each parameter added had the same hint, so it moved
    // others along; the scorecard's Simon's calls).
    const char* const earlier[] {
        unfurl::ids::air, unfurl::ids::mix, unfurl::ids::body, unfurl::ids::focusLow, unfurl::ids::clean,
        unfurl::ids::delta, unfurl::ids::phase, unfurl::ids::speed, unfurl::ids::sidechain, unfurl::ids::fullReach,
        unfurl::ids::speedFine, unfurl::ids::quality, unfurl::ids::longTermMatch, unfurl::ids::stereoLink, unfurl::ids::amount,
        unfurl::ids::colour, unfurl::ids::presence, unfurl::ids::output, unfurl::ids::drumsTarget, unfurl::ids::useCaptured,
        unfurl::ids::squash, unfurl::ids::stereo, unfurl::ids::weight, unfurl::ids::autoGain, unfurl::ids::focusHigh,
        unfurl::ids::bandFit, unfurl::ids::steadyLevel, unfurl::ids::squashCharacter, unfurl::ids::preciseMatch, unfurl::ids::targetProfile
    };
    // Then each added since, each with a hint above all before it: Full mix 2, Look-ahead 3.
    const char* const added[] { unfurl::ids::mixTarget, unfurl::ids::lookAhead };

    REQUIRE (list.size() == std::size (earlier) + std::size (added));
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        INFO (i << ": " << list[i].id);
        REQUIRE (list[i].id == (i < std::size (earlier) ? earlier[i] : added[i - std::size (earlier)]));
        // Every earlier parameter keeps hint 1, as every build so far gave it.
        REQUIRE (list[i].hint == (i < std::size (earlier) ? 1 : 2 + static_cast<int> (i - std::size (earlier))));
    }
}
