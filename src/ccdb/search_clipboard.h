// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <iostream>
#include <stdexcept>
#include "utf8.h"
#include "utils/binary.h"
#include "ccdb/search_editor.h"

#ifndef __WINDOWS_MSVC_BUILD__
#include "desktop_clipboard.h"
#endif

namespace ccdb::search_editor {
    class Clipboard {
        using Clock = std::chrono::steady_clock;
        Clock::time_point deadline{};
        std::string response;
        Clock::time_point receive_until{};
        bool escaped = false;
        bool overflow = false;
        static constexpr std::size_t max_bytes = 100000;

#ifndef __WINDOWS_MSVC_BUILD__
        using Desktop = detail::DesktopClipboard<max_bytes>;
        std::shared_ptr<Desktop::Result> local;
#endif

    public:
        static void copy(const std::u32string &text) {
            copy(utf8::utf32to8(text));
        }

        static void copy(std::string_view bytes) {
            if (bytes.size() <= max_bytes) {
#ifndef __WINDOWS_MSVC_BUILD__
                if (!bytes.empty()) Desktop::copy(bytes);
#endif
                const auto osc = "\033]52;c;" + utils::base64::base64_encode(bytes) + "\007";
                std::cout << osc << std::flush;
            }
        }

        void request_paste() {
#ifndef __WINDOWS_MSVC_BUILD__
            local = Desktop::read();
#endif
            deadline = Clock::now() + std::chrono::seconds(5);
            std::cout << "\033]52;c;?\007" << std::flush;
        }

        void cancel() {
            deadline = {};
#ifndef __WINDOWS_MSVC_BUILD__
            local.reset();
#endif
        }

        template<class Paste>
        void poll(Paste paste) {
#ifndef __WINDOWS_MSVC_BUILD__
            if (!local || Clock::now() > deadline) return;
            auto text = local->take();
            if (!text.empty()) {
                cancel();
                paste(text);
            }
#endif
        }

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
            std::u32string text;
            if (!overflow) {
                try {
                    const auto bytes = utils::base64::base64_decode(payload);
                    if (bytes.size() <= max_bytes && bytes.find('\0') == std::string::npos
                        && utf8::is_valid(bytes.begin(), bytes.end()))
                        text = single_line(bytes);
                } catch (const std::invalid_argument &) {
                    // Denied or malformed response. Preserve the user's selection.
                }
            }
#ifndef __WINDOWS_MSVC_BUILD__
            if (text.empty()) return true; // Other readers may still succeed.
#endif
            cancel();
            paste(text);
            return true;
        }
    };
}
