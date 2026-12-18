// utils/platform.h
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

#ifdef __WINDOWS_MSVC_BUILD__
#include "windows_platform.h"
#endif //__WINDOWS_MSVC_BUILD__
#include <cstdint>
#if defined(__DEBUG__) || defined(CCDB_REFLECTION)
# include <meta>
# include <source_location>
# ifndef CCDB_REFLECTION
#   define CCDB_REFLECTION true
# endif //CCDB_REFLECTION
#endif //__DEBUG__

#ifndef __attribute_deprecated__

#if __has_attribute (__deprecated__)
# define __attribute_deprecated__ __attribute__ ((__deprecated__))
#else
# define __attribute_deprecated__ /* Ignore */
#endif

#if __has_attribute (__attribute_deprecated_with_message__)
# define __attribute_deprecated_msg__(msg) __attribute__ ((__deprecated__ (msg)))
#else
# define __attribute_deprecated_msg__(msg) __attribute_deprecated__
#endif

#endif

#ifdef __DEBUG__
# include <typeinfo>
# include <cxxabi.h>
#endif

#ifdef __FreeBSD__
extern char * const * environ;
#endif

namespace ccdb::utils
{
    constexpr bool g_ccdb_32bit_platform = sizeof(void*) == sizeof(uint32_t);
}
