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

#include <base/debug_utils.hpp>
#include <base/hmac.hpp>
#include <cache/s3_cache_provider.hpp>
#include <config/configuration.hpp>

#include <cpp-base64/base64.h>
#include <ctime>
#include <iomanip>

#include <sstream>
#include <stdexcept>

namespace bcache {

std::string get_date_rfc2616_gmt() {
  // TODO(m): setlocale() is not guaranteed to be thread safe. Can we do this in a more thread safe
  // manner?

  // Set the locale to "C" (and save old locale).
  const auto* old_locale_ptr = ::setlocale(LC_ALL, nullptr);
  const auto old_locale =
      old_locale_ptr != nullptr ? std::string(::setlocale(LC_ALL, nullptr)) : std::string();
  ::setlocale(LC_ALL, "C");

  // Get the current date & time.
  time_t now = ::time(nullptr);
  struct tm tm = *::gmtime(&now);

  // Format the date & time according to RFC2616.
  char buf[100];
  if (::strftime(buf, sizeof(buf), "%a, %d %b %Y %H:%M:%S GMT", &tm) == 0) {
    throw std::runtime_error("strftime failed");
  }

  // Restore the old locale.
  ::setlocale(LC_ALL, old_locale.c_str());

  return std::string(&buf[0]);
}

bool s3_cache_provider_t::connect(const std::string& host_description) {
  // Get the access keys.
  if (config::s3_access().empty() || config::s3_secret().empty()) {
    debug::log(debug::ERROR)
        << "Missing S3 credentials (define BUILDCACHE_S3_ACCESS and BUILDCACHE_S3_SECRET)";
    return false;
  }
  m_access = config::s3_access();
  m_secret = config::s3_secret();

  return http_cache_provider_t::connect(host_description);
}

std::vector<std::string> s3_cache_provider_t::get_header(const std::string& method,
                                                         const std::string& key,
                                                         const std::string& payload) const {
  if (config::s3_signature_version() == 2) {
    // Use v2 signature (legacy).
    const std::string date_formatted = get_date_rfc2616_gmt();
    const std::string relative_path = get_path() + "/" + key;
    const std::string content_type = "application/octet-stream";

    // Generate a signature based on the S3 secret key.
    const std::string string_to_sign =
        method + "\n\n" + content_type + "\n" + date_formatted + "\n" + relative_path;
    const auto signature = sign_string(string_to_sign);

    return {"Date: " + date_formatted,
            "Content-Type: " + content_type,
            "Authorization: AWS " + m_access + ":" + signature};
  }

  if (config::s3_signature_version() == 4) {
    // Use v4 signature.
    const std::string date_iso = get_date_iso();
    const std::string region = extract_region_from_host();
    const std::string payload_hash = to_hex_string(sha256_hash(payload));
    const auto authorization = sign_string_v4(method, key, date_iso, region, payload_hash);

    return {"x-amz-date: " + date_iso,
            "x-amz-content-sha256: " + payload_hash,
            "Content-Type: application/octet-stream",
            "Authorization: " + authorization};
  }

  // The user has misconfigured the signature version.
  throw std::runtime_error("unsupported S3 signature version");
}

std::string s3_cache_provider_t::sign_string(const std::string& str) const {
  const auto hmac = sha1_hmac(m_secret, str);
  return base64_encode(reinterpret_cast<const unsigned char*>(hmac.data()),
                       static_cast<unsigned int>(hmac.size()));
}

std::string s3_cache_provider_t::get_date_iso() const {
  time_t now = ::time(nullptr);
  struct tm tm = *::gmtime(&now);

  char buf[20];
  if (::strftime(buf, sizeof(buf), "%Y%m%dT%H%M%SZ", &tm) == 0) {
    throw std::runtime_error("strftime failed for ISO date");
  }

  return std::string(buf);
}

std::string s3_cache_provider_t::get_date_stamp() const {
  time_t now = ::time(nullptr);
  struct tm tm = *::gmtime(&now);

  char buf[10];
  if (::strftime(buf, sizeof(buf), "%Y%m%d", &tm) == 0) {
    throw std::runtime_error("strftime failed for date stamp");
  }

  return std::string(buf);
}

std::string s3_cache_provider_t::extract_region_from_host() const {
  const std::string host = get_host();

  // Pattern 1: bucket.s3.REGION.amazonaws.com
  size_t s3_pos = host.find(".s3.");
  if (s3_pos != std::string::npos) {
    size_t region_start = s3_pos + 4;  // Skip ".s3."
    size_t region_end = host.find(".amazonaws.com", region_start);
    if (region_end != std::string::npos && region_end > region_start) {
      std::string region = host.substr(region_start, region_end - region_start);
      // Handle special case: bucket.s3.amazonaws.com (no region = us-east-1)
      if (!region.empty()) {
        return region;
      }
    }
  }

  // Pattern 2: s3.REGION.amazonaws.com
  if (host.find("s3.") == 0) {
    size_t region_start = 3;  // Skip "s3."
    size_t region_end = host.find(".amazonaws.com", region_start);
    if (region_end != std::string::npos && region_end > region_start) {
      std::string region = host.substr(region_start, region_end - region_start);
      if (!region.empty()) {
        return region;
      }
    }
  }

  // Pattern 3: s3-REGION.amazonaws.com (alternative format)
  if (host.find("s3-") == 0) {
    size_t region_start = 3;  // Skip "s3-"
    size_t region_end = host.find(".amazonaws.com", region_start);
    if (region_end != std::string::npos && region_end > region_start) {
      std::string region = host.substr(region_start, region_end - region_start);
      if (!region.empty()) {
        return region;
      }
    }
  }

  // Default fallback: us-east-1 (for non-AWS endpoints or unrecognized patterns)
  return "us-east-1";
}

std::string s3_cache_provider_t::create_canonical_request(const std::string& method,
                                                          const std::string& key,
                                                          const std::string& date_iso,
                                                          const std::string& payload_hash) const {
  const std::string canonical_uri = get_path() + "/" + key;
  const std::string canonical_querystring{};
  const std::string canonical_headers =
      "content-type:application/octet-stream\n"
      "host:" +
      get_host() +
      "\n"
      "x-amz-content-sha256:" +
      payload_hash +
      "\n"
      "x-amz-date:" +
      date_iso + "\n";
  const std::string signed_headers = "content-type;host;x-amz-content-sha256;x-amz-date";

  return method + "\n" + canonical_uri + "\n" + canonical_querystring + "\n" + canonical_headers +
         "\n" + signed_headers + "\n" + payload_hash;
}

std::string s3_cache_provider_t::create_string_to_sign(const std::string& canonical_request,
                                                       const std::string& date_iso,
                                                       const std::string& region) const {
  const std::string algorithm = "AWS4-HMAC-SHA256";
  const std::string credential_scope = get_date_stamp() + "/" + region + "/s3/aws4_request";
  const std::string hashed_canonical_request = to_hex_string(sha256_hash(canonical_request));

  return algorithm + "\n" + date_iso + "\n" + credential_scope + "\n" + hashed_canonical_request;
}

std::string s3_cache_provider_t::derive_signing_key(const std::string& date_stamp,
                                                    const std::string& region) const {
  const std::string k_secret = "AWS4" + m_secret;
  const auto k_date = sha256_hmac(k_secret, date_stamp);
  const auto k_region = sha256_hmac(k_date, region);
  const auto k_service = sha256_hmac(k_region, "s3");
  auto k_signing = sha256_hmac(k_service, "aws4_request");

  return k_signing;
}

std::string s3_cache_provider_t::sign_string_v4(const std::string& method,
                                                const std::string& key,
                                                const std::string& date_iso,
                                                const std::string& region,
                                                const std::string& payload_hash) const {
  const std::string canonical_request =
      create_canonical_request(method, key, date_iso, payload_hash);
  const std::string string_to_sign = create_string_to_sign(canonical_request, date_iso, region);
  const std::string signing_key = derive_signing_key(get_date_stamp(), region);
  const std::string signature = to_hex_string(sha256_hmac(signing_key, string_to_sign));

  const std::string credential_scope = get_date_stamp() + "/" + region + "/s3/aws4_request";
  const std::string credential = m_access + "/" + credential_scope;

  return "AWS4-HMAC-SHA256 Credential=" + credential +
         ", SignedHeaders=content-type;host;x-amz-content-sha256;x-amz-date" +
         ", Signature=" + signature;
}

}  // namespace bcache
