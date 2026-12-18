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
    class UnicodeDisplayWidth {
    private:
        /// Get display width of string (UTF8)
        /// @param utf8_str UTF8 string
        /// @return Space width on screen
        static int get_width_utf8(const std::string& utf8_str);

        /// Get display width of string (UTF32)
        /// @param utf32_str UTF8 string
        /// @return Space width on screen
        static int get_width_utf32(const std::u32string& utf32_str);

        /// Get display width of string (UTF8)
        /// @param c character
        /// @return Space width on screen
        static int get_char_width(char32_t c);

    public:
        /// Get display width of string (UTF8)
        /// @param str UTF8 string
        /// @return Space width on screen
        template < typename charType > requires (std::is_same_v<charType, char> || std::is_same_v<charType, char32_t>)
        static int get_width(const std::basic_string<charType> & str)
        {
            thread_local tsl::hopscotch_map < std::basic_string<charType>, int > cache_;
            if (const auto it = cache_.find(str); it != cache_.end()) {
                return it->second;
            }

            int result;
            if constexpr (std::is_same_v<charType, char>) {
                result = get_width_utf8(str);
            } else {
                result = get_width_utf32(str);
            }
            if (cache_.size() > 16 * 1024) cache_.clear();
            cache_.emplace(str, result);
            return result;
        }

        static int get_width(const char32_t c) {
            return get_char_width(c);
        }

    private:
        static int fallback_char_width(char32_t c);
        static bool is_fullwidth(char32_t c);
    };

    extern bool NO_0xFE0F_EXPAND_EMOJI;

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
