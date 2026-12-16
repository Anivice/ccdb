// mihomo.h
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

#ifndef MIHOMO_H
#define MIHOMO_H

#include <functional>
#include <stdexcept>
#include <type_traits>
#include <stop_token>
#include <utility>
#include <vector>
#include "httplib.h"
#include "json.hpp"
#include "utils.h"

class general_info_pulling;

constexpr int timeout_on_backend_ops_in_seconds = 60;
static_assert(std::is_same_v<httplib::UploadProgress, httplib::DownloadProgress>, "HTTPLIB API MISMATCH");

class mihomo
{
    std::string token_;
    std::string backend_address_;
    void read_stream(const std::string &path, std::stop_token stop,
                     const httplib::ContentReceiver &receive) const;

public:
    explicit mihomo(std::string direct_url, std::string token)
        : token_(std::move(token)), backend_address_(std::move(direct_url)) { }
    ~mihomo() = default;

    const std::string & token = token_;
    const std::string & backend_address = backend_address_;

    [[nodiscard]] bool change_proxy(const std::string & group_name, const std::string & proxy_name) const;
    [[nodiscard]] uint64_t memory_sample() const;
    [[nodiscard]] bool change_config(const std::string& json) const;
    [[nodiscard]] bool change_proxy_mode(const std::string & mode) const { return change_config( R"({"mode": ")" + mode +  "\"}"); }
    [[nodiscard]] bool close_all_connections() const;
    [[nodiscard]] bool close_connection(const std::string & id) const;

    using UploadMethod_path_body_ct_prgrs = httplib::Result (httplib::Client::*)
        (const std::string &path, const std::string &body, const std::string &content_type, httplib::UploadProgress);
    using DownloadMethod_path_prgrs = httplib::Result (httplib::Client::*)(const std::string &path, httplib::DownloadProgress);
    using Method_pathOnly = httplib::Result (httplib::Client::*)(const std::string &path);

    template <bool ProgressSupplyCheck = true, typename Method, typename... Args>
    httplib::Result generic_request(Method method, httplib::Headers headers, Args&&... args) const
    {
        return request_with_stop<ProgressSupplyCheck>({}, method, std::move(headers), std::forward<Args>(args)...);
    }

    template <bool ProgressSupplyCheck = true, typename Method, typename... Args>
    httplib::Result request_with_stop(std::stop_token stop, Method method, httplib::Headers headers, Args&&... args) const
    {
        auto ref_tuple = std::forward_as_tuple(args...);
        using LastType = std::tuple_element_t<sizeof...(Args) - 1, std::tuple<Args...>>;
        const std::any last_arg = std::get<sizeof...(Args) - 1>(ref_tuple);

        httplib::Client http_cli(backend_address_);
        ccdb::utils::set_ssl_automatically(http_cli, backend_address_);
        http_cli.set_decompress(false);
        http_cli.set_read_timeout(timeout_on_backend_ops_in_seconds, 0);
        if (!token_.empty()) {
            headers.emplace("Authorization", "Bearer " + token_);
            http_cli.set_default_headers(headers);
        }

        std::stop_callback cancel(stop, [&] { http_cli.stop(); });
        if (stop.stop_requested()) throw std::runtime_error("Request cancelled");
        httplib::Result res;
        if constexpr (!ProgressSupplyCheck ||
            std::is_same_v<LastType, httplib::UploadProgress> || std::is_same_v<LastType, httplib::DownloadProgress>)
        {
            res = std::invoke(method, http_cli, std::forward<Args>(args)...); // supplied progress
        } else { // no progress, add nullptr
            using func_progress = httplib::UploadProgress;
            func_progress none = nullptr;
            if constexpr (std::is_invocable_v<Method, decltype(http_cli), Args..., func_progress>) {
                res = std::invoke(method, http_cli, std::forward<Args>(args)..., none);
            } else {
                static_assert(false,
                    "COMPILE BUG: YOU SHOULD NOT BE ABLE TO REACH HERE\n"
                    "IF SO, THE COMPILER FAILED TO DEDUCE ARGUMENTS CORRECTLY, OR YOU SET WRONG RULES\n"
                    "CHECK YOUR RULES AGAIN");
                throw std::logic_error("Compile BUG"); // YOU SHOULD NOT BE ABLE TO REACH HERE
                // IF SO, THE COMPILER FAILED TO DEDUCE ARGUMENTS CORRECTLY, OR YOU SET WRONG RULES
                // CHECK YOUR RULES AGAIN
            }
        }

        if (!res) {
            throw std::runtime_error(httplib::to_string(res.error()));
        }

        return res;
    }

    template <typename InstanceType>
    void get_stream_info(
        const std::string& endpoint_name,
        const std::stop_token & stop_token,
        InstanceType* instance,
        void (InstanceType::*method)(const std::string&)
    )
    {
        std::string buffer;

        const httplib::ContentReceiver puller = [&](const char* data, const size_t len) -> bool
        {
            if (stop_token.stop_requested()) return false;

            buffer.append(data, len);
            auto pos = buffer.find('\n');
            while (pos != std::string::npos)
            {
                std::string line = buffer.substr(0, pos);
                buffer.erase(0, pos + 1);

                (instance->*method)(line);
                pos = buffer.find('\n');
            }

            return !stop_token.stop_requested();
        };

        while (!stop_token.stop_requested()) {
            buffer.clear();
            read_stream(endpoint_name, stop_token, puller);
        }
    }

    friend class general_info_pulling;
};

#endif //MIHOMO_H
