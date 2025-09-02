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

#include <cstring>
#include <algorithm>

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

// Write a big endian 64-bit word to a byte array.
void set_uint64_be(const uint64_t x, uint8_t* ptr) {
  ptr[0] = static_cast<uint8_t>(x >> 56);
  ptr[1] = static_cast<uint8_t>(x >> 48);
  ptr[2] = static_cast<uint8_t>(x >> 40);
  ptr[3] = static_cast<uint8_t>(x >> 32);
  ptr[4] = static_cast<uint8_t>(x >> 24);
  ptr[5] = static_cast<uint8_t>(x >> 16);
  ptr[6] = static_cast<uint8_t>(x >> 8);
  ptr[7] = static_cast<uint8_t>(x);
}

// Right rotate a 32-bit word.
uint32_t ror(const uint32_t x, const uint32_t shift) {
  return (x >> shift) | (x << (32U - shift));
}

/// @brief A class that implements SHA2-256 stream hashing.
class sha256_hasher_t {
public:
  sha256_hasher_t() {
    // Initial state of the hash.
    m_h[0] = 0x6a09e667U;
    m_h[1] = 0xbb67ae85U;
    m_h[2] = 0x3c6ef372U;
    m_h[3] = 0xa54ff53aU;
    m_h[4] = 0x510e527fU;
    m_h[5] = 0x9b05688cU;
    m_h[6] = 0x1f83d9abU;
    m_h[7] = 0x5be0cd19U;

    m_total_length = 0U;
  }

  /// @brief Append more data to the hash.
  /// @param msg The message.
  /// @param msg_size The number of bytes in the message.
  void append(const uint8_t* msg, size_t msg_size) {
    size_t buf_pos = m_total_length & (SHA256_CHUNK_BYTES - 1U);
    m_total_length += msg_size;

    while (msg_size != 0U) {
      // Try to fill up the internal buffer.
      const size_t bytes_to_copy = std::min(SHA256_CHUNK_BYTES - buf_pos, msg_size);
      std::memcpy(&m_buffer[buf_pos], msg, bytes_to_copy);
      msg += bytes_to_copy;
      buf_pos += bytes_to_copy;
      msg_size -= bytes_to_copy;

      // If we filled up the buffer, hash the chunk.
      if (buf_pos == SHA256_CHUNK_BYTES) {
        hash_one_chunk();
        buf_pos = 0U;
      }
    }
  }

  /// @brief Finalize the hash.
  /// @returns the SHA2-256 hash of the message.
  /// @note Once this function has been called, the hasher object is "spent".
  sha256_hash_t finalize() {
    // The original message size, in bits.
    const uint64_t original_length_bits = 8U * static_cast<uint64_t>(m_total_length);

    size_t buf_pos = m_total_length & (SHA256_CHUNK_BYTES - 1U);

    // Add a 1-bit.
    m_buffer[buf_pos++] = 0x80U;
    if (buf_pos == SHA256_CHUNK_BYTES) {
      hash_one_chunk();
      buf_pos = 0U;
    }

    // Zero-fill + add original bit length. This may require an extra chunk if the
    // 64-bit length specification does not fit in the current chunk.
    bool done = false;
    while (!done) {
      const auto bytes_left = SHA256_CHUNK_BYTES - buf_pos;
      memset(&m_buffer[buf_pos], 0, bytes_left);
      if (bytes_left >= 8U) {
        // Store the 64-bit word at the end of the buffer.
        set_uint64_be(original_length_bits, &m_buffer[SHA256_CHUNK_BYTES - 8U]);
        done = true;
      }
      hash_one_chunk();
      buf_pos = 0U;
    }

    // Write the hash to the output buffer.
    sha256_hash_t hash;
    set_uint32_be(m_h[0], hash.data());
    set_uint32_be(m_h[1], &hash[4]);
    set_uint32_be(m_h[2], &hash[8]);
    set_uint32_be(m_h[3], &hash[12]);
    set_uint32_be(m_h[4], &hash[16]);
    set_uint32_be(m_h[5], &hash[20]);
    set_uint32_be(m_h[6], &hash[24]);
    set_uint32_be(m_h[7], &hash[28]);

    return hash;
  }

private:
  // The number of bytes per hash chunk.
  static constexpr size_t SHA256_CHUNK_BYTES = 64;

  // Based on pseudocode from Wikipedia: https://en.wikipedia.org/wiki/SHA-2#Pseudocode
  void hash_one_chunk() {
    // Array of round constants.
    static const uint32_t k[64] = {
        0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
        0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
        0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
        0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
        0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
        0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
        0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
        0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
        0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
        0xc67178f2U};

    // Work buffer for each chunk.
    uint32_t w[64];

    // Extract the chunk as sixteen 32-bit words.
    for (size_t i = 0U; i < 16U; ++i) {
      w[i] = get_uint32_be(&m_buffer[i * 4U]);
    }

    // Extend the sixteen 32-bit words into eighty 32-bit words.
    for (size_t i = 16U; i < 64U; ++i) {
      uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    // Initialize working variables to current hash value.
    uint32_t a = m_h[0];
    uint32_t b = m_h[1];
    uint32_t c = m_h[2];
    uint32_t d = m_h[3];
    uint32_t e = m_h[4];
    uint32_t f = m_h[5];
    uint32_t g = m_h[6];
    uint32_t h = m_h[7];

    // Compression function main loop.
    for (size_t i = 0U; i < 64U; ++i) {
      const uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25);
      const uint32_t ch = (e & f) ^ ((~e) & g);
      const uint32_t temp1 = h + S1 + ch + k[i] + w[i];
      const uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t temp2 = S0 + maj;

      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
    }

    // Add the compressed chunk to the current hash value.
    m_h[0] += a;
    m_h[1] += b;
    m_h[2] += c;
    m_h[3] += d;
    m_h[4] += e;
    m_h[5] += f;
    m_h[6] += g;
    m_h[7] += h;
  }

  std::array<uint32_t, 8> m_h;
  std::array<uint8_t, SHA256_CHUNK_BYTES> m_buffer;
  size_t m_total_length;
};

}  // namespace

sha256_hash_t sha256(const uint8_t* msg, size_t msg_size) {
  sha256_hasher_t hasher;
  hasher.append(msg, msg_size);
  return hasher.finalize();
}

}  // namespace bcache
