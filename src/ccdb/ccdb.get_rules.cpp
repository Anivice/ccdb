// ccdb.get_rules.cpp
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

#include <algorithm>
#include <chrono>
#include <utility>
#include "print.h"
#include "ccdb.h"
#include "utils.h"

// --------------------------------------------- CCDB --------------------------------------------- //
using namespace ccdb::utils;

void ccdb::ccdb::get_rules()
{
    try
    {
        bool hide_disabled_rules = false;
        tsl::hopscotch_map<int, bool> enable_disabled_rules;
        const std::string disabled_rule_color = color::color24(128,128,128,32,32,32);
        auto refresh_rules = [&](std::vector<std::vector<std::string>> & table_vals,
            OverrideColorType & line_color_overrides)
        {
            enable_disabled_rules.clear();
            for (const auto &rule : backend_instance.get_rules()) {
                if (rule.disabled) {
                    enable_disabled_rules.emplace(rule.index, true);
                    if (hide_disabled_rules) continue;
                    line_color_overrides.emplace(table_vals.size(), disabled_rule_color);
                }
                table_vals.push_back({std::to_string(rule.index), rule.type, rule.payload, rule.proxy,
                    rule.disabled ? "Disabled" : "Enabled", std::to_string(rule.hits), std::to_string(rule.misses)});
            }
        };

        const std::vector table_titles = {
            sprint("Index"), sprint("Type"), sprint("Payload"), sprint("Proxy"), sprint("Status"), sprint("HitCount"), sprint("MissCount")
        };
        OverrideColorType line_color_overrides;
        std::vector<std::vector<std::string>> table_vals;

        // -x/--execute: print one plain snapshot instead of entering the live view.
        if (!interactive)
        {
            refresh_rules(table_vals, line_color_overrides);
            simple_print_table(table_titles, table_vals);
            return;
        }

        using frame_t = std::vector<std::string>;
        using const_iterator = std::vector<frame_t>::const_iterator;
        using ScopeType = std::pair<const_iterator /* begin */, const_iterator /* end */>;
        using ArgsCopyScope = const ScopeType &;

        using Clock = std::chrono::steady_clock;
        constexpr auto refresh_interval = std::chrono::seconds(5);
        auto next_refresh = Clock::now();
        int last_skip_lines = 0;

        continuous_table < frame_t, const_iterator, ScopeType >
        (
            {}, {2, 2, 2, 2, 2, 2, 2},
            {
                {"disableAllMissedRules", [&](ArgsCopyScope, CommandVectorType, const auto *) -> String {
                    tsl::hopscotch_map<int, bool> enabled;
                    for (const auto & rule : table_vals)
                        if (rule[5] == "0") enabled.emplace(convertToNumber<int>(rule.front()), false);
                    return enabled.empty() ? String{} : backend_instance.set_rule_enabled(enabled);
                }},
                {"enableAllRules", [&](ArgsCopyScope, CommandVectorType, const auto *) -> String {
                    return enable_disabled_rules.empty() ? String{} : backend_instance.set_rule_enabled(enable_disabled_rules);
                }},
                {"toggleHideAllDisabledRules", [&](ArgsCopyScope, CommandVectorType, const auto *) -> String {
                    hide_disabled_rules = !hide_disabled_rules;
                    return {};
                }},
            }, {},
            [&](const session_compliment_data_t * data)->ScopeType
            {
                const auto now = Clock::now();
                const int skip_lines = data->skip_lines_->load();
                if (skip_lines != last_skip_lines) {
                    last_skip_lines = skip_lines;
                    next_refresh = now + refresh_interval;
                }
                if (now > next_refresh)
                {
                    table_vals.clear();
                    line_color_overrides.clear();
                    refresh_rules(table_vals, line_color_overrides);
                    data->width_cache.snapshot_rows = true;
                    data->width_cache.measured = false;
                    next_refresh = Clock::now() + refresh_interval;
                }

                return {table_vals.begin(), table_vals.end()};
            },
            []() { return std::span<const std::string>{}; },
            [](const frame_t & rule)->const std::string & { return rule.front(); },
            [&](const ScopeType &, const uint64_t)->const OverrideColorType &
            {
                return line_color_overrides;
            },
            {
                {EVENT_KEY_K_PRESSED, [&](const frame_t * frame) -> std::any {
                    const auto index = convertToNumber<int>(frame->front());
                    backend_instance.set_rule_enabled({{index, enable_disabled_rules.contains(index)}});
                    return {};
                }},
            },
            [&]->StringScopeType {
                return {table_titles.begin(), table_titles.end()};
            },
            [&](const ScopeType &)->std::pair<decltype(table_vals)::const_iterator, decltype(table_vals)::const_iterator>
            {
                return { table_vals.begin(), table_vals.end() };
            },
            [](const auto & row, const auto & pattern) { return is_highlight_match(row, pattern); }
        );
    }
    catch (const std::exception & e)
    {
        print<is_error>("Failed to get rules: ", std::string_view(e.what()), "\n");
    }
}