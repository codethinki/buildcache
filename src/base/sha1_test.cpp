//--------------------------------------------------------------------------------------------------
// Copyright (c) 2025 Marcus Geelnard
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

#include <base/sha1.hpp>

#include <doctest/doctest.h>

#include <string>

// Workaround for macOS build errors.
// See: https://github.com/onqtam/doctest/issues/126
#include <iostream>

using namespace bcache;

namespace {
// Convert a binary hash to a hex string.
std::string as_string(const sha1_hash_t& hash) {
  static const char DIGITS[17] = "0123456789abcdef";
  std::string result(SHA1_BYTES * 2, '0');
  for (size_t i = 0; i < SHA1_BYTES; ++i) {
    result[i * 2] = DIGITS[hash[i] >> 4];
    result[i * 2 + 1] = DIGITS[hash[i] & 0x0fU];
  }
  return result;
}

// Calculate the hash of a string and return the value as a string.
std::string hash_as_string(const std::string& str) {
  return as_string(sha1(reinterpret_cast<const uint8_t*>(str.data()), str.size()));
}
}  // namespace

TEST_CASE("sha1() produces expected results") {
  SUBCASE("Case 1 - Empty data") {
    const std::string data;
    const auto result = hash_as_string(data);
    CHECK_EQ(result, "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  }

  SUBCASE("Case 2 - Hello world!") {
    const std::string data("Hello world!");
    const auto result = hash_as_string(data);
    CHECK_EQ(result, "d3486ae9136e7856bc42212385ea797094475802");
  }

  SUBCASE("Case 3 - Exactly 64 bytes") {
    const std::string data("aspuiyqewrbhjvpiuhewfhouivkjbewhuiqe3iubcf3bhvp5iuewfbhjvuiygqew");
    const auto result = hash_as_string(data);
    CHECK_EQ(result, "d2d96c56ae3576a69d47ba4f0d0bd7db18d9004f");
  }

  SUBCASE("Case 4 - A long message") {
    const std::string data(
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit. Etiam "
        "commodo venenatis justo vitae imperdiet. Phasellus vitae sapien quis "
        "sem faucibus volutpat. Duis convallis nisl magna, quis semper nunc "
        "vulputate molestie. Praesent quis mauris aliquet orci lobortis "
        "commodo. Nam eget purus purus. Fusce eget luctus purus. Aenean "
        "sollicitudin efficitur ornare. Morbi et dignissim elit, nec egestas "
        "felis. Ut ac eros augue. Duis ut fringilla mi. Mauris et justo nec "
        "turpis volutpat ullamcorper ut ac dolor. Vivamus varius, metus eget "
        "placerat pharetra, eros lectus luctus arcu, et tincidunt magna nisl "
        "sit amet turpis. Donec sodales in sapien in pharetra. Cras vel magna "
        "nec purus efficitur hendrerit. Nulla porta lacinia lorem sit amet "
        "eleifend. Quisque tempus quis nulla ac semper. Curabitur vehicula "
        "sapien non neque lobortis tempus. Etiam at fringilla justo. In vel "
        "ipsum pretium, sagittis purus sed, laoreet libero. Nullam dapibus "
        "tortor vitae eros gravida, a hendrerit elit gravida.");
    const auto result = hash_as_string(data);
    CHECK_EQ(result, "62b69a0df97397b8b58ecb5848a6ceca47cb2554");
  }
}
