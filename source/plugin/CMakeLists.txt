set(UNFURL_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND UNFURL_FORMATS AU)
endif()

# Which build this is, so testers' reports can be told apart while the version stays the
# same between beta drops. CI numbers each run (GITHUB_RUN_NUMBER); a local build has none.
set(UNFURL_BUILD_NUMBER "$ENV{GITHUB_RUN_NUMBER}" CACHE STRING "Build number (CI run), empty for a local build")
if(NOT UNFURL_BUILD_NUMBER MATCHES "^[0-9]*$")
    message(FATAL_ERROR "UNFURL_BUILD_NUMBER must be a whole number, not ${UNFURL_BUILD_NUMBER}")
endif()
if(UNFURL_BUILD_NUMBER)
    set(unfurlBundleVersion BUILD_VERSION "${UNFURL_BUILD_NUMBER}")
endif()

juce_add_plugin(Unfurl
    PRODUCT_NAME "Unfurl"
    COMPANY_NAME "Unfurl"
    BUNDLE_ID "com.unfurl.unfurl"
    PLUGIN_MANUFACTURER_CODE Unfu
    PLUGIN_CODE Unf1
    FORMATS ${UNFURL_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Unfurl shapes the tone of your audio input."
    VST3_CATEGORIES Fx EQ Dynamics
    AU_MAIN_TYPE kAudioUnitType_Effect
    ${unfurlBundleVersion}
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(Unfurl PRIVATE
    LookAndFeel.cpp
    Parameters.cpp
    PluginEditor.cpp
    PluginProcessor.cpp
    PresetManager.cpp
    SpectrumDisplay.cpp)

target_compile_definitions(Unfurl PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Unfurl
    PRIVATE
        unfurl_engine
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(UNFURL_BUILD_CLAP)
    clap_juce_extensions_plugin(TARGET Unfurl
        CLAP_ID "com.unfurl.unfurl"
        CLAP_FEATURES audio-effect equalizer compressor stereo mono)
endif()

# Every macOS bundle signed (ad hoc until there is a Developer ID). JUCE signs only the
# VST3, and before it writes the VST3's moduleinfo.json, which breaks that seal; the Audio
# Unit, CLAP and app it leaves unsigned. Signed again here, last, wherever the signature
# doesn't check out.
if(APPLE)
    foreach(format IN ITEMS VST3 AU CLAP Standalone)
        if(TARGET Unfurl_${format})
            add_custom_command(TARGET Unfurl_${format} POST_BUILD
                COMMAND sh -c "codesign --verify \"$0\" 2>/dev/null || codesign --force --sign - \"$0\"" "$<TARGET_BUNDLE_DIR:Unfurl_${format}>"
                VERBATIM)
        endif()
    endforeach()
endif()
