# The version is written in three places: project() in CMakeLists.txt (the
# core, the command line, the installer and the release take it from
# there), the VERSIONINFO in gui/brodalf.rc and the assembly identity in
# gui/brodalf.manifest (Windows reads these two from the .exe). This fails
# when the last two do not say the same as the first. Run as
#   cmake -DVERSION=<project version> -DSRC=<source folder> -P version_match.cmake

if(NOT VERSION OR NOT SRC)
    message(FATAL_ERROR "give -DVERSION=<x.y.z> -DSRC=<source folder>")
endif()
if(NOT VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
    message(FATAL_ERROR "the project version \"${VERSION}\" is not x.y.z")
endif()
set(commas "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")

set(failures 0)

file(READ "${SRC}/gui/brodalf.manifest" manifest)
if(manifest MATCHES "<assemblyIdentity[^>]*name=\"BRODALF\"[^>]*version=\"([0-9.]+)\"")
    set(found "${CMAKE_MATCH_1}")
else()
    set(found "(none)")
endif()
if(NOT found STREQUAL "${VERSION}.0")
    message(SEND_ERROR "gui/brodalf.manifest: the version is ${found}, not ${VERSION}.0 as in CMakeLists.txt")
    math(EXPR failures "${failures} + 1")
endif()

file(READ "${SRC}/gui/brodalf.rc" rc)
foreach(key FILEVERSION PRODUCTVERSION)
    if(rc MATCHES "\n${key} +([0-9]+ *, *[0-9]+ *, *[0-9]+ *, *[0-9]+)")
        string(REPLACE " " "" found "${CMAKE_MATCH_1}")
    else()
        set(found "(none)")
    endif()
    if(NOT found STREQUAL commas)
        message(SEND_ERROR "gui/brodalf.rc: ${key} is ${found}, not ${commas} as in CMakeLists.txt")
        math(EXPR failures "${failures} + 1")
    endif()
endforeach()
foreach(key FileVersion ProductVersion)
    if(rc MATCHES "VALUE \"${key}\", \"([^\"]*)\"")
        set(found "${CMAKE_MATCH_1}")
    else()
        set(found "(none)")
    endif()
    if(NOT found STREQUAL VERSION)
        message(SEND_ERROR "gui/brodalf.rc: \"${key}\" is ${found}, not ${VERSION} as in CMakeLists.txt")
        math(EXPR failures "${failures} + 1")
    endif()
endforeach()

if(failures GREATER 0)
    message(FATAL_ERROR "${failures} version numbers differ from project() in CMakeLists.txt")
endif()
message(STATUS "gui/brodalf.rc and gui/brodalf.manifest say ${VERSION}, as CMakeLists.txt does")
