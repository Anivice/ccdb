// httplib_communication_bridge.cpp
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

#include "httplib_communication_bridge.h"
#include "httplib.h"
#include "print.h"
#include "utils/network.h"
#include "utils/process.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <ostream>
#include <utility>

using bridge = httplib_communication_bridge;

struct bridge::implementation {
    httplib::Client client;
    explicit implementation(const std::string &origin) : client(origin) {}
    implementation(const std::string &path, const int port) : client(path, port) {}
};

bridge::httplib_communication_bridge(const std::string &origin, const options &settings)
{
    using ccdb::utils::getenv;
    std::string scheme, host, path;
    auto prefix = origin.substr(0, 8);
    std::ranges::transform(prefix, prefix.begin(), [](unsigned char c) { return std::tolower(c); });
    if (std::error_code ec; !prefix.starts_with("http://") && !prefix.starts_with("https://")
        && std::filesystem::is_socket(origin, ec)) {
        // The host/port overload preserves relative paths. AF_UNIX ignores the port.
        impl_ = std::make_unique<implementation>(origin, 80);
        impl_->client.set_address_family(AF_UNIX);
    } else {
        if (!ccdb::utils::parse_url(origin, scheme, host, path))
            throw std::invalid_argument(ccdb::utils::sprint("Invalid URL"));
        impl_ = std::make_unique<implementation>(origin);
    }

    auto &client = impl_->client;
    if (settings.timeout_seconds > 0) {
        client.set_read_timeout(settings.timeout_seconds, 0);
        client.set_write_timeout(settings.timeout_seconds, 0);
        client.set_connection_timeout(settings.timeout_seconds, 0);
    }
    client.set_keep_alive(settings.keep_alive);
    client.set_decompress(settings.decompress);
    if (!settings.bearer_token.empty())
        client.set_default_headers({{"Authorization", "Bearer " + settings.bearer_token}});
    if (!scheme.empty() && settings.use_environment_proxy) {
        std::string proxy;
        int port;
        if (ccdb::utils::parse_proxy(getenv(scheme + "_proxy"), proxy, port))
            client.set_proxy(proxy, port);
    }

    if (scheme != "https") return;
    if (settings.disable_verification || getenv("DISABLE_SERVER_CERTIFICATE_VERIFICATION") == "true") {
        client.enable_server_certificate_verification(false);
    } else if (!settings.ca_certificate.empty()) {
        client.set_ca_cert_path(settings.ca_certificate);
        client.enable_server_certificate_verification(true);
    } else {
        client.enable_server_certificate_verification(true);
        const auto path_prefix = getenv("PREFIX");
        static const std::string paths [] = {
            getenv("SSL_CERTIFICATE"),
#ifndef __WINDOWS_MSVC_BUILD__
            path_prefix + "/etc/ssl/certs/ca-certificates.crt",
            path_prefix + "/etc/ssl/certs/ca-bundle.trust.crt",
            path_prefix + "/etc/ssl/cert.pem",
            path_prefix + "/etc/tls/cert.pem",
            path_prefix + "/etc/pki/ca-trust/extracted/openssl/ca-bundle.trust.crt",
            path_prefix + "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
#endif //__WINDOWS_MSVC_BUILD__
        };
        for (const auto &file : paths) {
            if (!file.empty() && std::filesystem::exists(file)) {
                client.set_ca_cert_path(file);
                break;
            }
        }
    }
}

bridge::~httplib_communication_bridge() = default;
const char *bridge::version() noexcept { return CPPHTTPLIB_VERSION; }
void bridge::stop() const { impl_->client.stop(); }

bool bridge::header_less::operator()(const std::string &a, const std::string &b) const
{
    const auto fold = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; };
    return std::ranges::lexicographical_compare(a, b, {}, fold, fold);
}

std::string bridge::response::header(const std::string &name) const
{
    const auto it = fields.find(name);
    return it == fields.end() ? std::string{} : it->second;
}

namespace {
    bridge::response checked(httplib::Result result)
    {
        if (!result) throw bridge::transport_error(httplib::to_string(result.error()));
        return {result->status, std::move(result->body), {result->headers.begin(), result->headers.end()}};
    }
}

std::string httplib_communication_bridge::response::expect(const int expected_status) &&
{
    if (status != expected_status)
        throw std::runtime_error(std::to_string(status) + ": " + body);
    return std::move(body);
}

std::ostream &operator<<(std::ostream &out, const httplib_communication_bridge::response &res)
{
    out << res.status;
    if (!res.body.empty()) out << ": " << res.body;
    if (res.body.empty() || res.body.back() != '\n') out << '\n';
    return out;
}

bridge::response bridge::get(const std::string &path, std::stop_token token, const headers &fields) const
{
    std::stop_callback cancel(token, [this] { stop(); });
    if (token.stop_requested()) throw transport_error(ccdb::utils::sprint("Request cancelled"));
    return checked(impl_->client.Get(path, httplib::Headers(fields.begin(), fields.end())));
}

bridge::response bridge::get(const std::string &path, const headers &fields,
                             const on_headers &inspect, const receiver &receive) const
{
    return checked(impl_->client.Get(path, httplib::Headers(fields.begin(), fields.end()),
        [&](const httplib::Response &res) {
            return inspect({res.status, {}, {res.headers.begin(), res.headers.end()}});
        }, receive));
}

bridge::response bridge::head(const std::string &path, const headers &fields) const {
    return checked(impl_->client.Head(path, httplib::Headers(fields.begin(), fields.end())));
}

bridge::response bridge::post(const std::string &path) const {
    return checked(impl_->client.Post(path));
}

bridge::response bridge::put(const std::string &path) const {
    return checked(impl_->client.Put(path));
}

bridge::response bridge::put_json(const std::string &path, const std::string &body) const {
    return checked(impl_->client.Put(path, body, "application/json"));
}

bridge::response bridge::patch_json(const std::string &path, const std::string &body) const {
    return checked(impl_->client.Patch(path, body, "application/json"));
}

bridge::response bridge::remove(const std::string &path) const {
    return checked(impl_->client.Delete(path));
}

void httplib_communication_bridge::read_lines(const std::string &path, std::stop_token stop,
    const std::function<void(const std::string &)> &on_line)
{
    while (!stop.stop_requested()) {
        std::string buffer;
        read_stream(path, stop, [&](const char *data, size_t len) {
            buffer.append(data, len);
            size_t start = 0;
            while (!stop.stop_requested()) {
                const auto end = buffer.find('\n', start);
                if (end == std::string::npos) break;
                on_line(buffer.substr(start, end - start));
                start = end + 1;
            }
            buffer.erase(0, start);
            return !stop.stop_requested();
        });
    }
}

void httplib_communication_bridge::read_stream(const std::string &path, std::stop_token stop,
    const receiver &receive) const
{
    auto &client = impl_->client;

    // Wake a blocked read even when the server has not sent any data yet.
    std::stop_callback cancel(stop, [&] { client.stop(); });
    if (stop.stop_requested()) return;
    int status = 0;
    const auto result = client.Get(path, [&](const httplib::Response &response) {
        status = response.status;
        return status == 200;
    }, receive);
    if (stop.stop_requested()) return;
    if (status != 0 && status != 200)
        throw std::runtime_error(ccdb::utils::sprint("HTTP ", std::to_string(status), " reading ", path));
    // An idle subscription may time out and reconnect.
    if (!result && stop.stop_possible() && result.error() == httplib::Error::Read) return;
    if (!result && result.error() != httplib::Error::Canceled)
        throw transport_error(httplib::to_string(result.error()));
}
