// httplib_communication_bridge.h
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

#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <stdexcept>
#include <stop_token>
#include <string>

// One connection per instance. Use separate instances for simultaneous requests.
class httplib_communication_bridge
{
    struct implementation;
    std::unique_ptr<implementation> impl_;

public:
    struct options {
        std::string bearer_token;
        int timeout_seconds = 0;
        bool keep_alive = false;
        bool decompress = false;
        bool use_environment_proxy = false;
        std::string ca_certificate;
        bool disable_verification = false;
    };

    httplib_communication_bridge(const std::string &origin, const options &settings);
    ~httplib_communication_bridge();
    static const char *version() noexcept;
    void stop() const;

    struct header_less {
        bool operator()(const std::string &a, const std::string &b) const;
    };
    using headers = std::multimap<std::string, std::string, header_less>;
    struct transport_error : std::runtime_error { using std::runtime_error::runtime_error; };

    struct response {
        int status = 0;
        std::string body;
        headers fields;
        [[nodiscard]] std::string header(const std::string &name) const;
        std::string expect(int expected_status) &&;
        friend std::ostream &operator<<(std::ostream &, const response &);
    };

    using receiver = std::function<bool(const char *, std::size_t)>;
    using on_headers = std::function<bool(const response &)>;

    response get(const std::string &path, std::stop_token stop = {}, const headers &fields = {}) const;
    response get(const std::string &path, const headers &fields, const on_headers &inspect, const receiver &receive) const;
    response head(const std::string &path, const headers &fields = {}) const;
    response post(const std::string &path) const;
    response put(const std::string &path) const;
    response put_json(const std::string &path, const std::string &body) const;
    response patch_json(const std::string &path, const std::string &body) const;
    response remove(const std::string &path) const;

    void read_stream(const std::string &path, std::stop_token stop, const receiver &receive) const;
    void read_lines(const std::string &path, std::stop_token stop,
                    const std::function<void(const std::string &)> &on_line);
};
