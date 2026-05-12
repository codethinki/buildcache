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

#include <doctest/doctest.h>

#include <regex>
#include <string>

// Workaround for macOS build errors.
// See: https://github.com/onqtam/doctest/issues/126
#include <iostream>

using namespace bcache;

TEST_CASE("wrapper_name is empty and has_wrapper_name is false by default") {
  invocation::set_wrapper_name("");

  CHECK_EQ(invocation::wrapper_name(), "");
  CHECK_EQ(invocation::has_wrapper_name(), false);
}

TEST_CASE("set_wrapper_name sets the wrapper name") {
  SUBCASE("Setting a non-empty name") {
    invocation::set_wrapper_name("gcc");

    CHECK_EQ(invocation::wrapper_name(), "gcc");
    CHECK_EQ(invocation::has_wrapper_name(), true);
  }

  SUBCASE("Setting an empty name clears the wrapper name") {
    invocation::set_wrapper_name("clang");
    invocation::set_wrapper_name("");

    CHECK_EQ(invocation::wrapper_name(), "");
    CHECK_EQ(invocation::has_wrapper_name(), false);
  }

  SUBCASE("Overwriting a name with another name") {
    invocation::set_wrapper_name("gcc");
    invocation::set_wrapper_name("clang++");

    CHECK_EQ(invocation::wrapper_name(), "clang++");
    CHECK_EQ(invocation::has_wrapper_name(), true);
  }
}

TEST_CASE("stats_filter matches everything for an empty filter") {
  invocation::set_stats_filter("");

  CHECK_EQ(std::regex_search(std::string("gcc"), invocation::stats_filter()), true);
  CHECK_EQ(std::regex_search(std::string("clang"), invocation::stats_filter()), true);
  CHECK_EQ(std::regex_search(std::string(""), invocation::stats_filter()), true);
}

TEST_CASE("set_stats_filter filters by substring") {
  SUBCASE("Exact match") {
    invocation::set_stats_filter("gcc");

    CHECK_EQ(std::regex_search(std::string("gcc"), invocation::stats_filter()), true);
    CHECK_EQ(std::regex_search(std::string("clang"), invocation::stats_filter()), false);
  }

  SUBCASE("Substring match") {
    invocation::set_stats_filter("lang");

    CHECK_EQ(std::regex_search(std::string("clang"), invocation::stats_filter()), true);
    CHECK_EQ(std::regex_search(std::string("clang++"), invocation::stats_filter()), true);
    CHECK_EQ(std::regex_search(std::string("gcc"), invocation::stats_filter()), false);
  }

  SUBCASE("Alternation") {
    invocation::set_stats_filter("gcc|clang");

    CHECK_EQ(std::regex_search(std::string("gcc"), invocation::stats_filter()), true);
    CHECK_EQ(std::regex_search(std::string("clang"), invocation::stats_filter()), true);
    CHECK_EQ(std::regex_search(std::string("rustc"), invocation::stats_filter()), false);
  }
}

TEST_CASE("set_stats_filter leaves the filter unchanged on an invalid regex") {
  invocation::set_stats_filter("gcc");
  invocation::set_stats_filter("[invalid");

  // The previous valid filter ("gcc") should still be in effect.
  CHECK_EQ(std::regex_search(std::string("gcc"), invocation::stats_filter()), true);
  CHECK_EQ(std::regex_search(std::string("clang"), invocation::stats_filter()), false);
}
