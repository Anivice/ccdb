// backend_communication_bridge.cpp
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

#ifndef __WINDOWS_MSVC_BUILD__
#include <fcntl.h>
#include <sys/stat.h>
#endif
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
#include "backend_communication_bridge.h"
#include "httplib_communication_bridge.h"
#include <filesystem>
#include <optional>
#include "Readline.h"
#include "json.hpp"
#include "utils.h"

using json = nlohmann::json;

backend_communication_bridge::backend_communication_bridge(std::string address, std::string token)
    : address_(std::move(address)), token_(std::move(token))
{
}

backend_communication_bridge::~backend_communication_bridge()
{
    stop_continuous_updates();
}

void backend_communication_bridge::update_from_traffic(const std::string& info)
{
    try {
        json data = json::parse(info);
        current_upload_speed = static_cast<uint64_t>(data["up"]);
        current_download_speed = static_cast<uint64_t>(data["down"]);
    } catch (std::exception &) {
        // force_quit = true;
    }
}


void backend_communication_bridge::update_from_connections(const std::string& info)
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
            if (const bool being_ipv6_destination = ccdb::utils::is_this_address_IPv6(dest); being_ipv6_destination) {
                dest = "[" + dest + "]";
            }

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
            if (providerChains.size() != chains.size()) throw std::runtime_error(ccdb::utils::sprint("Backend BUG"));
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

void backend_communication_bridge::update_from_logs(const std::string& info)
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
#ifndef __WINDOWS_MSVC_BUILD__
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

#endif //__WINDOWS_MSVC_BUILD__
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

void backend_communication_bridge::update_from_memory(const std::string& info)
{
    try
    {
        const auto json = json::parse(info);
        const auto& inuse = json["inuse"];
        current_memory_in_use_by_mihomo.store(inuse, std::memory_order_relaxed);
    } catch (...) { }
}


void backend_communication_bridge::pull_continuous_updates()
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
        backend(3).read_lines("/traffic",
                    stop_token, [this](const std::string &line) { update_from_traffic(line); });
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
                update_from_connections(backend().get("/connections", stop_token).expect(200));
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
        const auto configJSON = json::parse(backend().get("/configs", stop_token).expect(200));
        puller_logLevel.set(std::string(configJSON["log-level"]));
        backend(3).read_lines("/logs?&level=" + puller_logLevel.get(),
                                stop_token, [this](const std::string &line) { update_from_logs(line); });
    }, "/logs");

    make_thread([&](const std::stop_token stop_token)
    {
        backend(3).read_lines("/memory",
                    stop_token, [this](const std::string &line) { update_from_memory(line); });
    }, "/memory");

    while (keep_pull_continuous_updates.load() && !force_quit.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10l));
    }

    workers.stop_and_join();
}

[[nodiscard]] std::vector < backend_communication_bridge::connection_t > backend_communication_bridge::get_active_connections()
{
    std::lock_guard lock(connection_map_mutex);
    const auto copy = connection_map | std::views::values;
    return { copy.begin(), copy.end() };
}

[[nodiscard]] std::vector < std::vector < std::string > > backend_communication_bridge::get_logs()
{
    std::lock_guard lock(logs_mutex); return { logs.begin(), logs.end() };
}

[[nodiscard]] backend_communication_bridge::proxy_info_summary_t backend_communication_bridge::get_proxies_and_latencies_as_pair()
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

void backend_communication_bridge::stop_continuous_updates()
{
    std::unique_lock lifecycle_lock(continuous_updates_mtx_);
    if (!keep_pull_continuous_updates.load()) return;


    keep_pull_continuous_updates.store(false, std::memory_order_release);

    continuous_update_workers_.stop_and_clear();

}

void backend_communication_bridge::start_continuous_updates()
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

backend_communication_bridge::latency_history backend_communication_bridge::update_proxy_list(bool include_history)
{
    const std::vector<std::string> ignored_proxies = { "COMPATIBLE", "PASS", "REJECT", "REJECT-DROP", "PASS-RULE" };
    const std::string proxies = backend().get("/proxies").expect(200);
    latency_history history;
    try
    {
        std::lock_guard lock(proxy_list_mtx);
        proxy_groups.clear();
        proxy_latency.clear();
        proxy_list.clear();

        auto response = json::parse(proxies);
        const auto &data = response.at("proxies");
        for (const auto & proxy : data)
        {
            std::string string_name(proxy["name"]);
            if (include_history && proxy.contains("extra")) {
                auto &records = history[string_name];
                for (const auto &[url, entry] : proxy.at("extra").items()) {
                    latency_record record{url, entry.value("alive", false), std::nullopt};
                    if (entry.contains("history")) {
                        auto &samples = record.samples.emplace();
                        for (const auto &sample : entry.at("history"))
                            samples.emplace_back(sample.at("time").get<std::string>(), sample.at("delay").get<int>());
                    }
                    records.push_back(std::move(record));
                }
            }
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
        ccdb::utils::print<ccdb::utils::is_error>("Cannot update proxy list: ", std::string_view(e.what()), "\n");
    }
    return history;
}

void backend_communication_bridge::latency_test(const std::string & url, const int timeout)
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
                const std::string& result = backend().get("/proxies/" + proxy_ + "/delay?url=" + url_ +"&timeout=" + std::to_string(timeout)).expect(200);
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

bool backend_communication_bridge::change_proxy(const std::string &group, const std::string &proxy, bool refresh)
{
    if (backend().put_json("/proxies/" + group, json{{"name", proxy}}.dump()).status != 204)
        return false;
    if (refresh) update_proxy_list();
    return true;
}

std::string backend_communication_bridge::get_current_mode() const
{
    std::string result = "[ERROR]";
    try
    {
        const std::string configs = get_config();
        json data = json::parse(configs);
        result = data["mode"];
    }
    catch (const std::exception & e)
    {
        ccdb::utils::print<ccdb::utils::is_error>("Cannot get mode: ", std::string_view(e.what()), "\n");
    }

    return result;
}

bool backend_communication_bridge::modify_config_int(const std::string &entry, const uint64_t val) const
{
    return modify_config(json{{entry, val}}.dump());
}

void backend_communication_bridge::get_memory_pprof(const std::string& name, std::vector<char>& profiles)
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

    const auto body = backend(60 + seconds).get("/debug/pprof/" + name + debug + suffix).expect(200);
    profiles.insert(profiles.end(), body.begin(), body.end());
}

std::string backend_communication_bridge::get_config() const
{
    return backend().get("/configs").expect(200);
}

std::vector<backend_communication_bridge::rule> backend_communication_bridge::get_rules() const
{
    const auto data = json::parse(backend().get("/rules").expect(200));
    std::vector<rule> rules;
    for (const auto &entry : data.at("rules")) {
        const auto &extra = entry.at("extra");
        rules.push_back({entry.at("index"), entry.at("type"), entry.at("payload"), entry.at("proxy"),
                         extra.at("disabled"), extra.at("hitCount"), extra.at("missCount")});
    }
    return rules;
}

std::vector<std::pair<std::string, std::string>> backend_communication_bridge::rule_providers() const
{
    const auto data = json::parse(backend().get("/providers/rules").expect(200));
    std::vector<std::pair<std::string, std::string>> providers;
    for (const auto &[name, provider] : data.at("providers").items())
        providers.emplace_back(name, provider.value("updatedAt", ""));
    return providers;
}

std::string backend_communication_bridge::get_version() const
{
    return json::parse(backend().get("/version").expect(200)).at("version").get<std::string>();
}

httplib_communication_bridge backend_communication_bridge::backend(int timeout_seconds) const
{
    // Polls and subscriptions must be independently cancellable.
    return {address_, {.bearer_token = token_, .timeout_seconds = timeout_seconds}};
}

std::string backend_communication_bridge::handshake(const std::string &address, const std::string &token)
{
    httplib_communication_bridge client(address, {.bearer_token = token, .timeout_seconds = 60});
    const auto greeting = json::parse(client.get("/").expect(200));
    if (!greeting.contains("hello")) throw std::runtime_error(ccdb::utils::sprint("No backend hello"));
    return greeting.at("hello").get<std::string>();
}

bool backend_communication_bridge::modify_config(const std::string &body) const
{
    if (!json::accept(body)) throw std::invalid_argument(ccdb::utils::sprint("Invalid configuration JSON"));
    return backend().patch_json("/configs", body).status == 204;
}

bool backend_communication_bridge::change_proxy_mode(const std::string &mode) const
{
    return modify_config(json{{"mode", mode}}.dump());
}

bool backend_communication_bridge::set_log_level(const std::string &level) const
{
    return modify_config(json{{"log-level", level}}.dump());
}

std::string backend_communication_bridge::log_level() const
{
    return json::parse(get_config()).at("log-level").get<std::string>();
}

bool backend_communication_bridge::allow_lan(bool enabled) const
{
    return modify_config(json{{"allow-lan", enabled}}.dump());
}

bool backend_communication_bridge::close_all_connections() const
{
    return backend().remove("/connections").status == 204;
}

bool backend_communication_bridge::close_connection(const std::string &id) const
{
    return backend().remove("/connections/" + id).status == 204;
}

std::string backend_communication_bridge::collect_garbage() const
{
    return backend().put("/debug/gc").expect(204);
}

std::string backend_communication_bridge::restart() const
{
    auto body = backend().post("/restart").expect(204);
    const auto result = json::parse(body, nullptr, false);
    if (result.contains("status") && result["status"].is_string()) return result["status"].get<std::string>();
    return body;
}

std::string backend_communication_bridge::flush_fake_ip() const
{
    return backend().post("/cache/fakeip/flush").expect(204);
}

std::string backend_communication_bridge::flush_dns() const
{
    return backend().post("/cache/dns/flush").expect(204);
}

std::string backend_communication_bridge::upgrade_geo() const
{
    return backend().post("/upgrade/geo").expect(204);
}

std::string backend_communication_bridge::upgrade_core(const std::string &channel) const
{
    const auto body = backend().post("/upgrade?channel=" + channel).expect(204);
    if (body.find_first_not_of(" \r\n\t") == std::string::npos) return {};
    const auto data = json::parse(body);
    return data.at(data.contains("message") ? "message" : "status").get<std::string>();
}

void backend_communication_bridge::upgrade_provider(const std::string &name) const
{
    backend().put("/providers/rules/" + name).expect(204);
}

namespace {
    // Preserve the command-line status line for successful mutations.
    std::string mutation_result(httplib_communication_bridge::response result)
    {
        if (result.status != 204) return std::move(result).expect(204);
        std::ostringstream out;
        out << result;
        return out.str();
    }
}

std::string backend_communication_bridge::reload(const std::string &path) const
{
    const json body = {{"path", path}, {"payload", ""}};
    return mutation_result(backend().put_json("/configs?force=true", body.dump()));
}

std::string backend_communication_bridge::store(const std::string &key, const std::string &data) const
{
    const json body = {{"data", ccdb::utils::base64::base64_encode(data)}};
    return mutation_result(backend().put_json("/storage/" + key, body.dump()));
}

std::string backend_communication_bridge::retrieve(const std::string &key) const
{
    auto body = backend().get("/storage/" + key).expect(200);
    const auto data = json::parse(body, nullptr, false);
    if (data.contains("data") && data["data"].is_string())
        return ccdb::utils::base64::base64_decode(data["data"].get<std::string>());
    return body;
}

std::string backend_communication_bridge::erase(const std::string &key) const
{
    return mutation_result(backend().remove("/storage/" + key));
}

std::string backend_communication_bridge::set_rule_enabled(const tsl::hopscotch_map<int, bool> &enabled) const
{
    auto changes = json::object();
    for (const auto &[index, value] : enabled) changes[std::to_string(index)] = !value;
    return mutation_result(backend().patch_json("/rules/disable", changes.dump()));
}

uint64_t backend_communication_bridge::memory_sample() const
{
    std::string pending;
    std::optional<uint64_t> usage;
    backend(3).read_stream("/memory", {}, [&](const char *data, size_t size) {
        pending.append(data, size);
        for (auto end = pending.find('\n'); end != std::string::npos; end = pending.find('\n')) {
            const auto line = pending.substr(0, end);
            pending.erase(0, end + 1);
            if (line.empty()) continue;
            // Mihomo can send an initial zero before its first measurement.
            const bool second = usage.has_value();
            usage = nlohmann::json::parse(line).at("inuse").get<uint64_t>();
            if (second || *usage != 0) {
                pending.clear();
                return false;
            }
        }
        return true;
    });
    if (!pending.empty())
        return nlohmann::json::parse(pending).at("inuse").get<uint64_t>();
    if (!usage) throw std::runtime_error(ccdb::utils::sprint("No memory sample received"));
    return *usage;
}
