#pragma once

#include <unfurl/ToneShaper.h>

#include <juce_audio_processors/juce_audio_processors.h>

namespace unfurl
{
    /** Parameter IDs. Never rename one or change its range once v0.1 ships: saved sessions
        and automation refer to them. A new parameter's default must be how the plugin
        played before it existed. */
    namespace ids
    {
        inline constexpr auto amount = "amount";
        inline constexpr auto weight = "weight";
        inline constexpr auto body = "body";
        inline constexpr auto presence = "presence";
        inline constexpr auto air = "air";
        inline constexpr auto squash = "squash";
        inline constexpr auto squashCharacter = "squashCharacter";
        inline constexpr auto colour = "colour";
        inline constexpr auto speed = "speed";
        inline constexpr auto speedFine = "speedFine";
        inline constexpr auto quality = "quality";
        inline constexpr auto mix = "mix";
        inline constexpr auto output = "output";
    }

    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /** The parameters' current values, read lock-free on the audio thread. */
    class ParameterReader
    {
    public:
        explicit ParameterReader (juce::AudioProcessorValueTreeState& state);

        ToneShaperParameters read() const noexcept;

    private:
        std::atomic<float>* amount;
        std::atomic<float>* weight;
        std::atomic<float>* body;
        std::atomic<float>* presence;
        std::atomic<float>* air;
        std::atomic<float>* squash;
        std::atomic<float>* squashCharacter;
        std::atomic<float>* colour;
        std::atomic<float>* speed;
        std::atomic<float>* speedFine;
        std::atomic<float>* quality;
        std::atomic<float>* mix;
        std::atomic<float>* output;
    };
} // namespace unfurl
