cmake_minimum_required(VERSION 3.22)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" rigloom_version LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
project(RigLoom VERSION ${rigloom_version} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.8 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
FetchContent_Declare(ebumeter
    URL https://codeload.github.com/jiixyj/libebur128/tar.gz/refs/tags/v1.2.6
    URL_HASH SHA256=baa7fc293a3d4651e244d8022ad03ab797ca3c2ad8442c43199afe8059faa613
    SOURCE_SUBDIR headers_only)
FetchContent_MakeAvailable(ebumeter)
# libebur128 v1.2.6 rewrites shared gating tables on every init. Initialize all
# of them under the existing meter-init lock so later audio reads are read-only.
file(READ "${ebumeter_SOURCE_DIR}/ebur128/ebur128.c" ebu_source)
string(REPLACE
[=[  /* initialize static constants */
  relative_gate_factor = pow(10.0, relative_gate / 10.0);
  minus_twenty_decibels = pow(10.0, -20.0 / 10.0);
  histogram_energy_boundaries[0] = pow(10.0, (-70.0 + 0.691) / 10.0);
  if (st->d->use_histogram) {]=]
[=[  static int tables_ready = 0;
  if (!tables_ready) {
    tables_ready = 1;
    relative_gate_factor = pow(10.0, relative_gate / 10.0);
    minus_twenty_decibels = pow(10.0, -20.0 / 10.0);
    histogram_energy_boundaries[0] = pow(10.0, (-70.0 + 0.691) / 10.0);]=]
    ebu_patched_source "${ebu_source}")
if(ebu_patched_source STREQUAL ebu_source)
    message(FATAL_ERROR "Could not apply the pinned libebur128 initialization patch.")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/rigloom_ebur128.c" CONTENT "@ebu_patched_source@" @ONLY)
if(NOT VST2_SDK)
    FetchContent_Declare(fst GIT_REPOSITORY https://git.iem.at/zmoelnig/FST.git
        GIT_TAG 647af068765b75867e3a28b4dd8991ab9ed47f7c SOURCE_SUBDIR headers_only)
    FetchContent_MakeAvailable(fst)
    set(VST2_SDK "${CMAKE_BINARY_DIR}/legacy-headers")
    file(COPY "${fst_SOURCE_DIR}/fst/" DESTINATION "${VST2_SDK}/pluginterfaces/vst2.x")
    # JUCE sizes allocations with sizeof. Use the fixed inline storage of the
    # 2.4 ABI for the buffers that FST describes as flexible arrays.
    set(fst_header "${VST2_SDK}/pluginterfaces/vst2.x/fst.h")
    file(READ "${fst_header}" fst_content)
    string(REPLACE "char keyName[];" "char keyName[64]; char reserved[8];" fst_content "${fst_content}")
    string(REPLACE "t_fstSpeakerProperties speakers[];" "t_fstSpeakerProperties speakers[8];" fst_content "${fst_content}")
    string(REPLACE "t_fstEvent*events[];" "t_fstEvent*events[2];" fst_content "${fst_content}")
    string(REPLACE "char shortLabel[8];" "char shortLabel[8]; char reserved[48];" fst_content "${fst_content}")
    string(REPLACE "FST_FLAG_UNKNOWN(PinIsActive)" "FST_FLAG(PinIsActive, 0)" fst_content "${fst_content}")
    string(REPLACE "FST_FLAG_UNKNOWN(PinIsStereo)" "FST_FLAG(PinIsStereo, 1)" fst_content "${fst_content}")
    string(REPLACE "FST_FLAG_UNKNOWN(PinUseSpeaker)" "FST_FLAG(PinUseSpeaker, 2)" fst_content "${fst_content}")
    file(WRITE "${fst_header}" "${fst_content}")
endif()
juce_set_vst2_sdk_path("${VST2_SDK}")

add_library(SnapshotEngine SHARED native/Bridge.cpp native/Chain.cpp)
target_link_libraries(SnapshotEngine PRIVATE comctl32)
set(vst3_sdk "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/VST3_SDK")
target_include_directories(SnapshotEngine PRIVATE "${vst3_sdk}")
target_sources(SnapshotEngine PRIVATE native/DeclaredTypes.cpp
    "${vst3_sdk}/public.sdk/source/vst/hosting/module.cpp"
    "${vst3_sdk}/public.sdk/source/vst/hosting/module_win32.cpp")
juce_add_plugin(SnapshotRecall COMPANY_NAME "Meidios" BUNDLE_ID "audio.vspst.recall"
    PLUGIN_MANUFACTURER_CODE Vspt PLUGIN_CODE VsRc FORMATS VST3 PRODUCT_NAME "RigLoom"
    NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT TRUE COPY_PLUGIN_AFTER_BUILD FALSE VST3_CATEGORIES Fx)
if(WIN32)
    # JUCE 8.0.8 omits the product metadata dependency from its Windows resource rule.
    get_target_property(bridge_generated_dir SnapshotRecall JUCE_GENERATED_SOURCES_DIRECTORY)
    get_target_property(bridge_info SnapshotRecall JUCE_INFO_FILE)
    add_custom_command(OUTPUT "${bridge_generated_dir}/SnapshotRecall_resources.rc" APPEND DEPENDS "${bridge_info}")
endif()
target_sources(SnapshotRecall PRIVATE native/Recall.cpp native/ResizeBackdrop.cpp native/EmbeddedEditor.cpp native/Bridge.cpp native/PresetLibrary.cpp native/PresetBrowser.cpp native/Chain.cpp)
target_compile_definitions(SnapshotRecall PRIVATE RIGLOOM_HOSTED=1)
target_link_libraries(SnapshotRecall PRIVATE comctl32 dwmapi uxtheme)
# Earlier Bridge versions used JUCE's wrapper-owned Bypass. Keep its public 'byps'
# ID and its private state field when binding that same switch to our editor.
set(vst3_client "${juce_SOURCE_DIR}/modules/juce_audio_plugin_client/juce_audio_plugin_client_VST3.cpp")
file(READ "${vst3_client}" bridge_client)
string(REPLACE "if (vst3WrapperProvidedBypassParam)"
               "if (vst3WrapperProvidedBypassParam || LegacyAudioParameter::getParamID (juceParam, false) == \"byps\")"
               bridge_client "${bridge_client}")
string(REPLACE "if (pluginInstance->getBypassParameter() == nullptr)\n        {"
               "if (comPluginInstance->getBypassParameter() != nullptr)\n        {" bridge_client "${bridge_client}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${vst3_client}")
# Refresh the controller cache on snapshot changes without recording preset loads as user edits.
string(REPLACE "return anyUpdated;" "return Vst::Parameter::setNormalized (param.getValue()) || anyUpdated;" bridge_client "${bridge_client}")
string(REPLACE "flags |= Vst::kParamTitlesChanged;" "flags |= Vst::kParamTitlesChanged | Vst::kParamValuesChanged;" bridge_client "${bridge_client}")
# JUCE 8.0.8's VST3 view reads a fixed outer ratio directly, bypassing checkBounds.
# Pass resize proposals through the panel's bordered constrainer in logical editor units.
set(panel_constraint_anchor "auto aspectRatio = (float) constrainer->getFixedAspectRatio();")
string(REPLACE "${panel_constraint_anchor}" [=[auto aspectRatio = (float) constrainer->getFixedAspectRatio();
                        if (auto* bordered = dynamic_cast<BorderedComponentBoundsConstrainer*> (constrainer))
                        {
                            auto next = editorBounds.withZeroOrigin().toNearestInt();
                            const auto old = editor->getLocalBounds();
                            bordered->checkBounds (next, old, old, false, false,
                                                   next.getHeight() != old.getHeight(), next.getWidth() != old.getWidth());
                            width = (float) next.getWidth();
                            height = (float) next.getHeight();
                        }]=] bridge_client "${bridge_client}")
# When the host supplies positioned bounds, a left-edge resize keeps the right edge fixed.
string(REPLACE "std::optional<ViewRect> lastReportedSize;"
    "std::optional<ViewRect> lastReportedSize, lastHostBounds;" bridge_client "${bridge_client}")
string(REPLACE "rect = roundToViewRect (convertFromHostBounds (*newSize));"
    "lastHostBounds = *newSize;\n            rect = roundToViewRect (convertFromHostBounds (*newSize));" bridge_client "${bridge_client}")
string(REPLACE "component = nullptr;\n                lastReportedSize.reset();"
    "component = nullptr;\n                lastReportedSize.reset();\n                lastHostBounds.reset();" bridge_client "${bridge_client}")
string(REPLACE [=[*rectToCheck = convertToHostBounds (clientBounds.withWidth (constrainedRect.getWidth())
                                                                        .withHeight (constrainedRect.getHeight()));]=]
    [=[auto adjusted = convertToHostBounds (clientBounds.withWidth (constrainedRect.getWidth())
                                                                        .withHeight (constrainedRect.getHeight()));
                        const auto previous = lastHostBounds.value_or (convertToHostBounds (component->getSizeToContainChild().toFloat()));
                        const bool stretchingLeft = rectToCheck->left != previous.left && rectToCheck->right == previous.right;
                        const auto adjustedWidth = adjusted.getWidth();
                        if (stretchingLeft)
                        {
                            adjusted.right = rectToCheck->right;
                            adjusted.left = adjusted.right - adjustedWidth;
                        }
                        *rectToCheck = adjusted;]=] bridge_client "${bridge_client}")
set(compatible_client "${CMAKE_CURRENT_BINARY_DIR}/RigLoomVST3Client.cpp")
# Live can expose the new host area synchronously inside resizeView. Size our child
# first and honor the host's final onSize even inside the resizeView callback.
string(REPLACE "component->setSize (rect.getWidth(), rect.getHeight());"
    "component->applyHostSize (rect.getWidth(), rect.getHeight());" bridge_client "${bridge_client}")
string(REPLACE "void createEditor (AudioProcessor& plugin)" [=[void applyHostSize (int width, int height)
            {
                const ScopedValueSetter<bool> accept (resizingParent, false);
                setSize (width, height);
                if (pluginEditor != nullptr && getSizeToContainChild() != getLocalBounds())
                    resized();
            }

            void createEditor (AudioProcessor& plugin)]=] bridge_client "${bridge_client}")
string(REPLACE "owner.plugFrame->resizeView (&owner, &newSize);" [=[const auto previous = getLocalBounds();
                            const bool live = detail::PluginUtilities::getHostType().isAbletonLive();
                            if (live)
                                setBounds (editorBounds.withZeroOrigin());
                            const auto accepted = owner.plugFrame->resizeView (&owner, &newSize);
                            if (live && accepted != kResultTrue)
                                applyHostSize (previous.getWidth(), previous.getHeight());]=] bridge_client "${bridge_client}")
string(REPLACE "host.isWavelab() || host.isAbletonLive() || host.isBitwigStudio()"
    "host.isWavelab() || host.isBitwigStudio()" bridge_client "${bridge_client}")
string(REPLACE "g.fillAll (Colours::black);" "g.fillAll (pluginEditor != nullptr ? pluginEditor->findColour (ResizableWindow::backgroundColourId) : Colours::darkgrey);" bridge_client "${bridge_client}")
# Both DAW track types share the editor and DSP, while keeping their published class IDs.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/native/InstrumentFactory.inc" instrument_factory)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/native/InstrumentFactory.inc")
string(REPLACE "static const ClassEntry classEntries[]" "${instrument_factory}\n        static const ClassEntry classEntries[]" bridge_client "${bridge_client}")
string(REPLACE "ClassEntry { controllerClass," "makeInstrumentEntry(), makeInstrumentControllerEntry(),\n            ClassEntry { controllerClass," bridge_client "${bridge_client}")
string(REPLACE "tresult PLUGIN_API getControllerClassId" "const bool instrumentClassID = ::rigLoomInstrument;\n    tresult PLUGIN_API getControllerClassId" bridge_client "${bridge_client}")
string(REPLACE "memcpy (classID, JuceVST3EditController::iid, sizeof (TUID));" "if (instrumentClassID) { const FUID id (0xABCDEF01, 0x1234ABCD, 0x56737074, 0x5267496E); id.toTUID (classID); } else memcpy (classID, JuceVST3EditController::iid, sizeof (TUID));" bridge_client "${bridge_client}")
string(PREPEND bridge_client "extern thread_local bool rigLoomInstrument;\n")
file(CONFIGURE OUTPUT "${compatible_client}" CONTENT "@bridge_client@" @ONLY)
set_source_files_properties("${vst3_client}" PROPERTIES HEADER_FILE_ONLY TRUE)
target_sources(SnapshotRecall_VST3 PRIVATE "${compatible_client}")

set(plaits_source "${CMAKE_CURRENT_SOURCE_DIR}/third_party/plaits-dsp")
file(GLOB_RECURSE plaits_engines CONFIGURE_DEPENDS "${plaits_source}/plaits/dsp/*.cc")
add_library(RigLoomPlaits STATIC ${plaits_engines}
    "${plaits_source}/plaits/resources.cc" "${plaits_source}/stmlib/dsp/units.cc" "${plaits_source}/stmlib/utils/random.cc")
target_include_directories(RigLoomPlaits SYSTEM PUBLIC "${plaits_source}")
target_compile_definitions(RigLoomPlaits PRIVATE TEST RIGLOOM_PLAITS_DESKTOP _USE_MATH_DEFINES)
target_compile_options(RigLoomPlaits PRIVATE /utf-8 /bigobj)
set_source_files_properties(native/MacroOscillator.cpp PROPERTIES COMPILE_DEFINITIONS "TEST;RIGLOOM_PLAITS_DESKTOP")

set(msfa_source "${CMAKE_CURRENT_SOURCE_DIR}/third_party/msfa-dx7")
add_library(RigLoomDX7 STATIC
    "${msfa_source}/dx7note.cc" "${msfa_source}/env.cc" "${msfa_source}/exp2.cc"
    "${msfa_source}/fm_core.cc" "${msfa_source}/fm_op_kernel.cc" "${msfa_source}/freqlut.cc"
    "${msfa_source}/lfo.cc" "${msfa_source}/patch.cc" "${msfa_source}/pitchenv.cc" "${msfa_source}/sin.cc")
target_include_directories(RigLoomDX7 SYSTEM PUBLIC "${msfa_source}")
target_compile_definitions(RigLoomDX7 PRIVATE _USE_MATH_DEFINES)
target_compile_options(RigLoomDX7 PRIVATE /utf-8)

set(cistern_scans pantheon hintze leake oldchurch undercroft bartless stourton mosque salt)
list(TRANSFORM cistern_scans PREPEND "third_party/cistern-spaces/")
list(TRANSFORM cistern_scans APPEND ".bin")
juce_add_binary_data(RigLoomRooms NAMESPACE RigLoomRoomData HEADER_NAME RigLoomRoomData.h SOURCES ${cistern_scans})

set(texture_source "${CMAKE_CURRENT_SOURCE_DIR}/third_party/texture-dsp")
file(GLOB texture_processors CONFIGURE_DEPENDS
    "${texture_source}/clouds/dsp/*.cc" "${texture_source}/clouds/dsp/pvoc/*.cc"
    "${texture_source}/supercell/dsp/*.cc" "${texture_source}/supercell/dsp/pvoc/*.cc")
add_library(RigLoomTextureDSP STATIC ${texture_processors}
    "${texture_source}/clouds/resources.cc" "${texture_source}/supercell/resources.cc"
    "${texture_source}/stmlib/dsp/atan.cc" "${texture_source}/stmlib/dsp/units.cc"
    "${texture_source}/stmlib/utils/random.cc")
target_include_directories(RigLoomTextureDSP SYSTEM PUBLIC "${texture_source}")
target_compile_definitions(RigLoomTextureDSP PRIVATE TEST _USE_MATH_DEFINES)
target_compile_options(RigLoomTextureDSP PRIVATE /utf-8)
set_source_files_properties(native/TextureEffects.cpp PROPERTIES COMPILE_DEFINITIONS TEST)

foreach(target SnapshotEngine SnapshotRecall)
    target_sources(${target} PRIVATE native/OperatorSynth.cpp)
    target_sources(${target} PRIVATE native/ImageScanner.cpp)
    target_link_libraries(${target} PRIVATE windowscodecs)
    target_sources(${target} PRIVATE native/PatchModules.cpp native/HarmonicBand.cpp native/RoomGeometry.cpp
        native/SpatialEcho.cpp native/StringVoice.cpp native/ControlSequencers.cpp native/Strata.cpp native/Arpeggiator.cpp
        native/TextureEffects.cpp native/Ametista.cpp native/SpectralCompressor.cpp
        native/OttDynamics.cpp native/ClassicDynamics.cpp native/PassiveEq.cpp native/LookaheadLimiter.cpp)
    target_sources(${target} PRIVATE native/Routing.cpp native/AudioUtility.cpp native/MultimodeFilter.cpp native/PhaseDispersion.cpp native/StereoDelay.cpp native/StereoReverb.cpp native/ParametricEQ.cpp native/Saturator.cpp native/Sampler.cpp native/AnalogOscillator.cpp native/MacroOscillator.cpp native/Scanner.cpp native/AltWarper.cpp native/Modulation.cpp native/Analysis.cpp "${CMAKE_BINARY_DIR}/rigloom_ebur128.c")
    target_include_directories(${target} PRIVATE "${ebumeter_SOURCE_DIR}/ebur128" "${ebumeter_SOURCE_DIR}/ebur128/queue")
    target_compile_definitions(${target} PRIVATE _USE_MATH_DEFINES)
    target_compile_definitions(${target} PUBLIC JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_REPORT_APP_USAGE=0)
    if(VST2_SDK)
        target_compile_definitions(${target} PUBLIC JUCE_PLUGINHOST_VST=1)
        target_include_directories(${target} PRIVATE "${VST2_SDK}")
    endif()
    target_compile_options(${target} PRIVATE /utf-8 /bigobj)
    target_link_libraries(${target} PRIVATE RigLoomPlaits RigLoomDX7 RigLoomRooms RigLoomTextureDSP juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography icu)
endforeach()

juce_add_binary_data(SnapshotTheme SOURCES desktop/ui/theme.json desktop/ui/icons/power.svg
    desktop/ui/icons/play.svg desktop/ui/icons/camera.svg desktop/ui/icons/ellipsis.svg desktop/ui/icons/undo-2.svg desktop/ui/icons/redo-2.svg
    desktop/ui/icons/star.svg desktop/ui/icons/star-filled.svg desktop/ui/icons/save.svg desktop/ui/icons/library.svg
    desktop/ui/surface-art.js native/surface-svg.js)
target_link_libraries(SnapshotRecall PRIVATE SnapshotTheme juce::juce_javascript)

set(panel_fonts_dir "${CMAKE_CURRENT_SOURCE_DIR}/desktop/ui/fonts")
set(panel_fonts Inter-Regular.ttf Inter-SemiBold.ttf NotoSansSC.ttf Inter-OFL.txt Noto-OFL.txt)
list(TRANSFORM panel_fonts PREPEND "${panel_fonts_dir}/")
set(bridge_resources "$<TARGET_FILE_DIR:SnapshotRecall_VST3>/../Resources")
set(embedded_notices "${CMAKE_CURRENT_SOURCE_DIR}/licenses/CHOC-QuickJS.txt" "${CMAKE_CURRENT_SOURCE_DIR}/licenses/Plaits-DSP-MIT.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/licenses/MSFA-DX7-Apache-2.0.txt" "${CMAKE_CURRENT_SOURCE_DIR}/licenses/Cistern-Spaces-CC-BY-4.0.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/licenses/Texture-DSP-MIT.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/licenses/WetCompressor-MIT.txt")
add_custom_target(SnapshotPanelResources
    COMMAND ${CMAKE_COMMAND} -E make_directory "${bridge_resources}/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${panel_fonts} "${bridge_resources}/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${embedded_notices} "${bridge_resources}"
    SOURCES ${panel_fonts} ${embedded_notices}
    VERBATIM)
find_program(DOTNET_EXECUTABLE dotnet REQUIRED)
add_custom_target(RigLoomEditorResources
    COMMAND "${DOTNET_EXECUTABLE}" publish "${CMAKE_CURRENT_SOURCE_DIR}/desktop/SnapshotStudio.csproj"
        -c $<CONFIG> --self-contained false "-p:EnginePath=$<TARGET_FILE:SnapshotEngine>"
        -o "${bridge_resources}/Editor"
    DEPENDS SnapshotEngine
    VERBATIM)
add_dependencies(SnapshotRecall_VST3 SnapshotPanelResources RigLoomEditorResources)
option(SNAPSHOT_BUILD_TESTS "Build isolated audio graph tests" OFF)
if(SNAPSHOT_BUILD_TESTS)
    enable_testing()
    add_executable(SnapshotModulationTests tests/OscillatorTests.cpp tests/MacroOscillatorTests.cpp tests/AltWarperTests.cpp tests/ScannerTests.cpp tests/SaturatorTests.cpp tests/EQTests.cpp tests/ReverbTests.cpp tests/PhaseDispersionTests.cpp tests/AnalysisPlotTests.cpp tests/PanelSnapshotTests.cpp tests/ModulationTests.cpp tests/NestedBridgeTests.cpp tests/PresetLibraryTests.cpp tests/CanvasEditorTests.cpp)
    target_sources(SnapshotModulationTests PRIVATE tests/OperatorSynthTests.cpp tests/PatchModulesTests.cpp)
    target_sources(SnapshotModulationTests PRIVATE tests/ClassicEffectsTests.cpp)
    target_sources(SnapshotModulationTests PRIVATE tests/ImageScannerTests.cpp)
    target_include_directories(SnapshotModulationTests PRIVATE native "${vst3_sdk}" $<TARGET_PROPERTY:SnapshotRecall,INCLUDE_DIRECTORIES>)
    target_compile_definitions(SnapshotModulationTests PRIVATE $<TARGET_PROPERTY:SnapshotRecall,COMPILE_DEFINITIONS>)
    target_compile_options(SnapshotModulationTests PRIVATE /utf-8 /bigobj)
    target_link_libraries(SnapshotModulationTests PRIVATE SnapshotRecall)
    add_dependencies(SnapshotModulationTests SnapshotRecall_VST3)
    add_test(NAME BeatGrid COMMAND SnapshotModulationTests --beat-grid "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME SnapshotModulation COMMAND SnapshotModulationTests)
    add_test(NAME TimeEffectMix COMMAND SnapshotModulationTests --time-effect-mix)
    add_test(NAME SnapshotScanner COMMAND SnapshotModulationTests --scanner)
    add_test(NAME SnapshotOSC COMMAND SnapshotModulationTests --osc)
    add_test(NAME SnapshotAltWarper COMMAND SnapshotModulationTests --alt-warper)
    add_test(NAME PhaseDispersion COMMAND SnapshotModulationTests --phase-dispersion "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME MacroOscillator COMMAND SnapshotModulationTests --macro-oscillator "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME Operator COMMAND SnapshotModulationTests --operator "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME ImageScanner COMMAND SnapshotModulationTests --image-scanner "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME PatchModules COMMAND SnapshotModulationTests --patch-modules "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME RoutingMultiDelete COMMAND SnapshotModulationTests --routing-delete "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME SnapshotPresetLibrary COMMAND SnapshotModulationTests --preset-library)
    add_test(NAME SnapshotNestedBridge COMMAND SnapshotModulationTests --nested-bridge "$<TARGET_FILE:SnapshotRecall_VST3>")
    add_test(NAME RigLoomInstrumentMidi COMMAND SnapshotModulationTests --instrument "$<TARGET_FILE:SnapshotRecall_VST3>")
endif()
