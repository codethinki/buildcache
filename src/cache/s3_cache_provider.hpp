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

#ifndef BUILDCACHE_S3_CACHE_PROVIDER_HPP_
#define BUILDCACHE_S3_CACHE_PROVIDER_HPP_

#include <cache/http_cache_provider.hpp>

namespace bcache {

class s3_cache_provider_t : public http_cache_provider_t {
public:
  // Override S3 specific parts of the http_cache_provider_t.
  bool connect(const std::string& host_description) override;

private:
  /// @brief Sign a string (to create an AWS authorization string) using v2 signature.
  /// @param str The string to sign.
  /// @returns the signature of the string.
  std::string sign_string(const std::string& str) const;

  /// @brief Sign a string using AWS v4 signature.
  /// @param method The HTTP method.
  /// @param key The S3 key.
  /// @param date_iso The date in ISO format.
  /// @param region The AWS region.
  /// @param payload_hash The SHA256 hash of the payload.
  /// @returns the authorization header value.
  std::string sign_string_v4(const std::string& method,
                             const std::string& key,
                             const std::string& date_iso,
                             const std::string& region,
                             const std::string& payload_hash) const;

  /// @brief Create canonical request for AWS v4 signature.
  std::string create_canonical_request(const std::string& method,
                                       const std::string& key,
                                       const std::string& date_iso,
                                       const std::string& payload_hash) const;

  /// @brief Create string to sign for AWS v4 signature.
  std::string create_string_to_sign(const std::string& canonical_request,
                                    const std::string& date_iso,
                                    const std::string& region) const;

  /// @brief Derive signing key for AWS v4 signature.
  std::string derive_signing_key(const std::string& date_stamp, const std::string& region) const;

  /// @brief Get date in ISO format for v4 signature.
  std::string get_date_iso() const;

  /// @brief Get date stamp for v4 signature.
  std::string get_date_stamp() const;

  /// @brief Extract AWS region from hostname.
  /// @returns the AWS region or "us-east-1" as default.
  std::string extract_region_from_host() const;

  std::vector<std::string> get_header(const std::string& method,
                                      const std::string& key,
                                      const std::string& payload = "") const override;

  std::string m_access;
  std::string m_secret;
};

}  // namespace bcache

#endif  // BUILDCACHE_S3_CACHE_PROVIDER_HPP_
