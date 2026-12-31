add_library(g1Lib STATIC g1mc.cpp g1mc.h g1flash.h g1dsp.cpp g1dsp.h g1probe.h g1cells.h g1duart.h g1cycleprofile.cpp g1cycleprofile.h g1format.cpp g1format.h g1thread.cpp g1thread.h)
target_link_libraries(g1Lib PUBLIC 68kEmu dsp56kEmu g1Midi)
# the 68k core's build copy (cmake/Mc68k.cmake) ahead of Gearmulator's own
target_include_directories(g1Lib PUBLIC ${G1_68K_INCLUDE} ${CMAKE_CURRENT_SOURCE_DIR}/.. ${GEARMULATOR_DIR}/source)
