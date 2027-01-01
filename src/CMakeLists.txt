cmake_minimum_required(VERSION 3.25..4.1)
include(cmake/BuildArguments.cmake)
project(CCDB C CXX)
set(CCDB_VERSION "")
if ("X${CCDB_VERSION_OVERRIDE}" STREQUAL "X")
    set(CCDB_VERSION 1.3.0-rc1)
else ()
    set(CCDB_VERSION "${CCDB_VERSION_OVERRIDE}")
endif ()

message(STATUS "CCDB Version is ${CCDB_VERSION}")
set(UTF8PROC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ExternalLibraries/utf8proc-2.12.0")
add_library(ccdb_utf8proc STATIC "${UTF8PROC_DIR}/utf8proc.c")
set_target_properties(ccdb_utf8proc PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(ccdb_utf8proc PUBLIC "${UTF8PROC_DIR}")
target_compile_definitions(ccdb_utf8proc PUBLIC UTF8PROC_STATIC)

if(MSVC)
    set(CCDB_WINDOWS_OPENSSL ON)
    include(cmake/Windows.cmake)
    target_compile_definitions(ccdb PRIVATE CMAKE_EXECUTABLE_BUILD_ARGUMENTS="${CCDB_BUILD_ARGUMENTS}")
    return()
endif()

set(CMAKE_CXX_STANDARD 26)

if ("${CMAKE_BUILD_STATIC}" STREQUAL "True" AND NOT "${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
    message(STATUS "Not debug, static")
    add_compile_options(-O3 -flto -fdevirtualize-at-ltrans -fno-omit-frame-pointer -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -Wl,--gc-sections -D_FORTIFY_SOURCE=2)
    add_link_options(-flto -fdevirtualize-at-ltrans -O3 -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -Wl,--gc-sections -D_FORTIFY_SOURCE=2)
endif ()

if(WIN32)
    message(STATUS "Configuring for Windows")
    set(WINDOWS_MSVC_BUILD True)
endif()

# readline only supports Makefile
find_program(MAKE_EXECUTABLE NAMES make gmake REQUIRED)
find_program(RECONFIGURE_EXECUTABLE NAMES autoreconf REQUIRED) # REQUIRED BY TAR
include(ExternalProject)
include_directories("${CMAKE_SOURCE_DIR}/ExternalLibraries/")

set(MAKE_CC_EXEC "${CMAKE_C_COMPILER}")
set(MAKE_CXX_EXEC "${CMAKE_CXX_COMPILER}")
find_program(CCACHE_PROGRAM ccache)
# message(STATUS ${CCACHE_PROGRAM})
if (   (NOT "${CCACHE_PROGRAM}" STREQUAL "CCACHE_PROGRAM-NOTFOUND") AND (NOT "${CCACHE_PROGRAM}" STREQUAL "NOTFOUND") AND ("${DO_NOT_USE_CCACHE}" STREQUAL "" OR (NOT "${DO_NOT_USE_CCACHE}" STREQUAL "True"))   )
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
    message(STATUS "Using ccache: ${CCACHE_PROGRAM}")
    set(MAKE_CC_EXEC "${CCACHE_PROGRAM} ${CMAKE_C_COMPILER}")
    set(MAKE_CXX_EXEC "${CCACHE_PROGRAM} ${CMAKE_CXX_COMPILER}")
    set(PerlEnv "env CC=\"${MAKE_CC_EXEC}\" CXX=\"${MAKE_CXX_EXEC}\" LD= ")
    set(PerlTail "CC=\"${MAKE_CC_EXEC}\" CXX=\"${MAKE_CXX_EXEC}\"")
else ()
    set(PerlEnv "env CC= CXX= LD= ")
endif()

message(STATUS "C: ${MAKE_CC_EXEC} C++: ${MAKE_CXX_EXEC}")

if ("${NO_USE_PERL_AS_NATIVE}" STREQUAL "True")
    set(PerlEnv "")
endif ()

set(ZLIB_BUILD_TESTING "OFF")
set(ZLIB_BUILD_SHARED "OFF")
set(ZLIB_INCLUDE_DIRS
        "${CMAKE_BINARY_DIR}/misc/img/zlib-1.3.2"
        "${CMAKE_SOURCE_DIR}/misc/img/zlib-1.3.2"
)
add_subdirectory(misc/img/zlib-1.3.2)
include_directories("${ZLIB_INCLUDE_DIRS}")

add_subdirectory(ExternalLibraries)
add_executable(xxd compile_utils/xxd.c)
add_executable(compress compile_utils/compress.cpp)
add_executable(decompress compile_utils/decompress.cpp)
target_include_directories(compress PRIVATE include)
target_include_directories(decompress PRIVATE include)

find_program(SED_EXEC   sed     REQUIRED)
find_program(GREP_EXEC  grep    REQUIRED)
find_program(CAT_EXEC   cat     REQUIRED)
find_program(TAR_EXEC   tar     REQUIRED)

function(generate_from_resource_file NAME RES OUT_CPP OUT_H XXD_NAME EVAL)
    set(_in   "${RES}")
    set(_outc "${CMAKE_CURRENT_BINARY_DIR}/${OUT_CPP}")
    set(_outh "${CMAKE_CURRENT_BINARY_DIR}/${OUT_H}")

    add_custom_command(
        OUTPUT "${_outc}" "${_outh}"
        COMMAND "${CMAKE_SOURCE_DIR}/script/gen_header.sh" "${_outc}" "${_outh}" "${XXD_NAME}" "${_in}" "${CMAKE_CURRENT_BINARY_DIR}/compress" "${CMAKE_CURRENT_BINARY_DIR}/xxd" ${EVAL}
        DEPENDS "${_in}" "${CMAKE_SOURCE_DIR}/script/gen_header.sh" "${CMAKE_SOURCE_DIR}/script/cmd.eval.sh" compress xxd
        VERBATIM
    )

    add_library(${NAME} STATIC "${_outc}" "${_outh}")
endfunction()

generate_from_resource_file(commandReadline "${CMAKE_SOURCE_DIR}/command.readline" command.readline.cpp command.readline.h command_readline true)
generate_from_resource_file(langJSON "${CMAKE_BINARY_DIR}/lang.json" lang.json.cpp lang.json.h lang_json false)
generate_from_resource_file(LICENSE "${CMAKE_SOURCE_DIR}/../LICENSE" LICENSE.cpp LICENSE.h LICENSE false)
generate_from_resource_file(img_8f87efc1c0d8fc8c "${CMAKE_SOURCE_DIR}/../img/8f87efc1c0d8fc8c.png" img_8f87efc1c0d8fc8c.cpp img_8f87efc1c0d8fc8c.h img_8f87efc1c0d8fc8c false)
generate_from_resource_file(ccdbrc "${CMAKE_SOURCE_DIR}/../ccdbrc.example" ccdbrc.cpp ccdbrc.h ccdbrc false)
generate_from_resource_file(default_color_scheme_txt  "${CMAKE_SOURCE_DIR}/default_color_scheme.txt" default_color_scheme.cpp default_color_scheme.h default_color_scheme false)

add_custom_command(
        OUTPUT "${CMAKE_BINARY_DIR}/lang.json"
        COMMAND "CMAKE_SOURCE_DIR=${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/script/gen_add_help.sh" "${CMAKE_SOURCE_DIR}/lang.json" "${CMAKE_BINARY_DIR}/lang.json"
        DEPENDS "${CMAKE_SOURCE_DIR}/lang.json" "${CMAKE_SOURCE_DIR}/script/gen_add_help.sh"
                "${CMAKE_SOURCE_DIR}/additional_help/additional_help.en.txt"
                "${CMAKE_SOURCE_DIR}/additional_help/additional_help.zh_CN.txt"
        VERBATIM
)
set(HelpLangs)
set(help_bag)
set(help_dep)
function(lang_add_help LANG)
    list(APPEND HelpLangs additionalHelp_${LANG})
    list(APPEND help_bag "${CMAKE_BINARY_DIR}/additional_help.${LANG}.cpp" "${CMAKE_BINARY_DIR}/additional_help.${LANG}.h")
    list(APPEND help_dep "${CMAKE_SOURCE_DIR}/additional_help/additional_help.${LANG}.txt")
    generate_from_resource_file(additionalHelp_${LANG} "${CMAKE_SOURCE_DIR}/additional_help/additional_help.${LANG}.txt" additional_help.${LANG}.cpp additional_help.${LANG}.h additional_help_${LANG} false)
    set(HelpLangs ${HelpLangs} PARENT_SCOPE)
    set(help_bag ${help_bag} PARENT_SCOPE)
endfunction()

lang_add_help(en)
lang_add_help(zh_CN)

add_custom_command(OUTPUT additional_help.h
        COMMAND cat ${CMAKE_BINARY_DIR}/additional_help.*.h > ${CMAKE_BINARY_DIR}/additional_help.h
        DEPENDS ${HelpLangs} ${help_dep} ${help_bag}
)

file(TOUCH ${CMAKE_BINARY_DIR}/additional_help.h)
add_library(AddiHelp STATIC
        ${help_bag} additional_help.h
)

function(generate_from_resource_dir NAME RES OUT_CPP OUT_H XXD_NAME)
    set(_in   "${RES}")
    set(_outc "${CMAKE_CURRENT_BINARY_DIR}/${OUT_CPP}")
    set(_outh "${CMAKE_CURRENT_BINARY_DIR}/${OUT_H}")

    add_custom_command(
            OUTPUT  "${_in}.tar"
            COMMAND /bin/sh -c "TMP=$(mktemp -d) && if command -v fsutil.exe; then fsutil.exe file setCaseSensitiveInfo C:/cygwin64/tmp/$(basename $TMP) enable || true; fi && cp -r ${_in} $TMP && ${TAR_EXEC} -cf ${_in}.tar -C $TMP $(basename ${_in})/ && rm -rf $TMP"
            DEPENDS NCURSES
            VERBATIM
    )

    add_custom_command(
            OUTPUT "${_outc}" "${_outh}"
            COMMAND "${CMAKE_SOURCE_DIR}/script/gen_header.sh" "${_outc}" "${_outh}" "${XXD_NAME}" "${_in}.tar" "${CMAKE_CURRENT_BINARY_DIR}/compress" "${CMAKE_CURRENT_BINARY_DIR}/xxd" false
            DEPENDS "${_in}.tar" "${CMAKE_SOURCE_DIR}/script/cmd.eval.sh" "${CMAKE_SOURCE_DIR}/script/gen_header.sh" compress xxd
            VERBATIM
    )

    add_library(${NAME} STATIC "${_outc}" "${_outh}")
endfunction()
generate_from_resource_dir(Zterminfotar ${CMAKE_BINARY_DIR}/ncurses/install/share/terminfo terminfotar.cpp terminfotar.h terminfotar)
generate_from_resource_file(tar.exe "${CMAKE_BINARY_DIR}/tar/install/bin/tar" tar.cpp tar.h tar_exe false)
add_dependencies(tar.exe TAR)

add_compile_options(-fPIC)
set(RE2_INSTALL OFF CACHE BOOL "Disable re2 installation" FORCE)
add_subdirectory(ExternalLibraries/abseil-cpp-20260817.0)
add_subdirectory(ExternalLibraries/re2-2da0056814cf180480a19f5cf811e7e1c054bf6d)

set(CCDB_SRC_FILES
        misc/Readline.cpp               include/Readline.h
        misc/color.cpp                  include/colors.h
        misc/utils.cpp                  include/utils.h
        misc/utils.backtracer.cpp
        misc/utils.gettext.cpp
        misc/utils.terminal.cpp
        misc/utils.string.cpp
        misc/utils.time.cpp
        misc/execute.cpp
        misc/config.cpp                 include/config.h
        misc/args.cpp                   include/args.h
        misc/sort.cpp
        misc/json.cpp                   include/json.hpp
        misc/term_name.cpp              include/term_name.h
        misc/httplib_communication_bridge.cpp
        include/httplib_communication_bridge.h
        misc/pull_subinfo.cpp           include/pull_subinfo.h

        misc/upgrade.cpp
        include/print.h

        ccdb/main.cpp
        ccdb/ccdb.cpp
        ccdb/ccdb.misc.cpp
        ccdb/ccdb.input.cpp
        ccdb/ccdb.get.cpp
        ccdb/ccdb.get_connections.cpp
        ccdb/ccdb.get_log.cpp
        ccdb/ccdb.set.cpp
        ccdb/ccdb.nload.cpp
        ccdb/backend_communication_bridge.cpp   include/backend_communication_bridge.h
        ccdb/ccdb.print_table.cpp       include/ccdb.h
        ccdb/ccdb.continuous_table.cpp
        ccdb/ccdb.get_rules.cpp

        versions.cpp                    include/versions.h
        misc/utils.bin.cpp
)

# CCDB
if ("${CMAKE_BUILD_STATIC}" STREQUAL "True")
    add_executable(ccdb ${CCDB_SRC_FILES})
    target_compile_definitions(ccdb PRIVATE __STATIC_MUSL__=1)
    if (NOT "${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
        target_compile_options(ccdb PRIVATE -fwhole-program)
        target_link_options(ccdb PRIVATE -fwhole-program)
    endif ()
else ()
    add_library(ccdb SHARED ${CCDB_SRC_FILES})
    # DT_RELR requires a compatible runtime loader. Skip AppImage and cross builds.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CCDB_APPIMAGE_BUILD AND NOT CMAKE_CROSSCOMPILING)
        include(CheckCSourceCompiles)
        include(CheckLinkerFlag)
        check_c_source_compiles("
            #include <features.h>
            #if !__GLIBC_PREREQ(2, 36)
            #error Loader lacks DT_RELR support
            #endif
            int main(void) { return 0; }" CCDB_GLIBC_RELR)
        check_linker_flag(C "LINKER:-z,pack-relative-relocs" CCDB_LINKER_RELR)
        if(CCDB_GLIBC_RELR AND CCDB_LINKER_RELR)
            option(CCDB_USE_RELR "Pack relative relocations (requires glibc 2.36+)" ON)
            if(CCDB_USE_RELR)
                target_link_options(ccdb PRIVATE "LINKER:-z,pack-relative-relocs")
            endif()
        endif()
    endif()
endif ()

if(NOT CMAKE_CROSSCOMPILING)
    set(tar_binary "${CMAKE_BINARY_DIR}/tar/install/bin/tar")
    set(tar_header "${CMAKE_CURRENT_BINARY_DIR}/tar_version.h")
    add_custom_command(OUTPUT "${tar_header}"
        COMMAND "${CMAKE_COMMAND}" "-DTAR_BINARY=${tar_binary}" "-DOUTPUT=${tar_header}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/TarVersion.cmake"
        DEPENDS TAR "${tar_binary}" cmake/TarVersion.cmake
        VERBATIM)
    target_sources(ccdb PRIVATE "${tar_header}")
    set_property(SOURCE versions.cpp APPEND PROPERTY COMPILE_DEFINITIONS CCDB_EMBED_TAR_VERSION)
endif()

target_include_directories(ccdb PRIVATE ./include ${READLINE_INCLUDE_DIR} ${CMAKE_BINARY_DIR})
# GitHub release redirects can carry Content-Security-Policy headers above 8 KiB.
# Keep this consistent across translation units using the header-only HTTP library.
target_compile_definitions(ccdb PRIVATE
        CMAKE_EXECUTABLE_BUILD_ARGUMENTS="${CCDB_BUILD_ARGUMENTS}"
        CCDB_VERSION="${CCDB_VERSION}"
        CPPHTTPLIB_OPENSSL_SUPPORT
        CPPHTTPLIB_HEADER_MAX_LENGTH=32768
)
target_link_libraries(ccdb PRIVATE
        ccdb_utf8proc
        AddiHelp langJSON commandReadline LICENSE Zterminfotar tar.exe ccdbrc default_color_scheme_txt
        openssl::openssl libpsl::libpsl icu4c::icu4c
        re2::re2
)
option(CCDB_WITH_GEOIP_AWARE_IP_SORTING "Group IPs by network, city and country" OFF)
if(CCDB_WITH_GEOIP_AWARE_IP_SORTING AND NOT WIN32)
    set(CCDB_GEOIP_FILE "${CMAKE_CURRENT_SOURCE_DIR}/resources/GeoLite2-City.mmdb" CACHE FILEPATH
        "GeoLite2 City database to embed into CCDB")
    add_subdirectory(ExternalLibraries/libmaxminddb-1.13.3 EXCLUDE_FROM_ALL)
    generate_from_resource_file(ccdb_geoip_database "${CCDB_GEOIP_FILE}"
        geoip_database.cpp geoip_database.h geoip_database false)
    set_target_properties(ccdb_geoip_database PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(ccdb PRIVATE maxminddb::maxminddb ccdb_geoip_database)
    target_compile_definitions(ccdb PRIVATE CCDB_WITH_GEOIP_AWARE_IP_SORTING=1)
endif()
add_dependencies(ccdb READLINE OPENSSL compress LIBPSL LIBUNWIND)
target_compile_options(ccdb PRIVATE -fno-omit-frame-pointer -g3 -gdwarf-4 -fstack-protector-all)

find_program(GIT_EXEC NAMES git REQUIRED)
find_program(HEAD_EXEC NAMES head REQUIRED)

if(NOT DEFINED GIT_HASH)
    execute_process(
        COMMAND /bin/sh -c "echo -n $(git ls-remote ${CMAKE_SOURCE_DIR}/.. HEAD | head -c 8)"
        OUTPUT_VARIABLE GIT_HASH
)
    set(GIT_HASH "${GIT_HASH}" CACHE STRING "${GIT_HASH}")
endif()

target_compile_definitions(ccdb PRIVATE GIT_HASH="${GIT_HASH}")
target_link_libraries(ccdb PRIVATE libunwind::libunwind caches)
target_compile_definitions(ccdb PRIVATE ENABLE_CRASH_CATCHER=1 UNW_LOCAL_ONLY=1)
target_compile_options(ccdb PRIVATE -rdynamic -fPIC)
add_dependencies(ccdb LIBUNWIND)

if ("${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
    if ("${CMAKE_SANITIZER_TYPE}" STREQUAL "address")
        target_compile_options(ccdb PRIVATE -fsanitize=address -fsanitize=undefined)
        target_link_libraries(ccdb PRIVATE asan ubsan atomic readline::readline ncurses::ncurses)
    elseif ("${CMAKE_SANITIZER_TYPE}" STREQUAL "thread")
        target_compile_options(ccdb PRIVATE -fsanitize=thread -fno-sanitize-recover=undefined -fno-sanitize=undefined)
        target_link_libraries(ccdb PRIVATE tsan atomic readline::readline ncurses::ncurses)
    else()
        target_link_libraries(ccdb PRIVATE atomic readline::readline ncurses::ncurses)
    endif()
    target_compile_options(ccdb PRIVATE -fconcepts-diagnostics-depth=3 -O0 -g3 -std=gnu++26 -freflection)
    target_compile_definitions(ccdb PRIVATE __DEBUG__=1)
else ()
    set(LD_STATIC "")
    if ("${CMAKE_BUILD_STATIC}" STREQUAL "True")
        if (NOT "${CLANG}" STREQUAL "True")
            set(LD_STATIC "-static-libgcc;-static-libstdc++")
        endif ()
        set_target_properties(ccdb PROPERTIES LINK_SEARCH_START_STATIC 1)
        set_target_properties(ccdb PROPERTIES LINK_SEARCH_END_STATIC 1)
        set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
    else ()
        target_compile_options(ccdb PRIVATE -fuse-linker-plugin)
        target_link_options(ccdb PRIVATE -fuse-linker-plugin)
    endif ()
    string(REPLACE " " ";" CC_ADDITIONAL_OPTIONS_CHAIN "${CC_ADDITIONAL_OPTIONS}")
    string(REPLACE " " ";" LD_ADDITIONAL_OPTIONS_CHAIN "${LD_ADDITIONAL_OPTIONS}")
    target_compile_options(ccdb PRIVATE -O3 ${CC_ADDITIONAL_OPTIONS_CHAIN})
    target_link_options(ccdb PRIVATE ${LD_STATIC} -O3 ${LD_ADDITIONAL_OPTIONS_CHAIN})
    if ("${CLANG}" STREQUAL "True")
        target_link_libraries(ccdb PRIVATE readline::readline ncurses::ncurses)
    else ()
        target_link_libraries(ccdb PRIVATE readline::readline ncurses::ncurses atomic)
    endif ()
    add_dependencies(ccdb READLINE NCURSES)
    target_compile_definitions(ccdb PRIVATE NCURSES_STATIC USE_TSL_HOPSCOTCH_MAP)
    target_compile_options(ccdb PRIVATE -O3 -flto -fdevirtualize-at-ltrans -fno-omit-frame-pointer -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -Wl,--gc-sections -D_FORTIFY_SOURCE=2 -fno-rtti -fvisibility=hidden)
    target_link_options(ccdb PRIVATE -Wl,--version-script=${CMAKE_SOURCE_DIR}/script/stripper.map -flto -fdevirtualize-at-ltrans -O3 -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -Wl,--gc-sections -D_FORTIFY_SOURCE=2)
endif ()

if ("${CCDB_COMPILE_WITH_IMG}" STREQUAL "True")
    set(PNG_SHARED OFF)
    set(PNG_STATIC ON)
    set(PNG_TESTS OFF)
    set(PNG_TOOLS OFF)
    add_subdirectory(misc/img/libpng-1.6.58)
    add_dependencies(png_static ZLIB::ZLIBSTATIC)
    add_library(tiv STATIC misc/img/CImg.h misc/img/tiv_lib.cpp misc/img/tiv_lib.h misc/img/libtiv.cpp)
    target_compile_options(tiv PRIVATE -std=c++23 -Wall -fexceptions)
    target_include_directories(tiv PRIVATE
            misc/img/libpng-1.6.58
            "${CMAKE_BINARY_DIR}/misc/img/libpng-1.6.58/"
            "${CMAKE_BINARY_DIR}"
            include
            "misc/img/zlib-1.3.2"
            "${CMAKE_BINARY_DIR}/misc/img/zlib-1.3.2")
    target_include_directories(ccdb PRIVATE
            misc/img/libpng-1.6.58
            "${CMAKE_BINARY_DIR}/misc/img/libpng-1.6.58/"
            "${CMAKE_BINARY_DIR}"
            include misc/img)
    target_link_libraries(tiv PRIVATE png_static img_8f87efc1c0d8fc8c)
    add_dependencies(tiv png_static)
    target_link_libraries(ccdb PRIVATE tiv)
    target_compile_definitions(ccdb PRIVATE __USE_IMG__=1 cimg_display=0)
    target_compile_definitions(tiv PRIVATE cimg_use_png=1 cimg_display=0)
endif ()

if(CCDB_VERSION MATCHES [[^[0-9]+\.[0-9]+\.[0-9]+-rc[0-9]+$]])
    target_compile_definitions(ccdb PRIVATE RELEASE_CANDIDATE_PRE_RELEASE_BUILD=1)
endif()

if (NOT "${CMAKE_BUILD_STATIC}" STREQUAL "True")
    find_program(OBJDUMP_EXEC NAMES objdump REQUIRED)
    find_program(SORT_EXEC NAMES sort REQUIRED)
    add_custom_command(
            OUTPUT ${CMAKE_BINARY_DIR}/ccdb.debug_info.txt
            COMMAND /bin/sh -c "${OBJDUMP_EXEC} -Tt ${CMAKE_BINARY_DIR}/libccdb.so | grep '\.text' | awk '{print $1, $NF}' | sort | uniq | grep -E '^[0-9|a-f|A-F]+' > ${CMAKE_BINARY_DIR}/ccdb.debug_info.txt"
            COMMENT "Generating object tracer..."
            DEPENDS ccdb
            VERBATIM
    )

    generate_from_resource_file(textDebugInfo
            "${CMAKE_BINARY_DIR}/ccdb.debug_info.txt"
            ccdb.debug_info.c
            ccdb.debug_info.h
            debugInfo false)

    add_custom_command(
            OUTPUT ${CMAKE_BINARY_DIR}/main.c
            COMMAND echo "extern int main_(int, char**); int main(int argc, char**argv) { return main_(argc, argv); }" > ${CMAKE_BINARY_DIR}/main.c
            VERBATIM
    )

    add_executable(ccdb.exe ${CMAKE_BINARY_DIR}/main.c)
    target_link_libraries(ccdb.exe PRIVATE ccdb textDebugInfo)

    if (NOT "${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
        target_compile_options(ccdb.exe PRIVATE -O3 -flto -fuse-linker-plugin -fdevirtualize-at-ltrans -fno-omit-frame-pointer -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -Wl,--gc-sections -D_FORTIFY_SOURCE=2 -fno-rtti -fvisibility=hidden -fwhole-program)
        target_link_options(ccdb.exe PRIVATE -flto -fuse-linker-plugin -fdevirtualize-at-ltrans -O3 -ffast-math -fstrict-aliasing -fdata-sections -ffunction-sections -Wl,--gc-sections -D_FORTIFY_SOURCE=2 -fwhole-program)
    else ()
        target_compile_options(ccdb.exe PRIVATE -O0 -g3 -gdwarf-4 -fno-omit-frame-pointer)
        target_link_options(ccdb.exe PRIVATE -O0 -g3 -gdwarf-4 -fno-omit-frame-pointer)
    endif()

    find_program(PATCHELF_EXEC NAMES patchelf REQUIRED)
    find_program(STRIP_EXEC NAMES strip REQUIRED)
    find_program(FILE_EXEC NAMES file REQUIRED)
    add_custom_target(copy_ccdb ALL
            COMMAND cp ccdb.exe ccdb
            COMMAND ${PATCHELF_EXEC} --set-rpath $ORIGIN ccdb
            COMMAND ${PATCHELF_EXEC} --add-rpath $ORIGIN/lib ccdb
            COMMAND ${PATCHELF_EXEC} --add-rpath /usr/lib ccdb
            COMMAND ${PATCHELF_EXEC} --add-rpath /lib ccdb
        COMMAND /bin/sh -c "file ccdb | sed -E 's/.*interpreter[[:space:]]([^,]+),.*/\\1/g' > interpreter.txt"
            COMMAND /bin/sh -c "cp $(cat interpreter.txt) ${CMAKE_BINARY_DIR}/"
            COMMAND /bin/sh -c "strip -g -S -d --strip-debug --strip-unneeded ${CMAKE_BINARY_DIR}/$(basename $(cat interpreter.txt))"
            COMMAND /bin/sh -c "ldd ccdb | grep -Ev 'libccdb.so|linux-vdso.so' | grep '=>' | sed -E \"$(cat ${CMAKE_SOURCE_DIR}/script/rule.txt)\" > libs.txt"
            COMMAND /bin/sh -c "rm -rf libs && mkdir -p libs && for file in $(cat libs.txt); do cp $file libs/; done"
            DEPENDS ccdb.exe ccdb
            BYPRODUCTS ccdb interpreter.txt libs.txt
            VERBATIM
    )
    add_dependencies(copy_ccdb ccdb.exe ccdb)

    if ("${CCDB_APPIMAGE_BUILD}" STREQUAL "True")
        message(STATUS "Enabled CCDB_APPIMAGE_BUILD")
        target_compile_definitions(ccdb PRIVATE APPIMAGE_BUILD=1)
        set(ARCHNAME "")
        if (CMAKE_SYSTEM_PROCESSOR MATCHES "(x86_64|AMD64|amd64)")
            set(ARCHNAME "x86_64")
        elseif (CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64")
            set(ARCHNAME "aarch64")
        endif ()
        message(STATUS "Arch determined to be ${ARCHNAME} from ${CMAKE_SYSTEM_PROCESSOR}")
        add_custom_target(static_ccdb ALL
                COMMAND rm -rf CCDB.AppDir/
                COMMAND /bin/sh -c "if ! [ -e appimagetool.finish ]; then curl -L https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-${ARCHNAME}.AppImage -o appimagetool && chmod +x appimagetool && touch appimagetool.finish; fi"
                COMMAND mkdir -p CCDB.AppDir/
                COMMAND cp ${CMAKE_SOURCE_DIR}/script/ccdb.desktop CCDB.AppDir/
                COMMAND cp ${CMAKE_SOURCE_DIR}/resources/ccdb.svg CCDB.AppDir/
                COMMAND cp ${CMAKE_SOURCE_DIR}/resources/ccdb.png CCDB.AppDir/
                COMMAND mv libs CCDB.AppDir/
                COMMAND cp ccdb CCDB.AppDir/
                COMMAND cp libccdb.so CCDB.AppDir/libs/ && strip -g -S -d --strip-debug --strip-unneeded CCDB.AppDir/libs/libccdb.so
                COMMAND /bin/sh -c "cp $(basename $(cat interpreter.txt)) CCDB.AppDir/"
                COMMAND /bin/sh -c "cat ${CMAKE_SOURCE_DIR}/script/AppRun | sed s/INTERPRETER/$(basename $(cat interpreter.txt))/g > CCDB.AppDir/AppRun"
                COMMAND chmod +x CCDB.AppDir/AppRun
                COMMAND ./appimagetool CCDB.AppDir
                DEPENDS copy_ccdb
                VERBATIM
        )
    endif ()

endif ()
