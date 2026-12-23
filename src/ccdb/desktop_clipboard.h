// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <utility>
#include <unistd.h>
#include "ccdb/search_editor.h"
#include "utf8.h"

namespace ccdb::search_editor::detail {
    // One worker per utility keeps a stuck display from delaying the others.
    template<std::size_t MaxBytes>
    class DesktopClipboard {
    public:
        struct Result {
            std::mutex mutex;
            std::u32string text;

            std::u32string take() {
                std::lock_guard lock(mutex);
                return std::move(text);
            }
        };

    private:
        using Command = std::array<const char *, 6>;
        const Command writer, reader;
        std::mutex mutex;
        std::condition_variable_any wake;
        std::string pending_copy;
        std::shared_ptr<Result> pending_read;
        std::jthread worker;

        static std::string run(const Command &command, std::string_view input, std::stop_token stop) {
            const bool reading = input.empty();
            int fd[2];
            if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fd)) return {};
            posix_spawn_file_actions_t actions;
            pid_t pid = -1;
            if (!posix_spawn_file_actions_init(&actions)) {
                char *args[std::tuple_size_v<Command>]{};
                for (std::size_t i = 0; i < command.size(); ++i)
                    args[i] = const_cast<char *>(command[i]);
                if (!posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_RDWR, 0)
                    && !posix_spawn_file_actions_adddup2(&actions, 2, reading ? 0 : 1)
                    && !posix_spawn_file_actions_adddup2(&actions, fd[1], reading ? 1 : 0)
#if defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 34)
                    && !posix_spawn_file_actions_addclosefrom_np(&actions, 3)
#endif
#endif
                ) {
                    if (posix_spawnp(&pid, args[0], &actions, nullptr, args, environ)) pid = -1;
                }
                posix_spawn_file_actions_destroy(&actions);
            }
            close(fd[1]);
            std::string output;
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (pid > 0 && !stop.stop_requested() && std::chrono::steady_clock::now() < until) {
                if (reading) {
                    char buffer[8192];
                    const auto n = recv(fd[0], buffer, sizeof(buffer), MSG_DONTWAIT);
                    if (n > 0) {
                        output.append(buffer, n);
                        if (output.size() > MaxBytes) break;
                        continue;
                    }
                    if (n < 0 && errno != EAGAIN && errno != EINTR) break;
                    if (n < 0) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        continue;
                    }
                } else if (!input.empty()) {
                    const auto n = send(fd[0], input.data(), input.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
                    if (n < 0 && errno != EAGAIN && errno != EINTR) break;
                    if (n > 0) input.remove_prefix(n);
                    if (input.empty()) shutdown(fd[0], SHUT_WR);
                }
                int status = 0;
                const auto done = waitpid(pid, &status, WNOHANG);
                if (done == pid || (done < 0 && errno != EINTR)) {
                    if (done < 0 || !WIFEXITED(status) || WEXITSTATUS(status)) output.clear();
                    pid = -1;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            close(fd[0]);
            if (pid > 0) {
                kill(pid, SIGKILL);
                while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
                return {};
            }
            return output;
        }

        void process(std::stop_token stop) {
            while (!stop.stop_requested()) {
                std::unique_lock lock(mutex);
                if (!wake.wait(lock, stop, [&] { return pending_read || !pending_copy.empty(); })) return;
                auto bytes = std::exchange(pending_copy, {});
                auto result = std::move(pending_read);
                lock.unlock();
                if (!bytes.empty()) run(writer, bytes, stop);
                if (result) {
                    auto text = run(reader, {}, stop);
                    if (text.find('\0') != std::string::npos || !utf8::is_valid(text.begin(), text.end())) continue;
                    auto line = single_line(text);
                    if (!line.empty()) {
                        std::lock_guard guard(result->mutex);
                        if (result->text.empty()) result->text = std::move(line);
                    }
                }
            }
        }

        DesktopClipboard(Command write, Command read)
            : writer(write), reader(read), worker([this](std::stop_token stop) { process(stop); }) {}

        static auto & helpers() {
            static DesktopClipboard utilities[] = {
                {{"wl-copy"}, {"wl-paste", "--no-newline", "--type", "text"}},
                {{"xclip", "-selection", "clipboard", "-in"}, {"xclip", "-selection", "clipboard", "-out"}},
                {{"xsel", "--clipboard", "--input"}, {"xsel", "--clipboard", "--output"}}
            };
            return utilities;
        }

    public:
        static void copy(std::string_view bytes) {
            for (auto &helper : helpers()) {
                std::lock_guard lock(helper.mutex);
                helper.pending_copy = bytes;
                helper.wake.notify_one();
            }
        }

        static std::shared_ptr<Result> read() {
            auto result = std::make_shared<Result>();
            for (auto &helper : helpers()) {
                std::lock_guard lock(helper.mutex);
                helper.pending_read = result;
                helper.wake.notify_one();
            }
            return result;
        }
    };
}
