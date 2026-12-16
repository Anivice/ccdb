// mihomo.cpp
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

#include <optional>
#include "mihomo.h"
#include "print.h"

bool mihomo::change_proxy(const std::string & group_name, const std::string & proxy_name) const
{
    const nlohmann::json body = { {"name", proxy_name} };
    return generic_request((UploadMethod_path_body_ct_prgrs)&httplib::Client::Put, {},
        "/proxies/" + group_name, body.dump(), "application/json");
}

bool mihomo::change_config(const std::string& json) const
{
    return generic_request((UploadMethod_path_body_ct_prgrs)&httplib::Client::Patch, {},
        "/configs", json, "application/json");
}

bool mihomo::close_all_connections() const {
    return close_connection("");
}

bool mihomo::close_connection(const std::string &id) const
{
    return generic_request((DownloadMethod_path_prgrs)&httplib::Client::Delete, {},
        "/connections" + (id.empty() ? "" : "/" + id));
}

void mihomo::read_stream(const std::string &path, std::stop_token stop,
                         const httplib::ContentReceiver &receive) const
{
    httplib::Client client(backend_address_);
    ccdb::utils::set_ssl_automatically(client, backend_address_);
    client.set_decompress(false);
    client.set_read_timeout(3, 0);
    if (!token_.empty()) client.set_default_headers({{"Authorization", "Bearer " + token_}});

    // Wake a blocked read even when the server has not sent any data yet.
    std::stop_callback cancel(stop, [&] { client.stop(); });
    if (stop.stop_requested()) return;
    const auto result = client.Get(path, receive);
    if (stop.stop_requested()) return;
    // Idle log subscriptions normally time out and reconnect without an error log.
    if (!result && stop.stop_possible() && result.error() == httplib::Error::Read) return;
    if (!result && result.error() != httplib::Error::Canceled)
        throw std::runtime_error(httplib::to_string(result.error()));
    if (result && result->status != 200)
        throw std::runtime_error("HTTP " + std::to_string(result->status) + " reading " + path);
}

uint64_t mihomo::memory_sample() const
{
    std::string pending;
    std::optional<uint64_t> usage;
    read_stream("/memory", {}, [&](const char *data, size_t size) {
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
    if (!usage) throw std::runtime_error("No memory sample received");
    return *usage;
}
