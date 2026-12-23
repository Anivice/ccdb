// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <iostream>
#include <stdexcept>
#include "utf8.h"
#include "utils/binary.h"
#include "ccdb/search_editor.h"

namespace ccdb::search_editor {
    class Clipboard {
        using Clock = std::chrono::steady_clock;
        Clock::time_point deadline{};
        std::string response;
        Clock::time_point receive_until{};
        bool escaped = false;
        bool overflow = false;
        static constexpr std::size_t max_bytes = 100000;

    public:
        static void copy(const std::u32string &text) {
            copy(utf8::utf32to8(text));
        }

        static void copy(std::string_view bytes) {
            if (bytes.size() <= max_bytes) {
                const auto osc = "\033]52;c;" + utils::base64::base64_encode(bytes) + "\007";
                std::cout << osc << std::flush;
            }
        }

        void request_paste() {
            deadline = Clock::now() + std::chrono::seconds(5);
            std::cout << "\033]52;c;?\007" << std::flush;
        }

        void cancel() { deadline = {}; }

        bool timed_out() {
            if (deadline == Clock::time_point{} || Clock::now() <= deadline) return false;
            cancel();
            return true;
        }

        // Consume OSC separately from shortcuts, including late or unsolicited replies.
        // A reply may span several reads and end with either BEL or ST.
        template<class Paste>
        bool consume(int byte, bool after_escape, Paste paste) {
            if (Clock::now() > receive_until) {
                if (!after_escape || byte != ']') return false;
                receive_until = Clock::now() + std::chrono::seconds(5);
                escaped = false;
                response.clear();
                overflow = false;
                return true;
            }
            if (byte != '\007' && !(byte == '\\' && escaped)) {
                escaped = byte == '\033';
                if (response.size() < 4 * ((max_bytes + 2) / 3) + 8)
                    response += static_cast<char>(byte);
                else
                    overflow = true;
                return true;
            }
            receive_until = {};
            if (byte == '\\') response.pop_back();
            std::string_view payload(response);
            if (payload.starts_with("52;c;")) payload.remove_prefix(5);
            else if (payload.starts_with("52;;")) payload.remove_prefix(4);
            else return true;
            if (Clock::now() > deadline) return true;
            cancel();
            std::u32string text;
            if (!overflow) {
                try {
                    const auto bytes = utils::base64::base64_decode(payload);
                    if (bytes.size() <= max_bytes) text = single_line(bytes);
                } catch (const std::invalid_argument &) {
                    // Denied or malformed response. Preserve the user's selection.
                }
            }
            paste(text);
            return true;
        }
    };
}
