//--------------------------------------------------------------------------------------------------
// Copyright (c) 2018 Marcus Geelnard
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

#include <wrappers/msvc_wrapper.hpp>

#include <base/debug_utils.hpp>
#include <base/env_utils.hpp>
#include <base/hasher.hpp>
#include <base/unicode_utils.hpp>
#include <cache/data_store.hpp>
#include <config/configuration.hpp>
#include <sys/sys_utils.hpp>

#include <codecvt>
#include <cstdlib>
#include <algorithm>
#include <fstream>
#include <locale>
#include <regex>
#include <set>
#include <stdexcept>

namespace bcache {
namespace {
// Tick this to a new number if the format has changed in a non-backwards-compatible way.
const std::string HASH_VERSION = "2";

// When cl.exe is started from Visual Studio, it explicitly sends certain output to the IDE
// process. This prevents capturing output otherwise written to stderr or stdout. The
// redirection is controlled by the VS_UNICODE_OUTPUT environment variable.
const std::string ENV_VS_OUTPUT_REDIRECTION = "VS_UNICODE_OUTPUT";

bool is_source_file(const std::string& arg) {
  const auto ext = lower_case(file::get_extension(arg));
  return ((ext == ".cpp") || (ext == ".cc") || (ext == ".cxx") || (ext == ".c"));
}

bool is_object_file(const std::string& file_ext) {
  const auto ext = lower_case(file_ext);
  return ((ext == ".obj") || (ext == ".o"));
}

bool arg_starts_with(const std::string& str, const std::string& sub_str) {
  const auto size = sub_str.size();
  const auto is_flag = (size >= 1) && ((str[0] == '/') || (str[0] == '-'));
  return is_flag && ((str.size() >= (size + 1)) && (str.substr(1, size) == sub_str));
}

bool arg_equals(const std::string& str, const std::string& sub_str) {
  const auto size = sub_str.size();
  const auto is_flag = (size >= 1) && ((str[0] == '/') || (str[0] == '-'));
  return is_flag && ((str.size() >= (size + 1)) && (str.substr(1) == sub_str));
}

// Apparently some cl.exe arguments can be specified with an optional colon separator (e.g.
// both "/Fooutput.obj" and "/Fo:output.obj" are valid).
std::string drop_leading_colon(const std::string& s) {
  if (s.length() > 0 && s[0] == ':') {
    return s.substr(1);
  }
  return s;
}

const std::string PCH_HASH_CACHE_NAME = "msvc_pchhash";
const time::seconds_t PCH_HASH_CACHE_LIFE_TIME = 300;  // Five minutes.

// Hash a .pch file and return the hash as a hex string (uncached, direct I/O).
std::string get_pch_hash(const std::string& pch_path) {
  hasher_t pch_hasher;
  pch_hasher.update_from_file(pch_path);
  return pch_hasher.final().as_string();
}

// Return the content hash of a .pch file, using a metadata-keyed cache (path + size + mtime)
// to avoid re-hashing large files on every invocation. The cache is shared between concurrent
// BuildCache processes via the data store, so only the first process pays the full I/O cost.
// Falls back to direct hashing if the data store is unavailable (same pattern as
// get_program_id_cached in program_wrapper.cpp).
std::string get_pch_hash_cached(const std::string& pch_path) {
  try {
    const auto file_info = file::get_file_info(pch_path);
    const auto key_str = file_info.path() + ":" + std::to_string(file_info.size()) + ":" +
                         std::to_string(file_info.modify_time());
    hasher_t key_hasher;
    key_hasher.update(key_str);
    const auto key = key_hasher.final().as_string();

    data_store_t store(PCH_HASH_CACHE_NAME);
    const auto item = store.get_item(key);
    if (item.is_valid()) {
      debug::log(debug::DEBUG) << "Found cached PCH hash for " << pch_path;
      return item.value();
    }

    debug::log(debug::DEBUG) << "PCH hash cache miss for " << pch_path << ", hashing full file";
    auto pch_hash = get_pch_hash(pch_path);
    store.store_item(key, pch_hash, PCH_HASH_CACHE_LIFE_TIME);
    return pch_hash;
  } catch (std::exception& e) {
    debug::log(debug::ERROR) << "Unable to get cached PCH hash: " << e.what();
  }

  return get_pch_hash(pch_path);
}

// Find the .pch file path for a /Yu (use precompiled header) compilation.
// Resolution order: /Fp flag, /Yu header name derivation, source file fallback.
std::string get_yu_pch_path(const string_list_t& args) {
  // /Fp takes highest priority.
  const auto is_fp_arg = [](const std::string& arg) { return arg_starts_with(arg, "Fp"); };
  const auto fp = std::find_if(args.begin(), args.end(), is_fp_arg);
  if (fp != args.end()) {
    return drop_leading_colon(fp->substr(3));
  }

  // Derive from /Yu header name.
  const auto is_yu_arg = [](const std::string& arg) { return arg_starts_with(arg, "Yu"); };
  const auto yu = std::find_if(args.begin(), args.end(), is_yu_arg);
  if (yu != args.end()) {
    const auto name = drop_leading_colon(yu->substr(3));
    if (!name.empty()) {
      return file::change_extension(name, ".pch");
    }
  }

  // Fall back to the source file's base name + ".pch".
  const auto src = std::find_if(args.begin(), args.end(), is_source_file);
  if (src != args.end()) {
    return file::change_extension(file::resolve_path(*src), ".pch");
  }

  return std::string();
}

std::string get_pch_file(const string_list_t& args) {
  // /Fp takes highest priority.
  const auto is_fp_arg = [](const std::string& arg) { return arg_starts_with(arg, "Fp"); };
  const auto fp = std::find_if(args.begin(), args.end(), is_fp_arg);
  if (fp != args.end()) {
    return drop_leading_colon(fp->substr(3));
  }

  // Next, derive the name from the /Yc argument if one was given.
  const auto is_yc_arg_with_filename = [](const std::string& arg) {
    return arg_starts_with(arg, "Yc");
  };
  const auto yc = std::find_if(args.begin(), args.end(), is_yc_arg_with_filename);
  if (yc != args.end() && !drop_leading_colon(yc->substr(3)).empty()) {
    return file::change_extension(drop_leading_colon(yc->substr(3)), ".pch");
  }

  // Fall back to the source file's base name + ".pch".
  const auto src = std::find_if(args.begin(), args.end(), is_source_file);
  if (src == args.end()) {
    throw std::runtime_error("Unable to determine precompiled header output file.");
  }

  return file::change_extension(file::resolve_path(*src), ".pch");
}

bool has_show_includes(const string_list_t& args) {
  for (const auto& arg : args) {
    if (arg_equals(arg, "showIncludes")) {
      return true;
    }
  }
  return false;
}

// Remove "Note: including file:" lines from a captured stdout string. These lines embed absolute
// workspace paths and must not be stored verbatim in the cache.
std::string strip_show_includes_output(const std::string& str) {
  constexpr char INCPATH_LINE[] = "Note: including file:";
  string_list_t lines(str, "\n");
  string_list_t filtered;
  for (const auto& line : lines) {
    if (line.find(INCPATH_LINE) == std::string::npos) {
      filtered += line;
    }
  }
  return filtered.join("\n");
}

string_list_t make_preprocessor_cmd(const string_list_t& args) {
  string_list_t preprocess_args;
  std::string source_file;

  // Drop arguments that we do not want/need, and check if the build will produce debug/coverage
  // info.
  bool has_debug_symbols = false;
  bool has_coverage_output = false;
  for (const auto& arg : args) {
    if (is_source_file(arg)) {
      if (!source_file.empty()) {
        throw std::runtime_error("Only a single source file is supported.");
      }
      source_file = arg;
      continue;
    }
    if (arg_equals(arg, "c") || arg_starts_with(arg, "Fo") || arg_equals(arg, "C") ||
        arg_equals(arg, "E") || arg_equals(arg, "EP") || arg_equals(arg, "-") ||
        arg_starts_with(arg, "Yc") || arg_starts_with(arg, "Yu") || arg_starts_with(arg, "Fp") ||
        arg_equals(arg, "showIncludes")) {
      continue;
    }
    if (arg_equals(arg, "Z7") || arg_equals(arg, "Zi") || arg_equals(arg, "ZI")) {
      has_debug_symbols = true;
    }
    if (arg_equals(arg, "DEBUG") || arg_equals(arg, "DEBUG:FULL") || arg_equals(arg, "Zi") ||
        arg_equals(arg, "ZI")) {
      has_coverage_output = true;
    }
    preprocess_args += arg;
  }

  // Should we inhibit line info in the preprocessed output?
  const bool debug_symbols_required =
      has_debug_symbols && (config::accuracy() >= config::cache_accuracy_t::STRICT);
  const bool coverage_symbols_required =
      has_coverage_output && (config::accuracy() >= config::cache_accuracy_t::DEFAULT);
  const bool inhibit_line_info = !(debug_symbols_required || coverage_symbols_required);

  // Append the required arguments for producing preprocessed output.
  if (inhibit_line_info) {
    preprocess_args += std::string("/EP");
  } else {
    preprocess_args += std::string("/E");
  }

  // Add argument for listing include files (used for direct mode and for cache hit regeneration).
  preprocess_args += std::string("/showIncludes");

  // Add source file to the end of the command line.
  if (source_file.empty()) {
    throw std::runtime_error("Missing source file.");
  }
  preprocess_args += std::string("--");
  preprocess_args += source_file;

  return preprocess_args;
}

string_list_t get_include_files(const std::string& std_err) {
  // Turn the std_err string into a list of strings.
  // TODO(m): Is this correct on Windows for instance?
  string_list_t lines(std_err, "\n");

  // Extract all unique include paths. Include path references in std_err start with the prefix
  // "Note: including file:", followed by one or more space characters, and finally the full path.
  //
  // See: https://docs.microsoft.com/en-us/cpp/build/reference/showincludes-list-include-files
  std::set<std::string> includes;
  constexpr char INCPATH_LINE[] = "Note: including file:";
  constexpr size_t INCPATH_LINE_SIZE = sizeof(INCPATH_LINE);
  for (const auto& line : lines) {
    const auto start = line.find(INCPATH_LINE);
    if (start != std::string::npos) {
      const auto include = strip(line.substr(start + INCPATH_LINE_SIZE));
      includes.insert(file::resolve_path(include));
    }
  }

  // Convert the set of includes to a list of strings.
  string_list_t result;
  for (const auto& include : includes) {
    result += include;
  }
  return result;
}
}  // namespace

msvc_wrapper_t::msvc_wrapper_t(const file::exe_path_t& exe_path,
                               const string_list_t& args,
                               const std::string& name)
    : program_wrapper_t(exe_path, args, name) {
}

void msvc_wrapper_t::resolve_args() {
  // Iterate over all args and load any response files that we encounter.
  m_args.clear();
  for (const auto& arg : m_unresolved_args) {
    if (arg.substr(0, 1) == "@") {
      std::ifstream file(arg.substr(1));
      if (file.is_open()) {
        // Look for UTF-16 BOM.
        int byte0 = file.get();
        int byte1 = file.get();
        if ((byte0 == 0xff && byte1 == 0xfe) || (byte0 == 0xfe && byte1 == 0xff)) {
          // Reopen stream knowing the file is UTF-16 encoded.
          file.close();
          std::wifstream wfile(arg.substr(1), std::ios::binary);
          wfile.imbue(std::locale(wfile.getloc(),
                                  new std::codecvt_utf16<wchar_t, 0x10ffff, std::consume_header>));
          std::wstring wline;
          while (std::getline(wfile, wline)) {
            m_args += string_list_t::split_args(strip(ucs2_to_utf8(wline)));
          }
        } else {
          // Assume UTF-8.
          file.clear();
          file.seekg(0);
          std::string line;
          while (std::getline(file, line)) {
            m_args += string_list_t::split_args(strip(line));
          }
        }
      }
    } else {
      m_args += arg;
    }
  }
}

bool msvc_wrapper_t::can_handle_command() {
  // Is this the right compiler?
  const auto cmd = lower_case(file::get_file_part(m_exe_path.real_path(), false));
  return (cmd == "cl");
}

string_list_t msvc_wrapper_t::get_capabilities() {
  // direct_mode - We support direct mode.
  // hard_links  - We can use hard links since MSVC will never overwrite already existing files.
  return string_list_t{"direct_mode", "hard_links"};
}

std::map<std::string, expected_file_t> msvc_wrapper_t::get_build_files() {
  std::map<std::string, expected_file_t> files;
  auto found_object_file = false;
  for (const auto& arg : m_args) {
    if (arg_starts_with(arg, "Fo") && is_object_file(file::get_extension(arg))) {
      if (found_object_file) {
        throw std::runtime_error("Only a single target object file can be specified.");
      }
      files["object"] = {drop_leading_colon(arg.substr(3)), true};
      found_object_file = true;
    } else if (arg_starts_with(arg, "Yc")) {
      files["pch"] = {get_pch_file(m_args), true};
    }
  }
  if (!found_object_file) {
    throw std::runtime_error("Unable to get the target object file.");
  }
  return files;
}

std::string msvc_wrapper_t::get_program_id() {
  // TODO(m): Add things like executable file size too.

  // Get the version string for the compiler.
  // Just calling "cl.exe" will return the version information. Note, though, that the version
  // information is given on stderr.
  scoped_unset_env_t scoped_off(ENV_VS_OUTPUT_REDIRECTION);

  string_list_t version_args;
  version_args += m_args[0];

  const auto result = sys::run(version_args, true);
  if (result.std_err.empty()) {
    throw std::runtime_error("Unable to get the compiler version information string.");
  }

  return HASH_VERSION + result.std_err;
}

string_list_t msvc_wrapper_t::get_relevant_arguments() {
  string_list_t filtered_args;

  // The first argument is the compiler binary without the path.
  filtered_args += file::get_file_part(m_args[0]);

  // Note: We always skip the first arg since we have handled it already.
  bool skip_next_arg = true;
  for (const auto& arg : m_args) {
    if (!skip_next_arg) {
      // Generally unwanted argument (things that will not change how we go from preprocessed code
      // to binary object files)?
      const auto first_two_chars = arg.substr(0, 2);
      const bool is_unwanted_arg =
          ((arg_equals(first_two_chars, "F") && !arg_equals(arg, "F")) ||
           arg_equals(first_two_chars, "I") || arg_equals(first_two_chars, "D") ||
           is_source_file(arg) || arg_equals(arg, "-"));

      if (!is_unwanted_arg) {
        filtered_args += arg;
      }
    } else {
      skip_next_arg = false;
    }
  }

  debug::log(debug::DEBUG) << "Filtered arguments: " << filtered_args.join(" ", true);

  return filtered_args;
}

string_list_t msvc_wrapper_t::get_relevant_direct_mode_arguments() {
  string_list_t filtered_args;

  // The first argument is the compiler binary without the path.
  filtered_args += file::get_file_part(m_args[0]);

  // Note: Unlike get_relevant_arguments(), we keep most /F* arguments here (e.g. /FI, /Fd, /Fp),
  // since there is no preprocessing step to otherwise capture their effect on the (direct mode)
  // cache key (e.g. /FI force-includes a header whose content would otherwise go unaccounted for).
  // We only strip /Fo (object file path) and /Fe (executable file path), since they purely control
  // where output is written and may differ on every invocation (e.g. a generated temporary path)
  // without affecting the cached result.
  // Note: We always skip the first arg since we have handled it already.
  bool skip_next_arg = true;
  for (const auto& arg : m_args) {
    if (!skip_next_arg) {
      const bool is_unwanted_arg = arg_starts_with(arg, "Fo") || arg_starts_with(arg, "Fe");

      if (!is_unwanted_arg) {
        filtered_args += arg;
      }
    } else {
      skip_next_arg = false;
    }
  }

  return filtered_args;
}

std::map<std::string, std::string> msvc_wrapper_t::get_relevant_env_vars() {
  // According to this: https://msdn.microsoft.com/en-us/library/kezkeayy.aspx
  // ...the following environment variables are relevant for compilation results: CL, _CL_
  static const std::string CL_ENV_VARS[] = {"CL", "_CL_"};
  std::map<std::string, std::string> env_vars;
  for (const auto& key : CL_ENV_VARS) {
    const auto* value = std::getenv(key.c_str());
    if (value != nullptr) {
      env_vars[key] = std::string(value);
    }
  }
  return env_vars;
}

std::string msvc_wrapper_t::get_hash_extra_content() {
  // When using precompiled headers (/Yu), hash the .pch file content into the cache key.
  // This ensures that cached .obj files are keyed to the specific PCH they were compiled against,
  // preventing /Z7 type info signature mismatches (LNK4206 linker warnings) when .obj files
  // from different compilation sessions reference incompatible precompiled type info in StdAfx.obj.
  //
  // The .pch content hash is cached in the data store (keyed by path + size + mtime) to avoid
  // re-hashing large .pch files (often 100-400+ MB) on every source file compilation. The cache
  // is shared between concurrent BuildCache processes.
  bool has_yu = false;
  for (const auto& arg : m_args) {
    if (arg_starts_with(arg, "Yu")) {
      has_yu = true;
      break;
    }
  }

  if (has_yu) {
    const auto pch_path = get_yu_pch_path(m_args);
    if (!pch_path.empty() && file::file_exists(pch_path)) {
      return get_pch_hash_cached(pch_path);
    }
  }

  return std::string();
}

string_list_t msvc_wrapper_t::get_input_files() {
  string_list_t input_files;
  for (const auto& arg : m_args) {
    if (is_source_file(arg)) {
      input_files += file::resolve_path(arg);
    }
  }
  return input_files;
}

std::string msvc_wrapper_t::preprocess_source() {
  // Check if this is a compilation command that we support.
  auto is_object_compilation = false;
  auto has_object_output = false;
  for (const auto& arg : m_args) {
    if (arg_equals(arg, "c")) {
      is_object_compilation = true;
    } else if (arg_starts_with(arg, "Fo") && (is_object_file(file::get_extension(arg)))) {
      has_object_output = true;
    } else if (arg_equals(arg, "Zi") || arg_equals(arg, "ZI")) {
      throw std::runtime_error("PDB generation is not supported.");
    }
  }
  if ((!is_object_compilation) || (!has_object_output)) {
    throw std::runtime_error("Unsupported compilation command.");
  }

  // Disable unwanted printing of source file name in Visual Studio.
  scoped_unset_env_t scoped_off(ENV_VS_OUTPUT_REDIRECTION);

  // Run the preprocessor step.
  const auto preprocessor_args = make_preprocessor_cmd(m_args);
  auto result = sys::run(preprocessor_args);
  if (result.return_code != 0) {
    throw std::runtime_error("Preprocessing command was unsuccessful.");
  }

  // Collect all the include files. They are reported in std_err.
  m_implicit_input_files = get_include_files(result.std_err);

  // Return the preprocessed file (from stdout).
  return result.std_out;
}

std::string msvc_wrapper_t::get_post_preprocess_hash_content() {
  // For a /Yc (PCH-creation) compile the .pch is registered as a cached build output (see
  // get_build_files), so a cache hit RESTORES a stored .pch. But the .pch snapshots the COMPLETE
  // preprocessor/declaration state of the header closure - including macros and declarations this
  // TU never expands itself (they are consumed by OTHER /Yu units). The preprocessed output that
  // keys the preprocessor mode is blind to those, so renaming such a symbol in a PCH header leaves
  // the key unchanged -> false hit -> a stale .pch is restored (with a fresh mtime) and every /Yu
  // consumer then fails to compile against it. Fold each implicit include's CONTENT hash into the
  // key so the PCH entry tracks any header change - what direct mode already validates, applied
  // here to the preprocessor-mode fall-back too. m_implicit_input_files is populated by the
  // preceding preprocess_source(); we only hash content (not paths), so the key stays portable.
  const auto is_yc_arg = [](const std::string& arg) { return arg_starts_with(arg, "Yc"); };
  if (std::find_if(m_args.begin(), m_args.end(), is_yc_arg) == m_args.end()) {
    return std::string();
  }

  hasher_t inc_hasher;
  for (const auto& include : m_implicit_input_files) {
    inc_hasher.update_from_file(include);
  }
  return inc_hasher.final().as_string();
}

void msvc_wrapper_t::finalize_after_hit() {
  if (!has_show_includes(m_args)) {
    return;
  }

  // Re-emit "Note: including file:" lines with the correct paths for the current workspace.
  // The cached stdout has these lines stripped (see run_for_miss), so we regenerate them here
  // from m_implicit_input_files which always reflects the actual current include paths.
  std::string output;
  for (const auto& include : m_implicit_input_files) {
    output += "Note: including file: " + include + "\n";
  }
  sys::print_raw_stdout(output);
}

sys::run_result_t msvc_wrapper_t::run_for_miss() {
  // Capture printed source file name (stdout) in cache entry.
  scoped_unset_env_t scoped_off(ENV_VS_OUTPUT_REDIRECTION);
  auto result = program_wrapper_t::run_for_miss();

  if (has_show_includes(m_args)) {
    // Strip "Note: including file:" lines from the stdout before caching. These lines embed
    // absolute paths from the current workspace and would be incorrect when replayed in a
    // different workspace. They are regenerated on cache hit by finalize_after_hit() instead.
    result.std_out = strip_show_includes_output(result.std_out);
  }

  return result;
}

}  // namespace bcache
