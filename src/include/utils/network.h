// utils/network.h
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

#include <string>
#include <string_view>
#include <vector>

namespace ccdb::utils
{
    /// Assumes a valid IPv4 or IPv6 literal without a port.
    [[nodiscard]] bool is_this_address_IPv6(std::string_view address) noexcept;

    // Comparator semantics:
    //
    // 1. If both strings match the requested URL-like shape,
    //    compare by suffix first, then prefix.
    // 2. If exactly one matches, matching strings sort before non-matching strings.
    // 3. If neither matches, fall back to plain lexical string comparison.
    //
    // This produces a deterministic strict weak ordering suitable for std::sort.
    bool sort_url_if_fit(const std::string& a, const std::string& b);

    /// Parse URL
    /// @param url URL
    /// @param scheme Return value, either http/https
    /// @param host Return value, Host for the URL
    /// @param path Return value, Path way in the URL
    /// @return If the provided url is, indeed, a URL
    bool parse_url(const std::string& url, std::string& scheme, std::string& host, std::string& path);

    /// Parse proxy URL
    /// @param url Proxy URL
    /// @param host Return value, proxy host
    /// @param port Return value, proxy port
    /// @return Whether the proxy URL is [scheme]://[host]:[port]
    bool parse_proxy(const std::string& url, std::string& host, int & port);
}

namespace ccdb
{
#ifndef APPIMAGE_BUILD
    std::vector<char> get_content(const std::string & dest_name, int timeout);
#endif
}
