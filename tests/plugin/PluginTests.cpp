#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using Catch::Matchers::WithinAbs;

namespace
{
    juce::AudioBuffer<float> noiseBuffer (int channels, int samples, unsigned seed)
    {
        juce::AudioBuffer<float> buffer (channels, samples);

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto noise = testing::pinkNoise (static_cast<std::size_t> (samples), seed + static_cast<unsigned> (ch), 0.25f);
            buffer.copyFrom (ch, 0, noise.data(), samples);
        }

        return buffer;
    }

    void setParameter (unfurl::UnfurlProcessor& p, const char* id, float value)
    {
        auto* parameter = p.state().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    /** Processes the whole buffer in blocks of blockSize, as a host would. */
    void processInBlocks (unfurl::UnfurlProcessor& p, juce::AudioBuffer<float>& buffer, int blockSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto n = std::min (blockSize, buffer.getNumSamples() - start);
            juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, n);
            p.processBlock (block, midi);
        }
    }
}

TEST_CASE ("The plugin accepts mono and stereo, matched in and out", "[plugin]")
{
    unfurl::UnfurlProcessor processor;
    juce::AudioProcessor::BusesLayout layout;

    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    layout.inputBuses.add (juce::AudioChannelSet::disabled());   // the sidechain, off
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    REQUIRE (processor.checkBusesLayoutSupported (layout));

    layout.inputBuses.getReference (0) = juce::AudioChannelSet::mono();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
    REQUIRE (processor.checkBusesLayoutSupported (layout));

    layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    REQUIRE_FALSE (processor.checkBusesLayoutSupported (layout));
}

TEST_CASE ("The sidechain input is off by default and may be mono or stereo", "[plugin][sidechain]")
{
    unfurl::UnfurlProcessor processor;
    REQUIRE (processor.getBusCount (true) == 2);
    REQUIRE_FALSE (processor.getBus (true, 1)->isEnabled());
    REQUIRE (processor.getTotalNumInputChannels() == 2);

    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    REQUIRE (processor.checkBusesLayoutSupported (layout));

    layout.inputBuses.getReference (1) = juce::AudioChannelSet::mono();
    REQUIRE (processor.checkBusesLayoutSupported (layout));

    layout.inputBuses.getReference (0) = juce::AudioChannelSet::mono();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
    layout.inputBuses.getReference (1) = juce::AudioChannelSet::stereo();
    REQUIRE (processor.checkBusesLayoutSupported (layout));

    layout.inputBuses.getReference (1) = juce::AudioChannelSet::create5point1();
    REQUIRE_FALSE (processor.checkBusesLayoutSupported (layout));
}

TEST_CASE ("The sidechain is heard only with the Sidechain switch on", "[plugin][sidechain][audio]")
{
    // Main (pink) on channels 0-1, sidechain (white) on 2-3, as a host lays them out.
    const auto render = [] (bool busOn, bool switchOn)
    {
        unfurl::UnfurlProcessor processor;
        if (busOn)
        {
            juce::AudioProcessor::BusesLayout layout;
            layout.inputBuses.add (juce::AudioChannelSet::stereo());
            layout.inputBuses.add (juce::AudioChannelSet::stereo());
            layout.outputBuses.add (juce::AudioChannelSet::stereo());
            REQUIRE (processor.setBusesLayout (layout));
        }

        setParameter (processor, unfurl::ids::amount, 1.0f);
        setParameter (processor, unfurl::ids::sidechain, switchOn ? 1.0f : 0.0f);
        processor.setRateAndBufferSizeDetails (48000.0, 512);
        processor.prepareToPlay (48000.0, 512);

        const auto samples = 48000;
        auto buffer = noiseBuffer (busOn ? 4 : 2, samples, 21);
        if (busOn)
            for (int ch = 2; ch < 4; ++ch)
            {
                const auto white = testing::whiteNoise (static_cast<std::size_t> (samples), 40u + static_cast<unsigned> (ch), 0.2f);
                buffer.copyFrom (ch, 0, white.data(), samples);
            }

        processInBlocks (processor, buffer, 512);
        std::vector<float> left (buffer.getReadPointer (0), buffer.getReadPointer (0) + samples);
        return left;
    };

    const auto noBus = render (false, false);
    REQUIRE (render (true, false) == noBus);   // routed but switched off: as before
    REQUIRE (render (false, true) == noBus);   // switched on, nothing routed: its own input
    REQUIRE (render (true, true) != noBus);    // both: the key sets the gains
}

TEST_CASE ("Every parameter but Quality is automatable and has a sensible default", "[plugin][parameters]")
{
    unfurl::UnfurlProcessor processor;
    const auto& params = processor.getParameters();
    REQUIRE (params.size() >= 18);

    for (auto* p : params)
    {
        INFO (p->getName (64));
        // Quality changes the latency, which hosts take by restarting the plug-in.
        REQUIRE (p->isAutomatable() == (p != processor.state().getParameter (unfurl::ids::quality)));
        REQUIRE (p->getDefaultValue() >= 0.0f);
        REQUIRE (p->getDefaultValue() <= 1.0f);
        REQUIRE (p->getText (p->getValue(), 64).isNotEmpty());
    }

    REQUIRE_THAT (processor.state().getRawParameterValue (unfurl::ids::amount)->load(), WithinAbs (0.5, 1.0e-6));
    REQUIRE_THAT (processor.state().getRawParameterValue (unfurl::ids::mix)->load(), WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (processor.state().getRawParameterValue (unfurl::ids::squash)->load(), WithinAbs (0.0, 1.0e-6));
    REQUIRE (processor.state().getParameter (unfurl::ids::squash)->getCurrentValueAsText() == "Off");
    REQUIRE (processor.state().getParameter (unfurl::ids::colour)->getCurrentValueAsText() == "Off");
}

TEST_CASE ("The plugin's state survives a save and load", "[plugin][state]")
{
    unfurl::UnfurlProcessor a;
    setParameter (a, unfurl::ids::amount, 0.8f);
    setParameter (a, unfurl::ids::presence, -3.5f);
    setParameter (a, unfurl::ids::quality, 2.0f);

    juce::MemoryBlock saved;
    a.getStateInformation (saved);

    unfurl::UnfurlProcessor b;
    b.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));

    REQUIRE_THAT (b.state().getRawParameterValue (unfurl::ids::amount)->load(), WithinAbs (0.8, 1.0e-4));
    REQUIRE_THAT (b.state().getRawParameterValue (unfurl::ids::presence)->load(), WithinAbs (-3.5, 1.0e-4));
    REQUIRE_THAT (b.state().getRawParameterValue (unfurl::ids::quality)->load(), WithinAbs (2.0, 1.0e-4));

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

TEST_CASE ("At Amount 0 the plugin is the input delayed by its reported latency", "[plugin][audio][latency]")
{
    unfurl::UnfurlProcessor processor;
    setParameter (processor, unfurl::ids::amount, 0.0f);
    processor.setPlayConfigDetails (2, 2, 48000.0, 256);
    processor.prepareToPlay (48000.0, 256);

    const auto latency = processor.getLatencySamples();
    REQUIRE (latency == 2048);

    auto buffer = noiseBuffer (2, 48000, 3);
    const auto original = buffer;
    processInBlocks (processor, buffer, 256);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i + latency < buffer.getNumSamples(); ++i)
            REQUIRE_THAT (buffer.getSample (ch, i + latency), WithinAbs (original.getSample (ch, i), 1.0e-5));

    processor.releaseResources();
}

TEST_CASE ("Changing quality changes the reported latency, from the message thread", "[plugin][latency]")
{
    unfurl::UnfurlProcessor processor;
    processor.setPlayConfigDetails (2, 2, 44100.0, 512);
    processor.prepareToPlay (44100.0, 512);
    REQUIRE (processor.getLatencySamples() == 2048);

    // The audio thread never reports it (hosts restart the plug-in on a latency change).
    setParameter (processor, unfurl::ids::quality, 2.0f);
    auto buffer = noiseBuffer (2, 512, 1);
    juce::MidiBuffer midi;
    processor.processBlock (buffer, midi);
    REQUIRE (processor.getLatencySamples() == 2048);

    processor.updateLatency();
    REQUIRE (processor.getLatencySamples() == 4096);

    setParameter (processor, unfurl::ids::quality, 0.0f);
    processor.updateLatency();
    REQUIRE (processor.getLatencySamples() == 0);
}

TEST_CASE ("The reported latency is the engine's at every rate and quality", "[plugin][latency]")
{
    for (const auto rate : { 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        for (const auto quality : { 0.0f, 1.0f, 2.0f })
        {
            INFO (rate << " Hz, quality " << quality);
            unfurl::UnfurlProcessor processor;
            setParameter (processor, unfurl::ids::quality, quality);
            setParameter (processor, unfurl::ids::amount, 0.0f);
            processor.setPlayConfigDetails (1, 1, rate, 512);
            processor.prepareToPlay (rate, 512);

            const auto latency = processor.getLatencySamples();
            REQUIRE (latency == processor.engine().latencySamples());

            // An impulse comes out exactly that late.
            juce::AudioBuffer<float> buffer (1, latency + 1024);
            buffer.clear();
            buffer.setSample (0, 0, 1.0f);
            processInBlocks (processor, buffer, 512);

            auto peak = 0;
            for (int i = 1; i < buffer.getNumSamples(); ++i)
                if (std::abs (buffer.getSample (0, i)) > std::abs (buffer.getSample (0, peak)))
                    peak = i;
            REQUIRE (peak == latency);
        }
}

TEST_CASE ("Bypassed, the plugin is its input delayed by the reported latency", "[plugin][audio][bypass]")
{
    for (const auto quality : { 0.0f, 1.0f, 2.0f })
    {
        INFO ("quality " << quality);
        unfurl::UnfurlProcessor processor;
        setParameter (processor, unfurl::ids::quality, quality);
        setParameter (processor, unfurl::ids::amount, 1.0f);
        setParameter (processor, unfurl::ids::air, 6.0f);
        processor.setPlayConfigDetails (2, 2, 48000.0, 256);
        processor.prepareToPlay (48000.0, 256);
        const auto latency = processor.getLatencySamples();

        // Half a second processed, then a second bypassed (in uneven blocks bigger than the
        // host promised, too).
        auto buffer = noiseBuffer (2, 72000, 9);
        const auto original = buffer;
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> first (buffer.getArrayOfWritePointers(), 2, 0, 24000);
        processInBlocks (processor, first, 256);

        for (int start = 24000; start < buffer.getNumSamples();)
        {
            const auto n = std::min (700, buffer.getNumSamples() - start);
            juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), 2, start, n);
            processor.processBlockBypassed (block, midi);
            start += n;
        }

        // From the moment bypass starts, the output carries straight on with the input from
        // `latency` samples before: no gap, no jump.
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 24000; i < buffer.getNumSamples(); ++i)
                REQUIRE_THAT (buffer.getSample (ch, i), WithinAbs (original.getSample (ch, i - latency), 0.0));
    }
}

TEST_CASE ("The plugin shapes audio when Amount is up", "[plugin][audio]")
{
    unfurl::UnfurlProcessor processor;
    setParameter (processor, unfurl::ids::amount, 1.0f);
    setParameter (processor, unfurl::ids::air, 6.0f);
    processor.setPlayConfigDetails (1, 1, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    auto buffer = noiseBuffer (1, 48000 * 2, 5);
    const auto original = buffer;
    processInBlocks (processor, buffer, 512);

    const auto latency = processor.getLatencySamples();
    double diff = 0.0;
    for (int i = 24000; i + latency < buffer.getNumSamples(); ++i)
        diff += std::abs (buffer.getSample (0, i + latency) - original.getSample (0, i));

    REQUIRE (diff > 1.0);
}

TEST_CASE ("Hosts that send bigger blocks than they promised are handled", "[plugin][audio]")
{
    unfurl::UnfurlProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000.0, 64);
    processor.prepareToPlay (48000.0, 64);

    auto buffer = noiseBuffer (2, 4096, 2);
    juce::MidiBuffer midi;
    processor.processBlock (buffer, midi);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            REQUIRE (std::isfinite (buffer.getSample (ch, i)));
}

TEST_CASE ("Every parameter's text reads back to the same text", "[plugin][parameters]")
{
    // What hosts and clap-validator check: value -> text -> value -> text is stable.
    unfurl::UnfurlProcessor processor;
    for (auto* param : processor.getParameters())
    {
        for (int i = 0; i <= 2000; ++i)
        {
            const auto v = static_cast<float> (i) / 2000.0f;
            const auto text = param->getText (v, 64);
            const auto back = param->getText (param->getValueForText (text), 64);
            INFO (param->getName (64) << " at " << v << ": '" << text << "' -> '" << back << "'");
            REQUIRE (back == text);
        }

        // The value clap-validator found, and values just above each named end.
        for (const auto v : { 0.0033756117740566536f, 1.0e-4f, 0.004f, 0.996f })
        {
            const auto text = param->getText (v, 64);
            INFO (param->getName (64) << " at " << v << ": '" << text << "'");
            REQUIRE (param->getText (param->getValueForText (text), 64) == text);
        }
    }
}
