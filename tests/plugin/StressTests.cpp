// The plugin driven from several threads at once, as hosts do: audio on its own thread, the
// host automating parameters from another, and the message thread opening and closing the
// editor, reading the display and saving and loading state. CI runs these under the thread
// sanitizer too (label "threads"), which reports any data race between them.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <random>
#include <thread>

TEST_CASE ("Audio, automation, editor and state all at once", "[stress][threads]")
{
    unfurl::UnfurlProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000.0, 256);
    processor.prepareToPlay (48000.0, 256);

    std::atomic<bool> stop { false };
    std::atomic<bool> finite { true };
    std::atomic<int> blocks { 0 };

    std::thread audio ([&] {
        const auto noise = testing::pinkNoise (48000, 2, 0.2f);
        juce::AudioBuffer<float> buffer (2, 256);
        juce::MidiBuffer midi;
        std::size_t pos = 0;

        while (! stop.load())
        {
            for (int ch = 0; ch < 2; ++ch)
                buffer.copyFrom (ch, 0, noise.data() + pos, 256);
            pos = (pos + 256) % (noise.size() - 256);

            processor.processBlock (buffer, midi);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 256; ++i)
                    if (! std::isfinite (buffer.getSample (ch, i)))
                        finite = false;

            blocks.fetch_add (1);
        }
    });

    std::thread automation ([&] {
        std::mt19937 rng (3);
        const auto params = processor.getParameters();
        while (! stop.load())
        {
            auto* p = params[static_cast<int> (rng() % static_cast<unsigned> (params.size()))];
            p->setValueNotifyingHost (static_cast<float> (rng() % 1001) / 1000.0f);
            std::this_thread::sleep_for (std::chrono::microseconds (300));
        }
    });

    // The message thread: the editor comes and goes, the display is read, state saved and
    // loaded. A fixed number of rounds (a slow sanitizer build just takes longer), with a time
    // limit only as a backstop.
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (60);
    constexpr int wantedRounds = 40;
    int rounds = 0;
    while (rounds < wantedRounds && std::chrono::steady_clock::now() < until)
    {
        {
            unfurl::UnfurlEditor editor (processor);
            unfurl::DisplayFrame frame;
            for (int i = 0; i < 5; ++i)
            {
                if (processor.readDisplay (frame))
                    editor.display().setFrame (frame);
                editor.setSize (800 + (rounds % 5) * 100, 500 + (rounds % 3) * 100);
                std::this_thread::sleep_for (std::chrono::milliseconds (5));
            }
        }

        juce::MemoryBlock state;
        processor.getStateInformation (state);
        processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));

        if (rounds % 7 == 0)
            processor.presetManager().loadFactoryPreset (rounds % processor.presetManager().numFactoryPresets());

        ++rounds;
    }

    stop = true;
    audio.join();
    automation.join();

    INFO (blocks.load() << " audio blocks, " << rounds << " editor rounds");
    REQUIRE (finite.load());
    REQUIRE (blocks.load() > 100);
    REQUIRE (rounds == wantedRounds);
    processor.releaseResources();
}

TEST_CASE ("Prepare and release over and over, with every layout", "[stress]")
{
    unfurl::UnfurlProcessor processor;
    const auto noise = testing::pinkNoise (4096, 5, 0.2f);
    juce::MidiBuffer midi;

    for (int round = 0; round < 30; ++round)
    {
        const auto channels = round % 2 == 0 ? 2 : 1;
        const double rates[] = { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 };
        const int blocks[] = { 16, 64, 480, 1024, 4096 };
        const auto rate = rates[round % 5];
        const auto block = blocks[(round / 2) % 5];

        processor.setPlayConfigDetails (channels, channels, rate, block);
        processor.prepareToPlay (rate, block);

        juce::AudioBuffer<float> buffer (channels, block);
        for (int i = 0; i < 4; ++i)
        {
            for (int ch = 0; ch < channels; ++ch)
                buffer.copyFrom (ch, 0, noise.data(), std::min (block, 4096));
            processor.processBlock (buffer, midi);
        }

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < block; ++i)
                REQUIRE (std::isfinite (buffer.getSample (ch, i)));

        processor.releaseResources();
    }
}
