// utils/numbers.h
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

#include <charconv>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace ccdb::utils
{
#if !((defined(__GNUC__) && __GNUC__ >= 15) && __cplusplus >= 202302L)
    template<typename T> std::enable_if_t < std::is_integral_v<T> && !std::is_same_v<T, bool>, bool >
    from_chars(const char* first, const char* last, T& value)
    {
        if (first == last)
            return false;

        typedef typename std::make_unsigned<T>::type U;

        const bool is_signed = std::numeric_limits<T>::is_signed;

        bool negative = false;

        if (*first == '-') {
            if (!is_signed)
                return false;

            negative = true;
            ++first;

            if (first == last)
                return false;
        }

        U limit;

        if (negative) {
            limit =
                static_cast<U>(
                    -(std::numeric_limits<T>::min() + 1)
                ) + 1;
        } else {
            limit = static_cast<U>(std::numeric_limits<T>::max());
        }

        U result = 0;
        bool parsed = false;

        while (first != last) {
            const char c = *first;

            if (c < '0' || c > '9')
                break;

            const U digit = static_cast<U>(c - '0');

            if (result > (limit - digit) / 10)
                return false;

            result = result * 10 + digit;

            ++first;
            parsed = true;
        }

        if (!parsed)
            return false;

        if (negative) {
            const U min_abs =
                static_cast<U>(
                    -(std::numeric_limits<T>::min() + 1)
                ) + 1;

            if (result == min_abs) {
                value = std::numeric_limits<T>::min();
            } else {
                value = static_cast<T>(-static_cast<T>(result));
            }
        } else {
            value = static_cast<T>(result);
        }

        return true;
    }
#endif

    template<typename T> requires std::is_integral_v<T>
    T convertToNumber(const std::string_view arg)
    {
        T value { };
#if !((defined(__GNUC__) && __GNUC__ >= 15) && __cplusplus >= 202302L)
        if (!from_chars(arg.data(), arg.data() + arg.size(), value)) {
            throw std::invalid_argument("Invalid argument: ");
        }
#else
        auto [ptr, ec] = std::from_chars(
            arg.data(),
            arg.data() + arg.size(),
            value
        );

        if (ec != std::errc{} || ptr != arg.data() + arg.size()) {
            throw std::invalid_argument("Invalid argument");
        }
#endif

        return value;
    }
}
