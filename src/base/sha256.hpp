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

#ifndef BUILDCACHE_SHA256_HPP_
#define BUILDCACHE_SHA256_HPP_

#include <cstddef>
#include <cstdint>
#include <array>

namespace bcache {

// Number of bytes in a SHA2-256 hash (256 bits = 32 bytes).
constexpr int SHA256_BYTES = 32;
using sha256_hash_t = std::array<uint8_t, SHA256_BYTES>;

/// @brief Calculate the SHA2-256 hash of a message.
/// @param msg The message.
/// @param msg_size The number of bytes in the message.
/// @returns the hash.
sha256_hash_t sha256(const uint8_t* msg, size_t msg_size);

}  // namespace bcache

#endif  // BUILDCACHE_SHA256_HPP_
