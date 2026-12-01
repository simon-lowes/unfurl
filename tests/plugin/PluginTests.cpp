#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

namespace
{
    juce::AudioBuffer<float> noiseBuffer (int channels, int samples, unsigned seed)
    {
        juce::AudioBuffer<float> buffer (channels, samples);

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto noise = testing::whiteNoise (static_cast<std::size_t> (samples), seed + static_cast<unsigned> (ch), 0.25f);
            buffer.copyFrom (ch, 0, noise.data(), samples);
        }

        return buffer;
    }
}

TEST_CASE ("The plugin accepts mono and stereo, matched in and out", "[plugin]")
{
    unfurl::UnfurlProcessor processor;
    juce::AudioProcessor::BusesLayout layout;

    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    REQUIRE (processor.checkBusesLayoutSupported (layout));

    layout.inputBuses.getReference (0) = juce::AudioChannelSet::mono();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
    REQUIRE (processor.checkBusesLayoutSupported (layout));

    layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    REQUIRE_FALSE (processor.checkBusesLayoutSupported (layout));
}

TEST_CASE ("The plugin's state survives a save and load", "[plugin][state]")
{
    unfurl::UnfurlProcessor a;
    juce::MemoryBlock saved;
    a.getStateInformation (saved);

    unfurl::UnfurlProcessor b;
    b.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));

    juce::MemoryBlock again;
    b.getStateInformation (again);
    REQUIRE (saved == again);
}

TEST_CASE ("The plugin makes an editor", "[plugin][editor]")
{
    unfurl::UnfurlProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);
    REQUIRE (editor->getWidth() > 0);
}

TEST_CASE ("The scaffold passes audio through unchanged", "[plugin][audio]")
{
    unfurl::UnfurlProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    auto buffer = noiseBuffer (2, 512, 3);
    const auto original = buffer;
    juce::MidiBuffer midi;
    processor.processBlock (buffer, midi);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i)
            REQUIRE_THAT (buffer.getSample (ch, i), Catch::Matchers::WithinAbs (original.getSample (ch, i), 0.0));

    processor.releaseResources();
}
