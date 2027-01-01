// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace ccdb::search_editor {
    struct Range {
        int start;
        int end;

        Range(int cursor, int anchor, int size) {
            cursor = std::clamp(cursor, 0, size);
            anchor = anchor < 0 ? cursor : std::min(anchor, size);
            start = std::min(cursor, anchor);
            end = std::max(cursor, anchor);
        }

        bool empty() const { return start == end; }

        int replace(std::u32string &line, std::u32string_view text) const {
            line.replace(start, end - start, text);
            return start + static_cast<int>(text.size());
        }
    };

    template<class NextCluster>
    int hit_test(std::u32string_view line, int first, int cell, NextCluster next_cluster) {
        int i = std::clamp(first, 0, static_cast<int>(line.size()));
        while (i < static_cast<int>(line.size())) {
            const auto [length, width] = next_cluster(line.substr(i));
            if (cell < width) break;
            cell -= width;
            i += static_cast<int>(length);
        }
        return i;
    }

    // Retain partial UTF-8 across reads. A new lead byte resynchronizes after malformed input.
    class Decoder {
        char32_t value = 0, minimum = 0;
        int remaining = 0;
    public:
        std::optional<char32_t> push(unsigned char byte) {
            if (remaining && (byte & 0xc0) == 0x80) {
                value = (value << 6) | (byte & 63);
                if (--remaining == 0 && value >= minimum && value <= 0x10ffff &&
                    !(value >= 0xd800 && value <= 0xdfff)) return value;
            } else {
                remaining = 0;
                if (byte < 128) return byte;
                if (byte >= 0xc2 && byte <= 0xf4) {
                    remaining = byte < 0xe0 ? 1 : byte < 0xf0 ? 2 : 3;
                    minimum = remaining == 1 ? 128 : remaining == 2 ? 2048 : 65536;
                    value = byte & (63 >> remaining);
                }
            }
            return {};
        }
    };

    inline std::u32string single_line(std::string_view bytes) {
        Decoder decoder;
        std::u32string result;
        for (unsigned char byte : bytes) {
            if (auto ch = decoder.push(byte)) {
                if (*ch == '\t' || *ch == '\n' || *ch == '\r') result += U' ';
                else if (*ch >= 32 && (*ch < 127 || *ch >= 160)) result += *ch;
            }
        }
        return result;
    }
}
