// ccdb/client.h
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

#include "config.h"
#include "backend_communication_bridge.h"
#include "utils.h"
#include "process.h"
#include "signal_watcher.h"
#include "table.h"
#include <optional>
#include <any>
#include <unordered_map>
#include <unordered_set>
#include <array>
#include <filesystem>
#include <map>
#include <regex>
#include <thread>
#include <type_traits>
#ifndef __WINDOWS_MSVC_BUILD__
#include "re2/re2.h"
#include "re2/set.h"
#endif

namespace ccdb
{
    class ccdb
    {
    private:
        template<typename T> struct function_return_type;

        template<typename R, typename... Args>
        struct function_return_type<std::function<R(Args...)>> {
            using type = R;
        };

        template<typename T> using function_return_type_t = function_return_type<T>::type;

#ifndef __WINDOWS_MSVC_BUILD__
        template <typename handler_t, typename returnType = function_return_type_t<handler_t> >
        class RegexDispatcher
        {
        public:
            RegexDispatcher(): regex_set_(RE2::Options{}, RE2::ANCHOR_BOTH) {}
            bool add(const std::string& pattern, handler_t handler_)
            {
                std::string error;
                if (const int id = regex_set_.Add(pattern, &error); id < 0) return false;
                handlers_.emplace_back(std::move(handler_));
                return true;
            }

            bool compile() {
                return regex_set_.Compile();
            }

            template<typename... Args>
            returnType dispatch(const std::string & input, const Args& ...args)
            {
                std::vector<int> matches;
                if (!regex_set_.Match(input, &matches)) throw std::invalid_argument("Command not found");
                const int id = *std::ranges::min_element(matches);
                return handlers_[id](args...);
            }

        private:
            RE2::Set regex_set_;
            std::vector<handler_t> handlers_;
        };

#else
        template<typename handler_t, typename returnType = function_return_type_t<handler_t>>
        class RegexDispatcher {
            std::vector<std::pair<std::regex, handler_t>> handlers_;
        public:
            bool add(const std::string& pattern, handler_t handler_) {
                handlers_.emplace_back(std::regex(pattern), std::move(handler_));
                return true;
            }
            bool compile() { return true; }
            template<typename... Args>
            returnType dispatch(const std::string& input, const Args&... args) {
                for (const auto& [pattern, handler_] : handlers_)
                    if (std::regex_match(input, pattern)) return handler_(args...);
                throw std::invalid_argument("Command not found");
            }
        };

#endif //__WINDOWS_MSVC_BUILD__
        // const bool experimental_features = utils::getenv("CCDB_ENABLE_EXPERIMENTAL_FEATURES") == "true";
        backend_communication_bridge backend_instance; // backend instance

        // get connections table: titles
        const std::array<std::string, 12> get_conn_titles = {
            utils::sprint("Host"),         // 0
            utils::sprint("Process"),      // 1
            utils::sprint("DL"),           // 2
            utils::sprint("UP"),           // 3
            utils::sprint("DL Speed"),     // 4
            utils::sprint("UP Speed"),     // 5
            utils::sprint("Rules"),        // 6
            utils::sprint("Time"),         // 7
            utils::sprint("Source IP"),    // 8
            utils::sprint("Destination IP"),   // 9
            utils::sprint("Type"),         // 10
            utils::sprint("Chains"),       // 11
        };

        const std::array<std::string, 3> log_titles = {
            utils::sprint("Time"), utils::sprint("Level"), utils::sprint("Log")
        };

        const std::array<std::string, 3> chat_titles = {
            utils::sprint("Time"), utils::sprint("User"), utils::sprint("Message")
        };

        bool reverse_filter_list = false; // reverse white list
        tsl::hopscotch_map < uint64_t, std::string > filter_patterns; // Regex filter patterns for `get connections`
        ccdb_atomic_t<std::vector<int>> sort_by; // get connections table: sort by which column
        std::atomic_bool sort_reverse = false; // get connections table: if sort is reversed?
        tsl::hopscotch_map < uint64_t, std::string > index_to_proxy_name_list; // vector translation list
        tsl::hopscotch_map < std::string /* groups */, std::vector < std::string > /* endpoint */ > g_proxy_list; // group-proxy list
        const std::string latency_url; // latency URL
        std::unique_ptr<configuration> ccdb_config;
        std::string clash_sublink;
        // std::string jq;
        std::string less;
        tsl::hopscotch_map < std::string, std::string > keyboard_shortcut_map;
        std::mutex keyboard_shortcut_map_mtx;
        std::function<bool(const std::vector<std::string> &)> handler;
        std::function<std::vector<std::string>(const std::vector<std::string> &, const std::string &, int)> auto_completion;
        std::vector<std::string> listed_all_commands_in_path;
        std::atomic_int screen_refresh_interval_in_ms = 500;
        tsl::hopscotch_map < std::string, std::string > alias_list;
        std::atomic_int & max_log_size = backend_instance.max_log_size;
        std::string external_puller_command;
        int external_puller_command_time_out_ms = 10000;
        std::deque < std::vector<std::string> > logPullerNoFilter;
        std::mutex logPullerNoFilter_mtx;
        enum log_level_t : uint8_t { ERROR = 1, DEBUG, WARNING, };
        using handler_t = std::function<bool(const std::vector<std::string> &)>;
        RegexDispatcher<handler_t> commandMatchesRegexCompiled;

        bool interactive = true;
        bool in_table_command = false;
        std::atomic_bool reverse_mouse;
        std::string banner_command;

        /// Pull groups and proxies from the backend
        void update_providers();

        /// print nload-like status update.
        /// This is supposed to be running in a separated thread
        /// @param total_upload atomic uint64_t of total uploaded bytes
        /// @param total_download atomic uint64_t of total downloaded bytes
        /// @param upload_speed atomic uint64_t of current upload speed
        /// @param download_speed atomic uint64_t of current download speed
        /// @param direct_upload_ratio fraction (0..1) of upload speed carried by DIRECT connections
        /// @param direct_download_ratio fraction (0..1) of download speed carried by DIRECT connections
        /// @param running atomic bool for thread running flag
        /// @param top_3_connections_using_most_speed // top 3 connections using most bandwidth
        /// @param top_3_connections_using_most_speed_mtx // mutex for top 3 connections using most bandwidth
        /// @returns NONE
        void nload(
            const std::atomic < uint64_t > * total_upload, const std::atomic < uint64_t > * total_download,
            const std::atomic < uint64_t > * upload_speed, const std::atomic < uint64_t > * download_speed,
            const std::atomic < double > * direct_upload_ratio, const std::atomic < double > * direct_download_ratio,
            std::atomic_bool * running,
            std::vector < std::string > & top_3_connections_using_most_speed,
            std::mutex * top_3_connections_using_most_speed_mtx);

        struct frame_data_t
        {
            uint64_t frame_index = 0;
            std::string frame;
            bool clear = false;
            bool pause = false;
            int input_column = 0;
        };

        static void display(NotificationType < frame_data_t > & frame, const std::atomic_bool * running);

        /// show info using pager
        /// @param str content to be shown
        /// @param override_less_check Skip availability test
        /// @param use_pager pager availability flag. If override_less_check is true, then use_pager is dictated here
        /// otherwise, pager availability flag is set automatically.
        /// @returns NONE
        void pager(const std::string & str, bool override_less_check = false, bool use_pager = true);

        /// print table
        // Multipass ranges (or iterator pairs); each row must contain at least
        // as many cells as there are titles. Extra cells are ignored. No input is copied.
        template<class Titles, class Rows, class Banners = std::span<const std::string>>
        std::string print_table(Titles &&, Rows &&, const print_table_context_t &, Banners && = {});

        void simple_print_table(
            std::vector < std::string > const & table_titles,
            std::vector < std::vector < std::string > > const & table_values);

        void simple_print_table_to_ostream(
            std::vector < std::string > const & table_titles,
            std::vector < std::vector < std::string > > const & table_values,
            std::ostream & out_stream);

        std::string simple_print_table_to_std_string(
            std::vector < std::string > const & table_titles,
            std::vector < std::vector < std::string > > const & table_values);

        void simple_print_table_w_pager(
            std::vector < std::string > const & table_titles,
            std::vector < std::vector < std::string > > const & table_values);

        bool is_connection_valid(const backend_communication_bridge::connection_t & conn);

        /// get proxy groups
        [[nodiscard]] std::vector<std::string> get_groups();
        /// get proxy endpoint by group name
        [[nodiscard]] std::vector<std::string> get_endpoints(const std::string & group);
        /// get vector proxy groups
        [[nodiscard]] std::vector<std::string> get_vgroups();
        /// get vector proxy group endpoints
        [[nodiscard]] std::vector<std::string> get_vendpoints(const std::string & group);


        enum search_move_t : int { IDLE_STATE = -1, SEARCH_MOVE_UP = 1, SEARCH_MOVE_DOWN = 2 };

    protected:
        // --- COMMANDS --- //

        void nload(const std::vector<std::string> &);
        void get_connections(const std::vector<std::string>& command_vector);
        void get_latency(const std::vector<std::string>& command_vector);
        void get_log();
        void get_logLevel() const;
        void get_proxy();
        void get_rules();
        void get_providerRules();
        void upgrade(const std::vector<std::string> & command_vector);
        void get_latencyHistory(std::vector<std::string> command_vector);
        backend_communication_bridge::latency_history refresh_proxies(bool show_vgroups = false, bool include_history = false);
        void set_mode(const std::vector<std::string> & command_vector) const;
        void __attribute_deprecated__ set_group(const std::vector<std::string> & command_vector);
        void set_vgroup(const std::vector<std::string> & command_vector);
        void set_chain_parser(const std::vector<std::string> & command_vector);
        void set_allowlan(const std::vector<std::string> & command_vector) const;
        void set_log_level(const std::vector<std::string> & command_vector);
        void set_sort_by(const std::vector<std::string> & command_vector);
        void set_sort_reverse(const std::vector<std::string> & command_vector);
        void set_filter_reverse(const std::vector<std::string> & command_vector);
        void set_filter(const std::vector<std::string> & command_vector);
        void clear_filter();
        void get_filter();
#ifndef __WINDOWS_MSVC_BUILD__
        void get_subinfo();
#endif //__WINDOWS_MSVC_BUILD__
        void get_config();
        void get_log_size() const;
        void get_filter_reverse() const;
        void get_sort_reverse() const;
        void get_sort_by();
        void help();
        static void reset_terminal_mode_forcefully();
        void set_port(int port); // Mihomo http proxy port,
        void set_socksport(int port); // Mihomo socks5 proxy port,
        void set_redirport(int port); // Mihomo redirect port,
        void set_tproxyport(int port); // Mihomo transparent proxy port,
        void set_mixedport(int port); // Mihomo mixed proxy port,
        void set_log_size(const std::vector<std::string> & command_vector);
        void apply() const;
#ifndef __WINDOWS_MSVC_BUILD__
        void fork_and_execute(const std::vector<std::string> &, int);
#endif //__WINDOWS_MSVC_BUILD__
        void map_proxy_chain();
        void ccdbrc();
        void reload(const std::vector<std::string> &) const;
        void changeRuleAffinity(const std::vector<std::string> &);
        void storage(const std::vector<std::string> &);
        bool commandProcessor(const std::vector<std::string> & command_vector_);
        std::vector<std::string> commandAutoCompletion(const std::vector<std::string> &, const std::string &, int arg_index);

        /// Input watcher that sets running flag when q is pressed
        /// @param name Thread name
        /// @param running Running flag
        void generic_input_watcher(const std::string & name, std::atomic_bool * running) const;

        struct get_conn_input_watcher_context_t {
            std::atomic_bool * running_ptr{};
            std::atomic_int * leading_spaces_ptr{};
            const std::atomic_int * max_leading_spaces_ptr{};
            std::atomic_int * current_skip_lines_ptr{};
            const std::atomic_int * max_skip_lines_ptr{};
            std::atomic_int * mouse_x{};
            std::atomic_int * mouse_y{};
            std::atomic_bool * space_pressed{};
            std::atomic_bool * kill_signal_sent{};
            std::atomic_bool * refocus{};
            std::atomic_bool * show_detail{};
            std::atomic_int * sort_by_ptr{};
            std::atomic_int * focus_move{};
            const std::atomic_bool * pause{};
            std::atomic_bool * show_search{};
            ccdb_atomic_t < std::u32string > * search_content_buffer{};
            std::atomic_int * cursor_position{};
            std::atomic < search_move_t > * search_focus_move{};
            std::atomic_int * tab_suggestion_requested{};
            std::atomic_bool * reset_completion{};
            search_view_t * search_view = nullptr;
            std::atomic_int * right_click_y = nullptr;
            notification_view_t * notification_view = nullptr;
        };

        /// Input watcher that sets running flag when q is pressed, and changes
        void get_conn_input_watcher(const get_conn_input_watcher_context_t &);
        void inferior_less(const std::string &);
        static std::string color_json(const std::string&);

        void init();

        struct subinfo_ball_t {
            uint64_t total_uploaded { };
            uint64_t total_downloaded { };
            uint64_t quota { };
            uint64_t last_subinfo_pulling_time { };
        };

        using atomic_subinfo_ball_t = std::unique_ptr < ccdb_atomic_t < subinfo_ball_t > >;
        struct subinfo_worker_t
        {
            std::atomic_bool finished { true };
            std::jthread worker;

            void join()
            {
                if (worker.joinable()) worker.join();
            }
        };

#ifndef __WINDOWS_MSVC_BUILD__
        [[nodiscard]] std::string update_subinfo(atomic_subinfo_ball_t &, subinfo_worker_t &) const;
#endif //__WINDOWS_MSVC_BUILD__

        const std::string history_file_loc = utils::getenv("HOME") + "/.cache/ccdb/ccdb_history";

        using CommandVectorType = const std::vector<std::string> &;
        enum TableEvent : int {
            EVENT_KEY_P_PRESSED,
            EVENT_KEY_K_PRESSED,
            EVENT_KEY_SPACE_PRESSED,
            EVENT_MOUSE_RIGHT_CLICK,
            EVENT_FRAME_VISIT,
            EVENT_FOCUSED_ROW_REMOVED,
        };
        struct TableNotification {
            String message;
            String level = "INFO";
            int timeout = -1;
        };
        template<typename Row>
        using TableEventMap = std::unordered_map<int, std::function<std::any(const Row *)>>;

        struct session_compliment_data_t
        {
            std::atomic_int * leading_spaces_;
            const std::atomic_int * max_leading_spaces_;
            std::atomic_int * skip_lines_;
            const std::atomic_int * max_skip_lines_;
            std::atomic_int * sort_by_from_watcher;
            bool skip_frame;
            const std::unordered_set<HashType> & highlighted_ids;
            print_table_context_t::width_cache_t & width_cache;
            std::function<void(std::string_view, std::string_view)> show_info;
        };
        template < typename ContainerType, typename ScopeType >
        using CommandType = tsl::hopscotch_map < std::string, std::function<std::string(const ScopeType &,
            CommandVectorType, const session_compliment_data_t *)>>;
        using CommandAutoCompleteType = tsl::hopscotch_map < std::string, std::vector<std::vector<std::string>>>;
        using LocalCommandHandler = std::function<bool(CommandVectorType)>;
        using SearchMatches = std::vector<std::pair<std::string_view, bool>>;

        struct continuous_table_state_t {
            struct notice_t {
                String text;
                String foreground;
                int timeout;
                std::chrono::steady_clock::time_point since;
            };
            std::vector<notice_t> notices;
            notification_view_t notification_view;
            String previous_command;
            int previous_cursor = -1;
            std::vector<String> base_args;
            int arg = -1;
            int suggestion = -1;
            std::vector<String> suggestions;
            std::vector<String> local_names;
            const String focus_color = "\033[07m";
            const String selected_color = color::color(5,5,0);
            const String selected_focus_color = selected_color + focus_color;
            std::unordered_set<HashType> highlighted_ids;
            HashType active_id;
            SearchMatches search_matches;
            std::vector<std::string_view> focus_lines;
            void show_info(std::string_view, std::string_view, int timeout = -1);
            void clear_completion();
            [[nodiscard]] bool notice_expired() const;
            print_table_context_t::notification_t notification();
            void complete_command(String, const decltype(auto_completion) &, const CommandAutoCompleteType &,
                                  std::atomic_int &, std::atomic_int &, ccdb_atomic_t<std::u32string> &);
            static std::pair<int, String> external_banner(const String &);
        };
        void execute_table_command(const String &, continuous_table_state_t &, const LocalCommandHandler &);
        // Range callbacks return references/views into callback-owned storage valid
        // until rendering completes. The table owns the focus snapshot.
        template <typename ContainerType, typename ConstantIteratorType, typename ScopeType,
                  class ContentFn, class StatusFn, class HashFn, class ColorsFn,
                  class TitlesFn, class ValuesFn, class MatchFn>
        requires (std::is_same_v<ScopeType, std::pair<ConstantIteratorType, ConstantIteratorType>> && Iterator<ConstantIteratorType>)
        void continuous_table(const std::vector < bool > & do_col_hide,
            const std::vector<int> & alignment,
            const CommandType<ContainerType, ScopeType> & local_commands,
            const CommandAutoCompleteType & local_completions,
            const ContentFn & ReturnContent,
            const StatusFn & GetStatusLines,
            const HashFn & HashContent,
            const ColorsFn & GenerateOverrideColorInContent,
            const TableEventMap<ContainerType> & events,
            const TitlesFn & GetTitleForCurrentSession,
            const ValuesFn & GetTableValueForCurrentSession,
            const MatchFn & MatchSearch);

        const bool ENABLE_CLEAR_ON_SHRINK = utils::getenv("ENABLE_CLEAR_ON_SHRINK") == "true";

    public:
        ccdb(const std::string & backend, const std::string & token, std::string latency_url_);
        ccdb(const std::string & backend, const std::string & token, std::string latency_url_, const std::vector<std::string> & cmd);

    };

#include "../ccdb.print_table.inl"
#include "../ccdb.continuous_table.inl"
}
