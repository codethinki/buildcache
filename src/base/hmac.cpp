//--------------------------------------------------------------------------------------------------
// Copyright (c) 2019 Marcus Geelnard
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

#include <base/hmac.hpp>

#include <base/sha1.hpp>
#include <base/sha256.hpp>

#if defined(__APPLE__) && defined(__MACH__)
// Use Apple Crypto.
#include <CommonCrypto/CommonHMAC.h>
#define HAS_APPLE_CRYPTO
#elif defined(_WIN32)
// Use Win32 Crypto.
#undef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#undef NOMINMAX
#define NOMINMAX
// Include order matters.
// clang-format off
#include <windows.h>
#include <wincrypt.h>
#include <cstring>
// clang-format on
#define HAS_WIN32_CRYPTO
#elif defined(HAS_OPENSSL)
// Use OpenSSL.
#include <openssl/evp.h>
#include <openssl/hmac.h>
#endif

#if !(defined(HAS_APPLE_CRYPTO) || defined(HAS_WIN32_CRYPTO) || defined(HAS_OPENSSL))
// Use a custom HMAC implementation if none is provided by the system.
#include <cstring>
#define USE_CUSTOM_HMAC
#endif

#include <cstdint>
#include <array>
#include <stdexcept>
#include <vector>

namespace bcache {

namespace {
#ifdef USE_CUSTOM_HMAC
template <int N>
std::array<uint8_t, N> pad_hmac_key(const std::string& key) {
  std::array<uint8_t, N> key_pad;
  std::memcpy(key_pad.data(), key.data(), key.size());
  if (key.size() < static_cast<std::string::size_type>(N)) {
    std::memset(&key_pad[key.size()], 0, N - key.size());
  }
  return key_pad;
}

std::array<uint8_t, 64> prepare_hmac_sha1_key(const std::string& key) {
  constexpr size_t N = 64U;
  if (key.size() > N) {
    // Keys longer than 64 characters are shortened by hashing them.
    std::array<uint8_t, N> key_pad;
    const auto hash = sha1(reinterpret_cast<const uint8_t*>(key.data()), key.size());
    std::memcpy(key_pad.data(), hash.data(), hash.size());
    std::memset(&key_pad[hash.size()], 0, N - hash.size());
    return key_pad;
  }

  // Keys shorter than N characters are padded with zeros on the right.
  return pad_hmac_key<N>(key);
}

std::array<uint8_t, 64> prepare_hmac_sha256_key(const std::string& key) {
  constexpr size_t N = 64U;
  if (key.size() > N) {
    // Keys longer than 64 characters are shortened by hashing them.
    std::array<uint8_t, N> key_pad;
    const auto hash = sha256(reinterpret_cast<const uint8_t*>(key.data()), key.size());
    std::memcpy(key_pad.data(), hash.data(), hash.size());
    std::memset(&key_pad[hash.size()], 0, N - hash.size());
    return key_pad;
  }

  // Keys shorter than N characters are padded with zeros on the right.
  return pad_hmac_key<N>(key);
}
#endif  // USE_CUSTOM_HMAC

template <typename HASH_T>
std::string to_string(const HASH_T& hash) {
  std::string result;
  result.reserve(hash.size());
  for (const auto& e : hash) {
    result += static_cast<char>(e);
  }
  return result;
}
}  // namespace

std::string sha1_hmac(const std::string& key, const std::string& data) {
  sha1_hash_t digest;

#if defined(HAS_APPLE_CRYPTO)
  CCHmac(kCCHmacAlgSHA1, key.data(), key.size(), data.data(), data.size(), digest.data());
#elif defined(HAS_WIN32_CRYPTO)
  // Windows implementation inspired by:
  // https://docs.microsoft.com/en-us/windows/desktop/seccrypto/example-c-program--creating-an-hmac
  HCRYPTPROV crypt_prov = 0;
  HCRYPTKEY crypt_key = 0;
  HCRYPTHASH crypt_hash = 0;

  // Acquire a handle to the default RSA cryptographic service provider.
  if (!CryptAcquireContext(&crypt_prov, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
    throw std::runtime_error("Unable to acquire a crtypto context");
  }

  try {
    {
      // Import the key as a plain text key blob. This is dirty.
      // See: https://stackoverflow.com/a/32365048
      using plain_text_key_blob_t = struct {
        BLOBHEADER hdr;
        DWORD key_length;
      };

      std::vector<BYTE> key_blob(sizeof(plain_text_key_blob_t) + key.size());
      auto* kb = reinterpret_cast<plain_text_key_blob_t*>(key_blob.data());
      std::memset(kb, 0, sizeof(plain_text_key_blob_t));
      kb->hdr.aiKeyAlg = CALG_RC2;
      kb->hdr.bType = PLAINTEXTKEYBLOB;
      kb->hdr.bVersion = CUR_BLOB_VERSION;
      kb->hdr.reserved = 0;
      kb->key_length = static_cast<DWORD>(key.size());
      std::memcpy(&key_blob[sizeof(plain_text_key_blob_t)], key.data(), key.size());
      if (CryptImportKey(crypt_prov,
                         key_blob.data(),
                         static_cast<DWORD>(key_blob.size()),
                         0,
                         CRYPT_IPSEC_HMAC_KEY,
                         &crypt_key) == 0) {
        throw std::runtime_error("Unable to import the key");
      }
    }

    if (CryptCreateHash(crypt_prov, CALG_HMAC, crypt_key, 0, &crypt_hash) == 0) {
      throw std::runtime_error("Unable to create the hash object");
    }

    HMAC_INFO hmac_info;
    ZeroMemory(&hmac_info, sizeof(hmac_info));
    hmac_info.HashAlgid = CALG_SHA1;
    if (CryptSetHashParam(crypt_hash, HP_HMAC_INFO, reinterpret_cast<const BYTE*>(&hmac_info), 0) ==
        0) {
      throw std::runtime_error("Unable to set the hash parameters");
    }

    if (CryptHashData(crypt_hash,
                      reinterpret_cast<const BYTE*>(data.data()),
                      static_cast<DWORD>(data.size()),
                      0) == 0) {
      throw std::runtime_error("Unable to hash the data");
    }

    DWORD hash_len = 0;
    if (CryptGetHashParam(crypt_hash, HP_HASHVAL, nullptr, &hash_len, 0) == 0) {
      throw std::runtime_error("Unable to retrieve the hashed data");
    }
    if (hash_len != SHA1_BYTES) {
      throw std::runtime_error("Invalid hash size");
    }
    if (CryptGetHashParam(crypt_hash, HP_HASHVAL, digest.data(), &hash_len, 0) == 0) {
      throw std::runtime_error("Unable to retrieve the hashed data");
    }

    // Release resources.
    CryptDestroyHash(crypt_hash);
    CryptDestroyKey(crypt_key);
    CryptReleaseContext(crypt_prov, 0);
  } catch (...) {
    // Release resources...
    if (crypt_hash != 0U) {
      CryptDestroyHash(crypt_hash);
    }
    if (crypt_key != 0U) {
      CryptDestroyKey(crypt_key);
    }
    CryptReleaseContext(crypt_prov, 0);

    // ...and re-throw the exception.
    throw;
  }
#elif defined(HAS_OPENSSL)
  const unsigned char* result = HMAC(EVP_sha1(),
                                     key.data(),
                                     static_cast<int>(key.size()),
                                     reinterpret_cast<const unsigned char*>(data.data()),
                                     data.size(),
                                     reinterpret_cast<unsigned char*>(digest.data()),
                                     nullptr);

  if (result == nullptr) {
    throw std::runtime_error("HMAC-SHA256 computation failed");
  }
#else  // USE_CUSTOM_HMAC
  // Based on pseudocode from Wikipedia: https://en.wikipedia.org/wiki/HMAC#Implementation

  // Prepare the key (make it exactly 64 characters long).
  const auto key_pad = prepare_hmac_sha1_key(key);

  // Inner and outer keys, padded.
  std::array<uint8_t, 64> inner_key_pad;
  std::array<uint8_t, 64> outer_key_pad;
  for (int i = 0; i < 64; ++i) {
    inner_key_pad[i] = key_pad[i] ^ 0x36U;
    outer_key_pad[i] = key_pad[i] ^ 0x5CU;
  }

  // Inner hash.
  sha1_hash_t inner_hash;
  {
    // Concatenate inner_key_pad + data.
    std::vector<uint8_t> msg(inner_key_pad.size() + data.size());
    std::memcpy(msg.data(), inner_key_pad.data(), inner_key_pad.size());
    if (!data.empty()) {
      std::memcpy(&msg[inner_key_pad.size()], data.data(), data.size());
    }

    // Calculate the inner hash.
    inner_hash = sha1(msg.data(), msg.size());
  }

  // Outer hash (i.e. the result)
  {
    // Concatenate outer_key_pad + inner_hash.
    std::vector<uint8_t> msg(outer_key_pad.size() + inner_hash.size());
    std::memcpy(msg.data(), outer_key_pad.data(), outer_key_pad.size());
    std::memcpy(&msg[outer_key_pad.size()], inner_hash.data(), inner_hash.size());

    // Calculate the outer hash.
    digest = sha1(msg.data(), msg.size());
  }
#endif

  return to_string(digest);
}

std::string sha256_hash(const std::string& data) {
#if defined(HAS_APPLE_CRYPTO)
  unsigned char digest[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256(data.data(), static_cast<CC_LONG>(data.size()), digest);
  return std::string(reinterpret_cast<const char*>(digest), CC_SHA256_DIGEST_LENGTH);
#elif defined(HAS_WIN32_CRYPTO)
  // Windows CNG implementation for SHA256
  HCRYPTPROV crypt_prov = 0;
  HCRYPTHASH crypt_hash = 0;

  if (!CryptAcquireContext(&crypt_prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
    throw std::runtime_error("Unable to acquire crypto context for SHA256");
  }

  try {
    if (CryptCreateHash(crypt_prov, CALG_SHA_256, 0, 0, &crypt_hash) == 0) {
      throw std::runtime_error("Unable to create SHA256 hash object");
    }

    if (CryptHashData(crypt_hash,
                      reinterpret_cast<const BYTE*>(data.data()),
                      static_cast<DWORD>(data.size()),
                      0) == 0) {
      throw std::runtime_error("Unable to hash SHA256 data");
    }

    DWORD hash_len = 32;
    unsigned char digest[32];
    if (CryptGetHashParam(crypt_hash, HP_HASHVAL, digest, &hash_len, 0) == 0) {
      throw std::runtime_error("Unable to retrieve SHA256 hash");
    }

    CryptDestroyHash(crypt_hash);
    CryptReleaseContext(crypt_prov, 0);

    return std::string(reinterpret_cast<const char*>(digest), 32);
  } catch (...) {
    if (crypt_hash != 0) {
      CryptDestroyHash(crypt_hash);
    }
    CryptReleaseContext(crypt_prov, 0);
    throw;
  }
#elif defined(HAS_OPENSSL)
  unsigned char digest[32];
  EVP_MD_CTX* ctx = EVP_MD_CTX_new();
  if (ctx == nullptr) {
    throw std::runtime_error("Failed to create EVP_MD_CTX");
  }

  if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1 ||
      EVP_DigestUpdate(ctx, data.data(), data.size()) != 1 ||
      EVP_DigestFinal_ex(ctx, digest, nullptr) != 1) {
    EVP_MD_CTX_free(ctx);
    throw std::runtime_error("SHA256 computation failed");
  }

  EVP_MD_CTX_free(ctx);
  return std::string(reinterpret_cast<const char*>(digest), 32);
#else
  sha256_hash_t digest = sha256(reinterpret_cast<const uint8_t*>(data.data()), data.size());
  return std::string(reinterpret_cast<const char*>(digest.data()), digest.size());
#endif
}

std::string sha256_hmac(const std::string& key, const std::string& data) {
#if defined(HAS_APPLE_CRYPTO)
  unsigned char digest[CC_SHA256_DIGEST_LENGTH];
  CCHmac(kCCHmacAlgSHA256, key.data(), key.size(), data.data(), data.size(), digest);
  return std::string(reinterpret_cast<const char*>(digest), CC_SHA256_DIGEST_LENGTH);
#elif defined(HAS_WIN32_CRYPTO)
  // Windows implementation for HMAC-SHA256
  HCRYPTPROV crypt_prov = 0;
  HCRYPTKEY crypt_key = 0;
  HCRYPTHASH crypt_hash = 0;

  if (!CryptAcquireContext(&crypt_prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
    throw std::runtime_error("Unable to acquire crypto context for HMAC-SHA256");
  }

  try {
    // Import the key as a plain text key blob
    using plain_text_key_blob_t = struct {
      BLOBHEADER hdr;
      DWORD key_length;
    };

    std::vector<BYTE> key_blob(sizeof(plain_text_key_blob_t) + key.size());
    auto* kb = reinterpret_cast<plain_text_key_blob_t*>(key_blob.data());
    std::memset(kb, 0, sizeof(plain_text_key_blob_t));
    kb->hdr.aiKeyAlg = CALG_RC2;
    kb->hdr.bType = PLAINTEXTKEYBLOB;
    kb->hdr.bVersion = CUR_BLOB_VERSION;
    kb->hdr.reserved = 0;
    kb->key_length = static_cast<DWORD>(key.size());
    std::memcpy(&key_blob[sizeof(plain_text_key_blob_t)], key.data(), key.size());

    if (CryptImportKey(crypt_prov,
                       key_blob.data(),
                       static_cast<DWORD>(key_blob.size()),
                       0,
                       CRYPT_IPSEC_HMAC_KEY,
                       &crypt_key) == 0) {
      throw std::runtime_error("Unable to import HMAC key");
    }

    if (CryptCreateHash(crypt_prov, CALG_HMAC, crypt_key, 0, &crypt_hash) == 0) {
      throw std::runtime_error("Unable to create HMAC hash object");
    }

    HMAC_INFO hmac_info;
    ZeroMemory(&hmac_info, sizeof(hmac_info));
    hmac_info.HashAlgid = CALG_SHA_256;
    if (CryptSetHashParam(crypt_hash, HP_HMAC_INFO, reinterpret_cast<const BYTE*>(&hmac_info), 0) ==
        0) {
      throw std::runtime_error("Unable to set HMAC-SHA256 parameters");
    }

    if (CryptHashData(crypt_hash,
                      reinterpret_cast<const BYTE*>(data.data()),
                      static_cast<DWORD>(data.size()),
                      0) == 0) {
      throw std::runtime_error("Unable to hash HMAC-SHA256 data");
    }

    DWORD hash_len = 32;
    unsigned char digest[32];
    if (CryptGetHashParam(crypt_hash, HP_HASHVAL, digest, &hash_len, 0) == 0) {
      throw std::runtime_error("Unable to retrieve HMAC-SHA256 hash");
    }

    CryptDestroyHash(crypt_hash);
    CryptDestroyKey(crypt_key);
    CryptReleaseContext(crypt_prov, 0);

    return std::string(reinterpret_cast<const char*>(digest), hash_len);
  } catch (...) {
    if (crypt_hash != 0) {
      CryptDestroyHash(crypt_hash);
    }
    if (crypt_key != 0) {
      CryptDestroyKey(crypt_key);
    }
    CryptReleaseContext(crypt_prov, 0);
    throw;
  }
#elif defined(HAS_OPENSSL)
  unsigned char digest[32];
  unsigned int digest_len;

  const unsigned char* result = HMAC(EVP_sha256(),
                                     key.data(),
                                     static_cast<int>(key.size()),
                                     reinterpret_cast<const unsigned char*>(data.data()),
                                     data.size(),
                                     digest,
                                     &digest_len);

  if (result == nullptr) {
    throw std::runtime_error("HMAC-SHA256 computation failed");
  }

  return std::string(reinterpret_cast<const char*>(digest), digest_len);
#else
  // Based on pseudocode from Wikipedia: https://en.wikipedia.org/wiki/HMAC#Implementation

  // Prepare the key (make it exactly 64 characters long).
  const auto key_pad = prepare_hmac_sha256_key(key);

  // Inner and outer keys, padded.
  std::array<uint8_t, 64> inner_key_pad;
  std::array<uint8_t, 64> outer_key_pad;
  for (int i = 0; i < 64; ++i) {
    inner_key_pad[i] = key_pad[i] ^ 0x36U;
    outer_key_pad[i] = key_pad[i] ^ 0x5CU;
  }

  // Inner hash.
  sha256_hash_t inner_hash;
  {
    // Concatenate inner_key_pad + data.
    std::vector<uint8_t> msg(inner_key_pad.size() + data.size());
    std::memcpy(msg.data(), inner_key_pad.data(), inner_key_pad.size());
    if (!data.empty()) {
      std::memcpy(&msg[inner_key_pad.size()], data.data(), data.size());
    }

    // Calculate the inner hash.
    inner_hash = sha256(msg.data(), msg.size());
  }

  // Outer hash (i.e. the result)
  {
    // Concatenate outer_key_pad + inner_hash.
    std::vector<uint8_t> msg(outer_key_pad.size() + inner_hash.size());
    std::memcpy(msg.data(), outer_key_pad.data(), outer_key_pad.size());
    std::memcpy(&msg[outer_key_pad.size()], inner_hash.data(), inner_hash.size());

    // Calculate the outer hash.
    return to_string(sha256(msg.data(), msg.size()));
  }
#endif
}

std::string to_hex_string(const std::string& data) {
  static const char hex_chars[] = "0123456789abcdef";
  std::string result;
  result.reserve(data.size() * 2);

  for (unsigned char c : data) {
    result.push_back(hex_chars[c >> 4]);
    result.push_back(hex_chars[c & 0x0f]);
  }

  return result;
}

}  // namespace bcache
