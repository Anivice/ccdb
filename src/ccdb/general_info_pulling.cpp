// general_info_pulling.cpp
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

#include <ctime>
#include <iomanip>
#include <sstream>
#include <string>
#include <cctype>
#include <chrono>
#include <fstream>
#include <functional>
#include <array>
#include <random>
#include <ranges>
#include <span>
#include <vector>
#ifndef __WINDOWS_MSVC_BUILD__
#include <poll.h>
#endif //__WINDOWS_MSVC_BUILD__
#include <fcntl.h>
#ifndef __WINDOWS_MSVC_BUILD__
#include <sys/uio.h>
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include <arpa/inet.h>
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include <netinet/in.h>
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include <sys/socket.h>
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include <unistd.h>
#endif //__WINDOWS_MSVC_BUILD__
#include <cerrno>
#include <cstring>
#ifndef __WINDOWS_MSVC_BUILD__
#include <net/if.h>
#endif //__WINDOWS_MSVC_BUILD__
#ifndef __WINDOWS_MSVC_BUILD__
#include <ifaddrs.h>
#endif //__WINDOWS_MSVC_BUILD__
#include "print.h"
#include "general_info_pulling.h"
#include "Readline.h"
#include "utils.h"
#include "httplib.h"
#include "DNSOverHTTPS.h"

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__

static constexpr const auto * MULTICAST_GROUP = "239.255.0.1";
static constexpr std::uint16_t PORT = 49361;

#ifdef __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
std::unique_ptr<ccdb::maxmindDB> ccdb::g_geoipdata { };
#endif

namespace
{
    struct multicast_interface_t
    {
        bool any = true;
        std::string name;
        in_addr address { .s_addr = htonl(INADDR_ANY) };
        unsigned int ifindex = 0;
    };
}

static multicast_interface_t multicast_interface;
static bool multicast_interface_config_valid = true;

static std::string ipv4_to_string(const in_addr address)
{
    char buffer[INET_ADDRSTRLEN] { };
    if (::inet_ntop(AF_INET, &address, buffer, sizeof(buffer)) == nullptr) return { };
    return buffer;
}

static bool resolve_interface_by_name(const std::string& name, multicast_interface_t& out)
{
    const unsigned int ifindex = ::if_nametoindex(name.c_str());
    if (ifindex == 0) return false;

    ifaddrs* interfaces = nullptr;
    if (::getifaddrs(&interfaces) < 0) return false;

    bool found = false;
    for (const ifaddrs* it = interfaces; it != nullptr; it = it->ifa_next)
    {
        if (it->ifa_addr == nullptr || it->ifa_addr->sa_family != AF_INET || it->ifa_name == nullptr) continue;
        if (name != it->ifa_name) continue;

        const auto* address = reinterpret_cast<const sockaddr_in*>(it->ifa_addr);
        out.any = false;
        out.name = name;
        out.address = address->sin_addr;
        out.ifindex = ifindex;
        found = true;
        break;
    }

    ::freeifaddrs(interfaces);
    return found;
}

static bool resolve_interface_by_address(const std::string& text, multicast_interface_t& out)
{
    in_addr wanted { };
    if (::inet_pton(AF_INET, text.c_str(), &wanted) != 1) return false;

    ifaddrs* interfaces = nullptr;
    if (::getifaddrs(&interfaces) < 0) return false;

    bool found = false;
    for (const ifaddrs* it = interfaces; it != nullptr; it = it->ifa_next)
    {
        if (it->ifa_addr == nullptr || it->ifa_addr->sa_family != AF_INET || it->ifa_name == nullptr) continue;
        const auto* address = reinterpret_cast<const sockaddr_in*>(it->ifa_addr);
        if (address->sin_addr.s_addr != wanted.s_addr) continue;

        const unsigned int ifindex = ::if_nametoindex(it->ifa_name);
        if (ifindex == 0) continue;

        out.any = false;
        out.name = it->ifa_name;
        out.address = wanted;
        out.ifindex = ifindex;
        found = true;
        break;
    }

    ::freeifaddrs(interfaces);
    return found;
}

static bool resolve_interface_spec(const std::string& spec, multicast_interface_t& out)
{
    if (spec.empty() || spec == "ADDR_ANY")
    {
        out = { };
        return true;
    }

    if (resolve_interface_by_name(spec, out)) return true;
    return resolve_interface_by_address(spec, out);
}

// Ask the kernel which local IPv4 it would use for the multicast destination,
// then map that address back to an interface name/index. This is used only when
// CCDB_SYNC_ADDRESS_BIND_TO is unset; an explicit setting always wins.
static bool resolve_default_multicast_interface(multicast_interface_t& out)
{
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    sockaddr_in destination { };
    destination.sin_family = AF_INET;
    destination.sin_port = htons(PORT);
    if (::inet_pton(AF_INET, MULTICAST_GROUP, &destination.sin_addr) != 1)
    {
        ::close(fd);
        return false;
    }

    if (::connect(fd, reinterpret_cast<const sockaddr*>(&destination), sizeof(destination)) < 0)
    {
        ::close(fd);
        return false;
    }

    sockaddr_in local { };
    socklen_t local_len = sizeof(local);
    const bool got_local = ::getsockname(fd, reinterpret_cast<sockaddr*>(&local), &local_len) == 0;
    ::close(fd);
    if (!got_local || local.sin_addr.s_addr == htonl(INADDR_ANY)) return false;

    return resolve_interface_by_address(ipv4_to_string(local.sin_addr), out);
}

static bool bind_socket_to_device(const int fd, const multicast_interface_t& interface)
{
    if (interface.any) return true;

    if (::setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE,
        interface.name.c_str(), static_cast<socklen_t>(interface.name.size() + 1)) < 0)
    {
        return false;
    }
    return true;
}

std::size_t general_info_pulling::message_key_hash_t::operator()(const message_key_t& key) const noexcept
{
    const auto h1 = std::hash<std::uint64_t>{}(key.sender_node_id);
    const auto h2 = std::hash<std::uint64_t>{}(key.message_id);
    return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
}

void general_info_pulling::write_u16(std::vector<std::uint8_t>& out, const std::size_t offset,
    const std::uint16_t value)
{
    out[offset] = static_cast<std::uint8_t>(value >> 8);
    out[offset + 1] = static_cast<std::uint8_t>(value);
}

void general_info_pulling::write_u32(std::vector<std::uint8_t>& out, const std::size_t offset,
    const std::uint32_t value)
{
    out[offset] = static_cast<std::uint8_t>(value >> 24);
    out[offset + 1] = static_cast<std::uint8_t>(value >> 16);
    out[offset + 2] = static_cast<std::uint8_t>(value >> 8);
    out[offset + 3] = static_cast<std::uint8_t>(value);
}

void general_info_pulling::write_u64(std::vector<std::uint8_t>& out, const std::size_t offset,
    const std::uint64_t value)
{
    for (std::size_t i = 0; i < 8; ++i) {
        out[offset + i] = static_cast<std::uint8_t>(value >> ((7 - i) * 8));
    }
}

std::uint16_t general_info_pulling::read_u16(const std::span<const std::uint8_t> in, const std::size_t offset)
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(in[offset]) << 8) |
        static_cast<std::uint16_t>(in[offset + 1]));
}

std::uint32_t general_info_pulling::read_u32(const std::span<const std::uint8_t> in, const std::size_t offset)
{
    return (static_cast<std::uint32_t>(in[offset]) << 24) |
        (static_cast<std::uint32_t>(in[offset + 1]) << 16) |
        (static_cast<std::uint32_t>(in[offset + 2]) << 8) |
        static_cast<std::uint32_t>(in[offset + 3]);
}

std::uint64_t general_info_pulling::read_u64(const std::span<const std::uint8_t> in, const std::size_t offset)
{
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        value = (value << 8) | in[offset + i];
    }
    return value;
}

std::uint32_t general_info_pulling::crc32(const std::span<const std::uint8_t> bytes)
{
    std::uint32_t crc = 0xffffffffu;
    for (const std::uint8_t byte : bytes)
    {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit)
        {
            const std::uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xedb88320u & mask);
        }
    }
    return ~crc;
}

std::uint64_t general_info_pulling::random_nonzero_u64()
{
    static thread_local std::mt19937_64 rng([] {
        std::random_device rd;
        std::seed_seq seed {
            rd(), rd(), rd(), rd(),
            static_cast<unsigned int>(::getpid()),
            static_cast<unsigned int>(std::chrono::steady_clock::now().time_since_epoch().count())
        };
        return std::mt19937_64(seed);
    }());

    std::uint64_t value = 0;
    while (value == 0) value = rng();
    return value;
}

std::vector<std::uint8_t> general_info_pulling::serialize_packet(const packet_type_t type,
    const std::uint64_t message_id, const std::span<const std::uint8_t> payload)
{
    if (node_id_.load() == 0) return { };

    if (type == packet_type_t::data)
    {
        if (payload.size() != sizeof(notifications_t) || message_id == 0) return { };
    }
    else
    {
        if (type == packet_type_t::hello) {
            if (payload.empty() || payload.size() > 1024) return { };
        } else if (!payload.empty()) return { };
        if (type == packet_type_t::ack && message_id == 0) return { };
        if (type != packet_type_t::ack && message_id != 0) return { };
    }

    std::vector<std::uint8_t> wire(protocol_header_size_ + payload.size(), 0);
    write_u32(wire, 0, protocol_magic_);
    wire[4] = protocol_version_;
    wire[5] = static_cast<std::uint8_t>(type);
    write_u16(wire, 6, 0); // flags
    write_u64(wire, 8, node_id_.load());
    write_u64(wire, 16, message_id);
    write_u16(wire, 24, static_cast<std::uint16_t>(payload.size()));
    write_u16(wire, 26, 0); // reserved
    write_u32(wire, 28, payload.empty() ? 0u : crc32(payload));
    std::copy(payload.begin(), payload.end(), wire.begin() + static_cast<std::ptrdiff_t>(protocol_header_size_));
    return wire;
}

bool general_info_pulling::parse_packet(const std::span<const std::uint8_t> wire, decoded_packet_t& out)
{
    if (wire.size() < protocol_header_size_) return false;
    if (read_u32(wire, 0) != protocol_magic_) return false;
    if (wire[4] != protocol_version_) return false;
    if (read_u16(wire, 6) != 0 || read_u16(wire, 26) != 0) return false;

    const auto raw_type = wire[5];
    if (raw_type < static_cast<std::uint8_t>(packet_type_t::discover) ||
        raw_type > static_cast<std::uint8_t>(packet_type_t::bye)) return false;

    const auto type = static_cast<packet_type_t>(raw_type);
    const auto sender_node_id = read_u64(wire, 8);
    const auto message_id = read_u64(wire, 16);
    const auto payload_size = read_u16(wire, 24);
    const auto expected_crc = read_u32(wire, 28);

    if (sender_node_id == 0) return false;
    if (wire.size() != protocol_header_size_ + payload_size) return false;

    if (type == packet_type_t::data)
    {
        if (payload_size != sizeof(notifications_t) || message_id == 0) return false;
    }
    else
    {
        if (type == packet_type_t::hello) {
            if (payload_size == 0 || payload_size > 1024) return false;
        } else if (payload_size != 0) return false;
        if (type == packet_type_t::ack) {
            if (message_id == 0) return false;
        } else if (message_id != 0) {
            return false;
        }
    }

    const auto payload = wire.subspan(protocol_header_size_, payload_size);
    if ((payload.empty() && expected_crc != 0) ||
        (!payload.empty() && expected_crc != crc32(payload))) return false;

    out = { };
    out.type = type;
    out.flags = 0;
    out.sender_node_id = sender_node_id;
    out.message_id = message_id;
    out.payload.assign(payload.begin(), payload.end());
    return true;
}

bool general_info_pulling::open_protocol_sockets()
{
    std::lock_guard send_lock(network_send_mtx_);
    close_protocol_sockets_unlocked();
    if (!multicast_interface_config_valid)
    {
        const nlohmann::json json = {
            {"type", "error"},
            {"payload", "CCDB UDP group synchronization disabled: invalid CCDB_SYNC_ADDRESS_BIND_TO."}
        };
        update_from_logs(json.dump());
        return false;
    }

    multicast_fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (multicast_fd_ < 0)
    {
        const nlohmann::json json = {
            {"type", "error"},
            {"payload", "socket(multicast): " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        return false;
    }

    const int reuse = 1;
    if (::setsockopt(multicast_fd_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "setsockopt(SO_REUSEADDR): " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }

    // Device binding is socket initialization state. Configure it once here;
    // never re-apply SO_BINDTODEVICE while serializing or sending packets.
    if (!bind_socket_to_device(multicast_fd_, multicast_interface)) {
        close_protocol_sockets_unlocked();
        return false;
    }

#ifdef IP_MULTICAST_ALL
    // Only deliver multicast groups explicitly joined by this socket.
    constexpr int multicast_all = 0;
    if (::setsockopt(multicast_fd_, IPPROTO_IP, IP_MULTICAST_ALL,
        &multicast_all, sizeof(multicast_all)) < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "IP_MULTICAST_ALL: " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }
#endif

    sockaddr_in local { };
    local.sin_family = AF_INET;
    local.sin_port = htons(PORT);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(multicast_fd_, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "bind(multicast): " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }

    ip_mreqn membership { };
    if (::inet_pton(AF_INET, MULTICAST_GROUP, &membership.imr_multiaddr) != 1)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "Invalid multicast address" }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }
    membership.imr_address = multicast_interface.any
        ? in_addr { .s_addr = htonl(INADDR_ANY) }
        : multicast_interface.address;
    membership.imr_ifindex = multicast_interface.any
        ? 0
        : static_cast<int>(multicast_interface.ifindex);

    if (::setsockopt(multicast_fd_, IPPROTO_IP, IP_ADD_MEMBERSHIP,
        &membership, sizeof(membership)) < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "IP_ADD_MEMBERSHIP: " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }

    tx_fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (tx_fd_ < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "socket(tx): " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }

    if (!bind_socket_to_device(tx_fd_, multicast_interface)) {
        close_protocol_sockets_unlocked();
        return false;
    }

    sockaddr_in tx_local { };
    tx_local.sin_family = AF_INET;
    tx_local.sin_port = htons(0);
    tx_local.sin_addr = multicast_interface.any
        ? in_addr { .s_addr = htonl(INADDR_ANY) }
        : multicast_interface.address;
    if (::bind(tx_fd_, reinterpret_cast<sockaddr*>(&tx_local), sizeof(tx_local)) < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "bind(tx): " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }

    if (!multicast_interface.any)
    {
        ip_mreqn outgoing { };
        outgoing.imr_address = multicast_interface.address;
        outgoing.imr_ifindex = static_cast<int>(multicast_interface.ifindex);
        if (::setsockopt(tx_fd_, IPPROTO_IP, IP_MULTICAST_IF, &outgoing, sizeof(outgoing)) < 0)
        {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "IP_MULTICAST_IF: " + std::string(strerror(errno)) }
            };
            update_from_logs(json.dump());
            close_protocol_sockets_unlocked();
            return false;
        }
    }

    const unsigned char ttl = 1;
    const unsigned char loop = 1;
    if (::setsockopt(tx_fd_, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl)) < 0 ||
        ::setsockopt(tx_fd_, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop)) < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "multicast tx options: " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }

    auto make_nonblocking = [](const int fd) -> bool {
        const int flags = ::fcntl(fd, F_GETFL, 0);
        return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
    };
    if (!make_nonblocking(multicast_fd_) || !make_nonblocking(tx_fd_))
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "fcntl(O_NONBLOCK): " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }

    sockaddr_in actual_tx { };
    socklen_t actual_tx_len = sizeof(actual_tx);
    if (::getsockname(tx_fd_, reinterpret_cast<sockaddr*>(&actual_tx), &actual_tx_len) < 0)
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload", "getsockname(tx): " + std::string(strerror(errno)) }
        };
        update_from_logs(json.dump());
        close_protocol_sockets_unlocked();
        return false;
    }
    tx_port_ = ntohs(actual_tx.sin_port);

    if (multicast_interface.any)
    {
        const nlohmann::json json =
        {
            {"type", "info"},
            {"payload", "CCDB multicast interface: ADDR_ANY, tx-port=" + std::to_string(tx_port_) }
        };
        update_from_logs(json.dump());
    } else {
        const nlohmann::json json =
        {
            {"type", "info"},
            {"payload", "CCDB multicast interface: " + multicast_interface.name + " ("
                + ipv4_to_string(multicast_interface.address) + ", ifindex="
                + std::to_string(multicast_interface.ifindex) + "), tx-port=" + std::to_string(tx_port_) }
        };
        update_from_logs(json.dump());
    }

    return true;
}

void general_info_pulling::close_protocol_sockets()
{
    std::lock_guard send_lock(network_send_mtx_);
    close_protocol_sockets_unlocked();
}

void general_info_pulling::close_protocol_sockets_unlocked()
{
    if (multicast_fd_ >= 0)
    {
        ip_mreqn membership { };
        if (::inet_pton(AF_INET, MULTICAST_GROUP, &membership.imr_multiaddr) == 1) {
            membership.imr_address = multicast_interface.any
                ? in_addr { .s_addr = htonl(INADDR_ANY) }
                : multicast_interface.address;
            membership.imr_ifindex = multicast_interface.any
                ? 0
                : static_cast<int>(multicast_interface.ifindex);
            (void)::setsockopt(multicast_fd_, IPPROTO_IP, IP_DROP_MEMBERSHIP,
                &membership, sizeof(membership));
        }
        ::close(multicast_fd_);
        multicast_fd_ = -1;
    }

    if (tx_fd_ >= 0) {
        ::close(tx_fd_);
        tx_fd_ = -1;
    }
    tx_port_ = 0;
}

bool general_info_pulling::send_multicast_packet(const packet_type_t type, const std::uint64_t message_id,
    const std::span<const std::uint8_t> payload)
{
    const auto hello = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(client_public_key_.data()), client_public_key_.size());
    const auto wire = serialize_packet(type, message_id, type == packet_type_t::hello ? hello : payload);
    if (wire.empty()) return false;

    sockaddr_in destination { };
    destination.sin_family = AF_INET;
    destination.sin_port = htons(PORT);
    if (::inet_pton(AF_INET, MULTICAST_GROUP, &destination.sin_addr) != 1) return false;

    std::lock_guard lock(network_send_mtx_);
    if (tx_fd_ < 0) return false;
    const auto n = ::sendto(tx_fd_, wire.data(), wire.size(), 0,
        reinterpret_cast<const sockaddr*>(&destination), sizeof(destination));
    if (n != static_cast<ssize_t>(wire.size()))
    {
        if (n < 0)
        {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "sendto(multicast): " + std::string(strerror(errno))}
            };
            update_from_logs(json.dump());
        }
        else
        {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "sendto(multicast): short UDP send, errno=" + std::string(strerror(errno))}
            };
            update_from_logs(json.dump());
        }
        return false;
    }
    return true;
}

bool general_info_pulling::send_unicast_packet(const sockaddr_in& destination, const packet_type_t type,
    const std::uint64_t message_id)
{
    const auto wire = serialize_packet(type, message_id, { });
    if (wire.empty()) return false;

    std::lock_guard lock(network_send_mtx_);
    if (tx_fd_ < 0) return false;
    const auto n = ::sendto(tx_fd_, wire.data(), wire.size(), 0,
        reinterpret_cast<const sockaddr*>(&destination), sizeof(destination));
    if (n != static_cast<ssize_t>(wire.size()))
    {
        if (n < 0)
        {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "sendto(unicast): " + std::string(strerror(errno))}
            };
            update_from_logs(json.dump());
        }
        else
        {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "sendto(unicast): short UDP send, errno=" + std::string(strerror(errno))}
            };
            update_from_logs(json.dump());
        }
        return false;
    }
    return true;
}

void general_info_pulling::refresh_peer(const std::uint64_t peer_id, const sockaddr_in& endpoint)
{
    if (peer_id == 0 || peer_id == node_id_.load()) return;
    std::lock_guard lock(peer_mtx_);
    auto& peer = peers_[peer_id];
    peer.endpoint = endpoint;
    peer.last_seen = std::chrono::steady_clock::now();
}

void general_info_pulling::remove_peer(const std::uint64_t peer_id)
{
    {
        std::lock_guard lock(peer_mtx_);
        peers_.erase(peer_id);
    }

    bool changed = false;
    {
        std::lock_guard lock(pending_mtx_);
        for (auto& pending : pending_sends_ | std::views::values) {
            changed = pending.waiting_for.erase(peer_id) > 0 || changed;
        }
    }
    if (changed) pending_cv_.notify_all();
}

void general_info_pulling::prune_peers()
{
    const auto now = std::chrono::steady_clock::now();
    std::vector<std::uint64_t> expired;
    {
        std::lock_guard lock(peer_mtx_);
        for (auto it = peers_.begin(); it != peers_.end();)
        {
            if (now - it->second.last_seen > peer_timeout_) {
                expired.push_back(it->first);
                it = peers_.erase(it);
            } else {
                ++it;
            }
        }
    }

    if (!expired.empty())
    {
        bool changed = false;
        {
            std::lock_guard lock(pending_mtx_);
            for (auto& pending : pending_sends_ | std::views::values) {
                for (const auto peer_id : expired) changed = pending.waiting_for.erase(peer_id) > 0 || changed;
            }
        }
        if (changed) pending_cv_.notify_all();
    }
}

void general_info_pulling::prune_recent_messages()
{
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(dedup_mtx_);
    for (auto it = recent_messages_.begin(); it != recent_messages_.end();) {
        if (now - it->second > dedup_timeout_) it = recent_messages_.erase(it);
        else ++it;
    }
}

bool general_info_pulling::mark_message_first_seen(const std::uint64_t sender_node_id,
    const std::uint64_t message_id)
{
    const auto now = std::chrono::steady_clock::now();
    const message_key_t key { sender_node_id, message_id };
    std::lock_guard lock(dedup_mtx_);

    for (auto it = recent_messages_.begin(); it != recent_messages_.end();) {
        if (now - it->second > dedup_timeout_) it = recent_messages_.erase(it);
        else ++it;
    }

    const auto [_, inserted] = recent_messages_.emplace(key, now);
    return inserted;
}

void general_info_pulling::regenerate_node_identity()
{
    const auto previous = node_id_.load();
    std::uint64_t next = previous;
    while (next == 0 || next == previous) next = random_nonzero_u64();
    node_id_.store(next);
}

std::unordered_set<std::uint64_t> general_info_pulling::snapshot_peer_ids()
{
    prune_peers();
    std::unordered_set<std::uint64_t> result;
    std::lock_guard lock(peer_mtx_);
    result.reserve(peers_.size());
    for (const auto& [peer_id, peer] : peers_)
        if (!peer.public_key_hash.empty()) result.insert(peer_id);
    return result;
}

std::uint64_t general_info_pulling::next_message_id()
{
    auto value = message_counter_.fetch_add(1) + 1;
    if (value == 0) value = message_counter_.fetch_add(1) + 1;
    return value;
}

void general_info_pulling::handle_packet(const decoded_packet_t& packet, const sockaddr_in& source)
{
    const auto local_id = node_id_.load();
    if (packet.sender_node_id == local_id)
    {
        // Multicast loopback of our own packet has the same ephemeral source port.
        if (ntohs(source.sin_port) == tx_port_) return;

        // Only an accepted HELLO can establish a genuine node-ID collision.
        // An unknown BYE (or forged DATA) must not provoke a HELLO.
        if (packet.type != packet_type_t::hello) return;
        try {
            const std::string key(packet.payload.begin(), packet.payload.end());
            if (!acceptable_clients().contains(public_key_hash(key))) return;
        } catch (const std::exception&) { return; }
        regenerate_node_identity();
        (void)send_multicast_packet(packet_type_t::hello);
    }

    if (packet.sender_node_id == node_id_.load()) return;

    switch (packet.type)
    {
        case packet_type_t::discover:
        {
            // DISCOVER has no identity. Wait for a trusted HELLO before replying.
            break;
        }
        case packet_type_t::hello:
            try {
                const std::string key(packet.payload.begin(), packet.payload.end());
                const auto hash = public_key_hash(key);
                if (!acceptable_clients().contains(hash)) { remove_peer(packet.sender_node_id); break; }
                refresh_peer(packet.sender_node_id, source);
                {
                    std::lock_guard lock(peer_mtx_);
                    auto& peer = peers_[packet.sender_node_id];
                    if (peer.public_key_hash != hash) {
                        pending_client_hello_.store(true);
                        // Respond promptly, but only once when this trusted peer is new.
                        static thread_local std::mt19937 rng(std::random_device{}());
                        std::uniform_int_distribution<int> jitter_ms(5, 30);
                        const auto due = std::chrono::steady_clock::now() + std::chrono::milliseconds(jitter_ms(rng));
                        if (scheduled_hello_ == std::chrono::steady_clock::time_point { } || due < scheduled_hello_)
                            scheduled_hello_ = due;
                    }
                    peer.public_key = key;
                    peer.public_key_hash = hash;
                }
            } catch (const std::exception&) { /* Invalid public key; do not stop the receiver. */ }
            break;

        case packet_type_t::bye:
            { std::lock_guard lock(peer_mtx_);
              if (!peers_.contains(packet.sender_node_id) || peers_.at(packet.sender_node_id).public_key_hash.empty()) break; }
            remove_peer(packet.sender_node_id);
            break;

        case packet_type_t::ack:
        {
            { std::lock_guard lock(peer_mtx_);
              if (!peers_.contains(packet.sender_node_id) || peers_.at(packet.sender_node_id).public_key_hash.empty()) break; }
            refresh_peer(packet.sender_node_id, source);
            bool changed = false;
            {
                std::lock_guard lock(pending_mtx_);
                if (const auto it = pending_sends_.find(packet.message_id); it != pending_sends_.end()) {
                    changed = it->second.waiting_for.erase(packet.sender_node_id) > 0;
                }
            }
            if (changed) pending_cv_.notify_all();
            break;
        }

        case packet_type_t::data:
        {
            const auto accepted = acceptable_clients();
            bool recognized = false;
            { std::lock_guard lock(peer_mtx_);
              if (const auto it = peers_.find(packet.sender_node_id); it != peers_.end())
                  recognized = accepted.contains(it->second.public_key_hash); }
            if (!recognized) {
                // ACK receipt without accepting or delivering the message. This keeps
                // a rejecting peer from delaying delivery to other trusted peers.
                (void)send_unicast_packet(source, packet_type_t::ack, packet.message_id);
                break;
            }
            refresh_peer(packet.sender_node_id, source);
            const bool first_seen = mark_message_first_seen(packet.sender_node_id, packet.message_id);
            if (first_seen)
            {
                notifications_t decoded { };
                std::memcpy(&decoded, packet.payload.data(), sizeof(decoded));
                notifications.push(decoded);
            }

            // Duplicate DATA is deliberately ACKed again, but never delivered twice.
            (void)send_unicast_packet(source, packet_type_t::ack, packet.message_id);
            break;
        }
    }
}

void general_info_pulling::receive_ready_datagram(const int fd)
{
    std::array<std::uint8_t, 2048> buffer { };
    iovec iov { buffer.data(), buffer.size() };
    sockaddr_in source { };
    msghdr message { };
    message.msg_name = &source;
    message.msg_namelen = sizeof(source);
    message.msg_iov = &iov;
    message.msg_iovlen = 1;

    ssize_t n;
    do {
        n = ::recvmsg(fd, &message, 0);
    } while (n < 0 && errno == EINTR);

    if (n < 0)
    {
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != ECONNREFUSED)
        {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "recvmsg: " + std::string(strerror(errno))}
            };
            update_from_logs(json.dump());
        }
        return;
    }

    if ((message.msg_flags & MSG_TRUNC) != 0) return;
    if (message.msg_namelen < sizeof(sockaddr_in) || source.sin_family != AF_INET) return;

    decoded_packet_t packet { };
    const auto bytes = std::span<const std::uint8_t>(buffer.data(), static_cast<std::size_t>(n));
    if (!parse_packet(bytes, packet)) return;
    handle_packet(packet, source);
}

void general_info_pulling::network_receiver_loop()
{
    auto next_hello = std::chrono::steady_clock::now() + hello_interval_;
    auto next_housekeeping = std::chrono::steady_clock::now() + std::chrono::seconds(1);

    while (keep_pull_continuous_updates.load() && !force_quit.load())
    {
        pollfd fds[2] = {
            { multicast_fd_, POLLIN, 0 },
            { tx_fd_, POLLIN, 0 },
        };

        const int result = ::poll(fds, 2, 100);
        if (result < 0)
        {
            if (errno == EINTR) continue;
            if (keep_pull_continuous_updates.load())
            {
                const nlohmann::json json =
                {
                    {"type", "error"},
                    {"payload", "poll(group): " + std::string(strerror(errno))}
                };
                update_from_logs(json.dump());
            }
            break;
        }

        if (result > 0)
        {
            if ((fds[0].revents & (POLLIN | POLLERR)) != 0) receive_ready_datagram(multicast_fd_);
            if ((fds[1].revents & (POLLIN | POLLERR)) != 0) receive_ready_datagram(tx_fd_);
            if ((fds[0].revents & POLLNVAL) != 0 || (fds[1].revents & POLLNVAL) != 0) break;
        }

        const auto now = std::chrono::steady_clock::now();
        if (scheduled_hello_ != std::chrono::steady_clock::time_point { } && now >= scheduled_hello_)
        {
            (void)send_multicast_packet(packet_type_t::hello);
            scheduled_hello_ = { };
        }

        if (now >= next_hello)
        {
            (void)send_multicast_packet(packet_type_t::hello);
            next_hello = now + hello_interval_;
        }

        if (now >= next_housekeeping)
        {
            prune_peers();
            prune_recent_messages();
            next_housekeeping = now + std::chrono::seconds(1);
        }
    }
}

void general_info_pulling::notify_all(const notifications_t& msg)
{
    static_assert(sizeof(notifications_t) == 255, "Unexpected notification wire size");
    std::unique_lock send_lock(notification_send_mtx_);
    if (!keep_pull_continuous_updates.load() || force_quit.load()) return;

    const auto message_id = next_message_id();
    const auto* payload_ptr = reinterpret_cast<const std::uint8_t*>(&msg);
    const auto payload = std::span<const std::uint8_t>(payload_ptr, sizeof(msg));
    const auto peers = snapshot_peer_ids();

    if (!peers.empty())
    {
        std::lock_guard lock(pending_mtx_);
        pending_sends_[message_id] = pending_send_t { peers };
    }

    static thread_local std::mt19937 jitter_rng(std::random_device{}());
    for (std::size_t attempt = 0; attempt <= max_retries_; ++attempt)
    {
        if (!keep_pull_continuous_updates.load() || force_quit.load()) break;
        (void)send_multicast_packet(packet_type_t::data, message_id, payload);

        if (peers.empty()) break;

        const auto factor = static_cast<std::int64_t>(1ULL << std::min<std::size_t>(attempt, 3));
        auto delay = retry_base_delay_ * factor;
        if (delay > std::chrono::milliseconds(600)) delay = std::chrono::milliseconds(600);
        std::uniform_int_distribution<int> jitter(0, std::max(1, static_cast<int>(delay.count() / 5)));
        delay += std::chrono::milliseconds(jitter(jitter_rng));

        std::unique_lock pending_lock(pending_mtx_);
        const bool complete_or_stopped = pending_cv_.wait_for(pending_lock, delay, [&] {
            if (!keep_pull_continuous_updates.load() || force_quit.load()) return true;
            const auto it = pending_sends_.find(message_id);
            return it == pending_sends_.end() || it->second.waiting_for.empty();
        });

        if (complete_or_stopped) break;
    }

    {
        std::lock_guard lock(pending_mtx_);
        pending_sends_.erase(message_id);
    }
}

#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__

general_info_pulling::general_info_pulling(const std::string& url, const std::string& token,
    const std::function<std::vector < std::vector < std::string > >()> & get_buffered_logs_):
backend_client(url, token), get_buffered_logs(get_buffered_logs_)
{
#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
    load_or_create_client_keys();
    const auto CCDB_SYNC_ADDRESS_BIND_TO = ccdb::utils::getenv("CCDB_SYNC_ADDRESS_BIND_TO");

    if (CCDB_SYNC_ADDRESS_BIND_TO.empty())
    {
        if (!resolve_default_multicast_interface(multicast_interface))
        {
            // Preserve a usable fallback if the host has no route to the multicast group yet.
            multicast_interface = { };
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "Cannot auto-detect the multicast interface; falling back to ADDR_ANY. "
                                "Set CCDB_SYNC_ADDRESS_BIND_TO=<ifname|IPv4> to force an interface."}
            };
            update_from_logs(json.dump());
        }
    }
    else
    {
        multicast_interface_config_valid = resolve_interface_spec(
            CCDB_SYNC_ADDRESS_BIND_TO, multicast_interface);
        if (!multicast_interface_config_valid)
        {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload", "Invalid CCDB_SYNC_ADDRESS_BIND_TO=" + std::string(CCDB_SYNC_ADDRESS_BIND_TO) +
                            ". Expected ADDR_ANY, a local interface name (for example eth0), "
                            "or a local IPv4 address.\n"}
            };
            update_from_logs(json.dump());
        }
    }

    if (multicast_interface_config_valid)
    {
        if (multicast_interface.any)
        {
            const nlohmann::json json =
            {
                {"type", "info"},
                {"payload", "CCDB_SYNC_ADDRESS_BIND_TO=ADDR_ANY"}
            };
            update_from_logs(json.dump());
        }
        else
        {
            const nlohmann::json json =
            {
                {"type", "info"},
                {"payload", "CCDB_SYNC_ADDRESS_BIND_TO=" + multicast_interface.name + " ("
                                + ipv4_to_string(multicast_interface.address) + ", ifindex="
                                + std::to_string(multicast_interface.ifindex) + ")" }
            };
            update_from_logs(json.dump());
        }
    }

#endif
}

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
void general_info_pulling::start_multicast_watcher()
{
    if (ccdb_multicast_watcher.joinable()) return;
    ccdb_multicast_watcher = std::jthread([this]
    {
        while (alive)
        {
            try
            {
                if (const auto str = receiveNotification(); !str.empty())
                {
                    if (const nlohmann::json json = decrypt_notification(json::parse(str));
                        json.contains("payload") && json.contains("backend")
                        && json["backend"] == ccdb::utils::sha256sum(backend_client_ref.backend_address + ":" + backend_client_ref.token))
                    {
                        if (const auto payload = std::string(json["payload"]);
                            payload == switch_log_level)
                        {
                            switch_loglevel(json);
                        }
                        else if (payload == ::generic_messages) {
                            generic_messages(json);
                        } else if (payload == log_content_sync) {
                            log_synchronization_notification(json);
                        }
                    }
                }

                if (!alive) break;
                if (pending_client_hello_.exchange(false) && keep_pull_continuous_updates.load())
                    broadcast(GENERIC_MESSAGE_HELLO, client_hello);

                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            catch (std::exception & e)
            {
                nlohmann::json log = {
                    {"type", "error"},
                    {"payload", e.what()},
                };
                update_from_logs(log.dump());
            }
        }
    });
}
#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__

general_info_pulling::~general_info_pulling()
{
#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
    alive.store(false, std::memory_order_release);
    if (ccdb_multicast_watcher.joinable()) {
        notifications.push({});
        ccdb_multicast_watcher.join();
    }
#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__
    stop_continuous_updates();
}

void general_info_pulling::update_from_traffic(const std::string& info)
{
    try {
        json data = json::parse(info);
        current_upload_speed = static_cast<uint64_t>(data["up"]);
        current_download_speed = static_cast<uint64_t>(data["down"]);
    } catch (std::exception &) {
        // force_quit = true;
    }
}

#ifdef __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
static const auto TIMEOUT_RESOLVED = ccdb::utils::getenv("CCDB_RESOLVED_TIMEOUT");
#endif // __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__

void general_info_pulling::update_from_connections(const std::string& info)
{
    try {
#ifdef __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
        bool map_empty = false;
        {
            std::lock_guard map_lock(connection_map_mutex);
            map_empty = connection_map.empty();
        }
#endif //__YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__

        json data;
        data = json::parse(info);
        total_downloaded_bytes = static_cast<uint64_t>(data["downloadTotal"]);
        total_uploaded_bytes = static_cast<uint64_t>(data["uploadTotal"]);
        tsl::hopscotch_map < std::string, connection_t > new_connection_map;
#ifdef __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
        int skip_current_lookup = 0;
#endif //__YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
        for (const auto& connection : data["connections"])
        {
            const std::string id = connection["id"];
            const auto network_type = std::string(connection["metadata"]["network"])
                + "/" + std::string(connection["metadata"]["dnsMode"]);
            const auto sniffHost = std::string(connection["metadata"]["sniffHost"]);
            const auto host = sniffHost.empty() ? std::string(connection["metadata"]["host"]) : sniffHost;
            auto dest = std::string(connection["metadata"]["destinationIP"]);
            if (const auto remoteIP = std::string(connection["metadata"]["remoteDestination"]);
                dest.empty() && remoteIP != "127.0.0.1") { dest = remoteIP; }
            const auto dest_port = std::string(connection["metadata"]["destinationPort"]);
            connection_t conn = { };
            conn.host = std::string(host.empty() ? dest : host) + ":" + dest_port;
            conn.src = std::string(connection["metadata"]["sourceIP"]) + ":" + std::string(connection["metadata"]["sourcePort"]);
#ifdef __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
            if (ccdb::g_geoipdata != nullptr && !map_empty)
            {
                std::vector<std::string> resolved;
                if (const thread_local std::regex r0(R"(^(?:(?:[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?\.)+[a-zA-Z](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?|[a-zA-Z][a-zA-Z0-9-]*)$)");
                    !host.empty() && std::regex_match(host, r0)
                    && !g_resolve.get().empty() && !g_how.get().empty())
                {
                    if (auto it = dns_lookup_cache_.find(host); it != dns_lookup_cache_.end()) {
                        resolved = it->second;
                    } else if (skip_current_lookup < 3) {
                        resolved = ccdb::resolve(g_resolve.get(), host, g_how.get(),
                            TIMEOUT_RESOLVED.empty() ? 1 : ccdb::utils::convertToNumber<int>(TIMEOUT_RESOLVED));
                        if (!resolved.empty()) {
                            if (dns_lookup_cache_.size() > 8192) dns_lookup_cache_.clear();
                            dns_lookup_cache_.emplace(host, resolved);
                        }
                        ++skip_current_lookup; // cache hit miss, give up rest of the look ups
                        // this way we maintain a reasonable amount of update speed
                        // the results should be stored inside cache
                    }

                    if (!keep_pull_continuous_updates) break;
                }

                bool found = false;
                auto auto_add = [&](const std::string& mm, const bool sync_mark = false)
                {
                    if (found) return;
                    if (const auto geoloc = ccdb::g_geoipdata->find(mm, "country", "iso_code"); geoloc) {
                        conn.destination = "[" + *geoloc + "] " + (dest == mm ? dest + (sync_mark ? " [SYNC]" : "") : dest + "/" + mm);
                        found = true;
                    } else if (sync_mark && dest == mm) {
                        conn.destination = dest + " [SYNC]";
                    }
                };

                if (const auto it = std::ranges::find(resolved, dest); it != resolved.end() || resolved.empty()) {
                    auto_add(dest, !resolved.empty());
                } else {
                    if (!std::ranges::any_of(resolved, [&](const auto & ip){ auto_add(ip); return found; }))
                        conn.destination = "MISS " + dest + "/" + resolved.front(); // if resolved.empty() it'd be condition above
                }
            }
#endif // __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
            if (conn.destination.empty()) {
                conn.destination = dest;
            }

            conn.processName = connection["metadata"]["process"];
            conn.uploadSpeed = 0;
            conn.downloadSpeed = 0;
            conn.totalUploadedBytes = connection["upload"];
            conn.totalDownloadedBytes = connection["download"];
            // conn.chainName = parseChains(connection["chains"]);
            conn.ruleName = std::string(connection["rule"]) +
                (std::string(connection["rulePayload"]).empty() ? "" : ("(" + std::string(connection["rulePayload"]) + ")"));
            const auto specialProxy = std::string(connection["metadata"]["specialProxy"]);
            const auto providerChains_vec = connection["providerChains"];
            std::vector < std::string > providerChains = { providerChains_vec.begin(), providerChains_vec.end() };
            std::vector < std::string > chains = connection["chains"];
            int off = 0;
            const bool direct_connection = !chains.empty() && chains.front() == "DIRECT";
            if (providerChains.size() != chains.size()) throw std::runtime_error("Backend BUG");
            std::ranges::for_each(providerChains, [&](const std::string & c) { if (!c.empty()) chains[off] = chains[off] + "(" + c + ")"; ++off; });
            conn.chainName = parseChains(chains);
            if (conn.ruleName.empty()) conn.ruleName = specialProxy.empty() ? "" : "SpecialProxy(" + specialProxy + ")";
            conn.networkType = std::string(connection["metadata"]["type"]) +
                (network_type.empty() ? "" : "(" + network_type + ")");
            const auto cur_time_sec = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            const auto timepoint_established_str = std::string(connection["start"]);
            const auto timepoint_established_sec = ccdb::utils::get_time(timepoint_established_str);
            conn.timeElapsedSinceConnectionEstablished = cur_time_sec > timepoint_established_sec ?
                cur_time_sec - timepoint_established_sec : timepoint_established_sec - cur_time_sec; // wtf
            const auto now = std::chrono::high_resolution_clock::now();
            conn.timeLastPulled = now;
            conn.metadata.connectionID = id;
            conn.metadata.raw_json = connection.dump();

            // TODO: inaccurate
            if (auto previous = connection_map.find(id); previous != connection_map.end())
            {
                const auto last_pull = previous->second.timeLastPulled;
                const auto duration = now - last_pull;
                const auto duration_in_milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
                const auto uploaded_during_pull = conn.totalUploadedBytes - previous->second.totalUploadedBytes;
                const auto download_during_pull = conn.totalDownloadedBytes - previous->second.totalDownloadedBytes;
                const auto uploaded_bytes_per_second = duration_in_milliseconds == 0 ? 0 : 
                    static_cast<long>(static_cast<double>(uploaded_during_pull) / (static_cast<double>(duration_in_milliseconds) / 1000));
                const auto downloaded_bytes_per_second = duration_in_milliseconds == 0 ? 0 : 
                    static_cast<long>(static_cast<double>(download_during_pull) / (static_cast<double>(duration_in_milliseconds) / 1000));

                conn.uploadSpeed = uploaded_bytes_per_second;
                conn.downloadSpeed = downloaded_bytes_per_second;
                conn.direct_connection = direct_connection;
            }

            new_connection_map[id] = conn;
        }

        std::lock_guard map_lock(connection_map_mutex);
        connection_map = new_connection_map; // update and discard previous
    } catch (std::exception &) {
        // force_quit = true;
    }
}

static std::string get_checksum(const std::vector < std::string > & line)
{
    std::random_device dev;
    std::mt19937 rng(dev());
    std::uniform_int_distribution<std::mt19937::result_type> dist6(0, std::numeric_limits<std::mt19937::result_type>::max());
    std::stringstream ss, res;
    std::ranges::for_each(line, [&ss](const auto & l){ ss << l; });
    const std::string str = ss.str();
    ccdb::utils::CRC64 crc64; crc64.update(reinterpret_cast<const uint8_t *>(str.data()), str.size());
    const auto checksum = crc64.get_checksum()
        ^ static_cast<uint64_t>(dist6(rng)) ^ (static_cast<uint64_t>(dist6(rng)) ^ static_cast<uint64_t>(dist6(rng)));
    res << std::hex << checksum;
    return res.str();
}

void general_info_pulling::update_from_logs(const std::string& info)
{
    try
    {
        json data = json::parse(info);
        std::string type = data["type"];
        const std::string payload = data["payload"];
        std::ranges::transform(type, type.begin(), ::toupper);

        std::lock_guard lock(logs_mutex);
        while (logs.size() >= max_log_size) {
            logs.pop_front();
        }

        std::vector line { ::ccdb::utils::getTimeNow(), type, payload };

        if (const std::string log_location = mihomo_output_log_location.get();
            !log_location.empty())
        {
            // 1. dirname of the path
            // 2. check if dir exists, if not we create them
            if (const std::string dirname = log_location.substr(0, log_location.find_last_of('/'));
                !std::filesystem::exists(dirname))
            {
                std::filesystem::create_directories(dirname);
            }

            // 3. open file, append log
            if (!std::filesystem::exists(log_location)) {
                (void)open(log_location.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0600);
            }

            const auto content = line.front() + ":" + type + " " + payload + "\n";
            Readline::blocked_append_file(log_location, content.c_str(), content.length());
        }

        const auto hash_checksum = get_checksum(line);
        line.emplace_back(hash_checksum);
        logs.emplace_back(line);
    } catch (const std::exception &) {
        // force_quit = true;
    }
}

void general_info_pulling::update_from_memory(const std::string& info)
{
    try
    {
        const auto json = json::parse(info);
        const auto& inuse = json["inuse"];
        current_memory_in_use_by_mihomo.store(inuse, std::memory_order_relaxed);
    } catch (...) { }
}

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
const char * client_hello = "New CCDB client joined the network.";
const char * switch_log_level = "Switch loglevel";
const char * log_content_sync = "log synchronization notification";
const char * generic_messages = "generic messages";

void general_info_pulling::switch_loglevel(const nlohmann::json & json)
{
    const auto loglevel = std::string(json["content"]);
    const nlohmann::json log = {
        {"type", "info"},
        {"payload",
            "Loglevel is changed by a CCDB within the local network! "
            "Restarting CCDB general info puller... (loglevel=" + loglevel + ")"},
    };
    update_from_logs(log.dump());
    stop_continuous_updates();
    start_continuous_updates();
}

void general_info_pulling::generic_messages(const nlohmann::json & json)
{
    const auto message = ccdb::utils::strip_color(std::string(json["content"]));
    const nlohmann::json log = {
        {"type", "info"},
        // remove control codes from online clients
        {"payload", message },
    };

#ifdef __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
    update_from_logs(log.dump());
    if (message == client_hello)
    {
        nlohmann::json sync_json = nlohmann::json::array();
        auto logs = get_logs();
        auto buffers = get_buffered_logs(); // buffers are always reversedco
        logs.insert(logs.begin(), buffers.begin(), buffers.end());
        for ( const auto & c : logs) {
            if (c.size() < 3) continue;
            nlohmann::json sync_log = { c[0], c[1], c[2] }; // only sync time, level, and content
            sync_json.push_back(sync_log.dump());
        }

        broadcast(LOG_CONTENT_SYNC, sync_json.dump());
    }
#endif
}

void general_info_pulling::log_synchronization_notification(const nlohmann::json & json)
{
#ifdef __YES_ENABLE_THE_CCDB_FUCK_AROUND_FEATURES__
    const auto message = nlohmann::json::parse(ccdb::utils::strip_color(std::string(json["content"])));
    std::vector<std::vector<std::string>> new_logs;
    for (const auto & it : message) {
        std::vector<std::string> log;
        for (const auto & ij : nlohmann::json::parse(it.get<std::string>())) {
            log.emplace_back(ij.get<std::string>());
        }
        new_logs.emplace_back(log);
    }

    std::vector<std::string> last_entry;
    {
        std::lock_guard<std::mutex> lock(logs_mutex);
        if (!logs.empty()) last_entry = logs.front();
    }

    if (last_entry.empty()) {
        if (const auto log_ = get_buffered_logs(); !log_.empty()) last_entry = log_.front();
    }

    uint64_t oldest_entry_time = ccdb::utils::get_time(ccdb::utils::getTimeNow());
    if (!last_entry.empty()) {
        oldest_entry_time = ccdb::utils::get_time(last_entry.front());
    }

    std::ranges::reverse(new_logs);
    {
        int log_count = 0;
        std::lock_guard<std::mutex> lock(logs_mutex);
        {
            std::vector <std::string> msg = { ccdb::utils::getTimeNow(), "INFO",
                "-------- Received " + std::to_string(new_logs.size()) + " log " + (new_logs.size() > 1 ? "entries" : "entry") +
                " from the CCDB local synchronization network --------",
            };
            const auto hash = get_checksum(msg);
            msg.emplace_back(hash);
            logs.emplace_front(msg);
        }
        bool begin = false;
        for (auto & log : new_logs) // order: latest to oldest
        {
            if (log.size() < 3) continue;
            if (!begin) {
                if (const auto entry_time = ccdb::utils::get_time(log.front());
                    entry_time > oldest_entry_time) // entry_time newer than oldest_entry_time
                {
                    continue;
                }
            }

            begin = true;
            const auto hash_checksum = get_checksum(log);
            log.emplace_back(hash_checksum);
            logs.emplace_front(log); // the front is older, and should be older
            // auto delete will attempt to remove front, which is, in order
            ++log_count;
        }

        if (log_count > 0)
        {
            std::vector <std::string> msg = { ccdb::utils::getTimeNow(), "INFO",
                "-------- Added " + std::to_string(log_count) + " log " + (log_count > 1 ? "entries" : "entry") +
                " from the CCDB local synchronization network --------",
            };
            const auto hash = get_checksum(msg);
            msg.emplace_back(hash);
            logs.emplace_front(msg);
        }

        // dedup
        std::ranges::sort(logs, [](const auto & a, const auto & b)->bool {
            return a.front() < b.front();
        });
        const auto [beg, end] = std::ranges::unique(logs);
        logs.erase(beg, end);
        log_sync_refreshed = true;
    }
#endif
}
#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__

void general_info_pulling::pull_continuous_updates()
{
    std::condition_variable_any wake;
    std::mutex wait_mutex;
    ccdb::utils::thread_group workers;

    auto make_thread = [&]<typename Func>(Func worker, const std::string & name = "")
    {
        workers.emplace_back([this, &wake, &wait_mutex, worker = std::move(worker), name](const std::stop_token stop_token) mutable
        {
            if (force_quit.load()) return;
            while (!stop_token.stop_requested() && !force_quit.load())
            {
                try
                {
                    worker(stop_token);
                }
                catch (std::exception & e)
                {
                    if (stop_token.stop_requested() || force_quit.load()) break;
                    nlohmann::json json = {
                        { "type", "ERROR" },
                        {"payload", e.what() }
                    };
                    update_from_logs(json.dump());
                    std::unique_lock lock(wait_mutex);
                    wake.wait_for(lock, stop_token, std::chrono::milliseconds(500), [] { return false; });
                }
            }
        });
    };

    make_thread([&](const std::stop_token stop_token)
    {
        backend_client.get_stream_info("/traffic",
                    stop_token,
                    this,
                    &general_info_pulling::update_from_traffic);
    }, "/traffic");

    // /connections puller
    make_thread([&](const std::stop_token stop_token)
    {
        const auto keep_running = [&]() noexcept {
            return !stop_token.stop_requested();
        };

        while (keep_running()) {
            const auto before = std::chrono::steady_clock::now();
            try {
                update_from_connections(generic_get("/connections", stop_token));
            } catch (const std::exception& e) {
                if (stop_token.stop_requested()) break;
                nlohmann::json json = {
                         { "type", "ERROR" },
                         {"payload", e.what() }
                     };
                update_from_logs(json.dump());
            }
            std::unique_lock lock(wait_mutex);
            wake.wait_until(lock, stop_token, before + std::chrono::milliseconds(500), [] { return false; });
        }
    }, "/connections");

    // /logs puller
    make_thread([&](const std::stop_token stop_token)
    {
        const auto configJSON = json::parse(generic_get("/configs", stop_token));
        puller_logLevel.set(std::string(configJSON["log-level"]));
        backend_client.get_stream_info("/logs?&level=" + puller_logLevel.get(),
                                stop_token,
                                this,
                                &general_info_pulling::update_from_logs);
    }, "/logs");

    make_thread([&](const std::stop_token stop_token)
    {
        backend_client.get_stream_info("/memory",
                    stop_token,
                    this,
                    &general_info_pulling::update_from_memory);
    }, "/memory");

    while (keep_pull_continuous_updates.load() && !force_quit.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10l));
    }

    workers.stop_and_join();
}

[[nodiscard]] std::vector < general_info_pulling::connection_t > general_info_pulling::get_active_connections()
{
    std::lock_guard lock(connection_map_mutex);
    const auto copy = connection_map | std::views::values;
    return { copy.begin(), copy.end() };
}

[[nodiscard]] std::vector < std::vector < std::string > > general_info_pulling::get_logs()
{
    std::lock_guard lock(logs_mutex); return { logs.begin(), logs.end() };
}

[[nodiscard]] general_info_pulling::proxy_info_summary_t general_info_pulling::get_proxies_and_latencies_as_pair()
{
    std::lock_guard<std::mutex> lock(proxy_list_mtx);
    auto _group = proxy_groups;
    tsl::hopscotch_map < std::string /* proxy name */, int /* latency in ms */ > _lat;
    for (const auto & [proxy, latency] : proxy_latency)
    {
        _lat[proxy] = latency;
    }

    return { _group, _lat };
}

void general_info_pulling::stop_continuous_updates()
{
    std::unique_lock lifecycle_lock(continuous_updates_mtx_);
    if (!keep_pull_continuous_updates.load()) return;

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
    if (node_id_.load() != 0) {
        (void)send_multicast_packet(packet_type_t::bye);
    }
#endif

    keep_pull_continuous_updates.store(false, std::memory_order_release);
#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
    pending_cv_.notify_all();
#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__

    continuous_update_workers_.stop_and_clear();

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__

    close_protocol_sockets();

    {
        std::lock_guard lock(peer_mtx_);
        peers_.clear();
    }
    {
        std::lock_guard lock(pending_mtx_);
        pending_sends_.clear();
    }
    {
        std::lock_guard lock(dedup_mtx_);
        recent_messages_.clear();
    }
#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__
}

void general_info_pulling::start_continuous_updates()
{
    std::unique_lock lifecycle_lock(continuous_updates_mtx_);
    if (
#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
        !alive.load(std::memory_order_acquire) ||
#endif
        keep_pull_continuous_updates.exchange(true)) return;

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
    start_multicast_watcher();
#endif
    continuous_update_workers_.emplace_back([this]
    {
        try {
            pull_continuous_updates();
        } catch (broken_connection_this_force_quit &) {
            force_quit = true;
        }
        catch (const std::exception &) {
        }
    });

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__
    regenerate_node_identity();
    message_counter_.store(random_nonzero_u64());

    if (!open_protocol_sockets())
    {
        const nlohmann::json json =
        {
            {"type", "error"},
            {"payload",  "CCDB UDP group synchronization disabled because sockets could not be initialized."}
        };
        update_from_logs(json.dump());
        return;
    }

    continuous_update_workers_.emplace_back([this]
    {
        try {
            network_receiver_loop();
        } catch (const std::exception& e) {
            const nlohmann::json json =
            {
                {"type", "error"},
                {"payload",  "Group receiver: " + std::string(e.what()) },
            };
            update_from_logs(json.dump());
        }
    });

    (void)send_multicast_packet(packet_type_t::hello);
#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__
}

nlohmann::json general_info_pulling::update_proxy_list()
{
    const std::vector<std::string> ignored_proxies = { "COMPATIBLE", "PASS", "REJECT", "REJECT-DROP", "PASS-RULE" };
    const std::string proxies = generic_get("/proxies");
    nlohmann::json data;
    try
    {
        std::lock_guard lock(proxy_list_mtx);
        proxy_groups.clear();
        proxy_latency.clear();
        proxy_list.clear();

        auto response = json::parse(proxies);
        data = std::move(response.at("proxies"));
        for (const auto & proxy : data)
        {
            std::string string_name(proxy["name"]);
            if (std::ranges::find(ignored_proxies, string_name) != ignored_proxies.end()) {
                // skip ignored words
                continue;
            }

            if (proxy.contains("history") && !proxy["history"].empty() && proxy["history"].front().contains("delay")) {
                const auto latency = proxy["history"].back()["delay"].get<int>();
                proxy_latency[string_name] = (latency > 0 ? latency : -1); // 0 means not valid
            } else {
                proxy_latency[string_name] = -1;
            }

            std::vector < std::string > group_members;
            if (proxy.contains("all"))
            {
                for (const auto & element : proxy["all"]) {
                    group_members.push_back(element);
                }
            } else {
                proxy_info_t p_info = {
                    .type = proxy["type"],
                    .udp = proxy["udp"],
                };
                proxy_list.emplace(string_name, p_info);
                continue; // not a group
            }

            // balancers doesn't have a fixed endpoint, thus lacking "now" in its JSON
            proxy_groups[string_name] = { group_members, proxy.contains("now") ? proxy["now"] : "" };
        }
    }
    catch (const std::exception & e)
    {
        ccdb::utils::print<ccdb::utils::is_error>("Cannot update proxy list: ", e.what(), "\n");
    }
    return data;
}

void general_info_pulling::latency_test(const std::string & url, const int timeout)
{
    tsl::hopscotch_map < std::string, std::atomic_int * > proxy_latency_local;
    {
        std::lock_guard<std::mutex> lock(proxy_list_mtx);
        std::ranges::for_each(proxy_list, [&](const std::pair < std::string, proxy_info_t > & proxy_)
        {
            proxy_latency_local.emplace(proxy_.first, &proxy_latency[proxy_.first]);
        });

        std::ranges::for_each(proxy_groups | std::views::keys, [&](const std::string & proxy_group)
        {
            proxy_latency_local.emplace(proxy_group, &proxy_latency[proxy_group]);
        });
    }

    std::atomic_int progress_counter = 0;
    ccdb::utils::thread_group thread_pool;
    const auto proxies = proxy_latency_local | std::views::keys;
    std::mutex print_mtx_;
    std::ranges::for_each(proxies, [&](const std::string & proxy)
    {
        *proxy_latency_local[proxy] = -1;
        auto * ptr = proxy_latency_local[proxy];
        auto worker = [&](std::string proxy_, const std::string& url_, std::atomic_int * ptr_)->void
        {
            std::string name;
            const std::string proxy_bk = proxy_;
            for (const auto & c : proxy_) {
                if (std::isprint(c)) name += c;
                else break;
            }

            if (force_quit)
            {
                ++progress_counter;
                return;
            }
            ccdb::utils::replace_all(proxy_, " ", "%20");
            try
            {
                const std::string& result = generic_get("/proxies/" + proxy_ + "/delay?url=" + url_ +"&timeout=" + std::to_string(timeout));
                if (const json data = json::parse(result);data.contains("delay")) {
                    *ptr_ = data.at("delay");
                } else {
                    std::lock_guard<std::mutex> lock(print_mtx_);
                    std::string msg(data["message"]);
                    while (!msg.empty() && msg.back() == '\n') msg.pop_back(); // remove multi-nls
                    ccdb::utils::print<ccdb::utils::is_error>("Cannot get latency on ", proxy_bk, ": ", msg, "\n");
                }
            } catch (std::exception & e) {
                std::lock_guard<std::mutex> lock(print_mtx_);
                std::string msg(e.what());
                while (!msg.empty() && msg.back() == '\n') msg.pop_back(); // remove multi-nls
                ccdb::utils::print<ccdb::utils::is_error>("Cannot get latency on ", proxy_bk, ": ", msg, "\n");
                *ptr_ = -1;
            }

            ++progress_counter;
        };

        thread_pool.emplace_back(worker, proxy, url, ptr);
    });

    while (!force_quit && progress_counter < proxies.size())
    {
        const auto ratio = static_cast<double>(progress_counter.load()) / static_cast<double>(proxies.size());
        const auto percentage = ratio * 100;
        const auto progress = static_cast<int>(std::round(percentage));
        ccdb::utils::set_progress_bar(ccdb::utils::SET_PROGRESS, progress);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    ccdb::utils::set_progress_bar(ccdb::utils::SET_PROGRESS, 100);
    ccdb::utils::set_progress_bar(ccdb::utils::CLEAR_PROGRESS_BAR, 0);

    thread_pool.join_all();
}

bool general_info_pulling::change_proxy_using_backend(const std::string & group_name, const std::string & proxy_name)
{
    if (!backend_client.change_proxy(group_name, proxy_name)) {
        return false;
    }

    update_proxy_list();
    return true;
}

std::string general_info_pulling::get_current_mode() const
{
    std::string result = "[ERROR]";
    try
    {
        const std::string configs = generic_get("/configs");
        json data = json::parse(configs);
        result = data["mode"];
    }
    catch (const std::exception & e)
    {
        ccdb::utils::print<ccdb::utils::is_error>("Cannot get mode: ", e.what(), "\n");
    }

    return result;
}

bool general_info_pulling::modify_config_int(const std::string &entry, const uint64_t val) const
{
    const std::string json = "{\"" + entry + "\": " + std::to_string(val) +  "}";
    return modify_config(json);
}

void general_info_pulling::get_memory_pprof(const std::string& name, std::vector<char>& profiles)
{
    int seconds = 15;
    std::string suffix, debug = "?debug=";
    if (name == "profile" || name == "trace")
    {
        if (const auto str = ccdb::utils::getenv("MIHOMO_PPROF_SECONDS"); !str.empty()) {
            seconds = ccdb::utils::convertToNumber<int>(str);
        }

        suffix = "&seconds=" + std::to_string(seconds);
    }

    if (const auto str = ccdb::utils::getenv("MIHOMO_PPROF_DBG"); !str.empty()) {
        debug += str;
    } else {
        debug += '1';
    }

    httplib::Client http_cli(backend_client.backend_address_);
    ccdb::utils::set_ssl_automatically(http_cli, backend_client.backend_address_);
    http_cli.set_decompress(false);
    http_cli.set_read_timeout(seconds + timeout_on_backend_ops_in_seconds, 0);
    const httplib::Headers headers = {
        {"Authorization", "Bearer " + backend_client.token_},
    };

    httplib::Result res;
    auto resp = [&](const char *data, const size_t len)
    {
        profiles.resize(profiles.size() + len);
        std::memcpy(profiles.data() + profiles.size() - len, data, len);
        return true;
    };

    if (!backend_client.token_.empty()) {
        res = http_cli.Get("/debug/pprof/" + name + debug + suffix, headers, resp);
    } else {
        res = http_cli.Get("/debug/pprof/" + name + debug + suffix, resp);
    }

    if (!res) {
        throw std::runtime_error(httplib::to_string(res.error()));
    }
}

std::string general_info_pulling::get_config() const
{
    return generic_get("/configs");
}

std::string general_info_pulling::get_rules() const
{
    return generic_get("/rules");
}

std::string general_info_pulling::get_providerRules() const
{
    return generic_get("/providers/rules");
}

std::string general_info_pulling::generic_post(const std::string & tail) const
{
    const auto res = backend_client.generic_request<false>((mihomo::Method_pathOnly)&httplib::Client::Post, {}, tail);
    if (res->status == 204) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::generic_put(const std::string & tail) const
{
    const auto res = backend_client.generic_request<false>((mihomo::Method_pathOnly)&httplib::Client::Put, {}, tail);
    if (res->status == 204) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::generic_get(const std::string &tail, std::stop_token stop) const
{
    const auto res = backend_client.request_with_stop(stop, (mihomo::DownloadMethod_path_prgrs)&httplib::Client::Get, {}, tail);
    if (res->status == 200) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::generic_delete(const std::string &tail) const
{
    const auto res = backend_client.generic_request((mihomo::DownloadMethod_path_prgrs)&httplib::Client::Delete, {}, tail);
    if (res->status == 204) return res->body;
    throw std::runtime_error(std::to_string(res->status) + ": " + res->body);
}

std::string general_info_pulling::get_version() const
{
    return generic_get("/version");
}

#ifdef __CCDB_ENABLE_LOCAL_MULTICASTING__

void general_info_pulling::sendNotification(const std::vector<uint8_t> & data)
{
    uint64_t pack_num = data.size() / sizeof(notifications_t::body) + (data.size() % sizeof(notifications_t::body) == 0 ? 0 : 1);
    std::random_device dev;
    std::mt19937 rng(dev());
    std::uniform_int_distribution<std::mt19937::result_type> dist6(0, std::numeric_limits<std::mt19937::result_type>::max());
    ccdb::utils::CRC64 crc64; crc64.update(data.data(), data.size());
    const uint64_t packName = crc64.get_checksum() ^ dist6(rng);

    for (uint64_t i = 0; i < pack_num; i++)
    {
        notifications_t PartialNotifications { };
        const uint64_t timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        std::memcpy(&PartialNotifications.header.timestamp, &timestamp, sizeof(timestamp));
        std::memcpy(&PartialNotifications.header.sequence, &i, sizeof(i));
        std::memcpy(&PartialNotifications.header.overall_sequence_size, &pack_num, sizeof(pack_num));
        std::memcpy(&PartialNotifications.header.packName, &packName, sizeof(packName));
        static_assert(
                   sizeof(timestamp) == sizeof(notifications_t::header.timestamp)
                && sizeof(i) == sizeof(notifications_t::header.sequence)
                && sizeof(pack_num) == sizeof(notifications_t::header.overall_sequence_size)
                && sizeof(packName) == sizeof(notifications_t::header.packName),
            "Invalid size");
        const char * data_ = reinterpret_cast<const char *>(data.data()) + i * sizeof(notifications_t::body);
        const auto len = i == pack_num - 1 ? data.size() - i * sizeof(notifications_t::body) :
            sizeof(notifications_t::body);
        PartialNotifications.header.size = static_cast<uint8_t>(len);
        std::memcpy(&PartialNotifications.body, data_, len);
        notify_all(PartialNotifications);
    }
}

void general_info_pulling::receiveNotification(std::vector<uint8_t> & data)
{
    data.clear();
    std::optional<notifications_t> notification;
    while (alive && (notification = notifications.wait_for(1000)) && alive)
    {
        {
            uint64_t packName_cur, pack_cur;
            std::memcpy(&packName_cur, &notification->header.packName, sizeof(packName_cur));
            std::memcpy(&pack_cur, &notification->header.sequence, sizeof(pack_cur));
            auto & map = SessionNotifications[packName_cur];
            map.emplace(pack_cur, *notification);

            if (puller_logLevel.get() == "debug")
            {
                uint64_t overall_size;
                std::memcpy(&overall_size, &notification->header.overall_sequence_size, sizeof(overall_size));
                const double pct = static_cast<double>(map.size()) / static_cast<double>(overall_size);
                auto & last_bucket = buckets[packName_cur];
                if (const int bucket = static_cast<int>(pct * 10);
                    last_bucket != bucket)
                {
                    const nlohmann::json json =
                    {
                        {"type", "debug"},
                        {"payload", ccdb::utils::sprint("Sync pack ", std::hex, packName_cur, ", #", std::dec,
                            map.size(), " of ", std::dec, overall_size, ", ",
                            static_cast<double>(map.size()) / static_cast<double>(overall_size) * 100, "%")
                        }
                    };

                    update_from_logs(json.dump());
                    last_bucket = bucket;
                }
            }
        }

        for (const auto & pack_ordered_map : SessionNotifications | std::views::values)
        {
            uint64_t overall_size = 0;
            if (!pack_ordered_map.empty())
            {
                const auto & [header, body] = pack_ordered_map.begin()->second;
                std::memcpy(&overall_size, &header.overall_sequence_size, sizeof(overall_size));
                if (overall_size == pack_ordered_map.size())
                {
                    data.reserve(overall_size * sizeof(notifications_t::body));
                    for (const auto & [header_, body_] : pack_ordered_map | std::views::values) {
                        data.resize(data.size() + header_.size);
                        std::memcpy(data.data() + data.size() - header_.size, &body_.data, header_.size);
                    }
                    // ERASE:
                    uint64_t packName;
                    std::memcpy(&packName, &header.packName, sizeof(packName));
                    SessionNotifications.erase(packName);
                    if (const auto it = buckets.find(packName); it != buckets.end()) buckets.erase(it);
                    return;
                }
            }
        }
    }
}

std::string general_info_pulling::receiveNotification()
{
    std::vector<uint8_t> data;
    receiveNotification(data);
    if (data.empty()) return {};
    std::string str; str.resize(data.size());
    std::memcpy(str.data(), data.data(), data.size());
    return {str};
}

void general_info_pulling::sendNotification(const nlohmann::json& json)
{
    broadcast(json);
}

void general_info_pulling::send_raw_envelope(const nlohmann::json& json)
{
    std::vector<uint8_t> data;
    const auto & dump = json.dump();
    data.resize(dump.size());
    std::memcpy(data.data(), dump.data(), dump.size());
    sendNotification(data);
}

void general_info_pulling::broadcast(const message_type_t type, const std::string &content)
{
    const char * payload = nullptr;
    switch (type) {
        case GENERIC_MESSAGE_HELLO: payload = ::generic_messages; break;
        case SWITCH_LOG_LEVEL: payload = switch_log_level; break;
        case LOG_CONTENT_SYNC: payload = log_content_sync; break;
        default: payload = ""; break;
    }

    const nlohmann::json json = {
        {"payload", payload},
        {"content", content},
        {"backend", ccdb::utils::sha256sum(backend_client_ref.backend_address + ":" + backend_client_ref.token) }
    };

    sendNotification(json);
}

#endif //__CCDB_ENABLE_LOCAL_MULTICASTING__