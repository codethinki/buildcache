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

#include <base/sha256.hpp>

#include <doctest/doctest.h>

#include <string>

// Workaround for macOS build errors.
// See: https://github.com/onqtam/doctest/issues/126
#include <iostream>

using namespace bcache;

namespace {
// Convert a binary hash to a hex string.
std::string as_string(const sha256_hash_t& hash) {
  static const char DIGITS[17] = "0123456789abcdef";
  std::string result(SHA256_BYTES * 2, '0');
  for (size_t i = 0; i < SHA256_BYTES; ++i) {
    result[i * 2] = DIGITS[hash[i] >> 4];
    result[i * 2 + 1] = DIGITS[hash[i] & 0x0fU];
  }
  return result;
}

// Calculate the hash of a string and return the value as a string.
std::string hash_as_string(const std::string& str) {
  return as_string(sha256(reinterpret_cast<const uint8_t*>(str.data()), str.size()));
}
}  // namespace

TEST_CASE("sha256() produces expected results") {
  SUBCASE("Case 1 - Empty data") {
    const std::string data;
    const auto result = hash_as_string(data);
    CHECK_EQ(result, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  }

  SUBCASE("Case 2 - Hello world!") {
    const std::string data("Hello world!");
    const auto result = hash_as_string(data);
    CHECK_EQ(result, "c0535e4be2b79ffd93291305436bf889314e4a3faec05ecffcbb7df31ad9e51a");
  }

  SUBCASE("Case 3 - Exactly 64 bytes") {
    const std::string data("aspuiyqewrbhjvpiuhewfhouivkjbewhuiqe3iubcf3bhvp5iuewfbhjvuiygqew");
    const auto result = hash_as_string(data);
    CHECK_EQ(result, "b433f82c6feba6551eb042fbf6342cfd134ef675cd84bf85ea79e2302b4881d7");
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
    CHECK_EQ(result, "5cacd4e31411378d5dccbc92030f0bb9f83e1f5b095afa5b86117bd785e58a84");
  }
}
