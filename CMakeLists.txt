cmake_minimum_required(VERSION 3.22)
project(ARSSpatial VERSION 0.4.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # static CRT: no VC++ redistributable needed
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_subdirectory(third_party/JUCE)

# zlib for libmysofa on Windows (macOS/Linux use the system zlib)
if(WIN32)
  include(FetchContent)
  set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
  FetchContent_Declare(zlib GIT_REPOSITORY https://github.com/madler/zlib.git GIT_TAG v1.3.1)
  set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(zlib)
  set(ZLIB_INCLUDE_DIRS ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR})
  # ZLIB_LIBRARIES deliberately left unset: libmysofa would link it into mysofa-static and its
  # install(EXPORT) then fails; zlibstatic is linked into the plugin instead (ARS_ZLIB_LINK)
endif()

# Phone head-tracker server: native Network.framework on macOS, portable Mbed TLS elsewhere
if(APPLE)
  option(ARS_PHONE_MBEDTLS "Use the portable (Mbed TLS) phone server" OFF)
else()
  option(ARS_PHONE_MBEDTLS "Use the portable (Mbed TLS) phone server" ON)
endif()
if(ARS_PHONE_MBEDTLS)
  include(FetchContent)
  set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)   # honour CMAKE_MSVC_RUNTIME_LIBRARY in the subproject
  FetchContent_Declare(mbedtls
    URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.4/mbedtls-3.6.4.tar.bz2
    URL_HASH SHA256=ec35b18a6c593cf98c3e30db8b98ff93e8940a8c4e690e66b41dfc011d678110)
  set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
  set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
  set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
  set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(mbedtls)
endif()

# libmysofa (SOFA HRTF reader, also used by SPARTA) - static, no tests
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/libmysofa EXCLUDE_FROM_ALL)
if(WIN32)
  # headers only: zlib itself is linked into the plugin (linking it to mysofa-static breaks libmysofa's export set)
  target_include_directories(mysofa-static PRIVATE ${ZLIB_INCLUDE_DIRS})
  list(APPEND ARS_ZLIB_LINK zlibstatic)
endif()
set(MYSOFA_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmysofa/src/hrtf ${CMAKE_CURRENT_BINARY_DIR}/third_party/libmysofa/src)

if(APPLE)
  set(ARS_FORMATS AU VST3)
else()
  set(ARS_FORMATS VST3)
endif()

juce_add_binary_data(ARSData SOURCES
    resources/sadie2_ku100_48k.arshrtf
    resources/layout_default.json
    resources/phone.html
    editor/index.html
    editor/editor.js
    editor/vendor/three.module.js
    editor/vendor/three.core.js
    editor/vendor/OrbitControls.js
    editor/vendor/TransformControls.js
    editor/vendor/CSS2DRenderer.js)

if(ARS_PHONE_MBEDTLS)
  set(ARS_PHONE_SERVER Source/PhoneServer_mbedtls.cpp)
  set(ARS_PLATFORM_LIBS mbedtls mbedx509 mbedcrypto)
else()
  set(ARS_PHONE_SERVER Source/PhoneServer.mm)
  set_source_files_properties(Source/PhoneServer.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
  set(ARS_PLATFORM_LIBS "-framework Network" "-framework Security" "-framework Foundation")
endif()

set(ARS_SOURCES
    Source/Layout.cpp
    Source/Hrtf.cpp
    Source/HeadphoneEq.cpp
    Source/MotionScript.cpp
    Source/Updater.cpp
    third_party/qrcodegen/cpp/qrcodegen.cpp
    Source/Registry.cpp
    Source/RoomEngine.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/EditorServer.cpp
    Source/Emitter.cpp
    Source/EmitterFx.cpp
    ${ARS_PHONE_SERVER})

# One code base, three plugins:
#   Chorochronos Source - on every track that should be placed in the room (role fixed)
#   Chorochronos Room   - on the Master: renders the 16 speaker feeds / headphone monitor (role fixed)
#   Chorochronos Scatter / Ring - spatial effects: many moving voices on the same bus
#   ARS Spatial         - the earlier combined plugin with a role menu, kept so old Live sets still open
# All of them share one bus inside the host process (see Registry.h).
function(choro_plugin target product company bundle mfr code role description)
  juce_add_plugin(${target}
      COMPANY_NAME "${company}"
      BUNDLE_ID "${bundle}"
      PLUGIN_MANUFACTURER_CODE ${mfr}
      PLUGIN_CODE ${code}
      FORMATS ${ARS_FORMATS}
      PRODUCT_NAME "${product}"
      DESCRIPTION "${description}"
      IS_SYNTH FALSE
      NEEDS_MIDI_INPUT FALSE
      NEEDS_MIDI_OUTPUT FALSE
      IS_MIDI_EFFECT FALSE
      EDITOR_WANTS_KEYBOARD_FOCUS TRUE
      VST3_CATEGORIES Fx Spatial
      AU_MAIN_TYPE kAudioUnitType_Effect
      COPY_PLUGIN_AFTER_BUILD FALSE)   # install with ./install.sh while Live is closed
  target_sources(${target} PRIVATE ${ARS_SOURCES})
  target_compile_definitions(${target} PUBLIC
      ARS_VERSION="${PROJECT_VERSION}"
      CHORO_ROLE=${role}
      JUCE_WEB_BROWSER=0
      JUCE_USE_CURL=0
      JUCE_VST3_CAN_REPLACE_VST2=0)
  target_include_directories(${target} PRIVATE ${MYSOFA_INCLUDES} third_party/qrcodegen/cpp)
  target_link_libraries(${target}
      PRIVATE
          ${ARS_PLATFORM_LIBS}
          ${ARS_ZLIB_LINK}
          ARSData
          mysofa-static
          juce::juce_osc
          juce::juce_javascript
          juce::juce_cryptography
          juce::juce_audio_utils
          juce::juce_audio_formats
          juce::juce_dsp
      PUBLIC
          juce::juce_recommended_config_flags
          juce::juce_recommended_lto_flags
          juce::juce_recommended_warning_flags)
endfunction()

choro_plugin(ChoroSource "Chorochronos Source" "Chorochronos" "org.chorochronos.source" Chrn Csrc 0
             "Places this track in the Chorochronos room")
choro_plugin(ChoroRoom "Chorochronos Room" "Chorochronos" "org.chorochronos.room" Chrn Croo 1
             "Chorochronos speaker-array renderer with HRTF headphone monitoring")
choro_plugin(ChoroScatter "Chorochronos Scatter" "Chorochronos" "org.chorochronos.scatter" Chrn Cscr 2
             "Granular spatial delay: grains fly out as particles into the Chorochronos room")
choro_plugin(ChoroRing "Chorochronos Ring" "Chorochronos" "org.chorochronos.ring" Chrn Crng 3
             "Puts the sound on a ring of voices around the audience")
choro_plugin(ChoroDrift "Chorochronos Drift" "Chorochronos" "org.chorochronos.drift" Chrn Cdrf 4
             "Echoes that travel outward and stretch as they go")
choro_plugin(ChoroRicochet "Chorochronos Ricochet" "Chorochronos" "org.chorochronos.ricochet" Chrn Crco 5
             "Attacks launch balls that bounce around the room")
choro_plugin(ChoroSwarm "Chorochronos Swarm" "Chorochronos" "org.chorochronos.swarm" Chrn Cswm 6
             "A flock of delayed copies flying around a leader")
choro_plugin(ChoroSpectral "Chorochronos Spectral" "Chorochronos" "org.chorochronos.spectral" Chrn Cspc 7
             "Frequency bands placed around the room")
choro_plugin(ARSSpatial "ARS Spatial" "ARS" "org.ars.spatial" Arsx Arsp -1
             "Legacy combined Chorochronos plugin")

# offline test harness (not part of the plugin)
juce_add_console_app(ARSRenderTest PRODUCT_NAME "ars_render_test")
target_include_directories(ARSRenderTest PRIVATE ${MYSOFA_INCLUDES} third_party/qrcodegen/cpp)
target_link_libraries(ARSRenderTest PRIVATE ${ARS_PLATFORM_LIBS} ${ARS_ZLIB_LINK})
target_sources(ARSRenderTest PRIVATE test/render_test.cpp Source/Layout.cpp Source/Hrtf.cpp Source/HeadphoneEq.cpp Source/MotionScript.cpp Source/Updater.cpp ${ARS_PHONE_SERVER} third_party/qrcodegen/cpp/qrcodegen.cpp Source/Registry.cpp
    Source/RoomEngine.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp Source/EditorServer.cpp Source/Emitter.cpp Source/EmitterFx.cpp)
target_compile_definitions(ARSRenderTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="Chorochronos" CHORO_ROLE=-1 JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 ARS_VERSION="${PROJECT_VERSION}")
target_link_libraries(ARSRenderTest PRIVATE ARSData mysofa-static juce::juce_osc juce::juce_javascript juce::juce_cryptography juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags)
