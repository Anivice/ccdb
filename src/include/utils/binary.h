// utils/binary.h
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

#include <array>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>
#include "lzw6.h"

namespace ccdb::utils
{
    /// Compress a data vector (LZW dynamic length, max 12 bits)
    /// @param data Data
    /// @return Compressed data
    std::vector<uint8_t> compress(const std::vector<uint8_t>& data);

    /// Deompress a data vector (LZW dynamic length, max 12 bits)
    /// @param data Compressed data
    /// @return Decompressed data
    std::vector<uint8_t> decompress(const std::vector<uint8_t>& data);

    std::string sha256sum(const char * data, size_t len);
    inline std::string sha256sum(const std::string & data) {
        return sha256sum(data.data(), data.size());
    };

    /// CRC64 calculator
    class CRC64 {
    public:
        CRC64();

        /// update a data
        /// @param data Data
        /// @param length Length
        void update(const uint8_t* data, size_t length);

        /// get checksum
        [[nodiscard]] uint64_t get_checksum() const;

        /// get checksum in std::string
        [[nodiscard]] std::string get_checksum_str() const;

    private:
        uint64_t crc64_value{};
        uint64_t table[256] {};

        static void c_bin2hex(char bin, char hex[2]);
        static std::string bin2hex(const std::vector < char > &);
        static std::string bin2hex(const std::string & str);
        void init_crc64();
        static uint64_t reverse_bytes(uint64_t x);
    };

    namespace base64 {
        std::string base64_encode(std::string_view input);
        std::string base64_decode(std::string_view input);
    }

    /// Unpack string from embedded compressed string from xxd
    std::string unpack_string(const unsigned char str[], unsigned int len);

    /// calculate CRC64 from std::string
    /// @param data Data
    /// @return crc64 string
    inline std::string fast_crc64(const std::string & data) {
        CRC64 crc64;
        crc64.update(reinterpret_cast<const uint8_t *>(data.c_str()), data.size());
        return crc64.get_checksum_str();
    }

    void exportBinary(const std::vector<uint8_t> &, std::basic_ostream<char> &);
    std::vector<uint8_t> importBinary(std::basic_istream<char> &);

    constexpr char dump_start_signature[] = "----------------- START OF THE DATA STRUCTURE -----------------";
    constexpr char dump_end_signature[] =   "------------------ END OF THE DATA STRUCTURE ------------------";

    constexpr std::array CharacterDictionary
    {
        'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h',
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
        '0', '1', '2', '3', '4', '6', '7', '8', '9', 'Z', '5', 'Q', 'R', 'S', 'T', 'U',
        'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', 'V', 'W', 'X', 'Y',
        '~', '`', '!', '@', '#', '$', '%', '^',  '*', '(', ')', '-', '_', '=', '+',
        '[', '{', ']', '}', '\\', '|', ';', ':', ',','<', '.', '>', '/', '?', '"', '\'', '&',
    };

    constexpr char header[] = "DATA SET SIZE: ";
    constexpr char hash_header[] = "CRC64: ";
}

/// Automatic unpack from xxd with xxd naming convention
/// @param name xxd's name
#define ccdb_utils_unpack_string(name) ::ccdb::utils::unpack_string(name, name##_len)
