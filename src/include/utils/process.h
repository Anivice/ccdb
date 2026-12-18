// utils/process.h
//
// Copyright 2026 Anivice Ives
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY// without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "platform.h"
#include <concepts>
#include <string>
#include <vector>
#include <utility>
#ifndef __WINDOWS_MSVC_BUILD__
#include <sys/types.h>
#endif

namespace ccdb::utils
{
    /// Get environment variable (safe)
    /// @param name Name of the environment variable
    /// @return Return the environment variable, or empty string if unset
    std::string getenv(const std::string& name) noexcept;

    /// Set environment variable
    /// @param name Name of the environment variable
    /// @return Return the environment variable, or empty string if unset
    void setenv(const std::string& name, const std::string & value) noexcept;

    struct cmd_status
    {
        std::string fd_stdout; // normal output
        std::string fd_stderr; // error information
        int exit_status{}; // exit status
    };

    /// execute a command
    /// @param cmd Command
    /// @param args Command args
    /// @param input Provided stdin of the subprocess
    /// @param child_interactive
    /// @return Command status
    cmd_status exec_command_(
        const std::string &cmd,
        const std::vector<std::string> &args,
        const std::string &input, bool child_interactive);

    // Concept for a single type that behaves like a string
    template<typename T> concept StringLike = std::convertible_to < T, std::string >;

    // Variadic concept for convenience (all pack elements satisfy StringLike)
    template<typename... Ts> concept all_string_like = (StringLike<Ts> && ...);

    /// execute commands for pager specific programs
    /// @tparam Strings command arguments, must be a string
    /// @param cmd Command
    /// @param input stdin for the subprocess
    /// @param args String arguments for the subprocess
    template < typename... Strings > requires all_string_like<Strings...>
    cmd_status exec_command(const std::string& cmd, const std::string &input, Strings&&... args)
    {
        const std::vector < std::string > vec { std::forward<Strings>(args)... };
        return exec_command_(cmd, vec, input, false);
    }

    /// execute commands for pager specific programs
    /// @tparam Strings command arguments, must be a string
    /// @param cmd Command
    /// @param input stdin for the subprocess
    /// @param args String arguments for the subprocess
    template < typename... Strings > requires all_string_like<Strings...>
    cmd_status exec_command2(const std::string& cmd, const std::string &input, Strings&&... args)
    {
        const std::vector < std::string > vec { std::forward<Strings>(args)... };
        return exec_command_(cmd, vec, input, true);
    }

    /// Check if pager is invokable
    /// @return true if available, false if not
    bool is_less_available();

    ssize_t cur_mem_size();

    cmd_status tar(const std::vector<std::string> & args, const std::string & to_write);
}
