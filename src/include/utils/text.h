// utils/text.h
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
#include <string>
#include <string_view>
#include <vector>
#include "string_replace.h"
#include "utf8.h"
#include "tsl/hopscotch_map.h"
#include <type_traits>

namespace ccdb::utils
{
    std::vector<std::string> splitString(const std::string& s, char delim = ' ');

    /// Split commands using Readline history library
    /// @param line Command
    /// @param delims Delimiters
    /// @return Splitted string in std::vector<std::string>
    std::vector<std::string> split_via_history(const std::string& line, const std::string& delims = " \t\n");

    /// UTF8 std::string to std::u32string
    /// @param s UTF8 string
    /// @return UTF32 string
    std::u32string utf8_to_u32(const std::string& s);

    /// Character display width
    extern bool NO_0xFE0F_EXPAND_EMOJI;

    class UnicodeDisplayWidth {
    private:
        static int get_char_width(char32_t c);

    public:
        // Length is in input units (UTF-8 bytes or UTF-32 code points).
        struct Cluster {
            std::size_t length;
            int width;
        };
        static Cluster next_cluster(std::string_view text);
        static Cluster next_cluster(std::u32string_view text);
        static int measure(std::string_view text);
        static int measure(std::u32string_view text);
        static std::size_t previous_boundary(std::u32string_view text, std::size_t position);

        template < typename charType > requires (std::is_same_v<charType, char> || std::is_same_v<charType, char32_t>)
        static int get_width(const std::basic_string<charType> & str)
        {
            thread_local tsl::hopscotch_map < std::basic_string<charType>, int > cache_;
            thread_local bool no_expand = NO_0xFE0F_EXPAND_EMOJI;
            if (no_expand != NO_0xFE0F_EXPAND_EMOJI) {
                cache_.clear();
                no_expand = NO_0xFE0F_EXPAND_EMOJI;
            }
            if (const auto it = cache_.find(str); it != cache_.end()) {
                return it->second;
            }

            const int result = measure(str);
            if (cache_.size() > 16 * 1024) cache_.clear();
            cache_.emplace(str, result);
            return result;
        }

        static int get_width(const char32_t c) {
            return get_char_width(c);
        }

    };

    /// Auto translator
    /// @param text Provided text
    /// @return translated text. will be provided text when no translation is found
    std::string get_text(const std::string & text);

    bool is_highlight_match(const std::vector < std::string > & line, const std::string & search_content);

    // Keep escaped colons usable as searches instead of ':' commands, while
    // validating and matching with the same Unicode regex syntax.
    std::u32string normalize_search_pattern(const std::u32string & pattern);
    bool try_update_search_pattern(std::string & current, const std::string & candidate);
}
