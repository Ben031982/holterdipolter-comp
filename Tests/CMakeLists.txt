# Offline-Tests, unabhaengig vom Plugin-Build:
#   cmake -S Tests -B build-tests -DJUCE_DIR=<Pfad zu JUCE 9.0.1>
#   cmake --build build-tests --config Release
#   build-tests/HdpTests_artefacts/Release/HdpTests [Ordner mit Referenzen]
# Referenzen aus einer aelteren Version: deren Source-Ordner auschecken und dasselbe Projekt
# mit -DHDP_REFERENCE=ON -DPLUGIN_SOURCE=<alter Source-Ordner> bauen und starten.
# Beide Programme auf demselben Rechner bauen, verglichen wird bitgenau.
cmake_minimum_required(VERSION 3.22)
project(HdpTests VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(JUCE_DIR "C:/JUCE-9.0.1" CACHE PATH "Pfad zum JUCE-Ordner")
set(PLUGIN_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../Source" CACHE PATH "Zu testende Plugin-Quellen")
option(HDP_REFERENCE "Nur Referenzen aus einer aelteren Version schreiben" OFF)
add_subdirectory("${JUCE_DIR}" JUCE)

juce_add_console_app(HdpTests)
target_sources(HdpTests PRIVATE
    $<IF:$<BOOL:${HDP_REFERENCE}>,WriteReference.cpp,Tests.cpp>
    "${PLUGIN_SOURCE}/PluginProcessor.cpp" "${PLUGIN_SOURCE}/PluginEditor.cpp")
target_include_directories(HdpTests PRIVATE "${PLUGIN_SOURCE}")
target_compile_definitions(HdpTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(HdpTests PRIVATE juce::juce_audio_utils juce::juce_dsp)

# Zaehlt Allokationen und Locks im Audio-Thread (nur Linux)
if(UNIX AND NOT APPLE AND NOT HDP_REFERENCE)
    target_compile_definitions(HdpTests PRIVATE HDP_COUNT_RT=1)
    target_link_options(HdpTests PRIVATE LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=pthread_mutex_lock)
endif()
