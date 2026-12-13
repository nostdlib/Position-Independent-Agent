# =============================================================================
# VerifyLogging.cmake - Verify what the linked image logs (run via cmake -P)
# =============================================================================
# Usage: cmake -DMAP_FILE=<path> -DLOGGING_EXPECTED=ON|OFF -P VerifyLogging.cmake
# =============================================================================
#
# The Logger's text is inlined into instructions by pic-transform, so a strings scan of the
# image says nothing either way. Its CODE is still named in the linker map, which is what
# this reads:
#
#   LOGGING_EXPECTED=OFF  (a deployed agent)  the map must name no Logger symbol
#   LOGGING_EXPECTED=ON   (a logging image)   the map must name one
#
# The second direction keeps the first honest: a logging image that produced no hit would
# mean the pattern stopped matching, and an empty result would prove nothing.
#
# Symbol spellings by output format:
#   section names (ELF, COFF)   .text$_ZN6Logger5ErrorI...          Itanium-mangled
#   COFF symbol table           Logger7WarningITk5TCHARcJ...        MSVC-mangled
#   demangled maps              Logger::WritePrefixAndTimestamp

cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED MAP_FILE)
    message(FATAL_ERROR "[pir:verify] MAP_FILE is required")
endif()

if(NOT EXISTS "${MAP_FILE}")
    message(STATUS "[pir:verify] Map file not found (expected for debug builds): ${MAP_FILE}")
    return()
endif()

file(READ "${MAP_FILE}" _content)

set(_pattern "(Logger::|_ZN?K?6Logger|Logger[0-9]|WritePrefixAndTimestamp)")
string(REGEX MATCHALL "${_pattern}" _hits "${_content}")
list(LENGTH _hits _hit_count)

if(LOGGING_EXPECTED)
    if(_hit_count EQUAL 0)
        message(FATAL_ERROR
            "[pir:verify] This build is meant to log, but its map names no Logger symbol!\n\n"
            "Either the logging code was not compiled in, or the pattern in\n"
            "cmake/scripts/VerifyLogging.cmake no longer matches the symbol spelling of this\n"
            "output format. Until the pattern is fixed, a clean result from a non-logging build\n"
            "proves nothing.\n\n"
            "Map file: ${MAP_FILE}"
        )
    endif()
    message(STATUS "[pir:verify] Logging verification passed: the image names ${_hit_count} Logger symbols, as this build asks")
    return()
endif()

if(NOT _hit_count EQUAL 0)
    message(FATAL_ERROR
        "[pir:verify] A non-logging image names ${_hit_count} Logger symbols!\n\n"
        "Logging writes to the console of whatever process hosts the image and carries its\n"
        "text inside the image. Configure without ENABLE_LOGGING (a stale value in the build\n"
        "directory's CMakeCache.txt counts: start from a fresh directory).\n\n"
        "Map file: ${MAP_FILE}"
    )
endif()

message(STATUS "[pir:verify] Logging verification passed: the image names no Logger symbol")
