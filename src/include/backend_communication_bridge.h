// backend_communication_bridge.h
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

#ifndef SRC_BACKEND_COMMUNICATION_BRIDGE_H
#define SRC_BACKEND_COMMUNICATION_BRIDGE_H

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <iterator>
#include <ranges>
#include <type_traits>
#include <utility>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "utils.h"
#include "tsl/hopscotch_map.h"

class httplib_communication_bridge;

class broken_connection_this_force_quit : public std::exception { };

template < class T >
class ccdb_atomic_t {
private:
    T val_ { };
    std::mutex mtx_;

public:
    ccdb_atomic_t() = default;
    explicit ccdb_atomic_t(const T & val) : val_(val) { }
    [[nodiscard]] T get() { std::lock_guard lock(mtx_); return val_; }
    void get(std::function<void(T & val)> callback) { std::lock_guard lock(mtx_); callback(val_); }
    void set(const T& val) { std::lock_guard lock(mtx_); val_ = val; }
    ccdb_atomic_t & operator = (const T& val) { set(val); return *this; }
};

class backend_communication_bridge
{
private:
    std::atomic < uint64_t > current_upload_speed { 0 };
    std::atomic < uint64_t > current_download_speed { 0 };
    std::atomic < uint64_t > total_uploaded_bytes { 0 };
    std::atomic < uint64_t > total_downloaded_bytes { 0 };

public:
    std::atomic < bool > parse_chains = true;
    std::atomic < bool > force_quit = false;
    ccdb_atomic_t < std::string > puller_logLevel;
    ccdb_atomic_t < std::string > mihomo_output_log_location;
    std::atomic_int max_log_size = 4096;

    struct connection_t
    {
    public:
        std::string host; // IP+Port
        std::string src;
        std::string destination;
        std::string processName;
        uint64_t uploadSpeed;
        uint64_t downloadSpeed;
        uint64_t totalUploadedBytes; // total up bytes in this connection
        uint64_t totalDownloadedBytes; // total download bytes in this connection
        std::string chainName;
        std::string ruleName;
        std::string networkType; // Tun, socks5, etc.
        uint64_t timeElapsedSinceConnectionEstablished; // in seconds
        bool direct_connection;

        struct {
            std::string connectionID;
            std::string raw_json;
        } metadata;

        friend class backend_communication_bridge;

    private:
        std::chrono::high_resolution_clock::time_point timeLastPulled;
    };

private:
    std::mutex connection_map_mutex;
    tsl::hopscotch_map < std::string, connection_t > connection_map;

    template <typename T, typename = void> struct is_container : std::false_type{};
    template <typename T>
        struct is_container<T,
            std::void_t<decltype(std::begin(std::declval<T>())), decltype(std::end(std::declval<T>()))>>
        : std::true_type { };

    template <typename Type> requires is_container<Type>::value
    std::string parseChains(const Type & chain)
    {
        std::vector<std::string> chains;
        for (auto it = begin(chain); it != end(chain); ++it)
        {
            chains.push_back(*it);
        }
        std::ranges::reverse(chains);

        if (parse_chains)
        {
            std::string ret;
            for (auto it = begin(chains); it != end(chains); ++it) {
                std::string final_str = *it;
                // remove tailing and leading spaces
                while (!final_str.empty() && final_str.front() == ' ') final_str.erase(final_str.begin());
                final_str = final_str.substr(0, final_str.find_last_not_of(' ') + 1);
                ret += final_str + (it == (end(chains) - 1) /* last element? */ ? "" : " => ");
            }

            return ret;
        }

        return (chains.empty() ? "" : chains.back());
    }

    const std::string address_;
    const std::string token_;
    httplib_communication_bridge backend(int timeout_seconds = 60) const;
    std::atomic_bool keep_pull_continuous_updates { false };
    std::deque < std::vector < std::string > > logs;
    std::mutex logs_mutex;
    std::mutex continuous_updates_mtx_;
    ccdb::utils::thread_group continuous_update_workers_;

    std::mutex proxy_list_mtx;
    tsl::hopscotch_map < std::string /* group name */, std::pair < std::vector < std::string > /* proxies */, std::string /* current */ > > proxy_groups;
    std::unordered_map < std::string /* proxy name */, std::atomic_int /* latency in ms */ > proxy_latency;
    // -- tsl::hopscotch_map doesn't support std::atomic_int -- //

private:
    struct proxy_info_t
    {
        std::string type;
        bool udp;
    };
    tsl::hopscotch_map < std::string, proxy_info_t > proxy_list;

    void pull_continuous_updates(); // blocked

public:
    backend_communication_bridge(std::string address, std::string token);
    ~backend_communication_bridge();
    static std::string handshake(const std::string &address, const std::string &token);
    uint64_t memory_sample() const;
    std::string collect_garbage() const;
    std::string restart() const;
    std::string flush_fake_ip() const;
    std::string flush_dns() const;
    std::string upgrade_geo() const;
    std::string upgrade_core(const std::string &channel) const;
    void upgrade_provider(const std::string &name) const;
    std::string reload(const std::string &path) const;
    std::string store(const std::string &key, const std::string &data) const;
    std::string retrieve(const std::string &key) const;
    std::string erase(const std::string &key) const;
    std::string set_rule_enabled(const tsl::hopscotch_map<int, bool> &enabled) const;
    std::string log_level() const;
    bool set_log_level(const std::string &level) const;
    bool allow_lan(bool enabled) const;

private:
    void update_from_traffic(const std::string& info);
    void update_from_connections(const std::string& info);
    void update_from_logs(const std::string& info);
    void update_from_memory(const std::string& info);

public:
    using proxy_info_summary_t = std::pair < decltype(proxy_groups),
        tsl::hopscotch_map < std::string /* proxy name */, int /* latency in ms */ > /* proxy_latency */ >;
    [[nodiscard]] uint64_t get_current_upload_speed() const { return current_upload_speed.load(); }
    [[nodiscard]] uint64_t get_current_download_speed() const { return current_download_speed.load(); }
    [[nodiscard]] uint64_t get_total_uploaded_bytes() const { return total_uploaded_bytes.load(); }
    [[nodiscard]] uint64_t get_total_downloaded_bytes() const { return total_downloaded_bytes.load(); }
    [[nodiscard]] std::vector < connection_t > get_active_connections();
    [[nodiscard]] std::vector < std::vector < std::string > > get_logs();
    [[nodiscard]] proxy_info_summary_t get_proxies_and_latencies_as_pair();
    [[nodiscard]] std::string get_config() const;
    struct rule {
        int index;
        std::string type, payload, proxy;
        bool disabled;
        uint64_t hits, misses;
    };
    struct latency_record {
        std::string url;
        bool alive;
        std::optional<std::vector<std::pair<std::string, int>>> samples;
    };
    using latency_history = std::unordered_map<std::string, std::vector<latency_record>>;
    [[nodiscard]] std::vector<rule> get_rules() const;
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> rule_providers() const;
    [[nodiscard]] std::string get_version() const;
    [[nodiscard]] std::string get_current_mode() const;

    void stop_continuous_updates();
    void start_continuous_updates();

    latency_history update_proxy_list(bool include_history = false);
    void latency_test(const std::string & url = "https://www.google.com/generate_204", int timeout = 15000);
    bool change_proxy(const std::string &group, const std::string &proxy, bool refresh = true);
    bool change_proxy_mode(const std::string &mode) const;
    bool close_all_connections() const;
    bool close_connection(const std::string &id) const;
    bool modify_config(const std::string &json) const;
    bool modify_config_int(const std::string & entry, uint64_t val) const;
    void clearLogs() { std::lock_guard lock(logs_mutex); logs.clear(); }

    std::atomic < uint64_t > current_memory_in_use_by_mihomo = 0;
    // std::atomic < uint64_t > current_memory_limit_by_mihomo = 0;
    void get_memory_pprof(const std::string & name, std::vector < char > & profiles);
};

#endif //SRC_BACKEND_COMMUNICATION_BRIDGE_H
