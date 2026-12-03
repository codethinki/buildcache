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

#ifndef BUILDCACHE_GCC_WRAPPER_HPP_
#define BUILDCACHE_GCC_WRAPPER_HPP_

#include <wrappers/program_wrapper.hpp>

namespace bcache {
/// @brief A program wrapper for GCC and GCC-like C/C++ compilers.
class gcc_wrapper_t : public program_wrapper_t {
public:
  gcc_wrapper_t(const file::exe_path_t& exe_path,
                const string_list_t& args,
                const std::string& name = "gcc");

  bool can_handle_command() override;

protected:
  string_list_t get_capabilities() override;
  std::map<std::string, expected_file_t> get_build_files() override;
  std::string get_program_id() override;
  string_list_t get_relevant_arguments() override;
  string_list_t get_relevant_direct_mode_arguments() override;
  string_list_t get_input_files() override;
  std::string preprocess_source() override;
  std::string get_post_preprocess_hash_content() override;
  void finalize_after_hit() override;

  /// @brief Returns true if @p arg is a compiler argument that is followed by a file path.
  static bool is_arg_plus_file_name(const std::string& arg);

  /// @brief Returns true if @p arg looks like a C/C++ source file name.
  static bool is_source_file(const std::string& arg);

private:
  void resolve_args() override;
  string_list_t parse_args(const string_list_t& args);
  string_list_t parse_response_file(const std::string& filename);

  /// @brief Get the compiler arguments for listing the include files during preprocessing.
  /// @param dependency_file The path to a file that the compiler may write the list to.
  virtual string_list_t get_include_list_args(const std::string& dependency_file) const;

  /// @brief Get the include files that were listed during preprocessing.
  /// @param std_err The standard error output of the preprocessor command.
  /// @param dependency_file The path that was passed to @c get_include_list_args.
  virtual string_list_t get_include_files(const std::string& std_err,
                                          const std::string& dependency_file);

  void maybe_generate_dependency_file() const;
};
}  // namespace bcache
#endif  // BUILDCACHE_GCC_WRAPPER_HPP_
