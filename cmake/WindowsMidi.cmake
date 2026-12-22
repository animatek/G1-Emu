# Windows.Devices.Midi2 is resolved at runtime. Only the metadata and the
# C++/WinRT generator are needed to build. No preview DLL, PRI or driver is
# installed or packaged, even when building a Windows release.
option(G1_FETCH_WINDOWS_MIDI "Fetch pinned Windows MIDI metadata and C++/WinRT for the standalone" OFF)
set(G1_WINDOWS_MIDI_SDK "" CACHE PATH "Extracted Windows.Devices.Midi2 package (0.99.107-preview.15)")
set(G1_CPPWINRT "" CACHE FILEPATH "C++/WinRT 3 cppwinrt.exe")

function(g1_midi_package name url hash member)
	set(dst "${CMAKE_BINARY_DIR}/midi-deps/${name}")
	file(MAKE_DIRECTORY "${dst}")
	file(DOWNLOAD "${url}" "${dst}.nupkg" TLS_VERIFY ON EXPECTED_HASH "SHA256=${hash}" TIMEOUT 300)
	file(ARCHIVE_EXTRACT INPUT "${dst}.nupkg" DESTINATION "${dst}" PATTERNS "${member}")
	if(NOT EXISTS "${dst}/${member}")
		message(FATAL_ERROR "Missing ${member} in ${name}")
	endif()
endfunction()

if(G1_FETCH_WINDOWS_MIDI)
	if(NOT G1_WINDOWS_MIDI_SDK)
		g1_midi_package(api
			"https://github.com/microsoft/MIDI/releases/download/inbox-preview-15/Windows.Devices.Midi2.0.99.107-preview.15.nupkg"
			267a321f3d07ab4c6702684c674cf001f4198a91cc73d5d061dd03f160ff5c3f
			ref/native/Windows.Devices.Midi2.winmd)
		set(G1_WINDOWS_MIDI_SDK "${CMAKE_BINARY_DIR}/midi-deps/api")
	endif()
	if(NOT G1_CPPWINRT)
		g1_midi_package(cppwinrt
			"https://api.nuget.org/v3-flatcontainer/microsoft.windows.cppwinrt/3.0.260520.1/microsoft.windows.cppwinrt.3.0.260520.1.nupkg"
			d22e2e26133d63217ae26e91b1685fb024b03a508a78af645f8347a3126c8435
			bin/cppwinrt.exe)
		set(G1_CPPWINRT "${CMAKE_BINARY_DIR}/midi-deps/cppwinrt/bin/cppwinrt.exe")
	endif()
endif()

if(G1_WINDOWS_MIDI_SDK)
	set(winmd "${G1_WINDOWS_MIDI_SDK}/ref/native/Windows.Devices.Midi2.winmd")
	if(NOT EXISTS "${G1_CPPWINRT}" OR NOT EXISTS "${winmd}")
		message(FATAL_ERROR "Windows MIDI requires both the .winmd and G1_CPPWINRT. See docs/windows-build.md.")
	endif()
	set(projection "${CMAKE_BINARY_DIR}/midi-projection")
	execute_process(COMMAND "${G1_CPPWINRT}" -input sdk -input "${winmd}" -output "${projection}"
		COMMAND_ERROR_IS_FATAL ANY)
	file(STRINGS "${projection}/winrt/Windows.Devices.Midi2.h" midi_probe REGEX "MidiApi::IsSystemProvided")
	if(NOT midi_probe)
		message(FATAL_ERROR "Outdated Windows MIDI metadata. Use 0.99.107-preview.15 or G1_FETCH_WINDOWS_MIDI.")
	endif()
	set(G1_HAVE_WINDOWS_MIDI TRUE)
	target_sources(g1Host PRIVATE windowsmidi.cpp windowsmidi.h midiump.cpp midiump.h)
	target_include_directories(g1Host PRIVATE "${projection}")
	target_compile_definitions(g1Host PUBLIC G1_WINDOWS_MIDI=1)
	target_link_libraries(g1Host PUBLIC runtimeobject)
endif()
