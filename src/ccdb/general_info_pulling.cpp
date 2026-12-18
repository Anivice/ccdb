// general_info_pulling.cpp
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

#include <ctime>
#include <iomanip>
#include <sstream>
#include <string>
#include <cctype>
#include <chrono>
#include <fstream>
#include <functional>
#include <array>
#include <random>
#include <ranges>
#include <span>
#include <vector>
#include "print.h"
#include "general_info_pulling.h"
#include "Readline.h"
#include "utils.h"
#include "httplib.h"


general_info_pulling::general_info_pulling(const std::string& url, const std::string& token,
    const std::function<std::vector < std::vector < std::string > >()> & get_buffered_logs_):
backend_client(url, token), get_buffered_logs(get_buffered_logs_)
{
}


general_info_pulling::~general_info_pulling()
{
    stop_continuous_updates();
}

void general_info_pulling::update_from_traffic(const std::string& info)
{
    try {
        json data = json::parse(info);
        current_upload_speed = static_cast<uint64_t>(data["up"]);
        current_download_speed = static_cast<uint64_t>(data["down"]);
    } catch (std::exception &) {
        // force_quit = true;
    }
}


void general_info_pulling::update_from_connections(const std::string& info)
{
    try {

        json data;
        data = json::parse(info);
        total_downloaded_bytes = static_cast<uint64_t>(data["downloadTotal"]);
        total_uploaded_bytes = static_cast<uint64_t>(data["uploadTotal"]);
        tsl::hopscotch_map < std::string, connection_t > new_connection_map;
        for (const auto& connection : data["connections"])
        {
            const std::string id = connection["id"];
            const auto network_type = std::string(connection["metadata"]["network"])
                + "/" + std::string(connection["metadata"]["dnsMode"]);
            const auto sniffHost = std::string(connection["metadata"]["sniffHost"]);
            const auto host = sniffHost.empty() ? std::string(connection["metadata"]["host"]) : sniffHost;
            auto dest = std::string(connection["metadata"]["destinationIP"]);
            if (const auto remoteIP = std::string(connection["metadata"]["remoteDestination"]);
                dest.empty() && remoteIP != "127.0.0.1") { dest = remoteIP; }
            const auto dest_port = std::string(connection["metadata"]["destinationPort"]);
            connection_t conn = { };
            conn.host = std::string(host.empty() ? dest : host) + ":" + dest_port;
            conn.src = std::string(connection["metadata"]["sourceIP"]) + ":" + std::string(connection["metadata"]["sourcePort"]);
            if (conn.destination.empty()) {
                conn.destination = dest;
            }

            conn.processName = connection["metadata"]["process"];
            conn.uploadSpeed = 0;
            conn.downloadSpeed = 0;
            conn.totalUploadedBytes = connection["upload"];
            conn.totalDownloadedBytes = connection["download"];
            // conn.chainName = parseChains(connection["chains"]);
            conn.ruleName = std::string(connection["rule"]) +
                (std::string(connection["rulePayload"]).empty() ? "" : ("(" + std::string(connection["rulePayload"]) + ")"));
            const auto specialProxy = std::string(connection["metadata"]["specialProxy"]);
            const auto providerChains_vec = connection["providerChains"];
            std::vector < std::string > providerChains = { providerChains_vec.begin(), providerChains_vec.end() };
            std::vector < std::string > chains = connection["chains"];
            int off = 0;
            const bool direct_connection = !chains.empty() && chains.front() == "DIRECT";
            if (providerChains.size() != chains.size()) throw std::runtime_error("Backend BUG");
            std::ranges::for_each(providerChains, [&](const std::string & c) { if (!c.empty()) chains[off] = chains[off] + "(" + c + ")"; ++off; });
            conn.chainName = parseChains(chains);
            if (conn.ruleName.empty()) conn.ruleName = specialProxy.empty() ? "" : "SpecialProxy(" + specialProxy + ")";
            conn.networkType = std::string(connection["metadata"]["type"]) +
                (network_type.empty() ? "" : "(" + network_type + ")");
            const auto cur_time_sec = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            const auto timepoint_established_str = std::string(connection["start"]);
            const auto timepoint_established_sec = ccdb::utils::get_time(timepoint_established_str);
            conn.timeElapsedSinceConnectionEstablished = cur_time_sec > timepoint_established_sec ?
                cur_time_sec - timepoint_established_sec : timepoint_established_sec - cur_time_sec; // wtf
            const auto now = std::chrono::high_resolution_clock::now();
            conn.timeLastPulled = now;
            conn.metadata.connectionID = id;
            conn.metadata.raw_json = connection.dump();

            // TODO: inaccurate
            if (auto previous = connection_map.find(id); previous != connection_map.end())
            {
                const auto last_pull = previous->second.timeLastPulled;
                const auto duration = now - last_pull;
                const auto duration_in_milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
                const auto uploaded_during_pull = conn.totalUploadedBytes - previous->second.totalUploadedBytes;
                const auto download_during_pull = conn.totalDownloadedBytes - previous->second.totalDownloadedBytes;
                const auto uploaded_bytes_per_second = duration_in_milliseconds == 0 ? 0 : 
                    static_cast<long>(static_cast<double>(uploaded_during_pull) / (static_cast<double>(duration_in_milliseconds) / 1000));
                const auto downloaded_bytes_per_second = duration_in_milliseconds == 0 ? 0 : 
                    static_cast<long>(static_cast<double>(download_during_pull) / (static_cast<double>(duration_in_milliseconds) / 1000));

                conn.uploadSpeed = uploaded_bytes_per_second;
                conn.downloadSpeed = downloaded_bytes_per_second;
                conn.direct_connection = direct_connection;
            }

            new_connection_map[id] = conn;
        }

        std::lock_guard map_lock(connection_map_mutex);
        connection_map = new_connection_map; // update and discard previous
    } catch (std::exception &) {
        // force_quit = true;
    }
}

static std::string get_checksum(const std::vector < std::string > & line)
{
    std::random_device dev;
    std::mt19937 rng(dev());
    std::uniform_int_distribution<std::mt19937::result_type> dist6(0, std::numeric_limits<std::mt19937::result_type>::max());
    std::stringstream ss, res;
    std::ranges::for_each(line, [&ss](const auto & l){ ss << l; });
    const std::string str = ss.str();
    ccdb::utils::CRC64 crc64; crc64.update(reinterpret_cast<const uint8_t *>(str.data()), str.size());
    const auto checksum = crc64.get_checksum()
        ^ static_cast<uint64_t>(dist6(rng)) ^ (static_cast<uint64_t>(dist6(rng)) ^ static_cast<uint64_t>(dist6(rng)));
    res << std::hex << checksum;
    return res.str();
}

void general_info_pulling::update_from_logs(const std::string& info)
{
    try
    {
        json data = json::parse(info);
        std::string type = data["type"];
        const std::string payload = data["payload"];
        std::ranges::transform(type, type.begin(), ::toupper);

        std::lock_guard lock(logs_mutex);
        while (logs.size() >= max_log_size) {
            logs.pop_front();
        }

        std::vector line { ::ccdb::utils::getTimeNow(), type, payload };

        if (const std::string log_location = mihomo_output_log_location.get();
            !log_location.empty())
        {
            // 1. dirname of the path
            // 2. check if dir exists, if not we create them
            if (const std::string dirname = log_location.substr(0, log_location.find_last_of('/'));
                !std::filesystem::exists(dirname))
            {
                std::filesystem::create_directories(dirname);
            }

            // 3. open file, append log
            if (!std::filesystem::exists(log_location)) {
                (void)open(log_location.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0600);
            }

            const auto content = line.front() + ":" + type + " " + payload + "\n";
            Readline::blocked_append_file(log_location, content.c_str(), content.length());
        }

        const auto hash_checksum = get_checksum(line);
        line.emplace_back(hash_checksum);
        logs.emplace_back(line);
    } catch (const std::exception &) {
        // force_quit = true;
    }
}

void general_info_pulling::update_from_memory(const std::string& info)
{
    try
    {
        const auto json = json::parse(info);
        const auto& inuse = json["inuse"];
        current_memory_in_use_by_mihomo.store(inuse, std::memory_order_relaxed);
    } catch (...) { }
}


void general_info_pulling::pull_continuous_updates()
{
    std::condition_variable_any wake;
    std::mutex wait_mutex;
    ccdb::utils::thread_group workers;

    auto make_thread = [&]<typename Func>(Func worker, const std::string & name = "")
    {
        workers.emplace_back([this, &wake, &wait_mutex, worker = std::move(worker), name](const std::stop_token stop_token) mutable
        {
            if (force_quit.load()) return;
            while (!stop_token.stop_requested() && !force_quit.load())
            {
                try
                {
                    worker(stop_token);
                }
                catch (std::exception & e)
                {
                    if (stop_token.stop_requested() || force_quit.load()) break;
                    nlohmann::json json = {
                        { "type", "ERROR" },
                        {"payload", e.what() }
                    };
                    update_from_logs(json.dump());
                    std::unique_lock lock(wait_mutex);
                    wake.wait_for(lock, stop_token, std::chrono::milliseconds(500), [] { return false; });
                }
            }
        });
    };

    make_thread([&](const std::stop_token stop_token)
    {
        backend_client.get_stream_info("/traffic",
                    stop_token,
                    this,
                    &general_info_pulling::update_from_traffic);
    }, "/traffic");

    // /connections puller
    make_thread([&](const std::stop_token stop_token)
    {
        const auto keep_running = [&]() noexcept {
            return !stop_token.stop_requested();
        };

        while (keep_running()) {
            const auto before = std::chrono::steady_clock::now();
            try {
                update_from_connections(generic_get("/connections", stop_token));
            } catch (const std::exception& e) {
                if (stop_token.stop_requested()) break;
                nlohmann::json json = {
                         { "type", "ERROR" },
                         {"payload", e.what() }
                     };
                update_from_logs(json.dump());
            }
            std::unique_lock lock(wait_mutex);
            wake.wait_until(lock, stop_token, before + std::chrono::milliseconds(500), [] { return false; });
        }
    }, "/connections");

    // /logs puller
    make_thread([&](const std::stop_token stop_token)
    {
        const auto configJSON = json::parse(generic_get("/configs", stop_token));
        puller_logLevel.set(std::string(configJSON["log-level"]));
        backend_client.get_stream_info("/logs?&level=" + puller_logLevel.get(),
                                stop_token,
                                this,
                                &general_info_pulling::update_from_logs);
    }, "/logs");

    make_thread([&](const std::stop_token stop_token)
    {
        backend_client.get_stream_info("/memory",
                    stop_token,
                    this,
                    &general_info_pulling::update_from_memory);
    }, "/memory");

    while (keep_pull_continuous_updates.load() && !force_quit.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10l));
    }

    workers.stop_and_join();
}

[[nodiscard]] std::vector < general_info_pulling::connection_t > general_info_pulling::get_active_connections()
{
    std::lock_guard lock(connection_map_mutex);
    const auto copy = connection_map | std::views::values;
    return { copy.begin(), copy.end() };
}

[[nodiscard]] std::vector < std::vector < std::string > > general_info_pulling::get_logs()
{
    std::lock_guard lock(logs_mutex); return { logs.begin(), logs.end() };
}

[[nodiscard]] general_info_pulling::proxy_info_summary_t general_info_pulling::get_proxies_and_latencies_as_pair()
{
    std::lock_guard<std::mutex> lock(proxy_list_mtx);
    auto _group = proxy_groups;
    tsl::hopscotch_map < std::string /* proxy name */, int /* latency in ms */ > _lat;
    for (const auto & [proxy, latency] : proxy_latency)
    {
        _lat[proxy] = latency;
    }

    return { _group, _lat };
}

void general_info_pulling::stop_continuous_updates()
{
    std::unique_lock lifecycle_lock(continuous_updates_mtx_);
    if (!keep_pull_continuous_updates.load()) return;


    keep_pull_continuous_updates.store(false, std::memory_order_release);

    continuous_update_workers_.stop_and_clear();

}

void general_info_pulling::start_continuous_updates()
{
    std::unique_lock lifecycle_lock(continuous_updates_mtx_);
    if (
        keep_pull_continuous_updates.exchange(true)) return;

    continuous_update_workers_.emplace_back([this]
    {
        try {
            pull_continuous_updates();
        } catch (broken_connection_this_force_quit &) {
            force_quit = true;
        }
        catch (const std::exception &) {
        }
    });

}

nlohmann::json general_info_pulling::update_proxy_list()
{
    const std::vector<std::string> ignored_proxies = { "COMPATIBLE", "PASS", "REJECT", "REJECT-DROP", "PASS-RULE" };
    const std::string proxies = generic_get("/proxies");
    nlohmann::json data;
    try
    {
        std::lock_guard lock(proxy_list_mtx);
        proxy_groups.clear();
        proxy_latency.clear();
        proxy_list.clear();

        auto response = json::parse(proxies);
        data = std::move(response.at("proxies"));
        for (const auto & proxy : data)
        {
            std::string string_name(proxy["name"]);
            if (std::ranges::find(ignored_proxies, string_name) != ignored_proxies.end()) {
                // skip ignored words
                continue;
            }

            if (proxy.contains("history") && !proxy["history"].empty() && proxy["history"].front().contains("delay")) {
                const auto latency = proxy["history"].back()["delay"].get<int>();
                proxy_latency[string_name] = (latency > 0 ? latency : -1); // 0 means not valid
            } else {
                proxy_latency[string_name] = -1;
            }

            std::vector < std::string > group_members;
            if (proxy.contains("all"))
            {
                for (const auto & element : proxy["all"]) {
                    group_members.push_back(element);
                }
            } else {
                proxy_info_t p_info = {
                    .type = proxy["type"],
                    .udp = proxy["udp"],
                };
                proxy_list.emplace(string_name, p_info);
                continue; // not a group
            }

            // balancers doesn't have a fixed endpoint, thus lacking "now" in its JSON
            proxy_groups[string_name] = { group_members, proxy.contains("now") ? proxy["now"] : "" };
        }
    }
    catch (const std::exception & e)
    {
        ccdb::utils::print<ccdb::utils::is_error>("Cannot update proxy list: ", e.what(), "\n");
    }
    return data;
}

void general_info_pulling::latency_test(const std::string & url, const int timeout)
{
    tsl::hopscotch_map < std::string, std::atomic_int * > proxy_latency_local;
    {
        std::lock_guard<std::mutex> lock(proxy_list_mtx);
        std::ranges::for_each(proxy_list, [&](const std::pair < std::string, proxy_info_t > & proxy_)
        {
            proxy_latency_local.emplace(proxy_.first, &proxy_latency[proxy_.first]);
        });

        std::ranges::for_each(proxy_groups | std::views::keys, [&](const std::string & proxy_group)
        {
            proxy_latency_local.emplace(proxy_group, &proxy_latency[proxy_group]);
        });
    }

    std::atomic_int progress_counter = 0;
    ccdb::utils::thread_group thread_pool;
    const auto proxies = proxy_latency_local | std::views::keys;
    std::mutex print_mtx_;
    std::ranges::for_each(proxies, [&](const std::string & proxy)
    {
        *proxy_latency_local[proxy] = -1;
        auto * ptr = proxy_latency_local[proxy];
        auto worker = [&](std::string proxy_, const std::string& url_, std::atomic_int * ptr_)->void
        {
            std::string name;
            const std::string proxy_bk = proxy_;
            for (const auto & c : proxy_) {
                if (std::isprint(c)) name += c;
                else break;
            }

            if (force_quit)
            {
                ++progress_counter;
                return;
            }
            ccdb::utils::replace_all(proxy_, " ", "%20");
            try
            {
                const std::string& result = generic_get("/proxies/" + proxy_ + "/delay?url=" + url_ +"&timeout=" + std::to_string(timeout));
                if (const json data = json::parse(result);data.contains("delay")) {
                    *ptr_ = data.at("delay");
                } else {
                    std::lock_guard<std::mutex> lock(print_mtx_);
                    std::string msg(data["message"]);
                    while (!msg.empty() && msg.back() == '\n') msg.pop_back(); // remove multi-nls
                    ccdb::utils::print<ccdb::utils::is_error>("Cannot get latency on ", proxy_bk, ": ", msg, "\n");
                }
            } catch (std::exception & e) {
                std::lock_guard<std::mutex> lock(print_mtx_);
                std::string msg(e.what());
                while (!msg.empty() && msg.back() == '\n') msg.pop_back(); // remove multi-nls
                ccdb::utils::print<ccdb::utils::is_error>("Cannot get latency on ", proxy_bk, ": ", msg, "\n");
                *ptr_ = -1;
            }

            ++progress_counter;
        };

        thread_pool.emplace_back(worker, proxy, url, ptr);
    });

    while (!force_quit && progress_counter < proxies.size())
    {
        const auto ratio = static_cast<double>(progress_counter.load()) / static_cast<double>(proxies.size());
        const auto percentage = ratio * 100;
        const auto progress = static_cast<int>(std::round(percentage));
        ccdb::utils::set_progress_bar(ccdb::utils::SET_PROGRESS, progress);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    ccdb::utils::set_progress_bar(ccdb::utils::SET_PROGRESS, 100);
    ccdb::utils::set_progress_bar(ccdb::utils::CLEAR_PROGRESS_BAR, 0);

    thread_pool.join_all();
}

bool general_info_pulling::change_proxy_using_backend(const std::string & group_name, const std::string & proxy_name)
{
    if (!backend_client.change_proxy(group_name, proxy_name)) {
        return false;
    }

    update_proxy_list();
    return true;
}

std::string general_info_pulling::get_current_mode() const
{
    std::string result = "[ERROR]";
    try
    {
        const std::string configs = generic_get("/configs");
        json data = json::parse(configs);
        result = data["mode"];
    }
    catch (const std::exception & e)
    {
        ccdb::utils::print<ccdb::utils::is_error>("Cannot get mode: ", e.what(), "\n");
    }

    return result;
}

bool general_info_pulling::modify_config_int(const std::string &entry, const uint64_t val) const
{
    const std::string json = "{\"" + entry + "\": " + std::to_string(val) +  "}";
    return modify_config(json);
}

void general_info_pulling::get_memory_pprof(const std::string& name, std::vector<char>& profiles)
{
    int seconds = 15;
    std::string suffix, debug = "?debug=";
    if (name == "profile" || name == "trace")
    {
        if (const auto str = ccdb::utils::getenv("MIHOMO_PPROF_SECONDS"); !str.empty()) {
            seconds = ccdb::utils::convertToNumber<int>(str);
        }

        suffix = "&seconds=" + std::to_string(seconds);
    }

    if (const auto str = ccdb::utils::getenv("MIHOMO_PPROF_DBG"); !str.empty()) {
        debug += str;
    } else {
        debug += '1';
    }

    httplib::Client http_cli(backend_client.backend_address_);
    ccdb::utils::set_ssl_automatically(http_cli, backend_client.backend_address_);
    http_cli.set_decompress(false);
    http_cli.set_read_timeout(seconds + timeout_on_backend_ops_in_seconds, 0);
    const httplib::Headers headers = {
        {"Authorization", "Bearer " + backend_client.token_},
    };

    httplib::Result res;
    auto resp = [&](const char *data, const size_t len)
    {
        profiles.resize(profiles.size() + len);
        std::memcpy(profiles.data() + profiles.size() - len, data, len);
        return true;
    };

    if (!backend_client.token_.empty()) {
        res = http_cli.Get("/debug/pprof/" + name + debug + suffix, headers, resp);
    } else {
        res = http_cli.Get("/debug/pprof/" + name + debug + suffix, resp);
    }

    if (!res) {
        throw std::runtime_error(httplib::to_string(res.error()));
    }
}

std::string general_info_pulling::get_config() const
{
    return generic_get("/configs");
}

std::string general_info_pulling::get_rules() const
{
    return generic_get("/rules");
}

std::string general_info_pulling::get_providerRules() const
{
    return generic_get("/providers/rules");
}

std::string general_info_pulling::generic_post(const std::string & tail) const
{
    const auto res = backend_client.generic_request<false>((mihomo::Method_pathOnly)&httplib::Client::Post, {}, tail);
    if (res->status == 204) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::generic_put(const std::string & tail) const
{
    const auto res = backend_client.generic_request<false>((mihomo::Method_pathOnly)&httplib::Client::Put, {}, tail);
    if (res->status == 204) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::generic_get(const std::string &tail, std::stop_token stop) const
{
    const auto res = backend_client.request_with_stop(stop, (mihomo::DownloadMethod_path_prgrs)&httplib::Client::Get, {}, tail);
    if (res->status == 200) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::generic_delete(const std::string &tail) const
{
    const auto res = backend_client.generic_request((mihomo::DownloadMethod_path_prgrs)&httplib::Client::Delete, {}, tail);
    if (res->status == 204) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::get_version() const
{
    return generic_get("/version");
}
