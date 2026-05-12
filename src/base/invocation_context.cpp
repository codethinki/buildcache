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

#include <base/invocation_context.hpp>

#include <base/debug_utils.hpp>

namespace bcache {
namespace invocation {

namespace {
std::string s_wrapper_name;
bool s_has_wrapper_name = false;
std::regex s_stats_filter("", std::regex_constants::egrep);
}  // namespace

void set_wrapper_name(const std::string& name) {
  s_wrapper_name = name;
  s_has_wrapper_name = !name.empty();
}

const std::string& wrapper_name() {
  return s_wrapper_name;
}

bool has_wrapper_name() {
  return s_has_wrapper_name;
}

void set_stats_filter(const std::string& filter) {
  try {
    auto re = std::regex(std::regex_replace(filter, std::regex("^^(['\"])(.*)\1$$"), "$2"),
                         std::regex_constants::egrep);
    s_stats_filter = std::move(re);
  } catch (...) {
    debug::log(debug::ERROR) << "Bad regular expression.";
  }
}

const std::regex& stats_filter() {
  return s_stats_filter;
}

}  // namespace invocation
}  // namespace bcache
