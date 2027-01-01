#ifndef __WINDOWS_MSVC_BUILD__
// pull_subinfo.cpp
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

#include "json.hpp"
#include <algorithm>
#include <string>
#include <chrono>
#include <thread>
#include <utility>
#include <filesystem>
#include <regex>
#include "pull_subinfo.h"
#include "httplib_communication_bridge.h"
#include <future>
#include "print.h"
#include "utils.h"
#include "ccdb.h"

static std::mutex mutex; // TODO: BUG inside OpenSSL, SSL has concurrency issues: https://github.com/openssl/openssl/issues/29212

ccdb::subinfo_t ccdb::pull_clash_subinfo(const std::string &url, int timeout, const std::string & header)
{
    if (timeout <= 0) throw std::logic_error("Internal BUG");
    std::lock_guard<std::mutex> lock(mutex);
    std::string scheme, host, path;
    if (!utils::parse_url(url, scheme, host, path)) {
        throw std::invalid_argument(utils::sprint("Invalid URL"));
    }

    httplib_communication_bridge client(scheme + "://" + host, {
        .timeout_seconds = timeout,
        .use_environment_proxy = true,
        .ca_certificate = utils::getenv("CCDB_POSSIBLE_SSL_CERTIFICATE"),
        .disable_verification = utils::getenv("DISABLE_SUBLINK_SERVER_CERTIFICATE_VERIFICATION") == "true"
    });
    auto request = std::async(std::launch::async, [&] {
        return client.head(path.empty() ? "/" : path, {{"User-Agent", header}});
    });
    if (request.wait_for(std::chrono::seconds(timeout)) == std::future_status::timeout) {
        client.stop();
        throw std::runtime_error(utils::sprint("Subscription request timed out"));
    }
    const auto response = request.get();
    if (response.status != 200)
        throw std::runtime_error(utils::sprint("Failed to pull: ", std::to_string(response.status)));

    const auto info = response.header("Subscription-Userinfo");
    if (info.empty()) return {};
    const std::regex pattern(R"(upload=(\d+).*?download=(\d+).*?total=(\d+).*?expire=(\d+))");
    if (std::smatch match; std::regex_search(info, match, pattern)) {
        return {
            .total_uploaded = std::stoull(match[1].str()),
            .total_downloaded = std::stoull(match[2].str()),
            .quota = std::stoull(match[3].str()),
            .expire_unix_timestamp = std::stoull(match[4].str())
        };
    }

    throw std::runtime_error(utils::sprint("Failed to parse info"));
}

// --------------------------------------------- CCDB --------------------------------------------- //
using namespace ccdb::utils;

std::string ccdb::ccdb::update_subinfo(atomic_subinfo_ball_t & atomic_subinfo_ball,
    subinfo_worker_t & thread_worker) const
{
    if (clash_sublink.empty() && external_puller_command.empty()) return "";
    auto [total_uploaded, total_downloaded, quota, last_subinfo_pulling_time] = atomic_subinfo_ball->get();
    auto return_subinfo = [&]->std::string
    {
        if (quota == 0) return "";
        std::stringstream ret;
        ret << utils::sprint("Quota usage: ",
                                     utils::value_to_size(total_uploaded + total_downloaded), " / ", utils::value_to_size(quota), " ",
                                     std::setprecision(4), std::setfill('0'),
                                     static_cast<double>(total_uploaded + total_downloaded) / static_cast<double>(quota) * 100, "%");
        return ret.str();
    };

    const auto now = std::chrono::high_resolution_clock::now();
    const std::chrono::system_clock::time_point tp{std::chrono::milliseconds(last_subinfo_pulling_time)};
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - tp).count() < external_puller_command_time_out_ms) {
        return return_subinfo();
    }

    if (thread_worker.worker.joinable())
    {
        if (!thread_worker.finished.load(std::memory_order_acquire)) {
            return return_subinfo();
        }
        thread_worker.worker.join();
    }

    thread_worker.finished.store(false, std::memory_order_release);
    thread_worker.worker = std::jthread([this, &atomic_subinfo_ball, &thread_worker]
    {
        try
        {
            subinfo_ball_t ball;
            const auto result = detach_execute([&](const int fd)->bool
            {
                auto [
                    total_uploaded_,
                    total_downloaded_,
                    quota_,
                    expire_unix_timestamp_] =
                        external_puller_command.empty() ?
                            pull_clash_subinfo(clash_sublink, 30) :
                            [this]()->subinfo_t
                            {
                                subinfo_t ball { };
                                if (const auto status = exec_command2("/bin/sh", external_puller_command);
                                     status.exit_status == 0)
                                {
                                    try {
                                        auto json = nlohmann::json::parse(status.fd_stdout);
                                        ball.total_uploaded = json["total_uploaded"];
                                        ball.total_downloaded = json["total_downloaded"];
                                        ball.quota = json["quota"];
                                        ball.expire_unix_timestamp = json["expire_unix_timestamp"];
                                    } catch (std::exception & /* e */) {
                                        // std::cerr << e.what() << std::endl;
                                    }
                                }
                                return ball;
                            }();

                const subinfo_ball_t ball_ = {
                    .total_uploaded = total_uploaded_,
                    .total_downloaded = total_downloaded_,
                    .quota = quota_,
                    .last_subinfo_pulling_time =
                        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>
                            (std::chrono::high_resolution_clock::now().time_since_epoch()).count())
                };

                if (const ssize_t written = write(fd, &ball_, sizeof(ball_));
                    written != sizeof(ball_))
                {
                    _exit(1);
                }

                return true;
            },
            [&](const int fd)->bool
            {
                std::vector<uint8_t> buffer(sizeof(subinfo_ball_t) + 1);
                const ssize_t n = read(fd, buffer.data(), buffer.size());
                if (n == sizeof(ball)) {
                    std::memcpy(&ball, buffer.data(), sizeof(ball));
                } else {
                    return false;
                }

                return true;
            },
            external_puller_command_time_out_ms);

            if (result) atomic_subinfo_ball->set(ball);
        }
        catch (...) { } // silent drop

        // Always publish completion, including the exception path. The old
        // per-thread flag was left false on exceptions and permanently blocked
        // future subscription refreshes.
        thread_worker.finished.store(true, std::memory_order_release);
    });

    return return_subinfo();
}

#endif //__WINDOWS_MSVC_BUILD__
