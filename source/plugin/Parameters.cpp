#include "Parameters.h"

namespace unfurl
{
    namespace
    {
        using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;
        using Float = juce::AudioParameterFloat;
        using Choice = juce::AudioParameterChoice;
        using Attributes = juce::AudioParameterFloatAttributes;

        constexpr int version = 1;

        juce::String percent (float value, int) { return juce::String (juce::roundToInt (value * 100.0f)) + " %"; }
        float fromPercent (const juce::String& text) { return text.retainCharacters ("-0123456789.").getFloatValue() / 100.0f; }

        juce::String decibels (float value, int)
        {
            return (value > 0.0f ? "+" : "") + juce::String (value, 1) + " dB";
        }

        float fromDecibels (const juce::String& text) { return text.retainCharacters ("-+0123456789.").getFloatValue(); }

        std::unique_ptr<Float> percentParameter (const char* id, const juce::String& name, float defaultValue)
        {
            return std::make_unique<Float> (juce::ParameterID { id, version }, name, juce::NormalisableRange<float> (0.0f, 1.0f),
                                            defaultValue,
                                            Attributes().withStringFromValueFunction (percent).withValueFromStringFunction (fromPercent));
        }

        std::unique_ptr<Float> decibelParameter (const char* id, const juce::String& name, float minimum, float maximum, float defaultValue)
        {
            return std::make_unique<Float> (juce::ParameterID { id, version }, name, juce::NormalisableRange<float> (minimum, maximum),
                                            defaultValue,
                                            Attributes().withStringFromValueFunction (decibels).withValueFromStringFunction (fromDecibels)
                                                        .withLabel ("dB"));
        }
    }

    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
    {
        Layout layout;
        const auto handle = TargetCurve::handleRangeDb;

        layout.add (percentParameter (ids::amount, "Amount", 0.5f));
        layout.add (decibelParameter (ids::weight, "Weight", -handle, handle, 0.0f));
        layout.add (decibelParameter (ids::body, "Body", -handle, handle, 0.0f));
        layout.add (decibelParameter (ids::presence, "Presence", -handle, handle, 0.0f));
        layout.add (decibelParameter (ids::air, "Air", -handle, handle, 0.0f));
        layout.add (std::make_unique<Choice> (juce::ParameterID { ids::speed, version }, "Speed",
                                              juce::StringArray { "Fast", "Medium", "Slow" }, 1));
        layout.add (std::make_unique<Float> (juce::ParameterID { ids::speedFine, version }, "Speed fine",
                                             juce::NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                                             Attributes().withStringFromValueFunction ([] (float v, int) {
                                                 return (v > 0.0f ? "+" : "") + juce::String (juce::roundToInt (v * 100.0f)) + " %";
                                             }).withValueFromStringFunction (fromPercent)));
        layout.add (std::make_unique<Choice> (juce::ParameterID { ids::quality, version }, "Quality",
                                              juce::StringArray { "Low latency", "Normal", "High" }, 1));
        layout.add (percentParameter (ids::mix, "Mix", 1.0f));
        layout.add (decibelParameter (ids::output, "Output", -24.0f, 24.0f, 0.0f));
        return layout;
    }

    ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& state)
        : amount (state.getRawParameterValue (ids::amount)),
          weight (state.getRawParameterValue (ids::weight)),
          body (state.getRawParameterValue (ids::body)),
          presence (state.getRawParameterValue (ids::presence)),
          air (state.getRawParameterValue (ids::air)),
          speed (state.getRawParameterValue (ids::speed)),
          speedFine (state.getRawParameterValue (ids::speedFine)),
          quality (state.getRawParameterValue (ids::quality)),
          mix (state.getRawParameterValue (ids::mix)),
          output (state.getRawParameterValue (ids::output))
    {
    }

    ToneShaperParameters ParameterReader::read() const noexcept
    {
        ToneShaperParameters p;
        p.amount = amount->load (std::memory_order_relaxed);
        p.handles = { weight->load (std::memory_order_relaxed), body->load (std::memory_order_relaxed),
                      presence->load (std::memory_order_relaxed), air->load (std::memory_order_relaxed) };
        p.speed = static_cast<Speed> (juce::jlimit (0, 2, juce::roundToInt (speed->load (std::memory_order_relaxed))));
        p.speedFine = speedFine->load (std::memory_order_relaxed);
        p.quality = static_cast<Quality> (juce::jlimit (0, 2, juce::roundToInt (quality->load (std::memory_order_relaxed))));
        p.mix = mix->load (std::memory_order_relaxed);
        p.outputDb = output->load (std::memory_order_relaxed);
        return p;
    }
} // namespace unfurl
