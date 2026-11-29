# Aemon Rack. AGPL-3.0-or-later.
# Every stage is one of our plugins, run as code (AEMON_INSIDE_RACK leaves out their entry points).
set(AEMON_RACK_MODULES AemonUtilityCode AemonTuneCode AemonRiderCode AemonEqCode AemonDeessCode AemonCompCode AemonMbCode AemonSatCode AemonTransCode AemonLowCode AemonImagerCode AemonDelCode AemonRevCode AemonClipCode AemonLimCode)
set_property(GLOBAL PROPERTY AEMON_RACK_MODULES ${AEMON_RACK_MODULES})

add_library(AemonRackCode INTERFACE)
target_sources(AemonRackCode INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/RackProcessor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/RackEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/RackStages.cpp)
target_include_directories(AemonRackCode INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/Source ${CMAKE_SOURCE_DIR}/shared/aemon_core/dsp)
target_compile_definitions(AemonRackCode INTERFACE
    AEMON_VERSION="${PROJECT_VERSION}"
    AEMON_INSIDE_RACK=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)
target_link_libraries(AemonRackCode INTERFACE
    ${AEMON_RACK_MODULES}
    aemon_core
    AemonFonts
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_extra)

juce_add_plugin(AemonRack
    PRODUCT_NAME "Aemon Rack"
    COMPANY_NAME "Aemon"
    COMPANY_WEBSITE "https://github.com/aemon-audio/aemon"
    BUNDLE_ID org.aemon.rack
    PLUGIN_MANUFACTURER_CODE Aemn
    PLUGIN_CODE AeRk
    VERSION ${PROJECT_VERSION}
    FORMATS ${AEMON_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES Fx
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_link_libraries(AemonRack
    PRIVATE
        AemonRackCode
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
