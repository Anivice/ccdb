// ccdb/process.h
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

#include <atomic>
#ifndef __WINDOWS_MSVC_BUILD__
#include <csignal>
#include <cstdlib>
#include <functional>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace ccdb
{
    extern std::atomic<int> g_pid;

#ifndef __WINDOWS_MSVC_BUILD__
    template <
        typename... ArgsForFetcherChild, typename... ArgsForFetcherParent,
        typename ChildFunc = std::function<bool(int, ArgsForFetcherChild...)>,
        typename ParentFunc = std::function<bool(int, ArgsForFetcherParent...)>
    >
    [[nodiscard]] bool detach_execute(
        const ChildFunc & child_func, ArgsForFetcherChild... args_for_fetcher_child,
        const ParentFunc & parent_func, ArgsForFetcherParent... args_for_fetcher_parent,
        int timeout_ms);

#include "../detach_execute.inl"
#endif
}
