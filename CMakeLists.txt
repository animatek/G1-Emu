cmake_minimum_required(VERSION 3.22)

# G1-Emu: the Nord Modular G1 emulated on the Gearmulator core (68331 + DSP56303).
# The core is NOT copied: it is linked from a clone of gearmulator-md-mm (GPLv3).
project(g1emu VERSION 0.0.1 LANGUAGES C CXX)

set(GEARMULATOR_DIR "$ENV{HOME}/src/gearmulator-md-mm" CACHE PATH "Clone of joelanders/gearmulator-md-mm")
if(NOT EXISTS "${GEARMULATOR_DIR}/source/mc68k")
	message(FATAL_ERROR "mc68k not found in GEARMULATOR_DIR=${GEARMULATOR_DIR}")
endif()
# The DSP56300 core alone comes from upstream (dsp56300/dsp56300), which has moved on from the
# fork's copy (docs/core-upgrade-plan.md). The 68k core and the MIDI bridge stay on the fork.
set(G1_DSP56300_DIR "$ENV{HOME}/src/dsp56300-upstream" CACHE PATH "Clone of dsp56300/dsp56300")
if(NOT EXISTS "${G1_DSP56300_DIR}/source/dsp56kEmu")
	message(FATAL_ERROR "dsp56kEmu not found in G1_DSP56300_DIR=${G1_DSP56300_DIR}")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Link-time optimization for Release builds: 3-5 % faster emulation on tools/bench/bench.sh, with the
# output byte-identical. G1_LTO=OFF to build without it (quicker links while developing).
option(G1_LTO "Link-time optimization in Release builds" ON)
if(G1_LTO)
	include(CheckIPOSupported)
	check_ipo_supported(RESULT g1_ipo OUTPUT g1_ipo_error LANGUAGES C CXX)
	if(g1_ipo)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
	else()
		message(STATUS "G1_LTO: not supported here (${g1_ipo_error})")
	endif()
endif()

include(${GEARMULATOR_DIR}/base.cmake)
include(CTest)

# From Gearmulator's tree only the 68k core and hardwareLib's MIDI are needed.
foreach(synth OSIRUS OSTIRUS VAVRA XENIA NODALRED2X JE8086 ELEKTRON)
	set(${CMAKE_PROJECT_NAME}_SYNTH_${synth} OFF CACHE BOOL "" FORCE)
endforeach()
set(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

# Gearmulator's top-level CMake generates synthLib/buildconfig.h in its source tree.
# Only the cores and the MIDI bridge the G1 needs are included.
set(ASMJIT_NO_INSTALL TRUE)
set(BUILD_SHARED_LIBS OFF)
add_subdirectory(${G1_DSP56300_DIR}/source dsp56300 EXCLUDE_FROM_ALL)
add_subdirectory(${GEARMULATOR_DIR}/source/mc68k gearmulator/mc68k EXCLUDE_FROM_ALL)
add_library(g1Midi STATIC
	${GEARMULATOR_DIR}/source/hardwareLib/sciMidi.cpp
	${GEARMULATOR_DIR}/source/synthLib/midiBufferParser.cpp)
target_include_directories(g1Midi PUBLIC ${GEARMULATOR_DIR}/source)
target_link_libraries(g1Midi PUBLIC 68kEmu)
include(cmake/Dsp56300.cmake)
include(cmake/Mc68k.cmake)

# Animatek NME, next to this repo: ../Animatek-NME, or ../Nomad2026, its old name (on the maintainer's
# Linux a link to the first, which Windows does not follow).
set(G1_NME_DEFAULT_DIR "${CMAKE_SOURCE_DIR}/../Animatek-NME")
if(NOT EXISTS "${G1_NME_DEFAULT_DIR}/CMakeLists.txt")
	set(G1_NME_DEFAULT_DIR "${CMAKE_SOURCE_DIR}/../Nomad2026")
endif()

# JUCE, for the window (app/gui) and the test bench (tools/patchtest). By default the one in
# Animatek NME next to this repo; G1_JUCE_DIR to use another. Without JUCE
# only the console and the tools are built.
set(G1_JUCE_DIR "${G1_NME_DEFAULT_DIR}/JUCE" CACHE PATH "JUCE tree")
set(G1_HAVE_JUCE OFF)
if(EXISTS "${G1_JUCE_DIR}/CMakeLists.txt")
	add_subdirectory(${G1_JUCE_DIR} ${CMAKE_BINARY_DIR}/juce EXCLUDE_FROM_ALL)
	set(G1_HAVE_JUCE ON)
	# CLAP beside the VST3: a clone of free-audio/clap-juce-extensions with its submodules. Not
	# Gearmulator's copy, which predates the JUCE 8.0.11 this builds against.
	set(G1_CLAP_DIR "$ENV{HOME}/src/clap-juce-extensions" CACHE PATH "Clone of free-audio/clap-juce-extensions")
	if(EXISTS "${G1_CLAP_DIR}/clap-libs/clap/include")
		add_subdirectory(${G1_CLAP_DIR} ${CMAKE_BINARY_DIR}/clap-juce-extensions EXCLUDE_FROM_ALL)
		set(G1_HAVE_CLAP ON)
	else()
		message(STATUS "No clap-juce-extensions in ${G1_CLAP_DIR} (cloned with its submodules?): no CLAP plugin")
	endif()
else()
	message(STATUS "No JUCE in ${G1_JUCE_DIR}: no window and no test bench")
endif()

enable_testing()
add_subdirectory(g1Lib)
add_subdirectory(tools)
add_subdirectory(app)
