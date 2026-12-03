//--------------------------------------------------------------------------------------------------
// Copyright (c) 2021 Marcus Geelnard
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

#ifndef BUILDCACHE_QCC_WRAPPER_HPP_
#define BUILDCACHE_QCC_WRAPPER_HPP_

#include <wrappers/gcc_wrapper.hpp>

namespace bcache {
/// @brief This is a wrapper for the QNX C/C++ compiler, QCC.
///
/// QCC is a command line front end that invokes GCC under the hood, so we derive the behaviour
/// from the GCC wrapper.
class qcc_wrapper_t : public gcc_wrapper_t {
public:
  qcc_wrapper_t(const file::exe_path_t& exe_path, const string_list_t& args);

  bool can_handle_command() override;

private:
  string_list_t get_capabilities() override;
  std::map<std::string, expected_file_t> get_build_files() override;
  std::string get_program_id() override;
  std::map<std::string, std::string> get_relevant_env_vars() override;
  string_list_t get_include_list_args(const std::string& dependency_file) const override;
  string_list_t get_include_files(const std::string& std_err,
                                  const std::string& dependency_file) override;
};
}  // namespace bcache

#endif  // BUILDCACHE_QCC_WRAPPER_HPP_
