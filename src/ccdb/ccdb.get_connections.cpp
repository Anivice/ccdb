// ccdb.get_connections.cpp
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

static constexpr int max_closed_connection_count = 4096;

#include <algorithm>
#include <chrono>
#include <utility>
#include "print.h"
#include "ccdb.h"
#include "search_clipboard.h"
#include "utils.h"
#include "sort.h"
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
# include <future>
#endif

namespace
{
    constexpr int new_connection_sat = 64;
    struct connection_frame_t
    {
        backend_communication_bridge::connection_t connection_data;
        std::chrono::system_clock::time_point time_of_the_closure;
        std::chrono::system_clock::time_point time_of_the_establishment;
        bool connection_is_closed = false;
        int connection_is_new = 0;
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
        std::string geoip_label;
#endif
    };
}

// --------------------------------------------- CCDB --------------------------------------------- //
using namespace ccdb::utils;
#define pad_string(NAME)                                                                            \
static void pad_##NAME(std::vector < connection_frame_t > & conns)                                  \
{                                                                                                   \
    int max = -1;                                                                                   \
    std::ranges::for_each(conns, [&](const connection_frame_t & t)                                  \
    {                                                                                               \
        if (const auto pos = t.connection_data.NAME.find_last_of(':'); pos != std::string::npos)    \
        {                                                                                           \
            if (const auto len = t.connection_data.NAME.size() - pos; len > 0) {                    \
                if (max < static_cast<int>(len)) max = len;                                         \
            }                                                                                       \
        }                                                                                           \
    });                                                                                             \
                                                                                                    \
    std::ranges::for_each(conns, [&max](connection_frame_t & t)                                     \
    {                                                                                               \
        if (const auto pos = t.connection_data.NAME.find_last_of(':'); pos != std::string::npos)    \
        {                                                                                           \
            if (const auto len = t.connection_data.NAME.size() - pos; len > 0) {                    \
                t.connection_data.NAME += std::string(((max - len) > 0) ? (max - len) : 0, ' ');    \
            }                                                                                       \
        }                                                                                           \
    });                                                                                             \
}

namespace
{
    pad_string(host)
    pad_string(src)
}

void ccdb::ccdb::get_connections(const std::vector<std::string>& command_vector)
{
#ifdef __DEBUG__
    uint64_t total = 0, skip = 0;
#endif
    std::vector<bool> do_col_hide;
    do_col_hide.resize(get_conn_titles.size(), false);
    auto hide_col = [](const std::string & hides, std::vector<bool> & do_col_hide)
    {
        std::string str_num;
        std::vector<int> numeric_values;
        std::istringstream numeric_stream(hides);
        while (std::getline(numeric_stream, str_num, ','))
        {
            if (str_num.find('-') == std::string::npos)
            {
                numeric_values.push_back(convertToNumber<int>(str_num));
            }
            else
            {
                std::string start = str_num.substr(0, str_num.find('-'));
                std::string stop = str_num.substr(str_num.find('-') + 1);
                const auto begin = convertToNumber<int>(start);
                const auto end = convertToNumber<int>(stop);
                for (int i = begin; i <= end; i++) {
                    numeric_values.push_back(i);
                }
            }
        }

        for (const auto & i : numeric_values)
        {
            if (do_col_hide.size() > i) {
                do_col_hide[i] = true;
            }
        }
    };

    if (command_vector.size() == 4)
    {
        if (command_vector[2] == "hide") {
            hide_col(command_vector[3], do_col_hide);
        } else {
            throw std::invalid_argument(sprint("Unknown command `") + command_vector[2] + "`");
        }
    }

    std::shared_ptr<const url_sort::CityDatabase> database;
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
    // Share one background load across views. Leaving the table never joins the worker.
    static const auto database_path = utils::getenv("CCDB_GEOIP_DB");
    using DatabaseFuture = std::shared_future<std::shared_ptr<const url_sort::CityDatabase>>;
    static const auto loading = []() -> DatabaseFuture {
        try {
            pthread_setname_np(pthread_self(), "LZW:/maxmind");
            return std::async(std::launch::async, url_sort::load_city_database, database_path).share();
        } catch (const std::system_error&) {
            return {}; // Thread creation failed. Leave ordinary sorting available.
        }
    }();
    const auto ready = [] {
        return !loading.valid() || loading.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    };
    bool announce_loading = !ready();
    bool load_pending = true;
#endif

    const auto color_for_closed_connections = color::color24(255,255,255,255,0,0);
    const auto color_for_newly_opened_connections = color::color24(0,0,0,0,255,0);

    tsl::hopscotch_map < std::string, connection_frame_t > connection_frame;
    static tsl::hopscotch_map < std::string, connection_frame_t > closed_connection_frame; // preserved
    std::vector < connection_frame_t > connections_filtered;
    auto subinfo_ball = std::make_unique<ccdb_atomic_t<subinfo_ball_t>>();
    subinfo_worker_t subinfo_worker;
    std::vector < std::string > title_this_session;
    bool pause_update = false;

    std::vector<int> sort_by_local;
    bool reverse_sort_local = sort_reverse;
    using ScopeType = std::pair<std::vector<connection_frame_t>::const_iterator, std::vector<connection_frame_t>::const_iterator>;
    using ArgsCopyScope = const ScopeType &;
    bool sorted_already = false;
    auto before = std::chrono::system_clock::now() - std::chrono::seconds(2);
    std::vector < std::vector < std::string > > table_vals;
    bool show_only_closed_connection_view = false;
    int closed_connection_view_max_size = max_closed_connection_count;
    int last_mouse_scrolling_vex = 0;
    auto unstable_timepoint = std::chrono::system_clock::now() - std::chrono::seconds(2);

    auto sort = [](std::vector<connection_frame_t> & connections, const std::vector<int> & sort_by_final,
                   const url_sort::CityDatabase* database)
    {
        std::ranges::sort(connections,
        [&](const connection_frame_t& a_, const connection_frame_t& b_)
        {
            const auto& a = a_.connection_data;
            const auto& b = b_.connection_data;

            const auto compare = [](const auto& x, const auto& y) -> int {
                if (x > y) return 1;
                if (y > x) return -1;
                return 0;
            };

            const auto compare_src = [&](const std::string& x,
                                         const std::string& y) -> int
            {
                const auto split = [](const std::string_view s)->std::string_view
                {
                    const auto pos = s.rfind(':');
                    return s.substr(0, pos);
                };

                return compare(split(x), split(y));
            };

            const auto compare_host = [&]() -> int {
                if (url_sort::sort_url_if_fit(a.host, b.host, database)) return 1;
                if (url_sort::sort_url_if_fit(b.host, a.host, database)) return -1;
                return 0;
            };

            for (const int key : sort_by_final)
            {
                int result = 0;

                switch (key) {
                case 0:
                        result = compare_host();
                        break;
                    case 1:
                        result = compare(a.processName, b.processName);
                        break;
                    case 2:
                        result = compare(a.totalDownloadedBytes, b.totalDownloadedBytes);
                        break;
                    case 3:
                        result = compare(a.totalUploadedBytes, b.totalUploadedBytes);
                        break;
                    case 4:
                        result = compare(a.downloadSpeed, b.downloadSpeed);
                        break;
                    case 5:
                        result = compare(a.uploadSpeed, b.uploadSpeed);
                        break;
                    case 6:
                        result = compare(a.ruleName, b.ruleName);
                        break;
                    case 7:
                        result = compare(
                            a.timeElapsedSinceConnectionEstablished,
                            b.timeElapsedSinceConnectionEstablished
                        );
                        break;
                    case 8:
                        result = compare_src(a.src, b.src);
                        break;
                    case 9:
                        result = compare(a.destination, b.destination);
                        break;
                    case 10:
                        result = compare(a.networkType, b.networkType);
                        break;
                    case 11:
                        result = compare(a.chainName, b.chainName);
                        break;
                    default:
                        result = compare(
                            a.downloadSpeed + a.uploadSpeed,
                            b.downloadSpeed + b.uploadSpeed
                        );
                        break;
                    }

                    if (result != 0)
                        return result > 0;
                }

                return compare_host() > 0;
        });
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
        if (database) {
            for (auto& row : connections) {
                const auto& conn = row.connection_data;
                row.geoip_label = url_sort::geoip_label(*database, conn.host, conn.destination);
            }
        }
#endif
    };

    auto refresh_sort = [this, &sort_by_local, &sorted_already, &reverse_sort_local]
        (const session_compliment_data_t * data_)
    {
        std::vector<int> sort_by_global = sort_by.get();
        if (sort_by_global.empty()) {
            sort_by_global = {0, 4, 5, 2, 3, 11};
            sort_by.set(sort_by_global);
        }

        // final sort value
        std::vector<int> sort_by_final;
        if (*data_->sort_by_from_watcher == -1) {
            sort_by_final = sort_by_global;
        }
        else
        {
            if (sort_by_global.size() == 1 && sort_by_global.front() == *data_->sort_by_from_watcher) {
                sort_reverse = !sort_reverse;
                sort_by_final = sort_by_global;
            } else if (sort_by_global.size() <= 1 /* && sort_by_global.front() != *data_->sort_by_from_watcher */) {
                sort_by.set({data_->sort_by_from_watcher->load()});
                sort_by_final = { *data_->sort_by_from_watcher };
            } else {
                // multi sort chain, swap the first sort qualification
                if (sort_by_global.front() != *data_->sort_by_from_watcher) {
                    sort_by_global.erase(sort_by_global.begin());
                    sort_by_global.insert(sort_by_global.begin(), *data_->sort_by_from_watcher);
                    // update global sort chain
                    sort_by.set(sort_by_global);
                    sort_by_final = sort_by_global;
                } else {
                    sort_reverse = !sort_reverse;
                    sort_by_final = sort_by_global;
                }
            }

            *data_->sort_by_from_watcher = -1;
        }

        if (sort_by_local != sort_by_final || sort_reverse != reverse_sort_local) sorted_already = false;
        sort_by_local = sort_by_final;
        sort_by = sort_by_final;
        return std::pair {sort_by_final, sort_by_global};
    };

    bool frame_established = false;
    auto refresh_frame = [
        this,
        &sorted_already,
        &connection_frame,
        &connections_filtered,
        &closed_connection_view_max_size,
        &show_only_closed_connection_view,
        &frame_established]
        (const session_compliment_data_t * data_)
    {
        sorted_already = false; // sort all after an update
        const auto cur_time = std::chrono::system_clock::now();
        for (auto it = connection_frame.begin(); it != connection_frame.end(); ++it)
        {
            if (auto & c_ = it.value(); !c_.connection_is_closed) {
                c_.connection_is_closed = true;
                c_.time_of_the_closure = cur_time;
            }
        }

        // get current connections, if missing, add it, if exist, update info and remove the close flag
        std::ranges::for_each(backend_instance.get_active_connections(),
            [&connection_frame, &cur_time, &frame_established](auto & c_)
            {
                auto it = connection_frame.find(c_.metadata.connectionID);
                if (it != connection_frame.end())
                {
                    it.value().connection_is_closed = false;
                    it.value().connection_data = c_;
                } else {
                    connection_frame.emplace(c_.metadata.connectionID, c_);
                    auto & sref = connection_frame[c_.metadata.connectionID];
                    if (frame_established) {
                        sref.connection_is_new = new_connection_sat;
                    }
                    sref.time_of_the_establishment = cur_time;
                }
            });

        // remove closed connections lasting more than 3s
        auto it = connection_frame.begin();
        while (it != connection_frame.end())
        {
            auto& c_ = it->second;
            const bool should_delete = c_.connection_is_closed &&
                std::chrono::duration_cast<std::chrono::seconds>(cur_time - c_.time_of_the_closure).count() > 3;

            if (should_delete) {
                auto new_data = it->second.connection_data;
                new_data.chainName = "Closed at " + format_time_local(it->second.time_of_the_closure) + " | " + new_data.chainName;
                closed_connection_frame.emplace(it->first, connection_frame_t{
                    .connection_data = new_data,
                    .time_of_the_closure = it->second.time_of_the_closure,
                    .connection_is_closed = false, // remove the color override
                });
                it = connection_frame.erase(it);
            } else {
                ++it;
            }
        }

        const auto old_size = connections_filtered.size();
        connections_filtered.clear();
        auto filter = [&](const connection_frame_t & connection)
        {
            // determine if we need to filter out the result
            if (is_connection_valid(connection.connection_data)) {
                connections_filtered.emplace_back(connection);
            }
        };

        if (closed_connection_frame.size() > closed_connection_view_max_size)
        {
            const auto & map_closed = closed_connection_frame | std::views::values;
            std::vector<connection_frame_t> map_closed_vector { map_closed.begin(), map_closed.end() };
            std::ranges::sort(map_closed_vector, [](const connection_frame_t & a_, const connection_frame_t & b_)->bool {
                return a_.time_of_the_closure < b_.time_of_the_closure; // older ones goes first
            });
            map_closed_vector.resize(map_closed_vector.size() - closed_connection_view_max_size);
            for (const auto & connection : map_closed_vector) {
                closed_connection_frame.erase(connection.connection_data.metadata.connectionID);
            }
        }

        for (const auto & map_active =
            (show_only_closed_connection_view ? closed_connection_frame : connection_frame) | std::views::values;
                const auto & connection : map_active)
        {
            filter(connection);
        }

        if (const auto new_size = connections_filtered.size();
            show_only_closed_connection_view && *data_->skip_lines_ != 0 && new_size > old_size)
        {
            *data_->skip_lines_ += static_cast<int>(new_size - old_size);
        }

        frame_established = true;
    };

    connection_frame_t focused_snapshot;
    std::vector<std::string> normal_banner, event_banner;
    OverrideColorType row_colors;
    continuous_table <connection_frame_t, std::vector<connection_frame_t>::const_iterator, ScopeType >
    (
        1,
        do_col_hide,
        // hard coded alignment justification: 0 left, 1: right, 2 center
        {
            1 /* host */, 2 /* process */, 1 /* DL */, 1 /* UP */, 1 /* DL Speed */, 1 /* UP Speed */,
            0 /* Rules */, 1 /* Time */, 1 /* Src IP */, 0 /* Dest IP */, 2 /* Type */, 0 /* Chains */
        },
        {
                {
                    "hide",
                        [&hide_col, &do_col_hide](ArgsCopyScope, CommandVectorType cmd,
                            const session_compliment_data_t *)->std::string
                        {
                            if (cmd.size() == 2) {
                                hide_col(cmd[1], do_col_hide);
                                return {};
                            }

                            return sprint("Unknown command");
                        },
                },
                {
                    "closeAll",
                        [this](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            if (!backend_instance.close_all_connections())
                            {
                                return sprint("Failed to close all connections");
                            }
                            return {};
                        },
                },
                {
                    "closeOnScreen",
                        [this, &show_only_closed_connection_view](ArgsCopyScope conns, CommandVectorType,
                            const session_compliment_data_t *)->std::string
                        {
                            if (show_only_closed_connection_view) return {}; // silent drop
                            std::stringstream ss;
                            std::for_each(conns.first, conns.second,[&](const auto & conn) {
                                if (!backend_instance.close_connection(conn.connection_data.metadata.connectionID)) {
                                    ss << sprint("Failed to close connection", conn.connection_data.host, " ");
                                }
                            });

                            return ss.str();
                        }
                },
                {
                    "filterReverse",
                        [this](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            reverse_filter_list = !reverse_filter_list;
                            return sprint("Filter reversed, current mode: ", reverse_filter_list ? "reverse" : "normal");
                        },
                },
                {
                    "clearFilters",
                        [this](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            clear_filter(); return {};
                        },
                },
                {
                    "reverseChainParser",
                        [this, &show_only_closed_connection_view, &connection_frame](ArgsCopyScope, CommandVectorType,
                            const session_compliment_data_t *)->std::string
                        {
                            if (show_only_closed_connection_view) return {}; // silent drop
                            backend_instance.parse_chains = !backend_instance.parse_chains;
                            connection_frame.clear();
                            return {};
                        },
                },
                {
                    "filter",
                        [this](ArgsCopyScope, CommandVectorType vec, const session_compliment_data_t *)->std::string
                        {
                            if (vec.size() == 3)
                            {
                                try
                                {
                                    const auto filter_id = convertToNumber<uint64_t>(vec[1]);
                                    if (filter_id >= get_conn_titles.size()) throw std::invalid_argument(sprint("Invalid filter ID"));
                                    std::regex r(vec[2]);
                                    filter_patterns[filter_id] = vec[2];
                                }
                                catch (const std::exception & e) {
                                    return sprint("Failed to parse filter pattern: ", e.what());
                                }

                                return { };
                            }

                            return sprint("Invalid filter command");
                        },
                },
                {
                    "pause",
                        [&pause_update](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            pause_update = true;
                            return sprint("Update paused");
                        }
                },
                {
                    "resume",
                        [&pause_update](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            pause_update = false;
                            return sprint("Update resumed");
                        }
                },
                {
                    "sort",
                        [this](ArgsCopyScope, CommandVectorType vec, const session_compliment_data_t *)->std::string
                        {
                            if (vec.size() == 2)
                            {
                                try
                                {
                                    const auto sort_id = convertToNumber<uint64_t>(vec[1]);
                                    if (sort_id >= get_conn_titles.size())
                                        throw std::invalid_argument(sprint("Invalid sort ID"));
                                    sort_by.set({static_cast<int>(sort_id)});
                                }
                                catch (const std::exception& e) {
                                    return sprint("Invalid sort: ", e.what());
                                }

                                return { };
                            }

                            return sprint("Invalid sort command");
                        }
                },
                {
                    "sortReverse",
                        [this](ArgsCopyScope, CommandVectorType, const session_compliment_data_t *)->std::string
                        {
                            sort_reverse = !sort_reverse; return {};
                        }
                },
                {
                    "switchView",
                        [&show_only_closed_connection_view](ArgsCopyScope, CommandVectorType,
                            const session_compliment_data_t *)->std::string
                        {
                            show_only_closed_connection_view = !show_only_closed_connection_view;
                            return sprint(show_only_closed_connection_view
                                ? "Closed connection view" : "Continuous connection view");
                        }
                },
                {
                    "move",
                        [](ArgsCopyScope, CommandVectorType cmd, const session_compliment_data_t * data_)->std::string
                        {
                            try {
                                if (cmd.size() == 3)
                                {
                                    if (cmd[1] == "vertical") {
                                        *data_->skip_lines_ += convertToNumber<int>(cmd[2]);
                                    } else if (cmd[1] == "horizontal") {
                                        *data_->leading_spaces_ += convertToNumber<int>(cmd[2]);
                                    } else {
                                        return sprint("Unknown command");
                                    }
                                }
                            } catch (const std::exception& e) {
                                return e.what();
                            }

                            return { };
                        }
                },
                {
                    "setClosedConnectionBufferSpace",
                        [&closed_connection_view_max_size](ArgsCopyScope, CommandVectorType vec,
                            const session_compliment_data_t *)->std::string
                        {
                            if (vec.size() == 2)
                            {
                                try
                                {
                                    closed_connection_view_max_size = convertToNumber<int>(vec[1]);
                                    if (closed_connection_view_max_size <= 0)
                                        closed_connection_view_max_size = max_closed_connection_count;
                                    return sprint("Size set to ", closed_connection_view_max_size);
                                }
                                catch (const std::exception& e) {
                                    return sprint("Invalid arguments: ", e.what());
                                }
                            }

                            return sprint("Invalid command");
                        }
                }
            },
            {
                {"filter", {{"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11"}}},
                {"sort", {{"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11"}}},
                {"move", {{"vertical", "horizontal"}}}
            },
        [&](const session_compliment_data_t * data_)->ScopeType
        {
#ifdef __DEBUG__
            ++total;
#endif
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
            if (announce_loading) {
                data_->show_info(database_path.empty() ? sprint("Decompressing GeoIP database...")
                                                       : sprint("Loading GeoIP database..."), "INFO");
                announce_loading = false;
            }
#endif
            const auto now = std::chrono::system_clock::now();
            if (last_mouse_scrolling_vex != data_->skip_lines_->load()) { // skip fast scrolling
#ifdef __DEBUG__
                ++skip;
#endif
                unstable_timepoint = now;
                last_mouse_scrolling_vex = data_->skip_lines_->load();
                return ScopeType{connections_filtered.begin(), connections_filtered.end()};
            }

            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - unstable_timepoint).count() < 500) {
                return ScopeType{connections_filtered.begin(), connections_filtered.end()};
            }

            unstable_timepoint = now;

            const auto [sort_by_final, sort_by_global] = refresh_sort(data_);

            // set existing ones as all closed
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - before).count() > 500 && !pause_update)
            {
                before = now;
                refresh_frame(data_);
            }
            else
            {
#ifdef __DEBUG__
                ++skip;
#endif
            }

            bool database_ready = false;
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
            // Poll only between sorts. All comparisons in a pass use the same database.
            if (load_pending && ready())
            {
                load_pending = false;
                try {
                    if (loading.valid()) database = loading.get();
                } catch (const std::exception&) {
                    // Decompression failed. Keep the ordinary host comparator.
                }
                database_ready = static_cast<bool>(database);
                if (!database_ready) {
                    data_->show_info(sprint("GeoIP database unavailable. Using standard sorting."), "WARNING");
                }
            }
#endif
            if (database_ready || (!sorted_already &&
                (!pause_update || sort_by_local != sort_by_global || reverse_sort_local != sort_reverse)))
            {
                sort(connections_filtered, sort_by_final, database.get());
                if (database_ready) {
                    data_->show_info(sprint("GeoIP sorting enabled."), "INFO");
                }
                sorted_already = true; // skip sort if no updates
                pad_host(connections_filtered);
                pad_src(connections_filtered);

                if (sort_reverse)
                {
                    std::ranges::reverse(connections_filtered);
                    sort_by_local = sort_by_global;
                    reverse_sort_local = sort_reverse;
                }
            }

            return ScopeType{connections_filtered.begin(), connections_filtered.end()};
        },
        [this, &sort_by_local, &normal_banner, &event_banner, &connection_frame
#ifndef __WINDOWS_MSVC_BUILD__
        , &subinfo_ball, &subinfo_worker
#endif //__WINDOWS_MSVC_BUILD__
            ](const message_type_t type, const connection_frame_t & current_focus) -> const std::vector<std::string> &
        {
            auto & buffer = type == NORMAL ? normal_banner : event_banner;
            switch (type)
            {
            default:
            case NORMAL:
                {
                    std::stringstream ss;
                    auto append_msg = [&](const std::string & msg) {
                        ss << msg;
                    };

                    uint64_t up_speed{}, down_speed{}, up_speed_direct{}, down_speed_direct {};

                    for (const auto& conn : connection_frame | std::views::values)
                    {
                        if (!conn.connection_is_closed)
                        {
                            if (conn.connection_data.direct_connection)
                            {
                                up_speed_direct += conn.connection_data.uploadSpeed;
                                down_speed_direct += conn.connection_data.downloadSpeed;
                            }
                            else
                            {
                                up_speed += conn.connection_data.uploadSpeed;
                                down_speed += conn.connection_data.downloadSpeed;
                            }
                        }
                    }

                    append_msg(sprint("Backend memory usage: ") + value_to_size(backend_instance.current_memory_in_use_by_mihomo.load(std::memory_order_relaxed)));
                    append_msg("   ");
                    append_msg(sprint("Frontend memory usage: ") + value_to_size(cur_mem_size()));
                    append_msg("   ");
                    append_msg(sprint("Sort chain: ") + sprint(sort_by_local));
                    append_msg("   ");
                    append_msg(sprint(" Proxied connection speed: Download ") + value_to_speed(down_speed)
                        + sprint(", Upload ") + value_to_speed(up_speed) + "    "
                        + sprint("Direct connection speed: Download ") + value_to_speed(down_speed_direct)
                        + sprint(", Upload ") + value_to_speed(up_speed_direct));
#ifndef __WINDOWS_MSVC_BUILD__
                    append_msg(update_subinfo(subinfo_ball, subinfo_worker));
#endif //__WINDOWS_MSVC_BUILD__
                    buffer = {ss.str()};
                }
            break;
            case FOCUSED_ON_NON_PRESENCE: {
                std::string host = current_focus.connection_data.host;
                while (!host.empty() && host.front() == ' ') host.erase(host.begin());
                while (!host.empty() && host.back() == ' ') host.pop_back();
                buffer = {sprint("Connection ", host, " not present, deleted")};
            }
            break;
            case KILL:{
                std::string host = current_focus.connection_data.host;
                while (!host.empty() && host.front() == ' ') host.erase(host.begin());
                while (!host.empty() && host.back() == ' ') host.pop_back();
                buffer = {sprint("Closing ", host, "...")};
            }
            break;
            }
            return buffer;
        },
        [](const connection_frame_t & conn)->const std::string & { return conn.connection_data.metadata.connectionID; },
        [&row_colors, &color_for_closed_connections, &connection_frame]
            (const ScopeType & on_screen_conns, uint64_t current_skip_lines)->const OverrideColorType &
        {
            auto & ret = row_colors;
            ret.clear();
            std::for_each(on_screen_conns.first, on_screen_conns.second, [&](const connection_frame_t & conn)
            {
                if (conn.connection_is_closed) ret.emplace(current_skip_lines, color_for_closed_connections);
                else if (conn.connection_is_new > 0)
                {
                    const auto rec = static_cast<int>(std::round(static_cast<double>(conn.connection_is_new) / new_connection_sat * 127.00 + 128.00));
                    ret.emplace(current_skip_lines, color::color24(0,0,0,255-rec,rec,255-rec));
                    --connection_frame[conn.connection_data.metadata.connectionID].connection_is_new;
                }
                current_skip_lines++;
            });
            return ret;
        },
        [this](const connection_frame_t * matched_connection)
        {
            if (matched_connection)
            {
                pager(color_json(matched_connection->connection_data.metadata.raw_json));
            }
        },
        [this, &show_only_closed_connection_view](const connection_frame_t * matched_connection)
        {
            if (matched_connection && !show_only_closed_connection_view) {
                try {
                    (void)backend_instance.close_connection(matched_connection->connection_data.metadata.connectionID);
                } catch (...) { }
            }
        },
        [](const connection_frame_t *row)->bool {
            search_editor::Clipboard::copy(row->connection_data.metadata.raw_json);
            return true;
        },
        [this, &title_this_session, &sort_by_local]()->StringScopeType
        {
            title_this_session.clear();
            int index_title = 0;
            std::ranges::for_each(get_conn_titles, [&](const std::string & title)
            {
                switch (index_title) {
                    case 2: // DL
                        title_this_session.emplace_back(title + " [" + value_to_size(backend_instance.get_total_downloaded_bytes()) + "]");
                        break;
                    case 3: // UP
                        title_this_session.emplace_back(title + " [" + value_to_size(backend_instance.get_total_uploaded_bytes()) + "]");
                        break;
                    case 4: // DL Speed
                        title_this_session.emplace_back(title + " [" + value_to_speed(backend_instance.get_current_download_speed()) + "]");
                        break;
                    case 5: // UP Speed
                        title_this_session.emplace_back(title + " [" + value_to_speed(backend_instance.get_current_upload_speed()) + "]");
                        break;
                    default:
                        title_this_session.emplace_back(title);
                        break;
                }

                if (!sort_by_local.empty() && index_title == sort_by_local.front()) {
                    title_this_session.back() += (sort_reverse ? " + " : " - ");
                }

                title_this_session.back() += " <F" + std::to_string(index_title + 1) + ">";
                index_title++;
            });

            return {title_this_session.begin(), title_this_session.end()};
        },
        [&table_vals](const auto & current_frame)->
            std::pair<decltype(table_vals)::const_iterator, decltype(table_vals)::const_iterator>
        {
            table_vals.clear();
            table_vals.reserve(current_frame.second - current_frame.first);
            std::for_each(current_frame.first, current_frame.second, [&](const auto & connection)
            {
                table_vals.emplace_back(std::vector{
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
                    connection.geoip_label.empty() ? connection.connection_data.host
                        : connection.geoip_label + " " + connection.connection_data.host,
#else
                    connection.connection_data.host,
#endif
                    connection.connection_data.processName,
                    value_to_size(connection.connection_data.totalDownloadedBytes),
                    value_to_size(connection.connection_data.totalUploadedBytes),
                    value_to_speed(connection.connection_data.downloadSpeed),
                    value_to_speed(connection.connection_data.uploadSpeed),
                    connection.connection_data.ruleName,
                    second_to_human_readable(connection.connection_data.timeElapsedSinceConnectionEstablished),
                    connection.connection_data.src,
                    connection.connection_data.destination,
                    connection.connection_data.networkType,
                    connection.connection_data.chainName,
                });
            });

            return {table_vals.begin(), table_vals.end()};
        },
        [this, &sort_by_local, &reverse_sort_local](session_compliment_data_t *)
        {
            sort_by_local = sort_by.get();
            reverse_sort_local = sort_reverse;
        },
        [&focused_snapshot](const connection_frame_t * row) -> const connection_frame_t & {
            if (row) focused_snapshot = *row;
            return focused_snapshot;
        },
        [](const auto & row, const auto & pattern) { return is_highlight_match(row, pattern); }
    );

#ifdef __DEBUG__
    std::cout << " total " << total << ", skipped " << skip << std::endl;
#endif
}
