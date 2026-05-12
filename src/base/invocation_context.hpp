//--------------------------------------------------------------------------------------------------
// Copyright (c) 2026 Marcus Geelnard
//
// This software is provided 'as-is', without any express or implied warranty. In no event will the
// authors be held liable for any damages arising from the use of this software.
//
// Permission is granted to anyone to use this software for any purpose, including commercial
// applications, and to alter it and redistribute it freely, subject to the following restrictions:
//
//  1. The origin of this software must not be misrepresented; you must not claim that you wrote
//     the original software. If you use this software in a product, an acknowledgment in the
//     product documentation would be appreciated but is not required.
//
//  2. Altered source versions must be plainly marked as such, and must not be misrepresented as
//     being the original software.
//
//  3. This notice may not be removed or altered from any source distribution.
//--------------------------------------------------------------------------------------------------

#ifndef BUILDCACHE_INVOCATION_CONTEXT_HPP_
#define BUILDCACHE_INVOCATION_CONTEXT_HPP_

#include <regex>
#include <string>

namespace bcache {
namespace invocation {

/// @brief Set the name of the wrapper selected for this invocation.
/// @param name The wrapper name (empty string means unnamed).
void set_wrapper_name(const std::string& name);

/// @returns the name of the wrapper used, or an empty string if unnamed.
const std::string& wrapper_name();

/// @returns true if the current invocation is for a named wrapper.
bool has_wrapper_name();

/// @brief Set the stats filter (substring match against wrapper and session names).
/// @param filter Comma-separated list of filter terms.
void set_stats_filter(const std::string& filter);

/// @returns the stats filter regex (empty pattern means show all).
const std::regex& stats_filter();

}  // namespace invocation
}  // namespace bcache

#endif  // BUILDCACHE_INVOCATION_CONTEXT_HPP_
