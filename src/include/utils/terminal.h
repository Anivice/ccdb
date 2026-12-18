// utils/terminal.h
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
#include <utility>
#ifndef __WINDOWS_MSVC_BUILD__
#include <termios.h>
#endif

namespace ccdb::utils
{
    /// Get Row and Column size from terminal
    /// @return Pair in [Col (x), Row (y)], or 80x25 if all possible attempt failed
    std::pair < const int, const int > get_screen_row_col() noexcept;

    inline int get_col_size() {
        return get_screen_row_col().second;
    }

    inline int get_line_size() {
        return get_screen_row_col().first;
    }

#ifdef __USE_IMG__
    /// Print hidden avatar
    void printImg();
#endif

    /// Use a terminal capability
    /// @param cap Capability string
    void put_cap(const char* cap);

    /// Human-readable capability string to terminal ANSI escape sequence
    /// @param name human-readable name
    /// @return ANSI escapes
    const char* capstr(const char* name);

#ifndef __WINDOWS_MSVC_BUILD__
    void init_terminfo();
#endif

    /// Automatic terminal setup
    class setup_term
    {
    private:
        static constexpr char clear_[] = { 0x1b, 0x5b, 0x48, 0x1b, 0x5b, 0x32, 0x4a, 0x1b, 0x5b, 0x33, 0x4a, 0x00 };
#ifndef __WINDOWS_MSVC_BUILD__
        termios old_tio { }; // old TIO backup
        termios new_tio { }; // new TIO backup
        int old_flags = 0; // old flag backup
#else
        DWORD old_input_mode = 0, old_output_mode = 0;
#endif //__WINDOWS_MSVC_BUILD__
        bool terminal_mode_changed = false; // is term mode changed by ccdb?

    public:
        const char* smcup = capstr("smcup");
        const char* rmcup = capstr("rmcup");
        const char* clear = capstr("clear");
        const char* civis = capstr("civis");
        const char* cnorm = capstr("cnorm");
        const char* ed    = capstr("ed");

        setup_term();
        ~setup_term();

        void move_home() const; // move cursor ro the beginning of the screen
        void ed_clear() const; // clear screen
        void reset_terminal_mode(); // reset mode to the previous one
        void set_conio_terminal_mode(); // set no echo non-blocking read mode
    };

    enum progress_bar_state_t : int { CLEAR_PROGRESS_BAR = 0, SET_PROGRESS = 1,
        /* unused */ ERROR_STATE = 2, UNDEFINED_BEHAVIOR = 3, WARNING_OR_PAUSED = 4 };
    void set_progress_bar(progress_bar_state_t, int percentages /* 0 - 100 */, const std::string & ETA = "");

    std::string generate_linear_handle(int content_total, int view_start, int view_end, int track_len);

    constexpr char unicode_box_upper_left[]   = "┌";
    constexpr char unicode_box_upper_right[]  = "┐";
    constexpr char unicode_box_upper_middle[] = "┬";
    constexpr char unicode_box_middle_middle[]= "┼";
    constexpr char unicode_box_bottom_left[]  = "└";
    constexpr char unicode_box_bottom_right[] = "┘";
    constexpr char unicode_box_bottom_middle[]= "┴";
    constexpr char unicode_box_left_middle[]  = "├";
    constexpr char unicode_box_right_middle[] = "┤";
    constexpr char unicode_box_line[]         = "─";
    constexpr char unicode_box_vertical[]     = "│";
    constexpr char unicode_dot[]              = "●";
}
