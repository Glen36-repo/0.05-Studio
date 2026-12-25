cmake_minimum_required(VERSION 3.22)
file(STRINGS VERSION APP_VERSION)
project(StudioMix VERSION ${APP_VERSION} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Pinned. Point FETCHCONTENT_SOURCE_DIR_<NAME> at a local copy to build without downloading.
include(FetchContent)
FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
FetchContent_Declare(httplib GIT_REPOSITORY https://github.com/yhirose/cpp-httplib GIT_TAG v0.72.0 GIT_SHALLOW TRUE)
set(HTTPLIB_COMPILE OFF)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF)
set(HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF)
FetchContent_MakeAvailable(juce httplib)

set(ON_WINDOWS 0)
if(WIN32)
  set(ON_WINDOWS 1)
endif()
juce_add_gui_app(StudioMix PRODUCT_NAME "0.05 Studio Mix Live" COMPANY_NAME "0.05"
  BUNDLE_ID com.zerofive.studiomix ICON_BIG "${CMAKE_SOURCE_DIR}/installer/icon.png"
  NEEDS_WEBVIEW2 ${ON_WINDOWS})
file(GLOB WEB_FILES CONFIGURE_DEPENDS web/*)
juce_add_binary_data(WebData HEADER_NAME WebData.h NAMESPACE web SOURCES ${WEB_FILES})
set_target_properties(WebData PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(CORE src/Engine.cpp src/Mixer.cpp src/Auto.cpp src/Plugins.cpp src/Soundcheck.cpp src/Tape.cpp)
set(COMMON_DEFS JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_REPORT_APP_USAGE=0 JUCE_MODAL_LOOPS_PERMITTED=0 JUCE_STRICT_REFCOUNTEDPOINTER=1
  APP_VERSION="${APP_VERSION}")
set(JUCE_LIBS juce::juce_audio_devices juce::juce_audio_formats juce::juce_audio_processors juce::juce_gui_extra)

target_sources(StudioMix PRIVATE src/Main.cpp src/Server.cpp ${CORE})
target_compile_definitions(StudioMix PRIVATE ${COMMON_DEFS} JUCE_WEB_BROWSER=${ON_WINDOWS})
target_link_libraries(StudioMix PRIVATE WebData httplib::httplib ${JUCE_LIBS} juce::juce_recommended_config_flags)
if(WIN32)
  FetchContent_Declare(asiosdk GIT_REPOSITORY https://github.com/audiosdk/asio GIT_TAG 496a0765b8bb9c26f764f22f9a9712a937177db2 SOURCE_SUBDIR none)
  FetchContent_MakeAvailable(asiosdk)
  target_include_directories(StudioMix PRIVATE ${asiosdk_SOURCE_DIR}/common)
  target_compile_definitions(StudioMix PRIVATE JUCE_ASIO=1 JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1 NOMINMAX WIN32_LEAN_AND_MEAN)
  target_compile_options(StudioMix PRIVATE /W4 /wd4100)
endif()

# Tests: sums on the engine by itself, and small plugins that misbehave on purpose.
option(STUDIO_TESTS "Build the tests" ON)
if(STUDIO_TESTS)
  juce_add_console_app(EngineTests)
  target_sources(EngineTests PRIVATE tests/engine_tests.cpp src/Engine.cpp)
  target_compile_definitions(EngineTests PRIVATE ${COMMON_DEFS} JUCE_WEB_BROWSER=0)
  target_link_libraries(EngineTests PRIVATE ${JUCE_LIBS} juce::juce_recommended_config_flags)
  add_executable(SoundcheckTests tests/soundcheck_tests.cpp src/Soundcheck.cpp)
  foreach(P IN ITEMS Kit Stereo)
    string(SUBSTRING ${P} 0 1 LETTER)
    juce_add_plugin(Test${P} PRODUCT_NAME "Test ${P}" COMPANY_NAME "Zero Five Test" FORMATS VST3 VST3_AUTO_MANIFEST FALSE
      PLUGIN_MANUFACTURER_CODE Zrfv PLUGIN_CODE Tst${LETTER} COPY_PLUGIN_AFTER_BUILD FALSE)
    target_sources(Test${P} PRIVATE testplugins/plugin.cpp)
    target_compile_definitions(Test${P} PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 TEST_${P}=1)
    target_link_libraries(Test${P} PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
  endforeach()
  if(WIN32)
    # A pretend ASIO driver, to try the real sound card code without one.
    add_library(fake_asio SHARED tests/fake_asio.cpp)
    target_include_directories(fake_asio PRIVATE ${asiosdk_SOURCE_DIR}/common)
  endif()
endif()
