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
        const std::string disabled_rule_color = color::color24(128,128,128,32,32,32);
        auto refresh_rules = [&](std::vector<std::vector<std::string>> & table_vals,
            OverrideColorType & line_color_overrides)
        {
            for (const auto &rule : backend_instance.get_rules()) {
                if (rule.disabled && hide_disabled_rules) continue;
                if (rule.disabled) line_color_overrides.emplace(rule.index, disabled_rule_color);
                table_vals.push_back({std::to_string(rule.index), rule.type, rule.payload, rule.proxy,
                    rule.disabled ? "Disabled" : "Enabled", std::to_string(rule.hits), std::to_string(rule.misses)});
            }
        };

        const std::vector table_titles = {
            sprint("Index"), sprint("Type"), sprint("Payload"), sprint("Proxy"), sprint("Status"), sprint("HitCount"), sprint("MissCount")
        };
        OverrideColorType line_color_overrides;
        std::vector<std::vector<std::string>> table_vals;
        auto now = std::chrono::steady_clock::now() - std::chrono::seconds(10);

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

        frame_t focused_snapshot;
        continuous_table < frame_t, const_iterator, ScopeType >
        (
            0,
            {}, {2, 2, 2, 2, 2, 2, 2}, {
                {
                    "disableAllMissedRules",
                        [&](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            tsl::hopscotch_map<int, bool> enabled;
                            for (const auto & rule : table_vals)
                            {
                                if (const auto hit = convertToNumber<int>(rule[5]);
                                    hit == 0)
                                {
                                    enabled.emplace(convertToNumber<int>(rule.front()), false);
                                }
                            }

                            backend_instance.set_rule_enabled(enabled);
                            now = std::chrono::steady_clock::now() - std::chrono::seconds(10);
                            return {};
                        },
                },
                {
                    "enableAllRules",
                        [&](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            tsl::hopscotch_map<int, bool> enabled;
                            for (const auto & rule : line_color_overrides | std::views::keys)
                            {
                                enabled.emplace(rule, true);
                            }

                            backend_instance.set_rule_enabled(enabled);
                            now = std::chrono::steady_clock::now() - std::chrono::seconds(10);
                            return {};
                        },
                },
                {
                    "toggleHideAllDisabledRules",
                        [&](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            hide_disabled_rules = !hide_disabled_rules;
                            now = std::chrono::steady_clock::now() - std::chrono::seconds(10);
                            return {};
                        },
                },
            }, {},
            [&](const session_compliment_data_t *)->ScopeType
            {
                if (const auto cur = std::chrono::steady_clock::now();
                    cur - now > std::chrono::seconds(5))
                {
                    table_vals.clear();
                    line_color_overrides.clear();
                    refresh_rules(table_vals, line_color_overrides);
                    now = cur;
                }

                return {table_vals.begin(), table_vals.end()};
            },
            [](message_type_t, const auto &) { return std::span<const std::string>{}; },
            [](const frame_t & rule)->const std::string & { return rule.front(); },
            [&](const ScopeType &, const uint64_t)->const OverrideColorType &
            {
                return line_color_overrides;
            },
            [](const auto *) {},
            [&](const auto * frame)
            {
                const auto index = convertToNumber<int>(frame->front());
                backend_instance.set_rule_enabled({{index, line_color_overrides.contains(index)}});
                now = std::chrono::steady_clock::now() - std::chrono::seconds(10);
            },
            {}, // No right-click action for rules.
            [&]->StringScopeType {
                return {table_titles.begin(), table_titles.end()};
            },
            [&](const ScopeType &)->std::pair<decltype(table_vals)::const_iterator, decltype(table_vals)::const_iterator>
            {
                return { table_vals.begin(), table_vals.end() };
            },
            [](session_compliment_data_t *){},
            [&](const frame_t * row) -> const frame_t & {
                if (row) focused_snapshot = *row;
                return focused_snapshot;
            },
            [](const auto & row, const auto & pattern) { return is_highlight_match(row, pattern); }
        );
    }
    catch (const std::exception & e)
    {
        print<is_error>("Failed to get rules: ", e.what(), "\n");
    }
}