#ifndef __WINDOWS_MSVC_BUILD__
// main.cpp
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

#include <string>
#include <iostream>
#include <vector>
#include <ranges>
#include <sys/stat.h>
#include <fstream>
#include <cstdlib>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <cxxabi.h>
#include <filesystem>
#include "ccdb.h"
#include "backend_communication_bridge.h"
#include "print.h"
#include "args.h"
#include "utils.h"
#include "pull_subinfo.h"
#include "LICENSE.h"
#include "Readline.h"
#include "versions.h"
#include "default_color_scheme.h"

#ifndef __STATIC_MUSL__
extern unsigned char debugInfo[] ;
extern unsigned int debugInfo_len ;
#endif //__STATIC_MUSL__

namespace utils = ccdb::utils;

namespace
{
    constexpr utils::PreDefinedArgumentType_Single MainArgument[] =
    {
        { .short_name = 'h', .long_name = "help",       .argument_required = false, .description = "Show help" },
        { .short_name = 'v', .long_name = "version",    .argument_required = false, .description = "Show version" },
        { .short_name = 'V', .long_name = "version-license", .argument_required = false, .description = "Show version along with LICENSE" },
        { .short_name = 'u', .long_name = "url",        .argument_required = true,  .description = "Backend url, usually http://localhost:9090" },
        { .short_name = 'x', .long_name = "execute",    .argument_required = true,  .description = "Execute a CCDB command" },
        { .short_name = 't', .long_name = "token",      .argument_required = true,  .description = "Backend HTTP auth password" },
        { .short_name = 'l', .long_name = "latency_url",.argument_required = true,  .description = "Latency URL" },
        { .short_name = -1,  .long_name = "subinfo",    .argument_required = false, .description = "Get subinfo" },
        { .short_name = -1,  .long_name = "subinfo_url",.argument_required = true,  .description = "Specify subscription URL (only for --subinfo)" },
        { .short_name = -1,  .long_name = "subinfo_timeout",.argument_required = true,  .description = "Timeout of subinfo puller (in seconds, only for --subinfo, default is 15s)" },
        { .short_name = -1,  .long_name = "subinfo_user-agent",.argument_required = true,  .description = "User agent of subinfo puller (only for --subinfo, default is `clash-verge/2.1.0`)" },
        { .short_name = -1,  .long_name = "report-issue",.argument_required = false,.description = "File a BUG report" },
        { .short_name = -1,  .long_name = "use-color-scheme", .argument_required = true, .description = "Specify a color scheme: legacy, distinct, continuous. Default is `distinct`" },
        { .short_name = 'Q', .long_name = "quiet", .argument_required = false, .description = "No banner or version info on start" },
#ifdef ENABLE_CRASH_CATCHER
        { .short_name = -1,  .long_name = "backtrace", .argument_required = false, .description = "Load symbol table for CCDB" },
        { .short_name = -1,  .long_name = "feedBacktrace", .argument_required = false, .description = "Print a symbol trace from a CCDB crash report" },
#endif //ENABLE_CRASH_CATCHER
    };
#ifndef __STATIC_MUSL__
    std::string demangle(const char* name)
    {
        int status = -4;
        std::unique_ptr<char, void(*)(void*)> res {
            abi::__cxa_demangle(name, nullptr, nullptr, &status),
            std::free
        };
        return (status == 0) ? res.get() : name;
    }
#endif //__STATIC_MUSL__

    void init_backtrace(const bool quiet)
    {
#ifndef __STATIC_MUSL__
        // load symbol tables
        std::string objdump_raw;
        {
            const auto decompressed_symbol_table_objdump = utils::decompress({debugInfo, debugInfo + debugInfo_len});
            objdump_raw.resize(decompressed_symbol_table_objdump.size());
            std::memcpy(objdump_raw.data(), decompressed_symbol_table_objdump.data(),
                decompressed_symbol_table_objdump.size());
        }

        std::istringstream ss(objdump_raw);
        std::vector <std::pair<uint64_t, std::string>> symbol_table;
        {
            objdump_raw.clear();
            //                  [addr         ][         ][l][          ][df][        ][*ABS*][      ][size          ][        ]
            // std::regex lr(R"(([0-9|A-Z|a-z]+)\s(?:\s+)?(\w+)\s(?:\s+)?(\w+)\s(?:\s+)?(.*)\s(?:\s+)?([0-9|A-Z|a-z]+)\s(?:\s+)?([\w|.]+)(?:\s+)?)");
            std::string line;
            while (std::getline(ss, line))
            {
                std::istringstream inSS(line);
                std::string sym_addr, symbol;
                inSS >> sym_addr >> symbol;
                if (sym_addr.empty() || symbol.empty()) continue; // not valid, skip
                const auto sym_addr_uint64 = std::strtoul(sym_addr.c_str(), nullptr, 16);
                symbol_table.emplace_back(sym_addr_uint64, symbol);
                if (symbol == "landmark") ccdb::init_crash_report.landmark_addr_in_symbol_map = sym_addr_uint64;
            }
        }

        if (!quiet) utils::print("Loaded ", symbol_table.size(), " symbols from the symbolic file.\n");

        ccdb::init_crash_report.flatSymbolicTable.reserve(symbol_table.size());
        for (const auto & [val, symbol] : symbol_table)
        {
            ccdb::init_crash_report_t::flatSymbolicTable_t table_entry{};
            table_entry.symval = val;
            std::memcpy(table_entry.name, symbol.data(), std::min(symbol.size(),
                static_cast<decltype(symbol.size())>(sizeof(table_entry.name) - 1)));
            ccdb::init_crash_report.flatSymbolicTable.emplace_back(table_entry);
        }

        ccdb::init_crash_report.flatSymbolicTable_literal = ccdb::init_crash_report.flatSymbolicTable.data();
        ccdb::init_crash_report.flatSymbolicTable_Size_literal = ccdb::init_crash_report.flatSymbolicTable.size();
#endif //__STATIC_MUSL__
    }

    // Resolve a module's frames together. Only use local module paths, and pass
    // every argument separately so that trace contents never become shell code.
    void resolve_frames(const std::string &module, const std::map<uint64_t, std::vector<size_t>> &frames,
                        std::vector<std::string> &lines)
    {
        std::vector<std::string> args{"-c", R"(exec addr2line -C -f -p -s -e "$@")", "addr2line", module};
        for (const auto &[address, indices] : frames) {
            std::ostringstream hex;
            hex << "0x" << std::hex << address;
            args.push_back(hex.str());
        }
        const auto result = utils::exec_command_("/bin/sh", args, "", true);
        if (result.exit_status != 0) return;

        std::istringstream output(result.fd_stdout);
        for (const auto &[address, indices] : frames) {
            std::string info;
            if (!std::getline(output, info)) break;
            if (info.empty() || info.starts_with("??")) continue;
            for (const auto i : indices) lines[i] = info;
        }
    }

    void runFeedBacktrace()
    {
        std::vector<std::string> lines;
        uint64_t landmark = 0;
        for (std::string line; std::getline(std::cin, line);) {
            if (line.starts_with("landmark: ")) {
                landmark = std::strtoull(line.c_str() + 10, nullptr, 16);
                continue;
            }
            if (!line.empty() && !line.starts_with("================ LANDMARK"))
                lines.push_back(std::move(line));
        }

        std::map<std::string, std::map<uint64_t, std::vector<size_t>>> modules;
        std::vector<std::string> prefixes(lines.size());
        size_t frame = 0;
#ifndef __STATIC_MUSL__
        const auto &report = ccdb::init_crash_report;
        const auto ccdb_module = std::ranges::find_if(report.flatObjectRuntimeTable, [](const auto &obj) {
            return std::filesystem::path(obj.name).filename() == "libccdb.so";
        });
#endif
        for (size_t i = 0; i < lines.size(); ++i) {
            auto &line = lines[i];
            if (line.starts_with("================ THREAD ")) frame = 0;
            if (!line.starts_with("0x")) continue;
            prefixes[i] = "  #" + std::to_string(frame++) + " -> ";
            const uint64_t ip = std::strtoull(line.c_str(), nullptr, 16);
#ifndef __STATIC_MUSL__
            // The recorded IP belongs to the crashed process. Undo its load
            // bias using the same landmark from the embedded symbol table.
            if (landmark && report.landmark_addr_in_symbol_map != UINT64_MAX &&
                ccdb_module != report.flatObjectRuntimeTable.end()) {
                const uint64_t address = ip - landmark + report.landmark_addr_in_symbol_map;
                const uint64_t start = ccdb_module->symval - ccdb_module->symoff;
                if (address >= start && address - start < ccdb_module->size) {
                    modules[ccdb_module->name][address].push_back(i);
                    if (const auto *symbol = ccdb::GetBacktrace(report.flatSymbolicTable.data(),
                            report.flatSymbolicTable.size(), address)) {
                        line = demangle(symbol->name) + " + " + std::to_string(address - symbol->symval);
                    }
                    continue;
                }
            }

            const auto name = line.find(" #");
            const auto offset = line.rfind(": 0x");
            if (name == std::string::npos || offset == std::string::npos || offset <= name + 2) continue;
            const auto path = line.substr(name + 2, offset - name - 2);
            for (const auto &obj : report.flatObjectRuntimeTable) {
                if (path != obj.name || path == "/proc/self/exe") continue;
                const auto address = std::strtoull(line.c_str() + offset + 2, nullptr, 16);
                modules[path][address].push_back(i);
                break;
            }
#else
            modules["/proc/" + std::to_string(getpid()) + "/exe"][ip].push_back(i);
#endif
        }

        if (utils::getenv("DO_NOT_USE_ADDR2LINE") != "true") {
            for (const auto &[path, frames] : modules) resolve_frames(path, frames, lines);
        }
        for (size_t i = 0; i < lines.size(); ++i)
            std::cout << prefixes[i] << lines[i] << '\n';
    }

    std::string testBackend(const std::string & backend, const std::string & token)
    {
        try {
            return backend_communication_bridge::handshake(backend, token);
        } catch (std::exception & e) {
            utils::print<utils::is_error>(std::string_view(e.what()), '\n', utils::flush);
            return {};
        }
    }

    int get_subinfo(std::string sub_url, const int timeout, const std::string & header)
    {
        namespace fs = std::filesystem;
        std::unique_ptr<ccdb::configuration> ccdb_config;
        if (const auto config = fs::path(utils::getenv("HOME")) / ".ccdbrc"; fs::exists(config)) {
            ccdb_config = std::make_unique<ccdb::configuration>(config);
        }

        if (((ccdb_config && !ccdb_config->config_signal_hash_map.contains("clash::link")) || !ccdb_config) &&
            sub_url.empty())
        {
            ccdb::utils::print<utils::is_error>("No subscription link provided!", "\n");
            return EXIT_FAILURE;
        }

        if (sub_url.empty()) {
            sub_url = ccdb_config->config_signal_hash_map.at("clash::link");
        }

        const auto [
            total_uploaded,
            total_downloaded,
            quota,
            expire_unix_timestamp] = ccdb::pull_clash_subinfo(sub_url, timeout, header);
        std::string percentage_lit; {
            const auto percentage = static_cast<double>(total_uploaded + total_downloaded) / static_cast<double>(quota);
            std::stringstream ss;
            ss << std::setprecision(4) << std::setfill('0') << percentage * 100.00 << "% ";
            percentage_lit = ss.str();
        }

        const std::chrono::seconds duration(expire_unix_timestamp);
        const std::chrono::system_clock::time_point time_point(duration);
        utils::print("Total uploaded:    ", utils::value_to_size(total_uploaded), "\n");
        utils::print("Total downloaded:  ", utils::value_to_size(total_downloaded), "\n");
        utils::print("Total used data:   ", utils::value_to_size(total_uploaded + total_downloaded), "\n");
        utils::print("Total usable data: ", utils::value_to_size(quota - (total_uploaded + total_downloaded)), "\n");
        utils::print("Quota:             ", utils::value_to_size(quota), "\n");
        utils::print("Quota usage perct.:", percentage_lit, "\n");
        utils::print("Expire on:         ",
#if (defined(__GNUC__) && __GNUC__ >= 15) && __cplusplus >= 202302L
            std::format("{:%Y-%m-%d %H:%M:%S}", time_point)
#else
            ccdb::utils::format_time_local(time_point)
#endif
            , "\n"
        );

        return EXIT_SUCCESS;
    }
}

#ifndef __STATIC_MUSL__
extern "C"
__attribute__((visibility("default")))
#endif

int
#ifndef __STATIC_MUSL__
main_
#else
main
#endif
    (int argc, char ** argv)
{
    if constexpr (!utils::g_ccdb_32bit_platform)
    {
        if (const auto dest = utils::getenv("HOME") + "/.ccdbrc";
            !std::filesystem::exists(dest))
        {
            if (std::ofstream ofile(dest, std::ios::trunc); ofile.good()) {
                const auto result = utils::decompress({default_color_scheme, default_color_scheme + default_color_scheme_len});
                ofile.write(reinterpret_cast<const char*>(result.data()), static_cast<std::streamsize>(result.size()));
                ofile.close();
            }
        }
    }
    else {
        utils::print<utils::is_error>("You are using a 32bit platform. "
            "32bit platforms are generally not supported. "
            "BUGs are expected, and available functions are reduced.\n");
    }

    try
    {
        namespace fs = std::filesystem;
        if (const auto config = fs::path(utils::getenv("HOME")) / ".config/ccdb"; fs::exists(config)) {
            fs::create_directories(config);
        }

        if (const auto cache = fs::path(utils::getenv("HOME")) / ".cache/ccdb"; fs::exists(cache)) {
            fs::create_directories(cache);
        }

        std::string token;
        std::string backend;
        std::string latency_url = "https://www.google.com/generate_204/";
        std::string sub_url;
        std::string header = "clash-verge/2.1.0";

        constexpr utils::PreDefinedArgumentType PreDefinedArguments(MainArgument);
        utils::ArgumentParser ArgumentParser(argc, argv, PreDefinedArguments);
        const auto parsed = ArgumentParser.parse();

        if (parsed.contains("help")) {
            utils::print(argv[0], " [OPTIONS [Arguments...]...]\n");
            utils::print(PreDefinedArguments.print_help());
            return EXIT_SUCCESS;
        }

        if (parsed.contains("version") || parsed.contains("version-license"))
        {
            if (!parsed.contains("version-license")) {
                utils::print(static_cast<std::string>(version_string));
            }
            else {
                const std::string content = static_cast<std::string>(version_string) + ccdb_utils_unpack_string(LICENSE);
                const auto result = utils::exec_command("/bin/sh", content, "-c",
                    (utils::getenv("PAGER").empty() ? "sh -c less 2>/dev/null"
                        : "sh -c \"" + utils::getenv("PAGER") + "\" 2>/dev/null"));
                if (result.exit_status != 0) {
                    utils::print(content, "\n");
                }
            }

            return EXIT_SUCCESS;
        }

        utils::init_terminfo();

        if (parsed.contains("report-issue")) {
#ifdef __USE_IMG__
            utils::printImg();
#endif
            utils::print("Report issue here: ", "https://github.com/Anivice/ccdb/issues/new", "\n");
            utils::exec_command("/bin/sh", "xdg-open https://github.com/Anivice/ccdb/issues/new");
            return EXIT_SUCCESS;
        }

        const bool quiet = parsed.contains("quiet");

#ifdef ENABLE_CRASH_CATCHER
        const bool feedBacktrace = parsed.contains("feedBacktrace");

        if (parsed.contains("backtrace") || feedBacktrace) {
            init_backtrace(quiet);
        }

        if (feedBacktrace)
        {
            runFeedBacktrace();
            return EXIT_SUCCESS;
        }
#endif

        if (parsed.contains("use-color-scheme"))
        {
            if (const auto scheme = parsed.at("use-color-scheme"); scheme == "legacy") {
                ccdb::color::USE_OLD_COLOR_SCHEME = true;
            } else if (!utils::g_ccdb_32bit_platform && scheme == "distinct") {
                sim::color_scheme = sim::RAINBOW_DISTINCT;
            } else if (!utils::g_ccdb_32bit_platform && scheme == "continuous") {
                sim::color_scheme = sim::RAINBOW_CONTINUOUS;
            } else if constexpr (!utils::g_ccdb_32bit_platform) {
                sim::color_scheme = sim::CUSTOMIZED;
                sim::customized_color_command_calc = scheme;
            }
        }

        auto add_arg = [&](const std::string & name, std::string & arg) {
            if (parsed.contains(name)) {
                arg = parsed.at(name);
            }
        };

        add_arg("url", backend);
        add_arg("token", token);
        add_arg("latency_url", latency_url);
        add_arg("subinfo_url", sub_url);

        if (parsed.contains("subinfo"))
        {
            int timeout = 15;
            if (parsed.contains("subinfo_timeout")) {
                timeout = utils::convertToNumber<int>(parsed.at("subinfo_timeout"));
            }

            add_arg("subinfo_user-agent", header);
            const auto ret = get_subinfo(sub_url, timeout, header);
            return ret;
        }

        if (backend.empty())
        {
            utils::print(argv[0], " [OPTIONS [Arguments...]...]\n");
            utils::print(PreDefinedArguments.print_help());
            return EXIT_FAILURE;
        }

        ////////////////////////////////////////////////////////////////////////////////////////
        if (!quiet) utils::print(static_cast<std::string>(version_string));
        if (!quiet) utils::print("Connecting to", " ", backend, "\n");
        ////////////////////////////////////////////////////////////////////////////////////////
        std::stringstream ss;
        for (int i = 0; i < argc; i++) {
            ss << argv[i] << " ";
        }
        utils::setenv("CCDB", ss.str());

        // verify connection
        if (const auto backend_name = testBackend(backend, token); !backend_name.empty()) {
            if (!quiet) utils::print("Backend is ", backend_name, "\n");
        } else {
            utils::print<utils::is_error>("Failed to communicate with the backend, either this is not a Mihomo control port,"
                " or you have the wrong password.", "\n");
            return EXIT_FAILURE;
        }

        if (parsed.contains("execute")) {
            ccdb::ccdb ccdb(backend, token, latency_url, utils::split_via_history(parsed.at("execute")));
        } else {
            ccdb::ccdb ccdb(backend, token, latency_url);
        }
    }
    catch (std::exception &e)
    {
        utils::print<utils::is_error>(std::string_view(e.what()), '\n', utils::flush);
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

#endif //__WINDOWS_MSVC_BUILD__
