// ccdb/signal_watcher.h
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

#include "utils/concurrency.h"
#include <atomic>
#include <list>
#include <mutex>

namespace ccdb
{
    /// signal watcher
    extern class signal_watcher_ {
    public:
        std::atomic_bool watcher_clear_disable = false; // disable auto clear
        std::list < NotificationType<int> * > watchers;
        std::mutex watcher_mutex;

        /// Create this instance to skip readline screen clear on SIGINT.
        /// SIGINT watcher will resume clear when this instance is destroyed.
        /// This instance can also be used in if() to check if SIGINT is received.
        class auto_signal_status_t {
        private:
            signal_watcher_ * watcher_;
            NotificationType<int> notification_;
            explicit auto_signal_status_t(signal_watcher_ * _watcher);
            bool stopped_ = false;

        public:
            friend class signal_watcher_;
            ~auto_signal_status_t();
            void stop();
            [[nodiscard]] int wait(); // return -1 as an indication of thread abort. blocked
        };

        auto_signal_status_t make_status_watcher() { return auto_signal_status_t(this); }

    protected:
        std::atomic_bool sigint_watcher_running = true;
        utils::thread_group worker_threads;
        void sigint_watcher();

    private:
        NotificationType<int> SignalWatcher;

    public:
        signal_watcher_();
        ~signal_watcher_();
    } watcher;
}
