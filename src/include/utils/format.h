// utils/format.h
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

#include "colors.h"
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ccdb::utils
{
    /// Converts a numerical value to a human-readable string with scaled units.
    /// This function scales down the input `value` by repeatedly dividing by `p` (e.g., 1024 for binary prefixes)
    /// until the result is less than `p` or the end of the unit list is reached.
    /// The final numeric part is formatted with one decimal place (e.g., "12.3") and appended with the
    /// corresponding unit suffix from `lvs`. If the value never drops below `p` (i.e., it exceeds the largest unit),
    /// the largest unit is used with the remaining scaled value.
    ///
    /// Typical use cases include converting byte counts to KiB/MiB/GiB or data rates to KB/s/MB/s/GB/s.
    ///
    /// @param value The input integer value to be converted
    /// @param p The scaling factor between consecutive units
    /// @param lvs A vector of unit suffix strings, ordered from smallest to largest unit
    /// @return A human-readable string combining the scaled numeric value (w/ decimal) and the appropriate unit suffix.
    std::string value_to_human(uint64_t value, uint64_t p, const std::vector < std::string > & lvs);

    /// Numeric value to speed
    /// @param value Numeric speed value
    /// @return A human-readable string combining the scaled numeric value
    inline std::string value_to_speed(const unsigned long long value) {
        return value_to_human(value, 1024, { "B/s", "KB/s", "MB/s", "GB/s" });
    }

    /// Numeric value to size
    /// @param value Numeric size value
    /// @return A human-readable string combining the scaled numeric value
    inline std::string value_to_size(const unsigned long long value) {
        return value_to_human(value, 1024, { "B", "KB", "MB", "GB", "TB", "PB" });
    }

    /// Seconds to human-readable strings
    /// @param value Seconds
    /// @return Time string
    std::string second_to_human_readable(unsigned long long value);

    /// Mihomo backend time string to UNIX timestamp
    unsigned long long get_time(const std::string &);

    std::string getTimeNow();

    template < typename Type >
    std::string color_coding(const Type delay, const int boundary = 500)
    {
        const Type r = (delay > boundary || delay == 0) ? boundary : delay;
        const double rd_pct = static_cast<double>(r) / boundary;
        const double gr_pct = 1.00 - rd_pct;
        const auto rgb_r = static_cast<Type>(rd_pct * 255);
        const auto rgb_g = static_cast<Type>(gr_pct * 255);
        return color::color24(static_cast<int>(rgb_r), static_cast<int>(rgb_g), 0);
    }

    /**
     * Compute the median of a sorted sub‑range of integers.
     * Returns a double to avoid unwanted integer truncation.
     */
    double median_of_sorted(const std::vector<int>& sorted, size_t start, size_t end);

    /**
     * Apply IQR‑based outlier removal and return a summary latency.
     *
     * @param data       Vector of (timestamp_epoch, latency_ms) pairs.
     * @param use_median If true, return the median of the cleaned data;
     *                   otherwise the arithmetic mean.
     * @return           Summary latency in milliseconds (double).
     */
    double iqr_filtered_latency(const std::vector<std::pair<uint64_t, int>>& data, bool use_median = true);

    /// timepoint to localtime string
    /// @param tp Timepoint
    /// @return localtime string
    std::string format_time_local(std::chrono::system_clock::time_point tp);
}
