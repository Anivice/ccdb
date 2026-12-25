// ccdb.continuous_table.cpp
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

#include "json.hpp"
#include <algorithm>
#include "ccdb.h"
#include "print.h"
#include "Readline.h"

using namespace ccdb::utils;

static constexpr int scrollable_timeout = -100;
static constexpr int suggestion_timeout_ms = 60000;

void ccdb::ccdb::continuous_table_state_t::show_info(const std::string_view msg, const std::string_view level, const int timeout)
{
    if (msg.empty()) return;
    auto foreground = level == "ERROR" ? color::color(5,0,0)
        : level == "WARNING" ? color::color(5,5,0) : color::color(5,5,5);
    notices.push_back({String(msg), std::move(foreground), timeout, std::chrono::steady_clock::now()});
}

void ccdb::ccdb::continuous_table_state_t::clear_completion()
{
    if (!notices.empty() && notices.front().timeout == suggestion_timeout_ms) notices.erase(notices.begin());
    suggestions.clear();
    base_args.clear();
    arg = -1;
    previous_command.clear();
    previous_cursor = -1;
    suggestion = -1;
}

void ccdb::ccdb::execute_table_command(const String & command, continuous_table_state_t & state,
    const LocalCommandHandler & run_local)
{
    std::ostringstream output, errors;
    {
        struct CommandScope {
            ccdb & host;
            bool was_interactive = std::exchange(host.interactive, false);
            bool was_table = std::exchange(host.in_table_command, true);
            outstream_t * previous_output = outstream_override_stdout;
            outstream_t * previous_errors = outstream_override_stderr;

            ~CommandScope() {
                outstream_override_stdout = previous_output;
                outstream_override_stderr = previous_errors;
                host.interactive = was_interactive;
                host.in_table_command = was_table;
            }
        } scope{*this};
        outstream_override_stdout = &output;
        outstream_override_stderr = &errors;
        try {
            const auto args = split_via_history(command, " \t\n|>");
            // Keep operators on the host path, including its table shell restrictions.
            const bool has_operator = std::ranges::any_of(args, [](const auto & token) {
                return token == "|" || token == ">";
            });
            if (!args.empty() && (has_operator || !run_local(args))) (void)handler(args);
        } catch (const std::exception & e) {
            print<is_error>(std::string_view(e.what()), '\n');
        }
    }

    const auto notify = [&](std::string text, std::string_view level) {
        if (text.empty()) return;
        if (!utf8::is_valid(text.begin(), text.end()) || text.find('\0') != String::npos)
            text = sprint("Binary output (", text.size(), " bytes)");
        else if (text.back() == '\n') text.pop_back();
        state.show_info(text, level, scrollable_timeout);
    };
    notify(std::move(output).str(), "INFO");
    notify(std::move(errors).str(), "ERROR");
}

void ccdb::ccdb::continuous_table_state_t::set_active_focus(std::string_view next_focused_id)
{
    if (!active_id.empty() && active_id != next_focused_id)
    {
        if (const auto old_focus = focused_ids.find(active_id);
            old_focus != focused_ids.end())
        {
            if (old_focus->second == focus_color) {
                focused_ids.erase(old_focus);
            }
            else if (old_focus->second.find(focus_color) != std::string::npos) {
                replace_all(old_focus->second, focus_color, "");
            }
        }
    }

    active_id = next_focused_id;
    auto & color = focused_ids[active_id];
    if (color.find(focus_color) == std::string::npos)
        color += focus_color;
}

void ccdb::ccdb::continuous_table_state_t::complete_command(String command_input,
    const decltype(auto_completion) & generate, const CommandAutoCompleteType & local_completions,
    std::atomic_int & tab_suggestion_requested,
    std::atomic_int & cursor_position, ccdb_atomic_t<std::u32string> & search_content_buffer)
{
    const int tab_request = tab_suggestion_requested.exchange(0);
    if (tab_request <= 0) return;
    command_input.erase(command_input.begin()); // leading ':'
    const int current_cursor = cursor_position.load();
    const bool new_cycle = arg < 0
        || previous_command != command_input
        || previous_cursor != current_cursor;
    if (new_cycle)
    {
        base_args = split_via_history(command_input, " \t\n>|");
        // Convert the UTF-32 cursor (including ':') to a command byte offset.
        const auto command_u32 = search_content_buffer.get();
        const int cursor_u32 = std::clamp(current_cursor, 1, static_cast<int>(command_u32.size()));
        const auto cursor_bytes = utf8::utf32to8(command_u32.substr(1, cursor_u32 - 1)).size();
        arg = std::clamp(Readline::argument_index(command_input.c_str(), static_cast<int>(cursor_bytes)) - 1,
                         0, static_cast<int>(base_args.size()));
        const std::string_view prefix = static_cast<std::size_t>(arg) < base_args.size()
                                ? std::string_view(base_args[arg]) : std::string_view{};
        suggestion = 0;
        suggestions.clear();
        if (base_args.empty() || (base_args.front() != "$" &&
            std::ranges::none_of(base_args, [](const auto & token) { return token == "|"; })))
        {
            if (arg == 0) {
                suggestions = Readline::completion_candidates(base_args, arg, generate);
                for (const auto & name : local_names)
                    if (std::ranges::find(suggestions, name) == suggestions.end()) suggestions.push_back(name);
            } else if (std::ranges::find(local_names, base_args.front()) != local_names.end()) {
                if (const auto it = local_completions.find(base_args.front());
                    it != local_completions.end() && static_cast<size_t>(arg) <= it->second.size())
                    suggestions = it->second[arg - 1];
            } else {
                suggestions = Readline::completion_candidates(base_args, arg, generate);
            }
            std::erase_if(suggestions, [&](const String & candidate) {
                return candidate == "$" || candidate == "|" || !candidate.starts_with(prefix);
            });
        }
        previous_command = command_input;
        previous_cursor = current_cursor;
    }

    if (suggestions.empty() || (suggestions.size() > 1 && new_cycle && tab_request == 1))
        return;

    // Keep the original arguments and target index throughout a Tab cycle.
    String new_cmd;
    const int argument_count = std::max(static_cast<int>(base_args.size()), arg + 1);
    for (int i = 0; i < argument_count; ++i)
    {
        if (i > 0) new_cmd += ' ';
        new_cmd += i == arg ? suggestions[suggestion] : std::string_view(base_args[i]);
    }
    search_content_buffer.set(utf8_to_u32(":" + new_cmd));
    cursor_position = static_cast<int>(search_content_buffer.get().size());
    previous_command = new_cmd;
    previous_cursor = cursor_position.load();

    if (suggestions.size() == 1)
    {
        suggestions.clear();
        arg = -1;
        return;
    }

    if (!notices.empty() && notices.front().timeout == suggestion_timeout_ms) notices.erase(notices.begin());
    String suggestion_text;
    for (std::size_t i = 0; i < suggestions.size(); ++i)
    {
        suggestion_text += suggestions[(suggestion + i) % suggestions.size()];
        suggestion_text += ' ';
    }
    show_info(sprint("(Tab suggestion: ") + suggestion_text + ")", "INFO", suggestion_timeout_ms);
    std::rotate(notices.begin(), notices.end() - 1, notices.end());
    suggestion = (suggestion + 1) % static_cast<int>(suggestions.size());
}

bool ccdb::ccdb::continuous_table_state_t::notice_expired() const
{
    if (notices.empty()) return false;
    const auto & notice = notices.front();
    if (notice.timeout == scrollable_timeout) return false;
    const auto duration = notice.timeout <= 0 ? 3000 / notices.size() : notice.timeout;
    return std::chrono::steady_clock::now() - notice.since >= std::chrono::milliseconds(duration);
}

ccdb::print_table_context_t::notification_t ccdb::ccdb::continuous_table_state_t::notification()
{
    auto & view = notification_view;
    if (view.dismiss.exchange(false) || notice_expired())
    {
        view.active = false;
        view.dx = view.dy = view.pages = view.horizontal_edge = 0;
        view.left = view.top = view.width = 0;
        view.lines.clear();
        notices.erase(notices.begin());
        if (!notices.empty()) notices.front().since = std::chrono::steady_clock::now();
    }
    if (notices.empty()) return {};
    const auto & notice = notices.front();
    if (notice.timeout != scrollable_timeout) return {notice.text, notice.foreground};

    if (!view.active) {
        std::istringstream input(strip_color(notice.text));
        for (String line; std::getline(input, line);) {
            std::ranges::replace(line, '\t', ' ');
            view.width = std::max(view.width, table_detail::display_width(line));
            view.lines.push_back(std::move(line));
        }
        view.active = true;
    }
    return {notice.text, notice.foreground, &view};
}

std::pair<int, std::string> ccdb::ccdb::continuous_table_state_t::external_banner(const String & banner_command)
{
#ifndef __WINDOWS_MSVC_BUILD__
    if (banner_command.empty()) return {0, ""};
    if (const auto & [fs_stdout, fd_stderr, status] =
        exec_command2("/bin/sh", "", "-c", banner_command); !status)
    {
        try {
            if (const auto json = nlohmann::json::parse(fs_stdout); json.contains("banner_lines")) {
                return { json["banner_lines"].get<int>(), json["banner"].get<std::string>() };
            }
        } catch (...) { }
    }

#endif //__WINDOWS_MSVC_BUILD__
    return {0, ""};
}
