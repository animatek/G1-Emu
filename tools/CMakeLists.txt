add_executable(g1boot g1boot.cpp)
target_link_libraries(g1boot PRIVATE g1Lib)

add_executable(dspdis dspdis.cpp)
target_link_libraries(dspdis PRIVATE dsp56kEmu)

add_executable(dspstalls dspstalls.cpp)
target_link_libraries(dspstalls PRIVATE dsp56kEmu)

add_executable(g1dspcheck g1dspcheck.cpp ../g1Lib/g1cycleprofile.cpp)
target_link_libraries(g1dspcheck PRIVATE dsp56kEmu)
add_test(NAME g1dspcheck COMMAND g1dspcheck)
# Labelled so CI can run our tests and not the ones Gearmulator registers from its own tree,
# whose binaries are EXCLUDE_FROM_ALL here and so are never built: ctest -L g1.
set_tests_properties(g1dspcheck PROPERTIES TIMEOUT 30 LABELS g1)
# The pipeline's interlocks against the manual's examples (cmake/dsp56300/pipelinestalls.h)
add_executable(g1stalltest g1stalltest.cpp)
target_link_libraries(g1stalltest PRIVATE dsp56kEmu)
add_test(NAME g1stalltest COMMAND g1stalltest)
set_tests_properties(g1stalltest PROPERTIES TIMEOUT 120 LABELS g1)
add_subdirectory(patchtest)
if(G1_HAVE_JUCE)
	add_subdirectory(vst3check)
endif()

add_executable(jitdiff jitdiff.cpp)
target_link_libraries(jitdiff PRIVATE dsp56kEmu)

add_executable(jitprobe jitprobe.cpp)
target_link_libraries(jitprobe PRIVATE dsp56kEmu)
