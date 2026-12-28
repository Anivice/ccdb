// ccdb/table_context.h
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

#include "backend_communication_bridge.h"
#include "tsl/hopscotch_map.h"
#include <atomic>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ccdb
{
    using String = std::string;
    using HashType = String;
    using OverrideColorType = tsl::hopscotch_map<uint64_t, std::string>;
    using StringIteratorType = std::vector<String>::const_iterator;
    using StringScopeType = std::pair<StringIteratorType, StringIteratorType>;
    using PrintTableHideIteratorType = std::vector < bool >::const_iterator;
    using PrintTableHideScopeType = std::pair < PrintTableHideIteratorType, PrintTableHideIteratorType >;
    using ColumnAlignmentIteratorType = std::vector < int >::const_iterator;
    using ColumnAlignmentScopeType = std::pair < ColumnAlignmentIteratorType, ColumnAlignmentIteratorType >;

    struct search_view_t {
        std::atomic_bool paste_unavailable{false};
        std::atomic_int anchor{-1};
        std::atomic_int first{0};
        std::atomic_uint revision{0};
        int column = 0; // Written and consumed by the frame producer only.
    };

    struct notification_view_t {
        // The input watcher posts actions. Only the frame producer owns the viewport.
        std::atomic_bool active{false}, dismiss{false};
        std::atomic_int dx{0}, dy{0}, pages{0}, horizontal_edge{0};
        std::vector<std::string> lines;
        int width = 0, left = 0, top = 0;

        bool pending() const { return dismiss || dx != 0 || dy != 0 || pages != 0 || horizontal_edge != 0; }
    };

    struct print_table_context_t
    {
        enum class output_mode_t
        {
            frame, // Return a viewport with scrollbars and a search/status line.
            full_table, // Write the complete table, including its bottom border.
            unpaged_table // Write untrimmed lines with the existing no-pager footer behavior.
        };

        PrintTableHideScopeType hidden_columns{};
        int horizontal_offset = 0; // Display columns skipped at the left edge.
        std::atomic_int * max_horizontal_offset = nullptr; // Also enables horizontal clipping in frame mode.
        output_mode_t output_mode = output_mode_t::frame;
        // Borrowed text and styles; valid for the duration of print_table().
        std::string_view external_banner;
        struct notification_t {
            std::string_view text;
            std::string_view foreground;
            notification_view_t * view = nullptr;
        } notification{};
        int row_offset = 0; // Data rows skipped at the top.
        std::atomic_int * max_row_offset = nullptr;
        const OverrideColorType * row_colors = nullptr; // Zero-based data row indices.
        std::span<const std::string_view> screen_line_colors; // One-based rendered line indices.
        std::ostream * output_stream = nullptr; // Text output destination; nullptr calls pager().
        std::atomic_bool * show_search = nullptr;
        ccdb_atomic_t < std::u32string > * search_content = nullptr;
        search_view_t * search_view = nullptr;
        std::atomic_int * search_cursor = nullptr; // Code point offset in search_content.
        std::string_view search_pattern;
        ColumnAlignmentScopeType column_alignment{}; // 0: left, 1: right, 2: center.
        int terminal_height = 0;
        int terminal_width = 0;

        int * status_width = nullptr; // Width before the horizontal scrollbar, used for mouse positioning.
        struct width_cache_t
        {
            std::vector<uint32_t> value_screen_widths;
            std::vector<int> visible_column_widths;
            std::vector<int> title_screen_widths;
            std::vector<uint32_t> column_widths;
            std::vector<int> line_widths;
            std::vector<int> trimmed_line_widths;

            // A sorted snapshot can keep its data widths while live titles change.
            bool snapshot_rows = false;
            std::vector<uint32_t> snapshot_maxima;

            // Opt in only for fixed titles and immutable rows prepended at the
            // front and evicted from the back. Accumulate across skipped frames.
            bool prepend_only = false;
            std::size_t pending_rows = 0;
            bool measured = false;

            void rows_prepended(std::size_t count)
            {
                prepend_only = true;
                pending_rows += count;
            }
        };
        width_cache_t * width_cache = nullptr; // Reuse numeric/clipping buffers; never retain source strings.

        struct {
            const char * vertical;
            const char * horizontal;
        } scroll_lock_labels{};
    };
}
