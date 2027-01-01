// ccdb.input.cpp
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

#include <chrono>
#include <csignal>
#include <thread>
#include <utility>
#include <algorithm>
#include <cmath>
#include <string>
#include "Readline.h"
#ifndef __WINDOWS_MSVC_BUILD__
#include <termios.h>
#include "ncursesw/ncurses.h"
#endif //__WINDOWS_MSVC_BUILD__
#include "ccdb.h"
#include "ccdb.input_history.h"
#include "search_clipboard.h"

// --------------------------------------------- CCDB --------------------------------------------- //
using namespace ccdb::utils;

ccdb::signal_watcher_::auto_signal_status_t::auto_signal_status_t(signal_watcher_* _watcher) : watcher_(_watcher)
{
    watcher_->watcher_clear_disable = true;
    std::lock_guard lock(watcher_->watcher_mutex);
    watcher_->watchers.emplace_back(&notification_);
}

ccdb::signal_watcher_::auto_signal_status_t::~auto_signal_status_t() {
    stop();
}

void ccdb::signal_watcher_::auto_signal_status_t::stop()
{
    if (stopped_) return;
    watcher_->watcher_clear_disable = false;
    // stop receiving notifications
    {
        std::lock_guard lock(watcher_->watcher_mutex);
        for (auto it = watcher_->watchers.begin(); it != watcher_->watchers.end(); ++it)
        {
            if (*it == &notification_) {
                watcher_->watchers.erase(it);
                break;
            }
        }
    }

    notification_.push(-1); // invalid signal, indicate abort
    stopped_ = true;
}

int ccdb::signal_watcher_::auto_signal_status_t::wait() {
    return notification_.wait();
}

ccdb::signal_watcher_ ccdb::watcher;
std::atomic<int> ccdb::g_pid = -1;
namespace
{
    volatile std::sig_atomic_t window_size_change = 0;
    volatile std::sig_atomic_t sysint_pressed = 0;

    void sigint_handler(int)
    {
        sysint_pressed = true;
    }

    void window_size_change_handler(int)
    {
        window_size_change = true;
    }
}

void ccdb::signal_watcher_::sigint_watcher()
{
    while (sigint_watcher_running)
    {
#ifdef __WINDOWS_MSVC_BUILD__
        if (windows::take_interrupt()) sysint_pressed = true;
        static int last_rows = -1, last_cols = -1;
        const auto [rows_now, cols_now] = get_screen_row_col();
        if (rows_now != last_rows || cols_now != last_cols) {
            window_size_change = true;
            last_rows = rows_now;
            last_cols = cols_now;
        }
#endif //__WINDOWS_MSVC_BUILD__
        if (sysint_pressed)
        {
            sysint_pressed = false;
#ifndef __WINDOWS_MSVC_BUILD__
            constexpr unsigned char ch = 0x03;
            if (!watcher_clear_disable && Readline::sig_pipe[1] != -1) {
                (void)write(Readline::sig_pipe[1], &ch, 1);
            }

            if (g_pid != -1) (void)kill(g_pid, SIGKILL);

#endif //__WINDOWS_MSVC_BUILD__
            SignalWatcher.push(SIGINT);
        }

        if (window_size_change)
        {
            window_size_change = false;
            SignalWatcher.push(SIGWINCH);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

ccdb::signal_watcher_::signal_watcher_()
{
    std::signal(SIGINT, sigint_handler);
#ifndef __WINDOWS_MSVC_BUILD__
    std::signal(SIGWINCH, window_size_change_handler);
    std::signal(SIGPIPE, SIG_IGN);
#endif //__WINDOWS_MSVC_BUILD__
    worker_threads.emplace_back(&signal_watcher_::sigint_watcher, this);
    worker_threads.emplace_back([this]
    {
        auto now = std::chrono::steady_clock::now();
        int successive_sigint = 0;
        while (sigint_watcher_running)
        {
            if (const int sig = SignalWatcher.wait(); sig != -1)
            {
                const auto cur = std::chrono::steady_clock::now();
                if (sig == SIGINT && cur - now < std::chrono::milliseconds(50)) {
                    successive_sigint++;
                } else {
                    successive_sigint = 0;
                }

                now = cur;

                if (successive_sigint > 5) { // requesting immediate quit
                    print<is_error>("You fired rapid SIGINT, assuming you want to quit immediately.\n", flush);
#                   ifdef ENABLE_CRASH_CATCHER
                    if (init_crash_report.crash_log_destination_literal &&
                        std::filesystem::exists(init_crash_report.crash_log_destination_literal))
                    {
                        std::filesystem::remove(init_crash_report.crash_log_destination_literal); // delete crash tailing
                    }
#                   endif
                    _Exit(EXIT_SUCCESS); // immediately quit
                }

                std::lock_guard lock(watcher_mutex);
                std::ranges::for_each(watchers, [&](auto * nt_) {
                    nt_->push(sig);
                });
            }
            else
            {
                break;
            }
        }
    });
}

ccdb::signal_watcher_::~signal_watcher_()
{
    sigint_watcher_running = false;
    SignalWatcher.push(-1);
    worker_threads.join_all();
}

[[nodiscard]]
#ifndef __WINDOWS_MSVC_BUILD__
static ssize_t read_with_timeout(const int fd, void *buf, const size_t count, const int timeout_ms)
{
    pollfd fds { };
    fds.fd = fd;
    fds.events = POLLIN;

    const int ret = poll(&fds, 1, timeout_ms);
    if (ret == -1) {
        return -1;
    }

    // Timeout
    if (ret == 0) {
        errno = ETIMEDOUT;
        return -1;
    }

    if ((fds.revents & POLLIN) || (fds.revents & (POLLHUP | POLLERR))) {
        return read(fd, buf, count);
    }

    return -1;  // should not happen
}
#else
static ssize_t read_with_timeout(const int fd, void *buf, const size_t count, const int timeout_ms)
{
    (void)fd;
    return ccdb::windows::read_input(buf, count, timeout_ms);
}
#endif //__WINDOWS_MSVC_BUILD__


void ccdb::ccdb::generic_input_watcher(const std::string &name, std::atomic_bool *running) const
{
    auto sigint_status = watcher.make_status_watcher();
    thread_group child_workers;

    child_workers.emplace_back([&] { while (*running) {
        if (backend_instance.force_quit) { (*running) = false; break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(50l));
    } });

    child_workers.emplace_back([&]
    {
        while (*running)
        {
            if (const auto sig = sigint_status.wait(); sig == SIGINT || sig < 0) {
                *running = false;
                break;
            }
        }
    });

    std::atomic_bool esc_caught = false;
    NotificationType<char> buffer;
    child_workers.emplace_back([&]
    {
        char buf[64]{ };
        while (*running)
        {
            if (const auto len = read_with_timeout(STDIN_FILENO, buf, sizeof(buf), 50); len != -1) {
                for (int i = 0; i < len; ++i) {
                    buffer.push(buf[i]);
                }
            } else if (esc_caught) {
                break;
            }
        }

        buffer.push(-1);
    });

    while (*running)
    {
        const char ch = buffer.wait();
        if (ch == -1) break;
        if (ch == 'q' || ch == 'Q')
        {
            break;
        }

        esc_caught = (ch == 27);
    }

    *running = false;
    sigint_status.stop();
    child_workers.join_all();
}

namespace {

using namespace std::chrono_literals;
constexpr auto kInputSequenceTimeout = 50ms;

class LegacyInputSequence {
public:
    LegacyInputSequence()
    {
        raw_.reserve(32);
        encoded_.reserve(64);
    }

    void clear()
    {
        raw_.clear();
        encoded_.clear();
    }

    [[nodiscard]] bool empty() const noexcept { return raw_.empty(); }
    [[nodiscard]] const std::vector<int>& raw() const noexcept { return raw_; }
    [[nodiscard]] const std::string& encoded() const noexcept { return encoded_; }

    void push(const int c)
    {
        raw_.push_back(c);

        // Preserve the old shortcut/config representation:
        // ESC => "^[", printable => char, other => "^<decimal int>".
        const auto uc = static_cast<unsigned char>(c);
        if (std::isprint(uc)) {
            encoded_.push_back(static_cast<char>(uc));
        } else if (uc == 27U) {
            encoded_ += "^[";
        } else {
            encoded_.push_back('^');
            encoded_ += std::to_string(c);
        }

        if (ccdb::utils::getenv("SHOW_INPUT_TRACE") == "true") {
            for (const int value : raw_) {
                std::cerr << std::hex << value << ' ';
            }
            std::cerr << "\n --> STR: " << encoded_ << std::endl;
        }
    }

    [[nodiscard]] bool matches(const std::string_view shortcut) const noexcept
    {
        if (shortcut.size() == 1) {
            return raw_.size() == 1 && raw_.front() == shortcut.front();
        }
        return encoded_ == shortcut;
    }

private:
    std::vector<int> raw_;
    std::string encoded_;
};

struct MouseEvent {
    std::uint64_t button{};
    std::uint64_t x{};
    std::uint64_t y{};
    char final{};
};

[[nodiscard]] bool parse_u64(const std::string_view text, std::uint64_t& out) noexcept
{
    if (text.empty()) {
        return false;
    }

    try
    {
        out = ccdb::utils::convertToNumber<std::uint64_t>(text);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Parses the exact textual shape accepted by the old mouse regex:
// ^[[<button;x;yM or ^[[<button;x;ym
[[nodiscard]] std::optional<MouseEvent> parse_mouse(const std::string_view input) noexcept
{
    constexpr std::string_view prefix = "^[[<";
    if (!input.starts_with(prefix) || input.size() <= prefix.size() + 1) {
        return std::nullopt;
    }

    const char final = input.back();
    if (final != 'M' && final != 'm') {
        return std::nullopt;
    }

    const auto body = input.substr(prefix.size(), input.size() - prefix.size() - 1);
    const auto sep1 = body.find(';');
    if (sep1 == std::string_view::npos) {
        return std::nullopt;
    }

    const auto sep2 = body.find(';', sep1 + 1);
    if (sep2 == std::string_view::npos || body.find(';', sep2 + 1) != std::string_view::npos) {
        return std::nullopt;
    }

    MouseEvent event;
    event.final = final;
    if (!parse_u64(body.substr(0, sep1), event.button) ||
        !parse_u64(body.substr(sep1 + 1, sep2 - sep1 - 1), event.x) ||
        !parse_u64(body.substr(sep2 + 1), event.y)) {
        return std::nullopt;
    }

    return event;
}

enum class InputAction {
    None,
    SearchNext,
    SearchPrev,
    ShowDetail,
    KillConn,
    Focus,
    MoveLeft,
    MoveRight,
    MoveUp,
    MoveDown,
    ToStart,
    ToEnd,
    PageUp,
    PageDown,
    Sort0,
    Sort1,
    Sort2,
    Sort3,
    Sort4,
    Sort5,
    Sort6,
    Sort7,
    Sort8,
    Sort9,
    Sort10,
    Sort11,
    HighlightUp,
    HighlightDown,
};

struct ShortcutBinding {
    const char* name;
    InputAction action;
};

constexpr std::array kPreMouseBindings{
    ShortcutBinding{"ShowDetail", InputAction::ShowDetail},
    ShortcutBinding{"KillConn", InputAction::KillConn},
    ShortcutBinding{"Focus", InputAction::Focus},
    ShortcutBinding{"MoveLeft", InputAction::MoveLeft},
    ShortcutBinding{"MoveRight", InputAction::MoveRight},
    ShortcutBinding{"MoveUp", InputAction::MoveUp},
    ShortcutBinding{"MoveDown", InputAction::MoveDown},
    ShortcutBinding{"ToStart", InputAction::ToStart},
    ShortcutBinding{"ToEnd", InputAction::ToEnd},
    ShortcutBinding{"PageUp", InputAction::PageUp},
    ShortcutBinding{"PageDown", InputAction::PageDown},
};

constexpr std::array kPostMouseBindings{
    ShortcutBinding{"SortBy0", InputAction::Sort0},
    ShortcutBinding{"SortBy1", InputAction::Sort1},
    ShortcutBinding{"SortBy2", InputAction::Sort2},
    ShortcutBinding{"SortBy3", InputAction::Sort3},
    ShortcutBinding{"SortBy4", InputAction::Sort4},
    ShortcutBinding{"SortBy5", InputAction::Sort5},
    ShortcutBinding{"SortBy6", InputAction::Sort6},
    ShortcutBinding{"SortBy7", InputAction::Sort7},
    ShortcutBinding{"SortBy8", InputAction::Sort8},
    ShortcutBinding{"SortBy9", InputAction::Sort9},
    ShortcutBinding{"SortBy10", InputAction::Sort10},
    ShortcutBinding{"SortBy11", InputAction::Sort11},
    ShortcutBinding{"HighlightUP", InputAction::HighlightUp},
    ShortcutBinding{"HighlightDown", InputAction::HighlightDown},
};

[[nodiscard]] int sort_index(const InputAction action) noexcept
{
    switch (action) {
        case InputAction::Sort0: return 0;
        case InputAction::Sort1: return 1;
        case InputAction::Sort2: return 2;
        case InputAction::Sort3: return 3;
        case InputAction::Sort4: return 4;
        case InputAction::Sort5: return 5;
        case InputAction::Sort6: return 6;
        case InputAction::Sort7: return 7;
        case InputAction::Sort8: return 8;
        case InputAction::Sort9: return 9;
        case InputAction::Sort10: return 10;
        case InputAction::Sort11: return 11;
        default: return -1;
    }
}

} // namespace

void ccdb::ccdb::get_conn_input_watcher(const get_conn_input_watcher_context_t & context)
{
    const auto & [ running_ptr,
        leading_spaces_ptr,
        max_leading_spaces_ptr,
        current_skip_lines_ptr,
        max_skip_lines_ptr,
        mouse_x,
        mouse_y,
        space_pressed,
        kill_signal_sent,
        refocus,
        show_detail,
        sort_by_ptr,
        focus_move,
        pause,
        show_search,
        search_content_buffer,
        cursor_position,
        search_focus_move,
        tab_suggestion_requested,
        reset_completion, search_view, right_click_y, notification_view ] = context;


    auto& running = *running_ptr;
    // auto& leading_spaces = *leading_spaces_ptr;
    // const auto& max_leading_spaces = *max_leading_spaces_ptr;
    // auto& current_skip_lines = *current_skip_lines_ptr;
    // const auto& max_skip_lines = *max_skip_lines_ptr;

    thread_group threads;
    auto sigint_status = watcher.make_status_watcher();

    threads.emplace_back([&] {
        while (running) {
            if (backend_instance.force_quit) {
                running = false;
                break;
            }
            std::this_thread::sleep_for(50ms);
        }
    });

    threads.emplace_back([&] {
        while (running) {
            if (const auto sig = sigint_status.wait(); sig == SIGINT || sig < 0) {
                running = false;
                break;
            }
        }
    });

    auto up = [&](const int step)
    {
        if (current_skip_lines_ptr && *current_skip_lines_ptr > 0) {
            if (*current_skip_lines_ptr > step) {
                *current_skip_lines_ptr -= step;
            } else {
                *current_skip_lines_ptr = 0;
            }
        }
    };

    auto down = [&](const int step) {
        if (current_skip_lines_ptr && max_skip_lines_ptr && *current_skip_lines_ptr < *max_skip_lines_ptr) {
            if ((*current_skip_lines_ptr + step) < *max_skip_lines_ptr) {
                *current_skip_lines_ptr += step;
            } else {
                *current_skip_lines_ptr = max_skip_lines_ptr->load();
            }
        }
    };

    auto hl_up = [&] {
        if (focus_move) *focus_move = 2;
    };

    auto hl_down = [&] {
        if (focus_move) *focus_move = 1;
    };

    auto execute_action = [&](const InputAction action) {
        switch (action) {
            case InputAction::SearchNext:
                if (search_focus_move) *search_focus_move = SEARCH_MOVE_DOWN;
                break;
            case InputAction::SearchPrev:
                if (search_focus_move) *search_focus_move = SEARCH_MOVE_UP;
                break;
            case InputAction::ShowDetail:
                if (show_detail) *show_detail = true;
                break;
            case InputAction::KillConn:
                if (kill_signal_sent) *kill_signal_sent = true;
                break;
            case InputAction::Focus:
                if (refocus) *refocus = true;
                break;
            case InputAction::MoveLeft: {
                const auto [row, col] = get_screen_row_col();
                (void)row;
                const int step = std::max(col / 8, 1);
                if (leading_spaces_ptr && *leading_spaces_ptr > 0) {
                    if (*leading_spaces_ptr > step) {
                        *leading_spaces_ptr -= step;
                    } else {
                        *leading_spaces_ptr = 0;
                    }
                }
                break;
            }
            case InputAction::MoveRight: {
                const auto [row, col] = get_screen_row_col();
                (void)row;
                const int step = std::max(col / 8, 1);
                if (leading_spaces_ptr && max_leading_spaces_ptr && *leading_spaces_ptr < *max_leading_spaces_ptr) {
                    if ((*leading_spaces_ptr + step) < *max_leading_spaces_ptr) {
                        *leading_spaces_ptr += step;
                    } else {
                        *leading_spaces_ptr = max_leading_spaces_ptr->load();
                    }
                }
                break;
            }
            case InputAction::MoveUp: {
                const auto [row, col] = get_screen_row_col();
                (void)col;
                up(std::max(row / 8, 1));
                break;
            }
            case InputAction::MoveDown: {
                const auto [row, col] = get_screen_row_col();
                (void)col;
                down(std::max(row / 8, 1));
                break;
            }
            case InputAction::ToStart:
                if (leading_spaces_ptr) *leading_spaces_ptr = 0;
                break;
            case InputAction::ToEnd:
                if (leading_spaces_ptr && max_leading_spaces_ptr) *leading_spaces_ptr = max_leading_spaces_ptr->load();
                break;
            case InputAction::PageUp: if (current_skip_lines_ptr) {
                const auto [row, col] = get_screen_row_col();
                (void)col;
                *current_skip_lines_ptr -= std::max(row - 8, 1);
                if (*current_skip_lines_ptr < 0) *current_skip_lines_ptr = 0;
                break;
            }
            case InputAction::PageDown: if (current_skip_lines_ptr && max_skip_lines_ptr) {
                const auto [row, col] = get_screen_row_col();
                (void)col;
                *current_skip_lines_ptr += std::max(row - 8, 1);
                if (*current_skip_lines_ptr > *max_skip_lines_ptr) {
                    *current_skip_lines_ptr = max_skip_lines_ptr->load();
                }
                break;
            }
            case InputAction::HighlightUp:
                hl_up();
                break;
            case InputAction::HighlightDown:
                hl_down();
                break;
            default:
                if (const int index = sort_index(action); index >= 0 && sort_by_ptr) {
                    *sort_by_ptr = index;
                }
                break;
        }
    };

    NotificationType<int> buffer;
    threads.emplace_back([&]
    {
        char buf[4096]{};

        while (running) {
            if (pause && pause->load()) {
                // The old 1 us sleep was effectively a busy-poll while paused.
                std::this_thread::sleep_for(1ms);
                continue;
            }

            if (const auto len = read_with_timeout(STDIN_FILENO, buf, sizeof(buf), 50); len != -1) {
                for (std::size_t i = 0; i < static_cast<std::size_t>(len); ++i) {
                    buffer.push(static_cast<unsigned char>(buf[i]));
                }
            }
        }
        buffer.push(-1);
    });

    LegacyInputSequence sequence;
    InputHistory input_history;
    auto last_updated_time = std::chrono::steady_clock::now();

    search_editor::Clipboard clipboard;
    search_editor::Decoder decoder;
    bool dragging = false;
    bool pasting = false;
    std::string pasted;

    auto deselect = [&] {
        clipboard.cancel();
        dragging = false;
        search_view->anchor = -1;
        ++search_view->revision;
    };
    auto replace = [&](std::u32string_view text, int deletion = 0) {
        auto line = search_content_buffer->get();
        const int size = static_cast<int>(line.size());
        search_editor::Range range(*cursor_position, search_view->anchor, size);
        if (range.empty()) {
            if (deletion < 0 && range.start > 0)
                range.start = static_cast<int>(UnicodeDisplayWidth::previous_boundary(line, range.start));
            if (deletion > 0 && range.end < size)
                range.end += static_cast<int>(UnicodeDisplayWidth::next_cluster(std::u32string_view(line).substr(range.end)).length);
        }
        if (range.empty() && text.empty()) return;
        const auto next = range.replace(line, text);
        search_content_buffer->set(line);
        *cursor_position = next;
        if (tab_suggestion_requested) *tab_suggestion_requested = 0;
        deselect();
    };

    auto paste = [&](const std::u32string &text) {
        if (!text.empty()) replace(text);
    };

    auto copy_selection = [&] {
        const auto line = search_content_buffer->get();
        const search_editor::Range range(*cursor_position, search_view->anchor, static_cast<int>(line.size()));
        if (range.empty()) return false;
        ::ccdb::search_editor::Clipboard::copy(line.substr(range.start, range.end - range.start));
        return true;
    };

    auto mouse_edit = [&](const MouseEvent &event)
    {
        if (event.final == 'm') {
            dragging = false;
            return;
        }
        if (event.y != static_cast<unsigned>(get_screen_row_col().first) || !event.x) return;
        if (event.button == 2) {
            if (copy_selection()) deselect();
            else clipboard.request_paste();
        } else if (event.button == 0 || (event.button == 32 && dragging)) {
            const auto line = search_content_buffer->get();
            const int pos = search_editor::hit_test(line, search_view->first, static_cast<int>(event.x - 1),
                [](std::u32string_view text) { return UnicodeDisplayWidth::next_cluster(text); });
            clipboard.cancel();
            if (event.button == 0) {
                dragging = true;
                search_view->anchor = pos;
            }
            *cursor_position = pos;
            ++search_view->revision;
        }
    };

#ifndef __WINDOWS_MSVC_BUILD__
    bool restore_isig = false;
#endif
    auto set_editing = [&](bool active) {
#ifndef __WINDOWS_MSVC_BUILD__
        // Only undo our own change. Preserve other terminal flags and queued input.
        termios mode{};
        if ((active || restore_isig) && tcgetattr(STDIN_FILENO, &mode) == 0) {
            if (active && (mode.c_lflag & ISIG)) {
                mode.c_lflag &= ~ISIG;
                restore_isig = tcsetattr(STDIN_FILENO, TCSANOW, &mode) == 0;
            } else if (!active) {
                mode.c_lflag |= ISIG;
                if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) == 0) restore_isig = false;
            }
        }
#endif
        if (show_search) *show_search = active;
    };

    auto expire_sequence = [&] {
        // Wait for the sequence timeout so arrow keys, Alt keys and mouse
        // reports are not mistaken for a standalone Escape.
        if (sequence.matches("^[") && notification_view && notification_view->active) {
            notification_view->dismiss = true;
        } else if (sequence.matches("^[") && show_search && show_search->load()) {
            clipboard.cancel();
            set_editing(false);
            // Submit an empty command to reuse completion cleanup without
            // executing the unfinished input or changing the active search.
            search_content_buffer->set(utf8_to_u32(":\n"));
            if (cursor_position) *cursor_position = -1;
        }
        sequence.clear();
    };

    while (running) {
        const auto ch = buffer.wait_for(50);
        if (show_search && *show_search) clipboard.poll(paste);
        if (clipboard.timed_out() && search_view) search_view->paste_unavailable = true;
        if (!ch) {
            expire_sequence();
            continue;
        }

        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_updated_time) >
            kInputSequenceTimeout) {
            expire_sequence();
        }
        last_updated_time = now;

        if (*ch < 0) break;
        if (pasting) {
            pasted += static_cast<char>(*ch);
            constexpr std::string_view end = "\033[201~";
            if (pasted.ends_with(end)) {
                pasted.resize(pasted.size() - end.size());
                if (show_search && *show_search) paste(search_editor::single_line(pasted));
                pasted.clear();
                pasting = false;
            }
            continue;
        }

        if (clipboard.consume(*ch, sequence.matches("^["), [&](const auto &text) {
                if (!show_search || !*show_search) return;
                if (text.empty()) search_view->paste_unavailable = true;
                else paste(text);
            })) {
            sequence.clear();
            continue;
        }

        const auto scalar = decoder.push(static_cast<unsigned char>(*ch));
        if (*ch >= 128) {
            sequence.clear();
            if (scalar && *scalar >= 160 && show_search && *show_search)
                replace(std::u32string_view(&*scalar, 1));
            continue;
        }

        // Preserve the original immediate one-byte commands.
        if (sequence.empty() && !(notification_view && notification_view->active)) {
            if (*ch == '/' && show_search && !show_search->load()) {
                input_history.begin();
                deselect();
                search_view->first = 0;
                set_editing(true);
                *cursor_position = 0;
                search_content_buffer->set({});
                continue;
            }

            if (*ch == '\n' && show_search && show_search->load()) {
                const auto line = search_content_buffer->get();
                clipboard.cancel();
                input_history.submit(line);
                set_editing(false);
                search_content_buffer->set(line + U"\n");
                if (cursor_position) *cursor_position = -1;
                continue;
            }

            if ((!show_search || !show_search->load()) && (*ch == 'q' || *ch == 'Q')) {
                break;
            }

            if ((!show_search || !show_search->load()) && *ch == ' ') {
                if (space_pressed) *space_pressed = true;
                continue;
            }
        }

        if (!*ch) continue;
        sequence.push(*ch);

        // The old code kept a local str_buffer even after validation() cleared ch_list.
        // Keep this frozen view to preserve that ordering quirk exactly.
        const std::string encoded = sequence.encoded();

        if (encoded == "^[[200~") {
            sequence.clear();
            pasting = true;
            continue;
        }
        if (notification_view && notification_view->active) {
            if (encoded == "^[" || encoded == "^[[" || encoded == "^[O" ||
                encoded == "^[[1" || encoded == "^[[4" || encoded == "^[[5" ||
                encoded == "^[[6" || encoded == "^[[7" || encoded == "^[[8") continue;
            if (encoded == "^[[A" || encoded == "^[OA") --notification_view->dy;
            if (encoded == "^[[B" || encoded == "^[OB") ++notification_view->dy;
            if (encoded == "^[[C" || encoded == "^[OC") ++notification_view->dx;
            if (encoded == "^[[D" || encoded == "^[OD") --notification_view->dx;
            if (encoded == "^[[5~") --notification_view->pages;
            if (encoded == "^[[6~") ++notification_view->pages;
            const bool home = encoded == "^[[H" || encoded == "^[OH" || encoded == "^[[1~" || encoded == "^[[7~";
            const bool end = encoded == "^[[F" || encoded == "^[OF" || encoded == "^[[4~" || encoded == "^[[8~";
            if (home || end) {
                notification_view->dx = 0;
                notification_view->horizontal_edge = home ? -1 : 1;
            }
            sequence.clear();
            continue;
        }
        if (const bool search_mode = show_search && show_search->load(); search_mode) {
            if (const auto event = parse_mouse(encoded)) {
                sequence.clear();
                mouse_edit(*event);
                continue;
            }
            enum class SearchHead { None, Copy, Paste, Left, Exit, Right, Start, End, Previous, Next };
            SearchHead head = SearchHead::None;

            {
                // The old lock covered the entire parser branch, including sleeps,
                // regex work and output mutation. We only hold it while consulting
                // keyboard_shortcut_map.
                std::lock_guard<std::mutex> lock(keyboard_shortcut_map_mtx);
                const auto &copy_binding = keyboard_shortcut_map.at("Copy");
                const auto &binding = keyboard_shortcut_map.at("Paste");
                // Legacy terminals encode Ctrl+Shift+C and Ctrl+C as the same byte.
                if (sequence.matches(copy_binding) ||
                    (copy_binding == "^[[99;6u" && (encoded == "^3" || encoded == "^[[27;6;99~"))) {
                    head = SearchHead::Copy;
                } else if (sequence.matches(binding) ||
                    (binding == "^[[118;6u" && (encoded == "^22" || encoded == "^[[27;6;118~"))) {
                    head = SearchHead::Paste;
                } else if (sequence.matches(keyboard_shortcut_map.at("MoveLeft"))) {
                    head = SearchHead::Left;
                } else if (sequence.matches("^[e")) {
                    head = SearchHead::Exit;
                } else if (sequence.matches(keyboard_shortcut_map.at("MoveRight"))) {
                    head = SearchHead::Right;
                } else if (sequence.matches(keyboard_shortcut_map.at("ToStart"))) {
                    head = SearchHead::Start;
                } else if (sequence.matches(keyboard_shortcut_map.at("ToEnd"))) {
                    head = SearchHead::End;
                } else if (sequence.matches(keyboard_shortcut_map.at("MoveUp")) ||
                           sequence.matches("^[[A") || sequence.matches("^[OA")) {
                    head = SearchHead::Previous;
                } else if (sequence.matches(keyboard_shortcut_map.at("MoveDown")) ||
                           sequence.matches("^[[B") || sequence.matches("^[OB")) {
                    head = SearchHead::Next;
                }
            }

            if (head != SearchHead::None) {
                sequence.clear();
                if (head != SearchHead::Copy && head != SearchHead::Paste) deselect();
                switch (head) {
                    case SearchHead::Copy:
                        copy_selection();
                        break;
                    case SearchHead::Paste:
                        clipboard.request_paste();
                        break;
                    case SearchHead::Left:
                        if (cursor_position && *cursor_position > 0)
                            *cursor_position = static_cast<int>(UnicodeDisplayWidth::previous_boundary(
                                search_content_buffer->get(), cursor_position->load()));
                        break;
                    case SearchHead::Exit:
                        set_editing(false);
                        search_content_buffer->set({});
                        if (cursor_position) *cursor_position = -1;
                        continue;
                    case SearchHead::Right:
                        if (cursor_position) {
                            const auto line = search_content_buffer->get();
                            const auto pos = static_cast<std::size_t>(cursor_position->load());
                            if (pos < line.size())
                                *cursor_position += static_cast<int>(UnicodeDisplayWidth::next_cluster(
                                    std::u32string_view(line).substr(pos)).length);
                        }
                        break;
                    case SearchHead::Start:
                        if (cursor_position) *cursor_position = 0;
                        break;
                    case SearchHead::End:
                        if (cursor_position) {
                            *cursor_position = static_cast<int>(search_content_buffer->get().length());
                        }
                        break;
                    case SearchHead::Previous:
                    case SearchHead::Next:
                    {
                        auto line = search_content_buffer->get();
                        const bool moved = head == SearchHead::Previous
                            ? input_history.previous(line) : input_history.next(line);
                        if (moved) {
                            search_content_buffer->set(line);
                            if (cursor_position) *cursor_position = static_cast<int>(line.size());
                            if (tab_suggestion_requested) *tab_suggestion_requested = 0;
                            if (reset_completion) *reset_completion = true;
                        }
                        break;
                    }
                    case SearchHead::None:
                        break;
                }
            }

            if (head != SearchHead::None) continue;
            if (encoded == "^[[3~" || encoded == "^127" || encoded == "^8") {
                replace({}, encoded == "^[[3~" ? 1 : -1);
                sequence.clear();
            } else if (sequence.raw().size() == 1 && *ch == '\t') {
                deselect();
                if (tab_suggestion_requested) ++*tab_suggestion_requested;
                sequence.clear();
            } else if (sequence.raw().size() == 1 && *ch >= 32 && *ch < 127) {
                replace(std::u32string_view(&*scalar, 1));
                sequence.clear();
            } else if (sequence.raw().size() == 1 && *ch != 27) {
                sequence.clear();
            } else if (encoded.starts_with("^[[") && encoded.size() > 3 && *ch >= 64 && *ch <= 126) {
                sequence.clear();
            }
            continue;
        }

        InputAction primary = InputAction::None;
        InputAction post_mouse = InputAction::None;
        std::optional<MouseEvent> mouse_event;

        // Fixed n/N win before configurable shortcuts, as before.
        if (sequence.matches("n")) {
            primary = InputAction::SearchNext;
        } else if (sequence.matches("N")) {
            primary = InputAction::SearchPrev;
        } else {
            // Preserve the original precedence under one short lock:
            // pre-mouse shortcuts -> mouse -> sort/highlight shortcuts.
            std::lock_guard<std::mutex> lock(keyboard_shortcut_map_mtx);

            for (const auto& binding : kPreMouseBindings) {
                if (sequence.matches(keyboard_shortcut_map.at(binding.name))) {
                    primary = binding.action;
                    break;
                }
            }

            if (primary == InputAction::None) {
                mouse_event = parse_mouse(encoded);
                if (!mouse_event) {
                    for (const auto& binding : kPostMouseBindings) {
                        if (sequence.matches(keyboard_shortcut_map.at(binding.name))) {
                            post_mouse = binding.action;
                            break;
                        }
                    }
                }
            }
        }

        if (primary != InputAction::None) {
            sequence.clear();
            execute_action(primary);
            continue;
        }

        if (mouse_event)
        {
            if (mouse_event->final == 'm' || (mouse_event->button & 32U)) {
                sequence.clear();
                continue;
            }
            const bool follow_focus = utils::getenv("FOCUS_FOLLOW_MOUSE_SCROLLING") == "true";

            if (mouse_event->button == 65U) {
                if (reverse_mouse) {
                    down(get_line_size() / 8);
                    if (follow_focus) hl_down();
                } else {
                    up(get_line_size() / 8);
                    if (follow_focus) hl_up();
                }
                if (refocus && follow_focus) *refocus = true;
            } else if (mouse_event->button == 64U) {
                if (reverse_mouse) {
                    up(get_line_size() / 8);
                    if (follow_focus) hl_up();
                } else {
                    down(get_line_size() / 8);
                    if (follow_focus) hl_down();
                }
                if (refocus && follow_focus) *refocus = true;
            } else if (mouse_event->button == 2 && right_click_y) {
                if (mouse_event->x > 1) right_click_y->store(static_cast<int>(mouse_event->y));
            } else {
                if (mouse_x) mouse_x->store(static_cast<int>(mouse_event->x));
                if (mouse_y) mouse_y->store(static_cast<int>(mouse_event->y));
            }

            sequence.clear();
            continue;
        }

        if (post_mouse != InputAction::None) {
            sequence.clear();
            execute_action(post_mouse);
        }
        // Otherwise keep the partial/unrecognized sequence until the same 50 ms
        // timeout used by the original parser. This preserves custom/escape
        // sequence behavior rather than introducing a new prefix policy here.
    }

    set_editing(false);
    running = false;
    sigint_status.stop();
    threads.join_all();
}
