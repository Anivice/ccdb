// utils/concurrency.h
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

#include "platform.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace ccdb::utils
{
    /// Small RAII owner for related worker threads.
    ///
    /// std::jthread gives every worker a stop-state when the callable accepts
    /// std::stop_token and guarantees that a still-joinable worker is stopped
    /// and joined during destruction. join_all() intentionally does not request
    /// cancellation so callers can preserve the old "wait for completion"
    /// semantics; stop_and_join() is for cooperative shutdown.
    class thread_group
    {
        std::vector<std::jthread> threads_;

        /// NEVER CALL THIS AS NON CONSTEXPR!
        /// Strip meta reflector's function name in print(...) to indicate caller.
        /// This is a helper for print(...) only.
        /// This introduces zero overhead at runtime.
        /// @param name Meta reflector's function name
        /// @return caller name
        static constexpr std::string_view strip_name(const char* name)
        {
            const char* pos = name;
            while (*pos)
            {
                if (pos[0] == '^' && pos[1] == '^') {
                    const char* begin = pos + 2;
                    const char* end = begin;
                    while (*end && *end != '(') {
                        ++end;
                    }
                    return { begin, static_cast<std::string_view::size_type>(end - begin) };
                }
                ++pos;
            }

            return {};
        }

    public:
        thread_group() = default;
        thread_group(const thread_group &) = delete;
        thread_group & operator=(const thread_group &) = delete;
        thread_group(thread_group &&) noexcept = default;
        thread_group & operator=(thread_group &&) noexcept = default;
        ~thread_group() = default;

        template <typename Func, typename... Args
        #ifdef CCDB_REFLECTION
            , const auto scope = std::meta::access_context::current().scope()
        #endif
        >
        std::jthread & emplace_back(Func && func, Args &&... args)
        {
            auto call = [
                fn = std::forward<Func>(func),
                stored_args = std::tuple<std::decay_t<Args>...>(
                    std::forward<Args>(args)...
                )
        #ifdef CCDB_REFLECTION
                , location = std::meta::source_location_of(scope)
        #endif
            ](std::stop_token stop) mutable
            {
        #if defined(CCDB_REFLECTION) && defined(__linux__)
                if (location.line() != 0)
                {
                    std::string_view file(location.file_name());

                    if (const auto pos = file.find_last_of("/\\");
                        pos != std::string_view::npos)
                    {
                        file.remove_prefix(pos + 1);
                    }

                    std::string name(file);
                    name += ":" + std::to_string(location.line());

                    // Linux TASK_COMM_LEN = 16 including '\0'.
                    if (name.size() > 15)
                        name.erase(0, name.size() - 15);

                    (void)pthread_setname_np(
                        pthread_self(), name.c_str()
                    );
                }
        #endif

                std::apply(
                    [&](auto &... values)
                    {
                        if constexpr (std::is_invocable_v<
                            std::decay_t<Func>,
                            std::stop_token,
                            std::decay_t<Args>...
                        >)
                        {
                            std::invoke(
                                std::move(fn),
                                stop,
                                std::move(values)...
                            );
                        }
                        else
                        {
                            std::invoke(
                                std::move(fn),
                                std::move(values)...
                            );
                        }
                    },
                    stored_args
                );
            };

            return threads_.emplace_back(std::move(call));
        }

        void request_stop() noexcept
        {
            for (auto & thread : threads_) thread.request_stop();
        }

        void join_all()
        {
            for (auto & thread : threads_) {
                if (thread.joinable()) thread.join();
            }
        }

        void stop_and_join()
        {
            request_stop();
            join_all();
        }

        void clear()
        {
            join_all();
            threads_.clear();
        }

        void stop_and_clear()
        {
            stop_and_join();
            threads_.clear();
        }

        [[nodiscard]] bool empty() const noexcept { return threads_.empty(); }
        [[nodiscard]] std::size_t size() const noexcept { return threads_.size(); }
    };
}

namespace ccdb
{
    template < typename T >
    class NotificationType {
        std::deque<T> queue_;
        std::mutex mutex_;
        std::condition_variable condition_;

    public:
        T wait()
        {
            std::unique_lock lock(mutex_);
            condition_.wait(lock, [&]{ return !queue_.empty(); });
            T value = std::move(queue_.front());
            queue_.pop_front();
            return value;
        }

        std::optional<T> wait_for(const uint64_t ms)
        {
            std::unique_lock lock(mutex_);
            if (!condition_.wait_for(lock, std::chrono::milliseconds(ms), [&]{ return !queue_.empty(); })) {
                return std::nullopt;
            }
            T value = std::move(queue_.front());
            queue_.pop_front();
            return value;
        }

        bool empty()
        {
            std::lock_guard lock(mutex_);
            return queue_.empty();
        }

        void push(T value)
        {
            {
                std::lock_guard lock(mutex_);
                queue_.push_back(std::move(value));
            }

            condition_.notify_one();
        }

        void flush()
        {
            {
                std::lock_guard lock(mutex_);
                queue_.clear();
            }

            condition_.notify_one();
        }
    };
}
