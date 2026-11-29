cmake_minimum_required(VERSION 3.17)
project(lab6 LANGUAGES NONE)
# GNU Make owns the separate kernel/user link steps and RISC-V flags.
find_program(UCORE_MAKE NAMES gmake make REQUIRED)
set(UCORE_SCHED stride CACHE STRING "ucore scheduling policy")
set_property(CACHE UCORE_SCHED PROPERTY STRINGS rr stride fifo sjf srtf priority mlfq cfs)
file(GLOB_RECURSE UCORE_SOURCES CONFIGURE_DEPENDS
     kern/*.c kern/*.h kern/*.S libs/*.c libs/*.h user/*.c user/*.h user/*.S tools/*.py)
add_custom_target(lab6 ALL
    COMMAND ${UCORE_MAKE} SCHED=${UCORE_SCHED}
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    SOURCES ${UCORE_SOURCES})
foreach(action qemu grade host-test)
    add_custom_target(${action}
        COMMAND ${UCORE_MAKE} SCHED=${UCORE_SCHED} ${action}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()
