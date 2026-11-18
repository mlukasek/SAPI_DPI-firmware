# Named copies of the build for a release (cmake -P after every build, firmware/CMakeLists.txt):
#   SAPI_<card>_v<version>.uf2 and .elf, e.g. SAPI_DPI-1L_v0.5.4.uf2
# Only a build of the release itself gets the clean name: HEAD exactly at the tag v<version> and no uncommitted
# changes. Any other build adds the commit and -dirty (SAPI_DPI-1L_v0.5.3-fd41cb9-dirty.uf2), so a test build is
# never taken for the release. dpi.uf2 and dpi.elf stay as they are (scripts, picotool, OpenOCD).
# Parameters: SRC (the repository), BIN (the build folder), CARD (DPI-1L, DPI-1), VERSION (0.5.4).

execute_process(COMMAND git describe --tags --exact-match HEAD
    WORKING_DIRECTORY ${SRC} OUTPUT_VARIABLE tag OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${SRC} OUTPUT_VARIABLE hash OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git status --porcelain --untracked-files=no
    WORKING_DIRECTORY ${SRC} OUTPUT_VARIABLE changes OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

set(ver "v${VERSION}")
if(hash STREQUAL "")
    string(APPEND ver "-nogit")                 # not built from a git checkout
elseif(NOT tag STREQUAL "v${VERSION}" OR NOT changes STREQUAL "")
    string(APPEND ver "-${hash}")
    if(NOT changes STREQUAL "")
        string(APPEND ver "-dirty")
    endif()
endif()
set(name "SAPI_${CARD}_${ver}")

# only the newest named copy of this card in the build folder
file(GLOB old "${BIN}/SAPI_${CARD}_v*.uf2" "${BIN}/SAPI_${CARD}_v*.elf")
list(REMOVE_ITEM old "${BIN}/${name}.uf2" "${BIN}/${name}.elf")
if(old)
    file(REMOVE ${old})
endif()
file(COPY_FILE "${BIN}/dpi.uf2" "${BIN}/${name}.uf2" ONLY_IF_DIFFERENT)
file(COPY_FILE "${BIN}/dpi.elf" "${BIN}/${name}.elf" ONLY_IF_DIFFERENT)
message(STATUS "Release name: ${name}.uf2")
