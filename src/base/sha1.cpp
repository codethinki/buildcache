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

#include <cstring>

namespace bcache {

namespace {

// Read a big endian 32-bit word from a byte array.
uint32_t get_uint32_be(const uint8_t* ptr) {
  return (static_cast<uint32_t>(ptr[0]) << 24) | (static_cast<uint32_t>(ptr[1]) << 16) |
         (static_cast<uint32_t>(ptr[2]) << 8) | static_cast<uint32_t>(ptr[3]);
}

// Write a big endian 32-bit word to a byte array.
void set_uint32_be(const uint32_t x, uint8_t* ptr) {
  ptr[0] = static_cast<uint8_t>(x >> 24);
  ptr[1] = static_cast<uint8_t>(x >> 16);
  ptr[2] = static_cast<uint8_t>(x >> 8);
  ptr[3] = static_cast<uint8_t>(x);
}

}  // namespace

// Calculate the SHA-1 hash for a message.
// Based on pseudocode from Wikipedia: https://en.wikipedia.org/wiki/SHA-1#SHA-1_pseudocode
sha1_hash_t sha1(const uint8_t* msg, const size_t msg_size) {
  // The original message size, in bits.
  const uint64_t original_size_bits = static_cast<uint64_t>(msg_size) * 8U;

  // The size of one "chunk": 512 bits.
  static constexpr size_t CHUNK_BYTES = 64;

  // Determine partition into head and tial (multiples of 512 bits + the rest).
  const size_t num_plaincopy_chunks = msg_size / CHUNK_BYTES;
  const size_t msg_head_size = num_plaincopy_chunks * CHUNK_BYTES;
  const size_t msg_tail_size = msg_size - msg_head_size;
  const size_t num_last_chunks = ((msg_tail_size + 1 + 8) > CHUNK_BYTES) ? 2 : 1;

  // Copy the tail of the message into a "last chunks" buffer (that is padded with zeros and some
  // metadata).
  std::array<uint8_t, 2 * CHUNK_BYTES> last_chunks;
  if (msg_tail_size > 0U) {
    std::copy(msg + msg_head_size, msg + msg_size, last_chunks.data());
  }

  // Set the first bit after the message to 1.
  last_chunks[msg_tail_size] = 0x80U;

  // Append the original size as a 64-bit big endian number.
  const size_t size_idx = num_last_chunks * CHUNK_BYTES - 8U;
  for (int i = 0; i < 8; ++i) {
    last_chunks[size_idx + i] = static_cast<uint8_t>(original_size_bits >> (56 - 8 * i));
  }

  // Pad the last chunk with zeros.
  std::memset(&last_chunks[msg_tail_size + 1], 0, size_idx - (msg_tail_size + 1));

  // Initial state of the hash.
  uint32_t h0 = 0x67452301U;
  uint32_t h1 = 0xEFCDAB89U;
  uint32_t h2 = 0x98BADCFEU;
  uint32_t h3 = 0x10325476U;
  uint32_t h4 = 0xC3D2E1F0U;

  // Work buffer for each chunk.
  uint32_t w[80];

  // Loop over all 512-bit chunks.
  const size_t num_chunks = num_plaincopy_chunks + num_last_chunks;
  for (size_t j = 0U; j < num_chunks; ++j) {
    // Extract the chunk as sixteen 32-bit words.
    const size_t idx = j * CHUNK_BYTES;
    const uint8_t* src = (j < num_plaincopy_chunks) ? &msg[idx] : &last_chunks[idx - msg_head_size];
    for (size_t i = 0U; i < 16U; ++i) {
      w[i] = get_uint32_be(&src[i * 4]);
    }

    // Extend the sixteen 32-bit words into eighty 32-bit words.
    for (size_t i = 16U; i < 80U; ++i) {
      uint32_t temp = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
      temp = (temp << 1) + (temp >> 31);
      w[i] = temp;
    }

    // Initialize hash value for this chunk.
    uint32_t a = h0;
    uint32_t b = h1;
    uint32_t c = h2;
    uint32_t d = h3;
    uint32_t e = h4;

    // Main loop.
    for (size_t i = 0U; i < 80U; ++i) {
      uint32_t f;
      uint32_t k;
      if (i < 20U) {
        f = (b & c) | ((~b) & d);
        k = 0x5A827999U;
      } else if (i < 40U) {
        f = b ^ c ^ d;
        k = 0x6ED9EBA1U;
      } else if (i < 60U) {
        f = (b & c) | (b & d) | (c & d);
        k = 0x8F1BBCDCU;
      } else {
        f = b ^ c ^ d;
        k = 0xCA62C1D6U;
      }

      f = ((a << 5) | (a >> 27)) + f + e + k + w[i];
      e = d;
      d = c;
      c = (b << 30) | (b >> 2);
      b = a;
      a = f;
    }

    // Add this chunk's hash to result so far.
    h0 = h0 + a;
    h1 = h1 + b;
    h2 = h2 + c;
    h3 = h3 + d;
    h4 = h4 + e;
  }

  // Write the hash to the output buffer.
  sha1_hash_t hash;
  auto* hash_bytes = hash.data();
  set_uint32_be(h0, hash_bytes);
  set_uint32_be(h1, hash_bytes + 4);
  set_uint32_be(h2, hash_bytes + 8);
  set_uint32_be(h3, hash_bytes + 12);
  set_uint32_be(h4, hash_bytes + 16);
  return hash;
}

}  // namespace bcache
