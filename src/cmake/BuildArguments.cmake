# Run before project() and option() replace the command-line cache help strings.
# Remember names only, so reconfiguration picks up changed values and -U removals.
function(ccdb_collect_build_arguments)
    get_cmake_property(keys CACHE_VARIABLES)
    list(SORT keys)
    set(names "")
    set(arguments "")
    foreach(key IN LISTS keys)
        get_property(help CACHE "${key}" PROPERTY HELPSTRING)
        if(NOT help STREQUAL "No help, variable specified on the command line."
           AND NOT key IN_LIST CCDB_ARGUMENT_NAMES)
            continue()
        endif()
        list(APPEND names "${key}")
        get_property(value CACHE "${key}" PROPERTY VALUE)
        if(NOT value MATCHES "^[a-zA-Z0-9_./:=,+@%-]*$")
            string(REPLACE "'" "'\\''" value "${value}")
            set(value "'${value}'")
        endif()
        string(APPEND arguments " -D${key}=${value}")
    endforeach()
    set(CCDB_ARGUMENT_NAMES "${names}" CACHE INTERNAL "Detected CMake -D argument names")
    string(STRIP "${arguments}" arguments)

    # Escape the C string, including characters special to CMake lists,
    # generator expressions and native build tools.
    string(REPLACE "\\" "\\\\" arguments "${arguments}")
    string(REPLACE "\"" "\\\"" arguments "${arguments}")
    string(REPLACE "\n" "\\n" arguments "${arguments}")
    string(REPLACE "\r" "\\r" arguments "${arguments}")
    string(REPLACE ";" "\\073" arguments "${arguments}")
    string(REPLACE "#" "\\043" arguments "${arguments}")
    string(REPLACE "$" "\\044" arguments "${arguments}")
    set(CCDB_BUILD_ARGUMENTS "${arguments}" PARENT_SCOPE)
endfunction()

ccdb_collect_build_arguments()
