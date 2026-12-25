#include "sort.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
#include <array>
#include <cstring>
#include <maxminddb.h>
#include <arpa/inet.h>
#include "geoip_database.h"
#include "utils/binary.h"
#endif
#include "utf8.h"
#include "tsl/hopscotch_map.h"
#ifndef __WINDOWS_MSVC_BUILD__
#include "libpsl.h"
#endif //__WINDOWS_MSVC_BUILD__

namespace url_sort {

#ifndef __WINDOWS_MSVC_BUILD__
static std::optional<std::string> normalize_host_with_libpsl(std::string_view host) 
{
    char* lower = nullptr;
    const psl_error_t rc =
        psl_str_to_utf8lower(std::string(host).c_str(), nullptr, nullptr, &lower);
    if (rc != PSL_SUCCESS || lower == nullptr) {
        return std::nullopt;
    }

    std::string out(lower);
    psl_free_string(lower);
    return out;
}
#endif //__WINDOWS_MSVC_BUILD__


struct ParsedHostPort {
    std::string host;        // normalized host
    std::uint16_t port = 0;  // validated numeric port
};

#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
struct IpKey {
    bool ipv6 = false;
    std::array<unsigned char, 16> bytes{};
    std::uint16_t port = 0;
};

#endif

struct SortKey {
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
    std::optional<IpKey> ip;
#endif
    bool matched = false;

    std::string registrable_reversed; // e.g. "com.example", "uk.co.example"
    std::string registrable_domain;   // e.g. "example.com", "example.co.uk"
    std::string subdomain_prefix;     // e.g. "a.b" for a.b.example.co.uk
    std::uint16_t port = 0;
    std::string normalized_host;      // lowercase host, no trailing dot
    std::string original;             // original input for strict tie-break
};

constexpr bool kAllowUnderscoreInLabels = false;

static inline bool is_ascii_alpha(char c) {
    const auto uc = static_cast<unsigned char>(c);
    return (uc >= 'A' && uc <= 'Z') || (uc >= 'a' && uc <= 'z');
}

static inline bool is_ascii_digit(char c) {
    const auto uc = static_cast<unsigned char>(c);
    return uc >= '0' && uc <= '9';
}

static std::string trim_ascii(std::string_view s) 
{
    std::size_t first = 0;
    while (first < s.size() &&
           std::isspace(static_cast<unsigned char>(s[first])) != 0) {
        ++first;
    }

    std::size_t last = s.size();
    while (last > first &&
           std::isspace(static_cast<unsigned char>(s[last - 1])) != 0) {
        --last;
    }

    return std::string(s.substr(first, last - first));
}

static std::string ascii_lower(std::string_view s) 
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

static bool all_digits(std::string_view s) 
{
    if (s.empty()) {
        return false;
    }
    return std::ranges::all_of(s, is_ascii_digit);
}

static std::vector<std::string_view> split_labels_sv(std::string_view s) 
{
    std::vector<std::string_view> labels;
    std::size_t start = 0;

    while (true) {
        const std::size_t dot = s.find('.', start);
        if (dot == std::string_view::npos) {
            labels.push_back(s.substr(start));
            break;
        }
        labels.push_back(s.substr(start, dot - start));
        start = dot + 1;
    }

    return labels;
}

static bool looks_like_ipv4(std::string_view host) 
{
    const auto labels = split_labels_sv(host);
    if (labels.size() != 4) {
        return false;
    }

    for (std::string_view label : labels) {
        if (label.empty() || label.size() > 3 || !all_digits(label)) {
            return false;
        }

        unsigned value = 0;
        for (char c : label) {
            value = value * 10u + static_cast<unsigned>(c - '0');
        }
        if (value > 255u) {
            return false;
        }
    }

    return true;
}

static bool is_valid_dns_label(std::string_view label,
                               bool allow_underscore = kAllowUnderscoreInLabels) 
{
    if (label.empty() || label.size() > 63) {
        return false;
    }

    auto ok = [allow_underscore](unsigned char c) {
        return is_ascii_alpha(static_cast<char>(c)) ||
               is_ascii_digit(static_cast<char>(c)) ||
               c == '-' || (allow_underscore && c == '_') || c >= 0x80;
    };

    if (!ok(static_cast<unsigned char>(label.front())) ||
        !ok(static_cast<unsigned char>(label.back()))) {
        return false;
    }

    if (label.front() == '-' || label.back() == '-') {
        return false;
    }

    bool has_non_ascii = false;
    for (const char c : label) {
        const auto byte = static_cast<unsigned char>(c);
        if (!ok(byte)) {
            return false;
        }
        has_non_ascii = has_non_ascii || byte >= 0x80;
    }

    // Internationalized labels are allowed, but only when they are well formed
    // UTF-8; otherwise fall back to the non-domain sort path.
    if (has_non_ascii && !utf8::is_valid(label.begin(), label.end())) {
        return false;
    }

    return true;
}

static bool validate_host_for_this_sorter(
    std::string_view host,
    bool allow_underscore = kAllowUnderscoreInLabels) 
{
    if (host.empty()) {
        return false;
    }

    // Conservative hostname-oriented bound.
    if (host.size() > 253) {
        return false;
    }

    // Must contain at least one dot so ordinary registrable domains match.
    if (host.find('.') == std::string_view::npos) {
        return false;
    }

    // Reject IP-looking and IPv6-ish inputs.
    if (host.find(':') != std::string_view::npos) {
        return false;
    }
    if (looks_like_ipv4(host)) {
        return false;
    }

    const auto labels = split_labels_sv(host);
    if (labels.size() < 2) {
        return false;
    }

    return std::ranges::all_of(labels, [allow_underscore](std::string_view label) {
        return is_valid_dns_label(label, allow_underscore);
    });
}

static std::optional<std::uint16_t> parse_port(std::string_view s) 
{
    if (!all_digits(s)) {
        return std::nullopt;
    }

    unsigned value = 0;
    for (char c : s) {
        value = value * 10u + static_cast<unsigned>(c - '0');
        if (value > 65535u) {
            return std::nullopt;
        }
    }

    return static_cast<std::uint16_t>(value);
}

#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
static std::optional<IpKey> parse_ip(std::string_view authority)
{
    IpKey key;
    auto host = authority;
    const auto colon = authority.find(':');
    if (authority.starts_with('[')) {
        const auto end = authority.find(']');
        if (end == std::string_view::npos) return std::nullopt;
        key.ipv6 = true;
        host = authority.substr(1, end - 1);
        authority.remove_prefix(end + 1);
    } else if (colon != authority.rfind(':')) {
        // Unbracketed IPv6 has no unambiguous port separator.
        key.ipv6 = true;
        authority = {};
    } else if (colon != std::string_view::npos) {
        host = authority.substr(0, colon);
        authority.remove_prefix(colon);
    } else {
        authority = {};
    }
    if (!authority.empty()) {
        if (authority.front() != ':') return std::nullopt;
        const auto port = parse_port(authority.substr(1));
        if (!port) return std::nullopt;
        key.port = *port;
    }
    if (host.size() >= INET6_ADDRSTRLEN || host.find('\0') != std::string_view::npos ||
        inet_pton(key.ipv6 ? AF_INET6 : AF_INET, std::string(host).c_str(), key.bytes.data()) != 1) {
        return std::nullopt;
    }
    return key;
}

class CityDatabase {
    std::vector<uint8_t> embedded;
    MMDB_s db{};
    bool opened = false;

public:
    explicit CityDatabase(const std::string& path) {
        if (!path.empty()) {
            opened = MMDB_open(path.c_str(), MMDB_MODE_MMAP, &db) == MMDB_SUCCESS;
            return;
        }
        embedded = ccdb::utils::decompress({geoip_database, geoip_database + geoip_database_len});
        opened = MMDB_open_buffer(embedded.data(), embedded.size(), &db) == MMDB_SUCCESS;
    }
    [[nodiscard]] bool valid() const { return opened; }
    ~CityDatabase() {
        if (opened) MMDB_close(&db);
    }
    CityDatabase(const CityDatabase&) = delete;
    CityDatabase& operator=(const CityDatabase&) = delete;

    // Views refer to the mapping or decompressed bytes owned by this database.
    [[nodiscard]] std::pair<std::string_view, std::string_view> location(const IpKey& ip, bool use_country_code = false) const
    {
        if (!opened) return {};
        sockaddr_in v4{};
        sockaddr_in6 v6{};
        const sockaddr* address;
        if (ip.ipv6) {
            v6.sin6_family = AF_INET6;
            std::memcpy(&v6.sin6_addr, ip.bytes.data(), sizeof(v6.sin6_addr));
            address = reinterpret_cast<const sockaddr*>(&v6);
        } else {
            v4.sin_family = AF_INET;
            std::memcpy(&v4.sin_addr, ip.bytes.data(), sizeof(v4.sin_addr));
            address = reinterpret_cast<const sockaddr*>(&v4);
        }
        int error = MMDB_SUCCESS;
        auto result = MMDB_lookup_sockaddr(&db, address, &error);
        if (error != MMDB_SUCCESS || !result.found_entry) return {};

        auto text = [&](const char* field, const char* key, const char* language) -> std::string_view {
            MMDB_entry_data_s data{};
            const char* path[] = {field, key, language, nullptr};
            if (MMDB_aget_value(&result.entry, &data, path) == MMDB_SUCCESS &&
                data.has_data && data.type == MMDB_DATA_TYPE_UTF8_STRING) {
                return {data.utf8_string, data.data_size};
            }
            return {};
        };
        return {text("city", "names", "en"), use_country_code
            ? text("country", "iso_code", nullptr) : text("country", "names", "en")};
    }
};

std::shared_ptr<const CityDatabase> load_city_database(const std::string& path)
{
    auto database = std::make_shared<CityDatabase>(path);
    return database->valid() ? database : nullptr;
}

std::string geoip_label(const CityDatabase& database, const std::string& host,
                        const std::string& destination)
{
    auto ip = parse_ip(trim_ascii(host));
    if (!ip && !destination.empty()) ip = parse_ip(destination);
    if (!ip) return {};

    const auto [city, code] = database.location(*ip, true);
    if (city.empty() && code.empty()) return {};
    std::string label = "[";
    label += city;
    if (!city.empty() && !code.empty()) label += '/';
    label += code;
    label += ']';
    return label;
}

static bool ip_less(const SortKey& left_key, const SortKey& right_key, const CityDatabase& database)
{
    const auto& a = *left_key.ip;
    const auto& b = *right_key.ip;
    if (a.ipv6 != b.ipv6) return !a.ipv6;
    // Network byte order makes byte comparison numeric for both /24 and /64.
    const int range = std::memcmp(a.bytes.data(), b.bytes.data(), a.ipv6 ? 8 : 3);
    if (range != 0) return range < 0;
    if (a.bytes != b.bytes) {
        const auto left = database.location(a);
        const auto right = database.location(b);
        if (left != right) return left < right;
        return a.bytes < b.bytes;
    }
    return std::tie(a.port, left_key.original) < std::tie(b.port, right_key.original);
}
#endif

static bool valid_scheme(std::string_view s) 
{
    if (s.empty() || !is_ascii_alpha(s.front())) {
        return false;
    }
    for (std::size_t i = 1; i < s.size(); ++i) {
        const char c = s[i];
        if (!(is_ascii_alpha(c) || is_ascii_digit(c) ||
              c == '+' || c == '-' || c == '.')) {
            return false;
        }
    }
    return true;
}

static std::optional<std::string_view> extract_authority(std::string_view s)
{
    if (s.empty()) {
        return std::nullopt;
    }

    std::size_t authority_begin = 0;

    if (const std::size_t scheme_pos = s.find("://");
        scheme_pos != std::string::npos) {
        if (!valid_scheme(std::string_view(s.data(), scheme_pos))) {
            return std::nullopt;
        }
        authority_begin = scheme_pos + 3;
    } else if (s.rfind("//", 0) == 0) {
        authority_begin = 2;
    } else {
        // Lenient bare-authority mode:
        // parse up to / ? # as authority candidate even without scheme or //.
        authority_begin = 0;
    }

    std::size_t authority_end = s.find_first_of("/?#", authority_begin);
    if (authority_end == std::string::npos) {
        authority_end = s.size();
    }
    if (authority_end <= authority_begin) {
        return std::nullopt;
    }

    std::string_view authority(s.data() + authority_begin,
                               authority_end - authority_begin);

    const std::size_t first_at = authority.find('@');
    if (first_at != std::string_view::npos) {
        if (authority.find('@', first_at + 1) != std::string_view::npos) {
            return std::nullopt; // malformed multiple raw '@'
        }
        authority.remove_prefix(first_at + 1);
    }

    if (authority.empty()) {
        return std::nullopt;
    }

    return authority;
}

static std::optional<ParsedHostPort> extract_host_port(std::string_view authority)
{
    // Reject bracketed IPv6/IP-literal.
    if (authority.front() == '[') {
        return std::nullopt;
    }

    const std::size_t colon = authority.rfind(':');
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }

    std::string_view host_sv = authority.substr(0, colon);
    std::string_view port_sv = authority.substr(colon + 1);

    if (host_sv.empty()) {
        return std::nullopt;
    }

    // More than one ':' in the host means IPv6-ish or malformed for our use.
    if (host_sv.find(':') != std::string_view::npos) {
        return std::nullopt;
    }

    auto port = parse_port(port_sv);
    if (!port) {
        return std::nullopt;
    }

    std::string host(host_sv);

    // Normalize a trailing FQDN dot away for grouping.
    if (!host.empty() && host.back() == '.') {
        host.pop_back();
    }

    host = ascii_lower(host);
#ifndef __WINDOWS_MSVC_BUILD__
    // ascii_lower leaves non-ASCII case alone; normalize it the same way the
    // registrable-domain lookup does so prefixes and hosts compare consistently.
    if (const auto normalized_host = normalize_host_with_libpsl(host); normalized_host) {
        host = *normalized_host;
    }
#endif //__WINDOWS_MSVC_BUILD__

    if (!validate_host_for_this_sorter(host)) {
        return std::nullopt;
    }

    return ParsedHostPort{std::move(host), *port};
}

static std::string reverse_labels(std::string_view domain) 
{
    const auto labels = split_labels_sv(domain);
    std::string out;

    for (auto label : std::views::reverse(labels)) {
        if (!out.empty()) {
            out.push_back('.');
        }
        out.append(label.data(), label.size());
    }

    return out;
}

static std::string prefix_before_suffix(std::string_view host,
                                        std::string_view suffix) 
{
    if (host == suffix) {
        return {};
    }
    if (host.size() < suffix.size()) {
        return {};
    }

    const std::size_t start = host.size() - suffix.size();
    if (host.compare(start, suffix.size(), suffix) != 0) {
        return {};
    }
    if (start == 0 || host[start - 1] != '.') {
        return {};
    }

    return std::string(host.substr(0, start - 1));
}

static std::optional<std::string> heuristic_registrable_domain(std::string_view host) 
{
    const auto labels = split_labels_sv(host);
    if (labels.size() < 2) {
        return std::nullopt;
    }

    // Small heuristic for common 2-letter ccTLD structures.
    static constexpr const char* const common_second_level[] = {
        "ac", "co", "com", "edu", "gov", "net", "org"
    };

    auto is_common_second_level = [](const std::string_view s) {
        return std::ranges::any_of(common_second_level, [s](std::string_view item) {
            return s == item;
        });
    };

    bool use_three = false;
    if (labels.size() >= 3) {
        const std::string_view tld = labels[labels.size() - 1];
        const std::string_view sld = labels[labels.size() - 2];

        if (tld.size() == 2 &&
            sld.size() >= 2 && sld.size() <= 3 &&
            is_common_second_level(sld)) {
            use_three = true;
        }
    }

    const std::size_t take = use_three ? 3u : 2u;
    if (labels.size() < take) {
        return std::nullopt;
    }

    std::string out;
    for (std::size_t i = labels.size() - take; i < labels.size(); ++i) {
        if (!out.empty()) {
            out.push_back('.');
        }
        out.append(labels[i].data(), labels[i].size());
    }

    return out;
}

#ifndef __WINDOWS_MSVC_BUILD__
static std::optional<std::string> registrable_domain_from_psl(std::string_view host) 
{
    const psl_ctx_t* psl = psl_builtin();
    if (psl == nullptr) {
        return std::nullopt;
    }

    std::string host_copy(host);
    if (const auto normalized_host = normalize_host_with_libpsl(host); normalized_host) {
        host_copy = *normalized_host;
    }

    const char* reg = psl_registrable_domain(psl, host_copy.c_str());
    if (reg == nullptr) {
        return std::nullopt;
    }

    return std::string(reg);
}
#else
static std::optional<std::string> registrable_domain_from_psl(std::string_view host)
{
    return std::nullopt;
}
#endif //__WINDOWS_MSVC_BUILD__


static SortKey make_sort_key(const std::string& original, [[maybe_unused]] const CityDatabase* database)
{
    SortKey key;
    key.original = original;

    const auto trimmed = trim_ascii(original);
    const auto authority = extract_authority(trimmed);
    if (!authority) return key;
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
    if (database) {
        key.ip = parse_ip(*authority);
        if (key.ip) return key;
    }
#endif
    const auto parsed = extract_host_port(*authority);
    if (!parsed) {
        return key;
    }

    key.port = parsed->port;
    key.normalized_host = parsed->host;

    auto registrable = registrable_domain_from_psl(parsed->host);
    if (!registrable) {
        registrable = heuristic_registrable_domain(parsed->host);
    }
    if (!registrable) {
        return key;
    }

    key.matched = true;
    key.registrable_domain = *registrable;
    key.registrable_reversed = reverse_labels(*registrable);
    key.subdomain_prefix = prefix_before_suffix(parsed->host, *registrable);
    return key;
}

bool sort_url_if_fit(const std::string& a, const std::string& b, const CityDatabase* database)
{
    thread_local tsl::hopscotch_map<std::string, bool> local_cache;
    const auto hash = a + b;
    if (const auto it = local_cache.find(hash); it != local_cache.end()) {
        return it->second;
    }

    const SortKey ka = make_sort_key(a, database);
    const SortKey kb = make_sort_key(b, database);

#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
    if (ka.matched != kb.matched) return ka.matched;
    if (ka.ip.has_value() != kb.ip.has_value()) return ka.ip.has_value();
    if (ka.ip) return ip_less(ka, kb, *database);
#endif
    // matched strings first; then domain-aware grouping; then tie-breakers
    const auto result = std::make_tuple(
               !ka.matched,
               ka.registrable_reversed,
               ka.registrable_domain,
               ka.subdomain_prefix,
               ka.port,
               ka.normalized_host,
               ka.original)
         < std::make_tuple(
               !kb.matched,
               kb.registrable_reversed,
               kb.registrable_domain,
               kb.subdomain_prefix,
               kb.port,
               kb.normalized_host,
               kb.original);
    if (local_cache.size() > 8192) local_cache.clear();
    local_cache.emplace(hash, result);
    return result;
}

} // namespace url_sort
