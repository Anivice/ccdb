// utils/cache.h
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

#include "process.h"
#include <iomanip>
#include <mutex>
#include <optional>
#include <iostream>
#include "tsl/hopscotch_map.h"
#include <unordered_map>
#ifndef __WINDOWS_MSVC_BUILD__
#include "caches/cache.hpp"
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include "caches/lru_cache_policy.hpp"
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include "caches/fifo_cache_policy.hpp"
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include "caches/lfu_cache_policy.hpp"
#endif //__WINDOWS_MSVC_BUILD__

namespace ccdb::utils
{
#ifndef __WINDOWS_MSVC_BUILD__
    template <
        typename Key,
        typename Value,
        unsigned long int max_size = 4096
#ifdef __DEBUG__
        , const auto scope = std::meta::access_context::current().scope()
#endif
    >
    class cache_w_freq_table_t
    {
    private:
        caches::fixed_sized_cache < Key, Value, caches::FIFOCachePolicy,
            tsl::hopscotch_map<Key, caches::WrappedValue<Value>> > caches_;
#ifdef __DEBUG__
        uint64_t access_ = 0, hit_ = 0, emplace_ = 0;
#endif
        const bool do_i_use_cache = getenv("DISABLE_CACHE_BEHAVIOR") != "true";
    public:
        cache_w_freq_table_t() : caches_(max_size) { }

#ifdef __DEBUG__
        ~cache_w_freq_table_t()
        {
            constexpr auto source_location_current = std::meta::source_location_of(scope);
            constexpr auto key_name = std::meta::display_string_of(^^Key);
            constexpr auto val_name = std::meta::display_string_of(^^Value);
            std::cerr << "Cache initialized at "
                << source_location_current.file_name() << ":" << source_location_current.line() << ":" << source_location_current.column()
                << " of the type < " << key_name << ", " << val_name << " >: "
                " size " << caches_.Size() << ", max size " << max_size <<
                ", utilization rate " << std::setprecision(4) << static_cast<double>(caches_.Size()) / static_cast<double>(max_size) * 100.00 << "%"
                << ", access " << access_ << " time(s), hit " << hit_ << " time(s), hit rate "
                << std::setprecision(4) << (access_ == 0 ? 0 : static_cast<double>(hit_) / static_cast<double>(access_) * 100.00) << "%, "
                << " elements added " << emplace_ << " times." << std::endl;
        }
#endif

        std::optional < Value > get_cache(const Key & key)
        {
            if (!do_i_use_cache) return std::nullopt;
#ifdef __DEBUG__
            ++access_;
#endif
            const auto [val, found] = caches_.TryGet(key);
            if (!found) return std::nullopt;
#ifdef __DEBUG__
            ++hit_;
#endif
            return *val;
        }

        void emplace_cache(const Key & key, const Value & value)
        {
            if (!do_i_use_cache) return;
#ifdef __DEBUG__
            ++emplace_;
#endif
            caches_.Put(key, value);
        }
    };

#else
    template<typename Key, typename Value, unsigned long max_size = 4096>
    class cache_w_freq_table_t {
        std::unordered_map<Key, Value> values_;
        std::mutex mutex_;
    public:
        std::optional<Value> get_cache(const Key& key) {
            std::lock_guard lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) return std::nullopt;
            return it->second;
        }
        void emplace_cache(const Key& key, const Value& value) {
            std::lock_guard lock(mutex_);
            if (values_.size() >= max_size) values_.clear();
            values_.insert_or_assign(key, value);
        }
    };

#endif //__WINDOWS_MSVC_BUILD__
}
