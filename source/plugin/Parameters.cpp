#include "Parameters.h"

#include <cmath>

namespace unfurl
{
    namespace
    {
        using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;
        using Float = juce::AudioParameterFloat;
        using Choice = juce::AudioParameterChoice;
        using Attributes = juce::AudioParameterFloatAttributes;

        // Audio Unit version hints (juce::ParameterID's second argument). Logic Pro and
        // GarageBand keep AU automation by a parameter's place in the list JUCE gives them,
        // which is sorted by hint and then by a hash of the ID, so a parameter added later
        // needs a hint above every earlier one or it moves some of them (StateTests checks the
        // order). VST3, CLAP and the saved state go by the ID and ignore the hint.
        // 1: every parameter up to Stereo link. 2: Full mix target. 3: Look-ahead. Whatever is
        // added next: 4. Hint 1 keeps the order every build since Stereo link gave; builds before
        // it had other orders, and which of them to keep is Simon's call (docs/SCORECARD.md), not
        // a change to make here unasked.
        constexpr int version = 1;
        constexpr int versionFullMix = 2;
        constexpr int versionLookAhead = 3;

        juce::String percent (float value, int) { return juce::String (juce::roundToInt (value * 100.0f)) + " %"; }
        float fromPercent (const juce::String& text) { return text.retainCharacters ("-0123456789.").getFloatValue() / 100.0f; }

        juce::String decibels (float value, int)
        {
            // Signed by what the text shows, so it reads back the same ("0.0 dB", never "-0.0").
            const auto shown = std::round (value * 10.0f) / 10.0f;
            if (shown == 0.0f)
                return "0.0 dB";
            return (shown > 0.0f ? "+" : "") + juce::String (shown, 1) + " dB";
        }

        float fromDecibels (const juce::String& text) { return text.retainCharacters ("-+0123456789.").getFloatValue(); }

        juce::String hertz (float value, int)
        {
            // Units and decimals chosen by what the text will show, so it reads back the same.
            if (juce::roundToInt (value) < 1000)
                return juce::String (juce::roundToInt (value)) + " Hz";
            const auto tenThousand = juce::roundToInt (value / 100.0f) >= 100;
            return juce::String (value / 1000.0f, tenThousand ? 1 : 2) + " kHz";
        }

        float fromHertz (const juce::String& text)
        {
            const auto v = text.retainCharacters ("0123456789.").getFloatValue();
            return text.containsIgnoreCase ("k") ? v * 1000.0f : v;
        }

        std::unique_ptr<Float> frequencyParameter (const char* id, const juce::String& name, float minimum, float maximum, float defaultValue)
        {
            // Logarithmic: equal travel per octave.
            juce::NormalisableRange<float> range (minimum, maximum,
                [] (float lo, float hi, float t) { return lo * std::pow (hi / lo, t); },
                [] (float lo, float hi, float v) { return std::log (v / lo) / std::log (hi / lo); });
            return std::make_unique<Float> (juce::ParameterID { id, version }, name, range, defaultValue,
                                            Attributes().withStringFromValueFunction (hertz).withValueFromStringFunction (fromHertz));
        }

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
                                            Attributes().withStringFromValueFunction (decibels).withValueFromStringFunction (fromDecibels));
        }
    }

    float normalisedFromSaved (const juce::RangedAudioParameter& parameter, const juce::var& saved)
    {
        const auto value = static_cast<double> (saved);
        if (! std::isfinite (value))
            return legacyNormalised (parameter);

        const auto& range = parameter.getNormalisableRange();
        const auto clamped = juce::jlimit (range.start, range.end, static_cast<float> (value));
        return juce::jlimit (0.0f, 1.0f, parameter.convertTo0to1 (clamped));
    }

    float normalisedFromTree (const juce::RangedAudioParameter& parameter, const juce::ValueTree& tree)
    {
        const auto child = tree.getChildWithProperty ("id", parameter.getParameterID());
        if (child.isValid() && child.hasProperty ("value"))
            return normalisedFromSaved (parameter, child.getProperty ("value"));
        return legacyNormalised (parameter);
    }

    float legacyNormalised (const juce::RangedAudioParameter& parameter)
    {
        // On by default since PR #31 (after beta build 29); off (0) in every session saved before.
        for (const auto* id : { ids::steadyLevel, ids::longTermMatch, ids::fullReach, ids::preciseMatch, ids::bandFit, ids::clean })
            if (parameter.getParameterID() == id)
                return 0.0f;

        return parameter.getDefaultValue();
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
        layout.add (std::make_unique<Float> (juce::ParameterID { ids::squash, version }, "Squash",
                                             juce::NormalisableRange<float> (0.0f, Squash::maxRangeDb), 0.0f,
                                             Attributes().withStringFromValueFunction ([] (float v, int) {
                                                 // Off whenever the text would read 0.0 dB, so text round-trips.
                                                 return v < 0.05f ? juce::String ("Off") : juce::String (v, 1) + " dB";
                                             }).withValueFromStringFunction (fromDecibels)));
        layout.add (std::make_unique<Float> (juce::ParameterID { ids::squashCharacter, version }, "Squash character",
                                             juce::NormalisableRange<float> (0.0f, 1.0f), 0.5f,
                                             Attributes().withStringFromValueFunction ([] (float v, int) {
                                                 // Named whenever the text would read 0 or 100 %, so text round-trips.
                                                 const auto shown = juce::roundToInt (v * 100.0f);
                                                 if (shown <= 0) return juce::String ("Gentle");
                                                 if (shown >= 100) return juce::String ("Firm");
                                                 return juce::String (shown) + " %";
                                             }).withValueFromStringFunction ([] (const juce::String& t) {
                                                 if (t.containsIgnoreCase ("gentle")) return 0.0f;
                                                 if (t.containsIgnoreCase ("firm")) return 1.0f;
                                                 return fromPercent (t);
                                             })));
        layout.add (std::make_unique<Float> (juce::ParameterID { ids::colour, version }, "Colour",
                                             juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                                             Attributes().withStringFromValueFunction ([] (float v, int) {
                                                 return juce::roundToInt (v * 100.0f) <= 0 ? juce::String ("Off") : percent (v, 0);
                                             }).withValueFromStringFunction ([] (const juce::String& t) {
                                                 return t.containsIgnoreCase ("off") ? 0.0f : fromPercent (t);
                                             })));
        layout.add (std::make_unique<Choice> (juce::ParameterID { ids::speed, version }, "Speed",
                                              juce::StringArray { "Fast", "Medium", "Slow" }, 1));
        layout.add (std::make_unique<Float> (juce::ParameterID { ids::speedFine, version }, "Speed fine",
                                             juce::NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                                             Attributes().withStringFromValueFunction ([] (float v, int) {
                                                 const auto shown = juce::roundToInt (v * 100.0f);
                                                 return (shown > 0 ? "+" : "") + juce::String (shown) + " %";
                                             }).withValueFromStringFunction (fromPercent)));
        // Not automatable: a new quality changes the latency, which hosts take by stopping
        // and restarting the plug-in.
        layout.add (std::make_unique<Choice> (juce::ParameterID { ids::quality, version }, "Quality",
                                              juce::StringArray { "Low latency", "Normal", "High" }, 1,
                                              juce::AudioParameterChoiceAttributes().withAutomatable (false)));
        layout.add (std::make_unique<Choice> (juce::ParameterID { ids::stereo, version }, "Stereo",
                                              juce::StringArray { "Linked", "Left/Right", "Mid/Side", "Mid only", "Side only" }, 0));
        layout.add (frequencyParameter (ids::focusLow, "Focus low", 20.0f, 2000.0f, 20.0f));
        layout.add (frequencyParameter (ids::focusHigh, "Focus high", 500.0f, 20000.0f, 20000.0f));
        layout.add (percentParameter (ids::mix, "Mix", 1.0f));
        layout.add (decibelParameter (ids::output, "Output", -24.0f, 24.0f, 0.0f));
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::autoGain, version }, "Auto gain", false));
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::delta, version }, "Delta", false));
        // Added after the first beta. Steady level, Long-term match (with Full reach, Precise
        // and Band fit) and Clean are on in new instances; a session that doesn't mention
        // them plays them off, as it did (legacyNormalised).
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::steadyLevel, version }, "Steady level", true));
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::longTermMatch, version }, "Long-term match", true));
        // Universal is the one target every earlier session used. Append new profiles at the
        // end only (TargetProfile's values are saved).
        layout.add (std::make_unique<Choice> (juce::ParameterID { ids::targetProfile, version }, "Target",
                                              juce::StringArray { "Universal", "Vocal", "Bass" }, 0));
        // Linear is how Normal and High played before; Low latency ignores it.
        layout.add (std::make_unique<Choice> (juce::ParameterID { ids::phase, version }, "Phase",
                                              juce::StringArray { "Linear", "Minimum" }, 0));
        // Refines Long-term match; does nothing without it.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::fullReach, version }, "Full reach", true));
        // Off is the Target choice, as before. A switch rather than a fourth Target choice, so
        // the Target parameter's steps (and any automation of it) stay as they were.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::useCaptured, version }, "Captured target", false));
        // Off analyses the input, as before; on with nothing routed to the sidechain input
        // (or the host offering none) analyses the input too.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::sidechain, version }, "Sidechain", false));
        // Refines Long-term match; does nothing without it.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::preciseMatch, version }, "Precise match", true));
        // Refines Long-term match; does nothing without it.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::bandFit, version }, "Band fit", true));
        // Low latency ignores it.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::clean, version }, "Clean", true));
        // Off is the Target choice, as before. A switch rather than a fourth Target choice, so
        // the Target parameter's steps (and any automation of it) stay as they were; the
        // editor shows it as Drums in the Target menu. Captured target, when on, wins.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::drumsTarget, version }, "Drums target", false));
        // Left/Right and Mid/Side only. 0 % keeps each channel's gains its own, as before;
        // 100 % gives both channels the same gains.
        layout.add (percentParameter (ids::stereoLink, "Stereo link", 0.0f));
        // Off is the Target choice, as before. Like Drums target, a switch rather than another
        // Target choice, so the Target parameter's steps (and any automation of it) stay as they
        // were; the editor shows it as Full mix in the Target menu (not "Mix", which is the
        // dry/wet control). Captured target and Drums target, when on, win. Added last, and
        // with a higher AU version hint, so no existing parameter's ID, range or AU position
        // changes and none of the plug-in's own parameters moves in any format's list. In VST3,
        // JUCE's own Bypass and Program parameters come after the plug-in's and move down a
        // place; hosts key them by their fixed IDs, so their automation is unaffected.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::mixTarget, versionFullMix }, "Full mix target", false));
        // On is how every earlier build played: Normal and High apply each frame's gains to that
        // frame. Off, they apply them one frame (four hops) later, so the EQ never moves ahead
        // of what it reacts to; the latency is the same. Low latency ignores it. Added last, and
        // with a higher AU version hint, as Full mix target is above (the same holds, VST3's
        // Bypass and Program included); on by default, so a session or preset that doesn't
        // mention it plays as it did.
        layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::lookAhead, versionLookAhead }, "Look-ahead", true));
        return layout;
    }

    ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& state)
        : amount (state.getRawParameterValue (ids::amount)),
          weight (state.getRawParameterValue (ids::weight)),
          body (state.getRawParameterValue (ids::body)),
          presence (state.getRawParameterValue (ids::presence)),
          air (state.getRawParameterValue (ids::air)),
          squash (state.getRawParameterValue (ids::squash)),
          squashCharacter (state.getRawParameterValue (ids::squashCharacter)),
          colour (state.getRawParameterValue (ids::colour)),
          speed (state.getRawParameterValue (ids::speed)),
          speedFine (state.getRawParameterValue (ids::speedFine)),
          quality (state.getRawParameterValue (ids::quality)),
          stereo (state.getRawParameterValue (ids::stereo)),
          focusLow (state.getRawParameterValue (ids::focusLow)),
          focusHigh (state.getRawParameterValue (ids::focusHigh)),
          mix (state.getRawParameterValue (ids::mix)),
          output (state.getRawParameterValue (ids::output)),
          autoGain (state.getRawParameterValue (ids::autoGain)),
          delta (state.getRawParameterValue (ids::delta)),
          steadyLevel (state.getRawParameterValue (ids::steadyLevel)),
          longTermMatch (state.getRawParameterValue (ids::longTermMatch)),
          targetProfile (state.getRawParameterValue (ids::targetProfile)),
          phase (state.getRawParameterValue (ids::phase)),
          fullReach (state.getRawParameterValue (ids::fullReach)),
          useCaptured (state.getRawParameterValue (ids::useCaptured)),
          sidechain (state.getRawParameterValue (ids::sidechain)),
          preciseMatch (state.getRawParameterValue (ids::preciseMatch)),
          bandFit (state.getRawParameterValue (ids::bandFit)),
          clean (state.getRawParameterValue (ids::clean)),
          drumsTarget (state.getRawParameterValue (ids::drumsTarget)),
          stereoLink (state.getRawParameterValue (ids::stereoLink)),
          mixTarget (state.getRawParameterValue (ids::mixTarget)),
          lookAhead (state.getRawParameterValue (ids::lookAhead))
    {
    }

    ToneShaperParameters ParameterReader::read() const noexcept
    {
        ToneShaperParameters p;
        p.amount = amount->load (std::memory_order_relaxed);
        p.handles = { weight->load (std::memory_order_relaxed), body->load (std::memory_order_relaxed),
                      presence->load (std::memory_order_relaxed), air->load (std::memory_order_relaxed) };
        p.squashDb = squash->load (std::memory_order_relaxed);
        p.squashCharacter = squashCharacter->load (std::memory_order_relaxed);
        p.colour = colour->load (std::memory_order_relaxed);
        p.speed = static_cast<Speed> (juce::jlimit (0, 2, juce::roundToInt (speed->load (std::memory_order_relaxed))));
        p.speedFine = speedFine->load (std::memory_order_relaxed);
        p.quality = static_cast<Quality> (juce::jlimit (0, 2, juce::roundToInt (quality->load (std::memory_order_relaxed))));
        p.stereo = static_cast<StereoMode> (juce::jlimit (0, 4, juce::roundToInt (stereo->load (std::memory_order_relaxed))));
        p.focusLowHz = focusLow->load (std::memory_order_relaxed);
        p.focusHighHz = std::max (focusHigh->load (std::memory_order_relaxed), p.focusLowHz * 1.5f);
        p.mix = mix->load (std::memory_order_relaxed);
        p.outputDb = output->load (std::memory_order_relaxed);
        p.autoGain = autoGain->load (std::memory_order_relaxed) > 0.5f;
        p.delta = delta->load (std::memory_order_relaxed) > 0.5f;
        p.steadyLevel = steadyLevel->load (std::memory_order_relaxed) > 0.5f;
        p.longTermMatch = longTermMatch->load (std::memory_order_relaxed) > 0.5f;
        p.profile = static_cast<TargetProfile> (juce::jlimit (0, numTargetProfiles - 1, juce::roundToInt (targetProfile->load (std::memory_order_relaxed))));
        p.phase = phase->load (std::memory_order_relaxed) > 0.5f ? Phase::minimum : Phase::linear;
        p.fullReach = fullReach->load (std::memory_order_relaxed) > 0.5f;
        p.preciseMatch = preciseMatch->load (std::memory_order_relaxed) > 0.5f;
        p.bandFit = bandFit->load (std::memory_order_relaxed) > 0.5f;
        p.clean = clean->load (std::memory_order_relaxed) > 0.5f;
        p.lookAhead = lookAhead->load (std::memory_order_relaxed) > 0.5f;
        p.sidechain = sidechain->load (std::memory_order_relaxed) > 0.5f;
        p.stereoLink = stereoLink->load (std::memory_order_relaxed);
        // Captured > Drums > Full mix > the Target choice.
        if (mixTarget->load (std::memory_order_relaxed) > 0.5f)
            p.profile = TargetProfile::mix;
        if (drumsTarget->load (std::memory_order_relaxed) > 0.5f)
            p.profile = TargetProfile::drums;
        if (useCaptured->load (std::memory_order_relaxed) > 0.5f)
            p.profile = TargetProfile::captured;
        return p;
    }
} // namespace unfurl
