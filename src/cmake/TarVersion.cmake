# Capture the bundled executable's banner, including its license and authors.
execute_process(COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C "${TAR_BINARY}" --version
    OUTPUT_VARIABLE banner COMMAND_ERROR_IS_FATAL ANY)
string(REGEX REPLACE "\n+$" "" banner "${banner}")
string(REPLACE "\n" "\n --- " banner "${banner}")
file(WRITE "${OUTPUT}" "constexpr char tar_banner[] = R\"tar(     tar:\n --- ${banner}\n)tar\";\n")
