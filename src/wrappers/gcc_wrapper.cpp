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

#include <wrappers/gcc_wrapper.hpp>

#include <base/debug_utils.hpp>
#include <base/file_utils.hpp>
#include <base/hasher.hpp>
#include <base/string_list.hpp>
#include <base/unicode_utils.hpp>
#include <cache/data_store.hpp>
#include <config/configuration.hpp>
#include <sys/sys_utils.hpp>

#include <algorithm>
#include <fstream>
#include <regex>
#include <set>
#include <stdexcept>

namespace bcache {
namespace {
// Tick this to a new number if the format has changed in a non-backwards-compatible way.
const std::string HASH_VERSION = "5";

bool has_debug_symbols(const string_list_t& args) {
  // TODO(m): Handle more debug options (e.g. -g0, -gxcoff3, ...).
  const std::set<std::string> debug_options = {"-g",
                                               "-ggdb",
                                               "-gdwarf",
                                               "-gdwarf-2",
                                               "-gdwarf-3",
                                               "-gdwarf-4",
                                               "-gdwarf-5",
                                               "-gstabs",
                                               "-gstabs+",
                                               "-gxcoff",
                                               "-gxcoff+",
                                               "-gvms"};

  for (const auto& arg : args) {
    if (debug_options.find(arg) != debug_options.end()) {
      return true;
    }
  }
  return false;
}

bool has_coverage_gcno_output(const string_list_t& args) {
  const std::set<std::string> coverage_options = {
      "-ftest-coverage", "-fprofile-arcs", "--coverage"};

  for (const auto& arg : args) {
    if (coverage_options.find(arg) != coverage_options.end()) {
      return true;
    }
  }
  return false;
}

bool has_clang_coverage_output(const string_list_t& args) {
  for (const auto& arg : args) {
    if (arg == "-fprofile-instr-generate") {
      return true;
    }
  }
  return false;
}

string_list_t make_preprocessor_cmd(const string_list_t& args,
                                    const std::string& preprocessed_file) {
  string_list_t preprocess_args;

  // Drop arguments that we do not want/need.
  bool drop_next_arg = false;
  for (const auto& arg : args) {
    auto drop_this_arg = drop_next_arg;
    drop_next_arg = false;
    if (arg == "-c") {
      drop_this_arg = true;
    } else if (arg == "-o") {
      drop_this_arg = true;
      drop_next_arg = true;
    } else if (arg == "-MF" || arg == "-MT" || arg == "-MQ") {
      drop_this_arg = true;
      drop_next_arg = true;
    } else if (starts_with(arg, "-M")) {
      // We don't want to generate any dependency files when running the preprocessor.
      drop_this_arg = true;
    }
    if (!drop_this_arg) {
      preprocess_args += arg;
    }
  }

  // Should we inhibit line info in the preprocessed output?
  const bool debug_symbols_required =
      has_debug_symbols(args) && (config::accuracy() >= config::cache_accuracy_t::STRICT);
  const bool coverage_symbols_required =
      (has_coverage_gcno_output(args) || has_clang_coverage_output(args)) &&
      (config::accuracy() >= config::cache_accuracy_t::DEFAULT);
  const bool inhibit_line_info = !(debug_symbols_required || coverage_symbols_required);

  // Append the required arguments for producing preprocessed output.
  preprocess_args += std::string("-E");
  if (inhibit_line_info) {
    preprocess_args += std::string("-P");
  }
  preprocess_args += std::string("-o");
  preprocess_args += preprocessed_file;

  // Add argument for listing include files (used for direct mode and dependency files).
  preprocess_args += std::string("-H");  // Supported by gcc, clang and ghc

  return preprocess_args;
}

bool creates_precompiled_header(const string_list_t& args) {
  return std::any_of(args.begin(), args.end(), [](const std::string& arg) {
    // E.g. "-x c++-header" or "-o foo.h.gch".
    return ends_with(arg, "-header") || ends_with(arg, ".gch");
  });
}

bool has_include_arg(const string_list_t& args) {
  return std::any_of(args.begin(), args.end(), [](const std::string& arg) {
    // E.g. "-include cmake_pch.hxx" or "-include-pch cmake_pch.hxx.pch".
    return starts_with(arg, "-include");
  });
}

// Get all the prerequisites, except the source files, of a dependency file with a single rule.
string_list_t get_prerequisites(const std::string& dependency_file,
                                const string_list_t& source_files) {
  const auto rule = file::read(dependency_file);
  const std::regex path_re(R"((\\[ #]|[^\s\\]|\\(?=\S))+)");
  const std::regex escape_re(R"(\\([ #])|\$(\$))");

  string_list_t result;
  const auto prerequisites_start = rule.begin() + static_cast<std::ptrdiff_t>(rule.find(": ") + 1U);
  for (std::sregex_iterator it(prerequisites_start, rule.end(), path_re), end; it != end; ++it) {
    const auto path = file::resolve_path(std::regex_replace(it->str(), escape_re, "$1$2"));
    if (std::find(source_files.begin(), source_files.end(), path) == source_files.end()) {
      result += path;
    }
  }
  return result;
}

// Check a few different known alternative names of a file, in the same directory as the invoked
// program, and see if any of them is an identical copy of the invoked program.
bool is_file_identical_to(const std::string& path,
                          const std::initializer_list<std::string>& alternative_names) {
  // Get the file info of the invoked program.
  const auto reference_info = file::get_file_info(path);

  // We compute the hash of the reference file on demand (we may not need it).
  bool reference_hash_computed = false;
  hasher_t::hash_t reference_hash;

  // Try the different alternative names.
  const auto dir = file::get_dir_part(path);
  for (const auto& alternative_name : alternative_names) {
    const auto alt_path = file::append_path(dir, alternative_name);

    try {
      const auto alt_info = file::get_file_info(alt_path);

      if (alt_info.size() == reference_info.size()) {
        // The files have equal size, so they are potentially identical.
        if (reference_info.inode() != 0U && alt_info.inode() == reference_info.inode()) {
          // The files have equal inode numbers, so they are hard links to the same data.
          return true;
        }

        // Compute the reference hash if needed.
        if (!reference_hash_computed) {
          hasher_t hasher;
          hasher.update_from_file(reference_info.path());
          reference_hash = hasher.final();
          reference_hash_computed = true;
        }

        // Check if the files have the same contents.
        hasher_t hasher;
        hasher.update_from_file(alt_info.path());
        if (hasher.final() == reference_hash) {
          return true;
        }
      }
    } catch (const std::runtime_error&) {
      // The file does not exist: Ignore.
    }
  }

  return false;
}

}  // namespace

bool gcc_wrapper_t::is_arg_plus_file_name(const std::string& arg) {
  // Is this an argument that is followed by a file path?
  static const std::set<std::string> path_args = {"-I", "-MF", "-MT", "-MQ", "-o"};
  return path_args.find(arg) != path_args.end();
}

bool gcc_wrapper_t::is_source_file(const std::string& arg) {
  static const std::set<std::string> source_exts = {".c", ".cc", ".cpp", ".cxx", ".m", ".mm"};
  const auto ext = lower_case(file::get_extension(arg));
  return source_exts.find(ext) != source_exts.end();
}

gcc_wrapper_t::gcc_wrapper_t(const file::exe_path_t& exe_path,
                             const string_list_t& args,
                             const std::string& name)
    : program_wrapper_t(exe_path, args, name) {
}

void gcc_wrapper_t::resolve_args() {
  // Iterate over all args and load any response files that we encounter.
  m_args = parse_args(m_unresolved_args);
}

string_list_t gcc_wrapper_t::parse_args(const string_list_t& args) {
  string_list_t parsed_args;

  for (const auto& arg : args) {
    if (arg.substr(0, 1) == "@") {
      parsed_args += parse_response_file(arg.substr(1));
    } else {
      parsed_args += arg;
    }
  }

  return parsed_args;
}

string_list_t gcc_wrapper_t::parse_response_file(const std::string& filename) {
  string_list_t parsed_file_contents;

  std::ifstream response_file(filename);
  if (response_file.is_open()) {
    std::string line;
    while (std::getline(response_file, line)) {
      parsed_file_contents += parse_args(string_list_t::split_args(line));
    }
  } else {
    // Unable to open the specified file.  GCC says to leave the argument parameter as-is.
    parsed_file_contents += (std::string("@") + filename);
  }

  return parsed_file_contents;
}

string_list_t gcc_wrapper_t::get_include_files(const std::string& std_err) const {
  // Turn the std_err string into a list of strings.
  // TODO(m): Is this correct on Windows for instance?
  string_list_t lines(std_err, "\n");

  // TODO(m): Also include implicit includes such as "/usr/include/stdc-predef.h".

  // Extract all unique include paths. Include path references in std_err start with one or more
  // periods (.) followed by a single space character, and finally the full path. In the regex we
  // also trim leading and trailing whitespaces from the path, just for good measure.
  const std::regex incpath_re(R"(\.+\s+(.*[^\s])\s*)");
  std::set<std::string> includes;
  for (const auto& line : lines) {
    std::smatch match;
    if (std::regex_match(line, match, incpath_re)) {
      if (match.size() == 2) {
        const auto& include = match[1].str();
        includes.insert(file::resolve_path(include));
      }
    }
  }

  // Convert the set of includes to a list of strings.
  string_list_t result;
  for (const auto& include : includes) {
    result += include;
  }
  return result;
}

void gcc_wrapper_t::maybe_generate_dependency_file() const {
  // Get the paths to input and output files from the command line.
  std::string srcfile;
  std::string target;
  std::string depfile;
  bool create_depfile = false;
  bool forced_target = false;
  bool phony_targets = false;
  for (size_t i = 0U; i < m_args.size(); ++i) {
    const auto next_idx = i + 1U;
    if ((m_args[i] == "-M") || (m_args[i] == "-MM") || (m_args[i] == "-MD") ||
        (m_args[i] == "-MMD")) {
      // TODO(m): Handle semantic differences between -M and -MD etc.
      create_depfile = true;
    } else if (m_args[i] == "-MP") {
      // Dummy header rules let make tolerate deleted headers. Skip the rule
      // block when there are no headers to avoid extra blank lines.
      phony_targets = m_implicit_input_files.size() > 0;
    } else if ((m_args[i] == "-o") && (next_idx < m_args.size())) {
      if (!forced_target) {
        target = m_args[next_idx];
      }
      i += 1;
    } else if ((m_args[i] == "-MF") && (next_idx < m_args.size())) {
      depfile = m_args[next_idx];
      i += 1;
    } else if ((m_args[i] == "-MT") && (next_idx < m_args.size())) {
      target = m_args[next_idx];
      forced_target = true;
      i += 1;
    } else if ((m_args[i] == "-MQ") && (next_idx < m_args.size())) {
      // TODO(m): Implement me.
      throw std::runtime_error("Unsupported flag: -MQ");
    } else if (is_source_file(m_args[i])) {
      srcfile = file::resolve_path(m_args[i]);
    } else if (is_arg_plus_file_name(m_args[i]) && (next_idx < m_args.size())) {
      i += 1;
    }
  }

  if (create_depfile) {
    if (srcfile.empty() || target.empty() || depfile.empty()) {
      throw std::runtime_error("Unable to create depfile (src=" + srcfile + " obj=" + target +
                               " dep=" + depfile + ")");
    }

    string_list_t deps;
    deps += target + ": " + srcfile;
    for (const auto& include : m_implicit_input_files) {
      deps += " " + include;
    }
    auto contents = deps.join(" \\\n") + "\n";
    if (phony_targets) {
      string_list_t phony;
      for (const auto& include : m_implicit_input_files) {
        phony += include + ":";
      }

      contents += "\n" + phony.join("\n\n") + "\n";
    }
    file::write(contents, depfile);
    debug::log(debug::INFO) << "Generated dependency file: " << depfile;
  }
}

bool gcc_wrapper_t::can_handle_command() {
  // Is this the right compiler?
  // Note: We keep the file extension part to support version strings in the executable file name,
  // such as "aarch64-unknown-nto-qnx7.0.0-g++".
  const auto cmd = lower_case(file::get_file_part(m_exe_path.real_path(), true));

  // gcc?
  if ((cmd.find("gcc") != std::string::npos) || (cmd.find("g++") != std::string::npos)) {
    return true;
  }

  // clang?
  {
    // We can't handle clang-cl style arguments (it's handled by the MSVC wrapper). We check the
    // virtual_path rather than the real path, since clang-cl may be invoked as a symlink to clang.
    const auto virt_cmd = lower_case(file::get_file_part(m_exe_path.virtual_path(), false));
    if (virt_cmd == "clang-cl") {
      return false;
    }

    // We allow things like "clang", "clang++", "clang-5", "x86-clang-6.0", but not "clang-tidy"
    // and similar.
    const std::regex clang_re(R"(.*clang(\+\+|-cpp)?(-[1-9][0-9]*(\.[0-9]+)*)?(\.exe)?)");
    if (std::regex_match(cmd, clang_re)) {
      return true;
    }

    // Special case: Some clang toolchains use a wrapper script called clang-target-wrapper.sh
    // to wrap calls to clang.
    if (cmd == "clang-target-wrapper.sh") {
      // We expect to see "clang" or "clang++" in the symlink.
      if (virt_cmd.find("clang") != std::string::npos) {
        return true;
      }
    }
  }

  // On some systems (e.g. macos / XCode) the generic cc & c++ commands are copies of or hard links
  // to the actual compiler front end. Find out if the front-end is in fact clang or gcc.
  //
  // * This is a relatively crude check, aiming to be fast rather than catching all possible
  //   cases.
  // * It is specifically designed to work with macos installations of XCode, but should work
  //   on other Un*x style systems with similar conditions.
  // * It currently does not work well on Windows (because this routine does not take .exe file
  //   extensions into account).
  if (cmd == "cc" || cmd == "c++") {
    bool is_gcc_compatible = false;

    // Check if we have previous knowledge about this executable.
    data_store_t store("gcc_wrapper");
    const auto store_key = "is_gcc_compatible_" + m_exe_path.real_path();
    const auto store_item = store.get_item(store_key);
    if (store_item.is_valid()) {
      is_gcc_compatible = (store_item.value() == "true");
    } else {
      // ...otherwise we have to perform the check (which may be costly in terms of time).
      is_gcc_compatible =
          is_file_identical_to(m_exe_path.real_path(), {"clang", "gcc", "clang++", "g++"});

      // Store the result for future invocations.
      const time::seconds_t VALUE_TIMEOUT = 30;
      store.store_item(store_key, is_gcc_compatible ? "true" : "false", VALUE_TIMEOUT);
    }

    if (is_gcc_compatible) {
      debug::log(debug::DEBUG) << "Recognized " << m_exe_path.real_path()
                               << " as a copy of a GCC compatible compiler";
      return true;
    }
  }

  return false;
}

string_list_t gcc_wrapper_t::get_capabilities() {
  // direct_mode - We support direct mode.
  // hard_links  - We can use hard links since GCC will never overwrite already existing files.
  return string_list_t{"direct_mode", "hard_links"};
}

std::map<std::string, expected_file_t> gcc_wrapper_t::get_build_files() {
  std::map<std::string, expected_file_t> files;
  auto found_object_file = false;
  for (size_t i = 0U; i < m_args.size(); ++i) {
    const auto next_idx = i + 1U;
    if ((m_args[i] == "-o") && (next_idx < m_args.size())) {
      if (found_object_file) {
        throw std::runtime_error("Only a single target object file can be specified.");
      }
      files["object"] = {m_args[next_idx], true};
      found_object_file = true;
    }
  }

  if (!found_object_file) {
    throw std::runtime_error("Unable to get the target object file.");
  }
  if (has_coverage_gcno_output(m_args)) {
    files["coverage"] = {file::change_extension(files["object"].path(), ".gcno"), true};
  }
  return files;
}

std::string gcc_wrapper_t::get_program_id() {
  // TODO(m): Add things like executable file size too.

  // Get the version string for the compiler.
  string_list_t version_args;
  version_args += m_args[0];
  version_args += "--version";
  const auto result = sys::run(version_args);
  if (result.return_code != 0) {
    throw std::runtime_error("Unable to get the compiler version information string.");
  }

  // Prepend the hash format version.
  auto id = HASH_VERSION + result.std_out;

  return id;
}

string_list_t gcc_wrapper_t::get_relevant_arguments() {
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
          ((first_two_chars == "-I") || (first_two_chars == "-D") || (first_two_chars == "-M") ||
           (arg.substr(0, 10) == "--sysroot=") || is_source_file(arg));

      if (is_arg_plus_file_name(arg)) {
        // We don't want to hash file paths.
        skip_next_arg = true;
      } else if (!is_unwanted_arg) {
        filtered_args += arg;
      }
    } else {
      skip_next_arg = false;
    }
  }

  debug::log(debug::DEBUG) << "Filtered arguments: " << filtered_args.join(" ", true);

  return filtered_args;
}

string_list_t gcc_wrapper_t::get_relevant_direct_mode_arguments() {
  string_list_t filtered_args;

  // The first argument is the compiler binary without the path.
  filtered_args += file::get_file_part(m_args[0]);

  // Note: Unlike get_relevant_arguments(), we keep -I/-D/-M*/--sysroot=/source-file-path here,
  // since there is no preprocessing step to otherwise capture their effect on the (direct mode)
  // cache key. We only strip "-o <file>", since it purely controls where output is written and
  // may differ on every invocation (e.g. a generated temporary object path) without affecting the
  // cached result. We deliberately keep "-MF"/"-MT"/"-MQ" (and their file name arguments), since
  // they can affect the content of a generated dependency file, which may itself be a cached
  // output.
  // Note: We always skip the first arg since we have handled it already.
  bool skip_next_arg = true;
  for (const auto& arg : m_args) {
    if (!skip_next_arg) {
      if (arg == "-o") {
        // We don't want to hash the output file path.
        skip_next_arg = true;
      } else {
        filtered_args += arg;
      }
    } else {
      skip_next_arg = false;
    }
  }

  return filtered_args;
}

string_list_t gcc_wrapper_t::get_input_files() {
  string_list_t input_files;

  // Iterate over the command line arguments to find input files.
  // Note: We always skip the first arg (it's the program executable).
  bool skip_next_arg = true;
  for (const auto& arg : m_args) {
    if (!skip_next_arg) {
      if (is_arg_plus_file_name(arg)) {
        skip_next_arg = true;
      } else if (is_source_file(arg)) {
        input_files += file::resolve_path(arg);
      }
    } else {
      skip_next_arg = false;
    }
  }
  return input_files;
}

std::string gcc_wrapper_t::preprocess_source() {
  // Check if this is a compilation command that we support.
  auto is_object_compilation = false;
  auto has_object_output = false;
  for (const auto& arg : m_args) {
    if (arg == "-c") {
      is_object_compilation = true;
    } else if (arg == "-o") {
      has_object_output = true;
    }
  }
  if ((!is_object_compilation) || (!has_object_output)) {
    throw std::runtime_error("Unsupported compilation command.");
  }

  // Run the preprocessor step.
  file::tmp_file_t preprocessed_file(sys::get_local_temp_folder(), ".i");
  auto preprocessor_args = make_preprocessor_cmd(m_args, preprocessed_file.path());

  // The -H option does not list files that are included via the -include option (which is how CMake
  // includes precompiled headers), so for those commands we need a dependency file.
  file::tmp_file_t dependency_file(sys::get_local_temp_folder(), ".d");
  const auto use_dependency_file = has_include_arg(m_args) || creates_precompiled_header(m_args);
  if (use_dependency_file) {
    preprocessor_args += "-Wp,-MD," + dependency_file.path();
  }

  auto result = sys::run(preprocessor_args);
  if (result.return_code != 0) {
    throw std::runtime_error("Preprocessing command was unsuccessful.");
  }

  // Collect all the include files. Unless we have a dependency file, they are reported in std_err.
  m_implicit_input_files = use_dependency_file
                               ? get_prerequisites(dependency_file.path(), get_input_files())
                               : get_include_files(result.std_err);

  // Read and return the preprocessed file.
  return file::read(preprocessed_file.path());
}

std::string gcc_wrapper_t::get_post_preprocess_hash_content() {
  // A precompiled header contains macros, but the preprocessed output does not. Hash the content of
  // all the headers instead.
  if (!creates_precompiled_header(m_args)) {
    return std::string();
  }

  hasher_t include_hasher;
  for (const auto& include : m_implicit_input_files) {
    include_hasher.update_from_file(include);
  }
  return include_hasher.final().as_string();
}

void gcc_wrapper_t::finalize_after_hit() {
  // At this point we need to generate a dependency file if requested on the command line.
  maybe_generate_dependency_file();
}

}  // namespace bcache
