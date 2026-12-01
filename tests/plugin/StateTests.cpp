#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <random>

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

TEST_CASE ("Every parameter is automatable and saved", "[state]")
{
    unfurl::UnfurlProcessor a;
    std::mt19937 rng (12);
    std::uniform_real_distribution<float> dist (0.0f, 1.0f);

    // Random values for every parameter, normalised.
    std::map<juce::String, juce::String> wanted;
    for (auto* p : a.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        REQUIRE (ranged != nullptr);
        REQUIRE (ranged->isAutomatable());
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

TEST_CASE ("Sessions missing newer parameters load them at their defaults", "[state][compatibility]")
{
    unfurl::UnfurlProcessor p;
    p.state().getParameter (unfurl::ids::delta)->setValueNotifyingHost (1.0f);
    p.state().getParameter (unfurl::ids::focusLow)->setValueNotifyingHost (0.7f);

    // An early session: just the parameter tree, with a few of today's parameters.
    load (p, fromXml (R"(<Unfurl><PARAM id="amount" value="0.25"/><PARAM id="presence" value="2.0"/></Unfurl>)"));

    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::amount)->load(), WithinAbs (0.25, 1.0e-4));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::presence)->load(), WithinAbs (2.0, 1.0e-4));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::delta)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::focusLow)->load(), WithinAbs (20.0, 1.0e-3));
    REQUIRE_THAT (p.state().getRawParameterValue (unfurl::ids::stereo)->load(), WithinAbs (0.0, 1.0e-6));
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
