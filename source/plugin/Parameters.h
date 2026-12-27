#pragma once

#include <unfurl/ToneShaper.h>

#include <juce_audio_processors/juce_audio_processors.h>

namespace unfurl
{
    /** Parameter IDs. Never rename one or change its range once v0.1 ships: saved sessions
        and automation refer to them. A session that doesn't mention a parameter must play as
        the plug-in did before it existed: either the default is that, or legacyNormalised()
        says what it was (for an improvement that new instances get by default). */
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
        inline constexpr auto stereo = "stereo";
        inline constexpr auto focusLow = "focusLow";
        inline constexpr auto focusHigh = "focusHigh";
        inline constexpr auto mix = "mix";
        inline constexpr auto output = "output";
        inline constexpr auto autoGain = "autoGain";
        inline constexpr auto delta = "delta";
        inline constexpr auto steadyLevel = "steadyLevel";   // added after the first beta
        inline constexpr auto longTermMatch = "longTermMatch"; // added after the first beta
        inline constexpr auto targetProfile = "targetProfile"; // added after the first beta
        inline constexpr auto phase = "phase";                 // added after the first beta
        inline constexpr auto fullReach = "fullReach";         // added after the first beta
        inline constexpr auto useCaptured = "useCaptured";     // added after the first beta
        inline constexpr auto sidechain = "sidechain";         // added after the first beta
        inline constexpr auto preciseMatch = "preciseMatch";         // added after the first beta
        inline constexpr auto bandFit = "bandFit";                   // added after the first beta
        inline constexpr auto clean = "clean";                       // added after the first beta
        inline constexpr auto drumsTarget = "drumsTarget";           // added after the first beta
        inline constexpr auto stereoLink = "stereoLink";             // added after the first beta
        inline constexpr auto mixTarget = "mixTarget";               // added after the first beta
        inline constexpr auto lookAhead = "lookAhead";               // added after the first beta
    }

    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /** A value from a saved session or preset file, normalised for the parameter: within its
        range, and its default if the value isn't a number at all (a hand-edited or damaged
        file can hold "nan", which would otherwise reach the audio). */
    float normalisedFromSaved (const juce::RangedAudioParameter& parameter, const juce::var& saved);

    /** The saved value of a parameter in a parameter tree (APVTS form), normalised; the
        parameter's default if the tree doesn't mention it. */
    float normalisedFromTree (const juce::RangedAudioParameter& parameter, const juce::ValueTree& tree);

    /** How a session or preset that doesn't mention a parameter plays it: the value the
        plug-in had before the parameter existed, or before its default changed. For most
        parameters that is the default. The improvements that new instances get by default
        (Steady, Long-term with Full reach, Precise and Band fit, and Clean) were off in every
        build before they became the default, so a session without them keeps them off and
        sounds as it did. */
    float legacyNormalised (const juce::RangedAudioParameter& parameter);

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
        std::atomic<float>* stereo;
        std::atomic<float>* focusLow;
        std::atomic<float>* focusHigh;
        std::atomic<float>* mix;
        std::atomic<float>* output;
        std::atomic<float>* autoGain;
        std::atomic<float>* delta;
        std::atomic<float>* steadyLevel;
        std::atomic<float>* longTermMatch;
        std::atomic<float>* targetProfile;
        std::atomic<float>* phase;
        std::atomic<float>* fullReach;
        std::atomic<float>* useCaptured;
        std::atomic<float>* sidechain;
        std::atomic<float>* preciseMatch;
        std::atomic<float>* bandFit;
        std::atomic<float>* clean;
        std::atomic<float>* drumsTarget;
        std::atomic<float>* stereoLink;
        std::atomic<float>* mixTarget;
        std::atomic<float>* lookAhead;
    };
} // namespace unfurl
