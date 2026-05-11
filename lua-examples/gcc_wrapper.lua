-- match(.*(gcc|g\+\+|clang|clang\+\+).*)

-------------------------------------------------------------------------------
-- Copyright (c) 2018 Marcus Geelnard
--
-- This software is provided 'as-is', without any express or implied warranty.
-- In no event will the authors be held liable for any damages arising from the
-- use of this software.
--
-- Permission is granted to anyone to use this software for any purpose,
-- including commercial applications, and to alter it and redistribute it
-- freely, subject to the following restrictions:
--
--  1. The origin of this software must not be misrepresented; you must not
--     claim that you wrote the original software. If you use this software in
--     a product, an acknowledgment in the product documentation would be
--     appreciated but is not required.
--
--  2. Altered source versions must be plainly marked as such, and must not be
--     misrepresented as being the original software.
--
--  3. This notice may not be removed or altered from any source distribution.
-------------------------------------------------------------------------------

-------------------------------------------------------------------------------
-- This is a re-implementation of the C++ class gcc_wrapper_t.
--
-- Note: The Lua and C++ implementations are not interchangeable (cache entries
-- produced by one of them will not produce a cache hit for the other). The
-- main purpose of this implementation is to serve as an example.
-------------------------------------------------------------------------------

require_std("io")
require_std("os")
require_std("string")
require_std("table")
require_std("bcache")


-------------------------------------------------------------------------------
-- Internal helper functions.
-------------------------------------------------------------------------------

local function starts_with (s, substr)
  return s:sub(1, #substr) == substr
end

local function is_source_file (path)
  local ext = bcache.get_extension(path):lower()
  return (ext == ".cpp") or (ext == ".cc") or (ext == ".cxx") or (ext == ".c")
end

-- Returns true when the argument takes a following path/file argument.
local function is_arg_plus_file_name (arg)
  return (arg == "-I") or (arg == "-MF") or (arg == "-MT") or
         (arg == "-MQ") or (arg == "-o")
end

local function has_coverage_gcno_output (args)
  local coverage_options = {
    ["-ftest-coverage"] = true,
    ["-fprofile-arcs"] = true,
    ["--coverage"] = true,
  }
  for _, arg in ipairs(args) do
    if coverage_options[arg] then
      return true
    end
  end
  return false
end

local function make_preprocessor_cmd (args, preprocessed_file)
  local preprocess_args = {}

  -- Drop arguments that we do not want/need.
  local drop_next_arg = false
  for _, arg in ipairs(args) do
    local drop_this_arg = drop_next_arg
    drop_next_arg = false
    if arg == "-c" then
      drop_this_arg = true
    elseif arg == "-o" then
      drop_this_arg = true
      drop_next_arg = true
    elseif (arg == "-MF") or (arg == "-MT") or (arg == "-MQ") then
      -- Drop dependency-file options and their arguments.
      drop_this_arg = true
      drop_next_arg = true
    elseif starts_with(arg, "-M") then
      -- Drop any other dependency-generation flags (e.g. -MD, -MMD, -MM).
      drop_this_arg = true
    end
    if not drop_this_arg then
      table.insert(preprocess_args, arg)
    end
  end

  -- Append arguments for producing preprocessed output.
  -- Note: We simplify by always adding -P (inhibit line markers). The C++
  -- implementation conditionally omits -P when debug or coverage accuracy
  -- is required (config::accuracy()), which is not available in Lua.
  table.insert(preprocess_args, "-E")
  table.insert(preprocess_args, "-P")
  table.insert(preprocess_args, "-o")
  table.insert(preprocess_args, preprocessed_file)

  -- Add -H to make the preprocessor report all included files on stderr.
  -- This is used for direct mode and for generating dependency files.
  table.insert(preprocess_args, "-H")

  return preprocess_args
end

-- Parse include-file paths from the output produced by the -H flag.
-- Each line in std_err that starts with one or more '.' characters followed
-- by a space and a path describes an included file.
local function get_include_files (std_err)
  local includes = {}
  local seen = {}
  for line in std_err:gmatch("[^\n]+") do
    local path = line:match("^%.+%s+(.-)%s*$")
    if path and not seen[path] then
      local resolved = bcache.resolve_path(path)
      if not seen[resolved] then
        seen[resolved] = true
        table.insert(includes, resolved)
      end
    end
  end
  return includes
end

-- Load and parse a response file, returning a flat list of arguments.
local function parse_response_file (filename)
  local parsed = {}
  local f = io.open(filename, "rb")
  if f then
    for line in f:lines() do
      local split = bcache.split_args(line)
      for _, arg in ipairs(split) do
        table.insert(parsed, arg)
      end
    end
    f:close()
  else
    -- GCC leaves the argument as-is when the file cannot be opened.
    table.insert(parsed, "@" .. filename)
  end
  return parsed
end

-- Expand @<file> response-file arguments recursively.
local function parse_args (args)
  local result = {}
  for _, arg in ipairs(args) do
    if starts_with(arg, "@") then
      local expanded = parse_response_file(arg:sub(2))
      for _, expanded_arg in ipairs(expanded) do
        table.insert(result, expanded_arg)
      end
    else
      table.insert(result, arg)
    end
  end
  return result
end

-- Write a dependency (.d) file if the command line requested one.
local function maybe_generate_dependency_file ()
  local srcfile = ""
  local target = ""
  local depfile = ""
  local create_depfile = false
  local forced_target = false

  local i = 1
  while i <= #m_args do
    local arg = m_args[i]
    local next_idx = i + 1

    if (arg == "-M") or (arg == "-MM") or (arg == "-MD") or (arg == "-MMD") then
      create_depfile = true
    elseif (arg == "-o") and (next_idx <= #m_args) then
      if not forced_target then
        target = m_args[next_idx]
      end
      i = i + 1
    elseif (arg == "-MF") and (next_idx <= #m_args) then
      depfile = m_args[next_idx]
      i = i + 1
    elseif (arg == "-MT") and (next_idx <= #m_args) then
      target = m_args[next_idx]
      forced_target = true
      i = i + 1
    elseif arg == "-MQ" then
      error("Unsupported flag: -MQ")
    elseif is_source_file(arg) then
      srcfile = bcache.resolve_path(arg)
    elseif is_arg_plus_file_name(arg) and (next_idx <= #m_args) then
      i = i + 1
    end

    i = i + 1
  end

  if create_depfile then
    if srcfile == "" or target == "" or depfile == "" then
      error("Unable to create depfile (src=" .. srcfile ..
            " obj=" .. target .. " dep=" .. depfile .. ")")
    end

    -- Build the dependency lines.
    local lines = { target .. ": " .. srcfile }
    for _, inc in ipairs(m_implicit_input_files) do
      table.insert(lines, " " .. inc)
    end
    local content = table.concat(lines, " \\\n") .. "\n"

    local f = assert(io.open(depfile, "w"))
    f:write(content)
    f:close()

    bcache.log_debug("Generated dependency file: " .. depfile)
  end
end


-------------------------------------------------------------------------------
-- Wrapper interface implementation.
-------------------------------------------------------------------------------

function can_handle_command ()
  -- Is this a recognised GCC/Clang-compatible compiler?
  local exe_path = m_unresolved_args[1]
  local cmd = bcache.get_file_part(exe_path):lower()

  -- gcc / g++
  if cmd:find("gcc", 1, true) or cmd:find("g++", 1, true) then
    return true
  end

  -- clang / clang++ / clang-N / clang++-N / clang-cpp  (but NOT clang-tidy, clang-cl, …)
  if cmd:match("^.*clang%+*$") or        -- clang, clang++
     cmd:match("^.*clang%+*%.exe$") or   -- clang.exe, clang++.exe
     cmd:match("^.*clang%+*%-%d") or     -- clang-5, clang++-6.0
     cmd:match("^.*clang%-cpp") or       -- clang-cpp, clang-cpp-14
     cmd == "clang-target-wrapper.sh" then
    return true
  end

  -- Simplified: for generic "cc" / "c++" we skip the costly hash-based
  -- identity check that the C++ implementation performs (data_store_t is not
  -- available in Lua). We accept them unconditionally.
  if (cmd == "cc") or (cmd == "c++") then
    return true
  end

  error("Not a recognised GCC/Clang compiler: " .. exe_path)
end

function resolve_args ()
  -- Expand @<file> response-file references in the argument list.
  m_args = parse_args(m_unresolved_args)
end

function get_capabilities ()
  -- direct_mode - We support direct mode (tracking included header files).
  -- hard_links  - GCC never overwrites existing files, so hard links are safe.
  return { "direct_mode", "hard_links" }
end

function get_build_files ()
  local files = {}
  local found_object_file = false
  for i = 2, #m_args do
    local next_idx = i + 1
    if (m_args[i] == "-o") and (next_idx <= #m_args) then
      if found_object_file then
        error("Only a single target object file can be specified.")
      end
      files["object"] = m_args[next_idx]
      found_object_file = true
    end
  end
  if not found_object_file then
    error("Unable to get the target object file.")
  end

  -- When code coverage is requested, GCC/Clang also write a .gcno file.
  if has_coverage_gcno_output(m_args) then
    local obj = files["object"]
    local ext = bcache.get_extension(obj)
    local gcno = obj:sub(1, #obj - #ext) .. ".gcno"
    files["coverage"] = gcno
  end

  return files
end

function get_program_id ()
  -- TODO(m): Add things like executable file size too.

  -- Get the version string for the compiler.
  local result = bcache.run({m_args[1], "--version"})
  if result.return_code ~= 0 then
    error("Unable to get the compiler version information string.")
  end

  return result.std_out
end

function get_relevant_arguments ()
  local filtered_args = {}

  -- The first argument is the compiler binary without the path.
  table.insert(filtered_args, bcache.get_file_part(m_args[1]))

  -- Note: We always skip the first arg since we have handled it already.
  local skip_next_arg = true
  for _, arg in ipairs(m_args) do
    if not skip_next_arg then
      -- Arguments that name a file path (the following arg is the path).
      if is_arg_plus_file_name(arg) then
        skip_next_arg = true
      else
        -- Generally unwanted arguments: things that do not affect how we go
        -- from preprocessed code to binary object files.
        local first_two = arg:sub(1, 2)
        local is_unwanted = (first_two == "-I") or
                            (first_two == "-D") or
                            (first_two == "-M") or
                            starts_with(arg, "--sysroot=") or
                            is_source_file(arg)
        if not is_unwanted then
          table.insert(filtered_args, arg)
        end
      end
    else
      skip_next_arg = false
    end
  end

  bcache.log_debug("Filtered arguments: " .. table.concat(filtered_args, " "))

  return filtered_args
end

function get_relevant_env_vars ()
  -- TODO(m): What environment variables can affect the build result?
  return {}
end

function get_input_files ()
  local input_files = {}

  -- Iterate over command-line arguments to find source input files.
  -- Note: We always skip the first arg (the program executable).
  local skip_next_arg = true
  for _, arg in ipairs(m_args) do
    if not skip_next_arg then
      if is_arg_plus_file_name(arg) then
        skip_next_arg = true
      elseif is_source_file(arg) then
        table.insert(input_files, bcache.resolve_path(arg))
      end
    else
      skip_next_arg = false
    end
  end

  return input_files
end

function preprocess_source ()
  -- Check that this is a compilation command we can handle.
  local is_object_compilation = false
  local has_object_output = false
  for _, arg in ipairs(m_args) do
    if arg == "-c" then
      is_object_compilation = true
    elseif arg == "-o" then
      has_object_output = true
    end
  end
  if (not is_object_compilation) or (not has_object_output) then
    error("Unsupported compilation command.")
  end

  -- Run the preprocessor step.
  local preprocessed_file = os.tmpname()
  local preprocessor_args = make_preprocessor_cmd(m_args, preprocessed_file)
  local result = bcache.run(preprocessor_args)
  if result.return_code ~= 0 then
    os.remove(preprocessed_file)
    error("Preprocessing command was unsuccessful.")
  end

  -- Collect included files reported by -H (written to stderr).
  -- m_implicit_input_files is a global read by the C++ wrapper for direct-mode
  -- header validation (analogous to m_implicit_input_files in the C++ class).
  m_implicit_input_files = get_include_files(result.std_err)

  -- Read and return the preprocessed file.
  local f = assert(io.open(preprocessed_file, "rb"))
  local preprocessed_source = f:read("*all")
  f:close()
  os.remove(preprocessed_file)

  return preprocessed_source
end

function finalize_after_hit ()
  -- Generate a dependency file if one was requested on the command line.
  maybe_generate_dependency_file()
end
