// utils/crash_report.h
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

#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace ccdb
{
#ifdef ENABLE_CRASH_CATCHER
    class init_crash_report_t
    {
    private:
        std::string crash_log_destination;
        std::string additional_prefix;
        std::thread init_thread;

    public:
        struct flatSymbolicTable_t
        {
            uint64_t symval{};
            uint64_t symoff{};
            uint64_t size{};
            char name[256]{};
        };

        std::vector<flatSymbolicTable_t> flatSymbolicTable, flatObjectRuntimeTable;
        uint64_t landmark_addr_in_symbol_map = UINT64_MAX;

        uint64_t flatObjectRuntimeTable_literal_size = 0;
        flatSymbolicTable_t * flatObjectRuntimeTable_literal = nullptr;

        flatSymbolicTable_t * flatSymbolicTable_literal = nullptr;
        uint64_t flatSymbolicTable_Size_literal = 0;
        const char * crash_log_destination_literal = nullptr;
        size_t crash_log_destination_literal_size = 0;
        const char * additional_prefix_literal = nullptr;
        size_t additional_prefix_size = 0;

        init_crash_report_t();
        ~init_crash_report_t();
    };

    extern init_crash_report_t init_crash_report;
    const init_crash_report_t::flatSymbolicTable_t * GetBacktrace(const init_crash_report_t::flatSymbolicTable_t *, uint64_t /* sym map size */, uint64_t /* sym */) noexcept;
#endif
}
