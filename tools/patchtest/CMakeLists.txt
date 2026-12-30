# g1patchtest: headless test bench. It loads a .pch with NME's own code (the one the editor uses
# to upload it), uploads it to the emulated G1 packet by packet like NME, plays a note and
# measures the output. Only built if NME is next to this repo (../Animatek-NME, or ../Nomad2026): the emulator does
# not depend on NME.
set(NME_DIR "${G1_NME_DEFAULT_DIR}" CACHE PATH "Animatek NME tree")
if(EXISTS "${NME_DIR}/source/midi/OsUpdate.cpp")
	set(NME_HAS_OSUPDATE ON)
else()
	set(NME_HAS_OSUPDATE OFF)
endif()
if(NOT G1_HAVE_JUCE OR NOT EXISTS "${NME_DIR}/source/model/PatchSerializer.cpp")
	message(STATUS "g1patchtest: NME not found in ${NME_DIR}; not built")
	return()
endif()

juce_add_console_app(g1patchtest PRODUCT_NAME "g1patchtest")
target_sources(g1patchtest PRIVATE
	g1patchtest.cpp
	${NME_DIR}/source/model/Patch.cpp
	${NME_DIR}/source/model/ModuleDescriptions.cpp
	${NME_DIR}/source/model/ModuleTags.cpp
	${NME_DIR}/source/model/ThemeData.cpp
	${NME_DIR}/source/format/ValueFormatters.cpp
	${NME_DIR}/source/model/PatchSerializer.cpp
	${NME_DIR}/source/model/PatchParser.cpp
	${NME_DIR}/source/model/PchFileIO.cpp
	${NME_DIR}/source/midi/UploadPacketizer.cpp
	${NME_DIR}/source/midi/SysExCodec.cpp
	${NME_DIR}/source/midi/NmMessages.cpp
	# (NME 0.25 and later: NmMessages uses OsUpdate; an older tree does not have the file)
	$<$<BOOL:${NME_HAS_OSUPDATE}>:${NME_DIR}/source/midi/OsUpdate.cpp>
	${NME_DIR}/source/protocol/KnobAssignmentMessage.cpp
	${NME_DIR}/source/protocol/NewModuleMessage.cpp
	${NME_DIR}/source/protocol/DeleteModuleMessage.cpp
	${NME_DIR}/source/protocol/ParameterEncoder.cpp
	${NME_DIR}/source/protocol/SysExMessage.cpp)
# NmMessages.cpp calls OsUpdate since NME 0.26 (the OS update's greeting); older trees have neither.
if(EXISTS "${NME_DIR}/source/midi/OsUpdate.cpp")
	target_sources(g1patchtest PRIVATE ${NME_DIR}/source/midi/OsUpdate.cpp)
endif()
target_include_directories(g1patchtest PRIVATE ${NME_DIR}/source)
target_compile_definitions(g1patchtest PRIVATE
	NME_DATA_DIR="${NME_DIR}/data"
	JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(g1patchtest PRIVATE g1Lib juce::juce_core juce::juce_events juce::juce_data_structures juce::juce_graphics)
