//--------------------------------------------------------------------------------------------------
// Copyright (c) 2019 Alexey Sheplyakov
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
#include <base/file_utils.hpp>
#include <base/invocation_context.hpp>
#include <config/configuration.hpp>

#include <cache/cache_stats.hpp>
#include <cjson/cJSON.h>

#include <iostream>
#include <memory>
#include <regex>
#include <string>
#include <unordered_map>
#include <vector>

namespace bcache {

namespace {

constexpr char DIRECT_HIT_COUNT[] = "direct_hit_count";
constexpr char DIRECT_MISS_COUNT[] = "direct_miss_count";
constexpr char LOCAL_HIT_COUNT[] = "local_hit_count";
constexpr char LOCAL_MISS_COUNT[] = "local_miss_count";
constexpr char REMOTE_HIT_COUNT[] = "remote_hit_count";
constexpr char REMOTE_MISS_COUNT[] = "remote_miss_count";
constexpr char DETAILED_STATS[] = "detailed_stats";

struct JSON_Deleter {
  void operator()(cJSON* obj) const {
    if (obj != nullptr) {
      cJSON_Delete(obj);
    }
  }
};

std::string stat_id_key(const std::string& stat_id) {
  return "session/" + stat_id;
}

std::string wrapper_name_key(const std::string& wrapper_name) {
  return "wrapper/" + wrapper_name;
}

}  // namespace

using JSONPtr = std::unique_ptr<cJSON, JSON_Deleter>;

bool stats_t::from_json(cJSON const* obj) noexcept {
  if (obj == nullptr) {
    return false;
  }
  auto* node = cJSON_GetObjectItemCaseSensitive(obj, DIRECT_HIT_COUNT);
  if ((node != nullptr) && (cJSON_IsNumber(node) != 0)) {
    m_direct_hit_count = node->valueint;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, DIRECT_MISS_COUNT);
  if ((node != nullptr) && (cJSON_IsNumber(node) != 0)) {
    m_direct_miss_count = node->valueint;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, LOCAL_HIT_COUNT);
  if ((node != nullptr) && (cJSON_IsNumber(node) != 0)) {
    m_local_hit_count = node->valueint;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, LOCAL_MISS_COUNT);
  if ((node != nullptr) && (cJSON_IsNumber(node) != 0)) {
    m_local_miss_count = node->valueint;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, REMOTE_HIT_COUNT);
  if ((node != nullptr) && (cJSON_IsNumber(node) != 0)) {
    m_remote_hit_count = node->valueint;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, REMOTE_MISS_COUNT);
  if ((node != nullptr) && (cJSON_IsNumber(node) != 0)) {
    m_remote_miss_count = node->valueint;
  }
  return true;
}

bool stats_t::to_json(cJSON* obj) const noexcept {
  if (obj == nullptr) {
    return false;
  }
  auto* node = cJSON_GetObjectItemCaseSensitive(obj, DIRECT_HIT_COUNT);
  if (node != nullptr) {
    cJSON_SetNumberValue(node, m_direct_hit_count);
  } else {
    node = cJSON_AddNumberToObject(obj, DIRECT_HIT_COUNT, m_direct_hit_count);
  }
  if (node == nullptr) {
    debug::log(debug::ERROR) << "failed to serialize cache_stats object";
    return false;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, DIRECT_MISS_COUNT);
  if (node != nullptr) {
    cJSON_SetNumberValue(node, m_direct_miss_count);
  } else {
    node = cJSON_AddNumberToObject(obj, DIRECT_MISS_COUNT, m_direct_miss_count);
  }
  if (node == nullptr) {
    debug::log(debug::ERROR) << "failed to serialize cache_stats object";
    return false;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, LOCAL_HIT_COUNT);
  if (node != nullptr) {
    cJSON_SetNumberValue(node, m_local_hit_count);
  } else {
    node = cJSON_AddNumberToObject(obj, LOCAL_HIT_COUNT, m_local_hit_count);
  }
  if (node == nullptr) {
    debug::log(debug::ERROR) << "failed to serialize cache_stats object";
    return false;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, LOCAL_MISS_COUNT);
  if (node != nullptr) {
    cJSON_SetNumberValue(node, m_local_miss_count);
  } else {
    node = cJSON_AddNumberToObject(obj, LOCAL_MISS_COUNT, m_local_miss_count);
  }
  if (node == nullptr) {
    debug::log(debug::ERROR) << "failed to serialize cache_stats object";
    return false;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, REMOTE_HIT_COUNT);
  if (node != nullptr) {
    cJSON_SetNumberValue(node, m_remote_hit_count);
  } else {
    node = cJSON_AddNumberToObject(obj, REMOTE_HIT_COUNT, m_remote_hit_count);
  }
  if (node == nullptr) {
    debug::log(debug::ERROR) << "failed to serialize cache_stats object";
    return false;
  }
  node = cJSON_GetObjectItemCaseSensitive(obj, REMOTE_MISS_COUNT);
  if (node != nullptr) {
    cJSON_SetNumberValue(node, m_remote_miss_count);
  } else {
    node = cJSON_AddNumberToObject(obj, REMOTE_MISS_COUNT, m_remote_miss_count);
  }
  if (node == nullptr) {
    debug::log(debug::ERROR) << "failed to serialize cache_stats object";
    return false;
  }

  return true;
}

void stats_t::dump(std::ostream& os, const std::string& prefix) const {
  os << prefix << "Direct hits:       " << m_direct_hit_count << '\n';
  os << prefix << "Direct misses:     " << m_direct_miss_count << '\n';
  os << prefix << "Local hits:        " << m_local_hit_count << '\n';
  os << prefix << "Local misses:      " << m_local_miss_count << '\n';
  os << prefix << "Remote hits:       " << m_remote_hit_count << '\n';
  os << prefix << "Remote misses:     " << m_remote_miss_count << '\n';
  os << prefix << "Misses:            " << global_miss_count() << '\n';
  os << prefix << "Direct hit ratio:  " << direct_hit_ratio() << '%' << '\n';
  os << prefix << "Local hit ratio:   " << local_hit_ratio() << '%' << '\n';
  os << prefix << "Remote hit ratio:  " << remote_hit_ratio() << '%' << '\n';
  os << prefix << "Hit ratio:         " << global_hit_ratio() << '%' << '\n';
}

cache_stats_t::cache_stats_t(stats_t stats) : m_overall_stats(stats) {
  if (bcache::config::has_stat_id()) {
    m_detailed_stats[stat_id_key(bcache::config::stat_id())] = stats;
  }
  if (bcache::invocation::has_wrapper_name()) {
    m_detailed_stats[wrapper_name_key(bcache::invocation::wrapper_name())] = stats;
  }
}

bool cache_stats_t::from_file(const std::string& path) noexcept {
  if (!file::file_exists(path)) {
    return false;
  }
  JSONPtr ptr;
  try {
    const auto str = file::read(path);
    ptr.reset(cJSON_Parse(str.c_str()));
  } catch (...) {
    return false;
  }
  return from_json(ptr.get());
}

bool cache_stats_t::from_json(cJSON const* obj) noexcept {
  if (obj == nullptr) {
    return false;
  }
  if (!m_overall_stats.from_json(obj)) {
    return false;
  }
  auto* node = cJSON_GetObjectItemCaseSensitive(obj, DETAILED_STATS);
  if ((node != nullptr) && (cJSON_IsObject(node) != 0)) {
    const cJSON* wrapper = nullptr;
    cJSON_ArrayForEach(wrapper, node) {
      if ((wrapper != nullptr) && (cJSON_IsObject(wrapper) != 0)) {
        m_detailed_stats[wrapper->string].from_json(wrapper);
      }
    }
  }
  return true;
}

bool cache_stats_t::to_json(cJSON* obj) const noexcept {
  if (obj == nullptr) {
    return false;
  }
  if (!m_overall_stats.to_json(obj)) {
    return false;
  }
  if (m_detailed_stats.empty()) {
    return true;
  }
  auto* container = cJSON_GetObjectItemCaseSensitive(obj, DETAILED_STATS);
  if (container == nullptr) {
    container = cJSON_AddObjectToObject(obj, DETAILED_STATS);
  }
  if (container == nullptr) {
    debug::log(debug::ERROR) << "failed to serialize cache_stats object";
    return false;
  }
  for (const auto& entry : m_detailed_stats) {
    auto* node = cJSON_GetObjectItemCaseSensitive(container, entry.first.c_str());
    if (node == nullptr) {
      node = cJSON_AddObjectToObject(container, entry.first.c_str());
    }
    entry.second.to_json(node);
  }
  return true;
}

bool cache_stats_t::to_file(const std::string& path) const noexcept {
  JSONPtr jsonptr{cJSON_CreateObject()};
  if (!jsonptr) {
    return false;
  }
  if (!to_json(jsonptr.get())) {
    return false;
  }
  std::unique_ptr<char, decltype(&cJSON_free)> str{nullptr, cJSON_free};
  str.reset(cJSON_Print(jsonptr.get()));
  if (str) {
    try {
      file::create_dir_with_parents(file::get_dir_part(path));
      file::write(std::string(str.get()), path);
      return true;
    } catch (...) {
    }
  }
  return false;
}

void cache_stats_t::clear_wrapper_or_session() {
  std::vector<std::string> entries;
  for (const auto& entry : m_detailed_stats) {
    if (std::regex_match(entry.first, bcache::invocation::stats_filter())) {
      entries.push_back(entry.first);
    }
  }
  if (!entries.empty()) {
    for (const auto& entry : entries) {
      m_detailed_stats.erase(entry);
    }
  }
}

void cache_stats_t::dump(std::ostream& os, const std::string& prefix) const {
  m_overall_stats.dump(os, prefix);

  std::vector<std::string> entries;
  for (const auto& entry : m_detailed_stats) {
    if (std::regex_match(entry.first, bcache::invocation::stats_filter())) {
      entries.push_back(entry.first);
    }
  }
  if (!entries.empty()) {
    std::sort(entries.begin(), entries.end());
    os << prefix << "Detailed statistics:\n";
    std::string indent = prefix + prefix;
    indent += prefix;
    for (const auto& entry : entries) {
      os << prefix << prefix << entry << ":\n";
      m_detailed_stats.at(entry).dump(os, indent);
    }
  }
}

}  // namespace bcache
