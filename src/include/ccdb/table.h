// ccdb/table.h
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

#include "table_context.h"
#include <algorithm>
#include <functional>
#include <iterator>
#include <ranges>

namespace ccdb
{
    template <typename T> concept Iterator = std::forward_iterator<T>;

    template < typename Itr_ >
    std::pair<Itr_, Itr_> make_screen_vector_frame(const Itr_ begin, const Itr_ end, const uint64_t ScopeSize,
        const int current_skip_lines, const int get_line_size, const int start_line, const uint64_t window_frame_size)
    {
        if (begin == end) return { };
        if (current_skip_lines >= ScopeSize) return { }; // throw std::logic_error("Internal BUG");
        const uint64_t endScope = current_skip_lines +
            std::min(static_cast<long>(get_line_size - start_line),
                    static_cast<long>(ScopeSize) - current_skip_lines);
        const auto offset_end = std::min(
            std::min(endScope, ScopeSize),
            current_skip_lines + window_frame_size);
        return { std::ranges::next(begin, current_skip_lines, end),
                 std::ranges::next(begin, static_cast<std::iter_difference_t<Itr_>>(offset_end), end) };
    }

    namespace table_detail {
        template<class I, class S> auto range(const std::pair<I, S> & pair)
        { return std::ranges::subrange(pair.first, pair.second); }
        template<std::ranges::forward_range R> auto range(R & value)
        { return std::ranges::ref_view(value); }

        // This deliberately rejects owning string conversions from proxy elements.
        inline std::string_view text(std::string_view value) { return value; }
        inline std::string_view text(const std::string & value) { return value; }
        inline const std::string & text(const std::reference_wrapper<const std::string> value)
        { return value.get(); }
        inline const std::string & text(const std::reference_wrapper<std::string> value)
        { return value.get(); }
        int display_width(std::string_view);
        int append_pager_line(std::string & output, const std::string & line, int left, int columns);
        std::u32string decode(std::string_view);
        std::string make_border(std::span<const int>, const char *);
        void append_cell(std::string &, std::string_view, int, int);
        void print_status(const print_table_context_t &, std::ostream &, int, int, int, uint64_t, int,
                          const std::string &);
        class table_frame_formatter_t {
            const print_table_context_t & context_;
            const std::string cursor_style_;
            const char32_t cursor_;
            const std::string search_style_;
            [[nodiscard]] std::u32string format_search_line(int) const;
        public:
            explicit table_frame_formatter_t(const print_table_context_t &);
            [[nodiscard]] std::string format(std::string_view, int, int, int, int) const;
        };
        struct line_printer_t {
            const print_table_context_t & context;
            print_table_context_t::width_cache_t & width_cache;
            uint64_t horizontal_offset;
            const std::string & border_style;
            std::ostream & frame;
            std::ostream & text_output;
            int & rendered_line_count;
            int & matches;
            int tab_space_size;
            std::u32string search_pattern;
            line_printer_t(const print_table_context_t &, print_table_context_t::width_cache_t &,
                           uint64_t, const std::string &, std::ostream &, std::ostream &, int &, int &);
            void operator()(std::string_view, const std::string &) const;
        };
        std::string row_style(const print_table_context_t &, int, int, const std::string &);
    }
}
