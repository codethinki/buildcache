# Using BuildCache

To use BuildCache for your builds, simply prefix the build command with
`buildcache`. For instance:

```bash
$ buildcache g++ -c -O2 hello.cpp -o hello.o
```

## Using with CMake

A convenient solution for bigger CMake-based projects is to use the
`CMAKE_<LANG>_COMPILER_LAUNCHER` property to use BuildCache for all compilation commands,
like so:

```cmake
find_program(buildcache_program buildcache)
if(buildcache_program)
  set(CMAKE_C_COMPILER_LAUNCHER "${buildcache_program}")
  set(CMAKE_CXX_COMPILER_LAUNCHER "${buildcache_program}")

  # If building with MSVC, set the debug information format to Embedded.
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
endif()
```

For find_program() to work here, it is neccessary that buildcache is available
on the PATH or that its path is specified in any of the environment variables
`CMAKE_PREFIX_PATH` or `CMAKE_PROGRAM_PATH` or any of the other search options
for [find_program](https://cmake.org/cmake/help/latest/command/find_program.html).

The compiler launchers can also be set when configuring CMake as follows:

```bash
cmake -DCMAKE_C_COMPILER_LAUNCHER=/path/to/buildcache    \
      -DCMAKE_CXX_COMPILER_LAUNCHER=/path/to/buildcache  \
      ...                                                \
      path/to/source/directory
```

## Symbolic links

Another alternative is to create symbolic links that redirect invokations of
your favourite compiler to go via BuildCache instead. For instance, if
`$HOME/bin` is early in your PATH, you can do the following:

```bash
$ ln -s /path/to/buildcache $HOME/bin/cc
$ ln -s /path/to/buildcache $HOME/bin/c++
$ ln -s /path/to/buildcache $HOME/bin/gcc
$ ln -s /path/to/buildcache $HOME/bin/g++
…
```

You can check that it works by invoking the compiler with BuildCache debugging
enabled:

```bash
$ BUILDCACHE_DEBUG=1 gcc
BuildCache[52286] (DEBUG) Invoked as symlink: gcc
…
```

## Impersonating a wrapped tool

Setting `BUILDCACHE_IMPERSONATE` forces BuildCache to operate as a tool wrapper,
using the value of the property as the tool to wrap. This allows pointing build
systems directly at the BuildCache executable instead of using symbolic links.
Note that when this setting has a non-default value BuildCache command line
arguments cannot be used - since any arguments are always forwarded to the
wrapped tool.

For example:

```bash
# Wraps execution of "g++ -c -O2 hello.cpp -o hello.o"
$ BUILDCACHE_IMPERSONATE=g++ buildcache -c -O2 hello.cpp -o hello.o

# Wraps execution of "g++ -s", probably not desired!
$ export BUILDCACHE_IMPERSONATE=g++
$ buildcache -s
```

## Using with icecream

[icecream](https://github.com/icecc/icecream) (or ICECC) is a tool for
distributed compilation. To use icecream you can set the environment variable
`BUILDCACHE_PREFIX` to the icecc executable, e.g:

```bash
$ BUILDCACHE_PREFIX=/usr/bin/icecc buildcache g++ -c -O2 hello.cpp -o hello.o
```

## Using a shared remote cache

To improve the cache hit ratio in a cluster of machines that often perform
the same or similar build tasks, you can use a shared remote cache (in
addition to the local cache).

To do so, set `BUILDCACHE_REMOTE` to a valid remote server address (see below).

### Redis

[Redis](https://redis.io/) is a fast, in-memory data store with built in
[LRU](https://en.wikipedia.org/wiki/Cache_replacement_policies#Least_recently_used_(LRU))
eviction policies. It is suitable for build systems that produce many small
object files, such as is typical for C/C++ compilation.

[Authentication](https://redis.io/commands/auth) is supported using 
`BUILDCACHE_REDIS_PASSWORD` with or without `BUILDCACHE_REDIS_USERNAME`.

Example:
```bash
$ BUILDCACHE_REMOTE=redis://my-redis-server:6379 buildcache g++ -c -O2 hello.cpp -o hello.o
```

### HTTP

The HTTP storage backend works with any HTTP server which allows `GET` and `PUT`
requests on the configured path.

Example:
```bash
$ BUILDCACHE_REMOTE=http://my-http-server:9000/my-buildcache-path buildcache g++ -c -O2 hello.cpp -o hello.o
```

### S3

[S3](https://en.wikipedia.org/wiki/Amazon_S3) is an open HTTP based protocol
that is often provided by [object storage](https://en.wikipedia.org/wiki/Object_storage)
solutions. [Amazon AWS](https://aws.amazon.com/) is one such service. An open
source alternative is [MinIO](https://min.io/).

Compared to a Redis cache, an S3 object store usually has a higher capacity and
a slightly higher performance overhead. Thus it is better suited for larger
build artifacts.

When using an S3 remote, you also need to define `BUILDCACHE_S3_ACCESS` and
`BUILDCACHE_S3_SECRET`. You will also need to create a bucket for BuildCache
in your S3 storage, and configure some retention policy (e.g. periodic LRU
eviction).

Example:
```bash
$ BUILDCACHE_REMOTE=s3://my-minio-server:9000/my-buildcache-bucket BUILDCACHE_S3_ACCESS="ABCDEFGHIJKL01234567" BUILDCACHE_S3_SECRET="sOMloNgSecretKeyThatsh0uldnotBeshownatAll" buildcache g++ -c -O2 hello.cpp -o hello.o
```

## Using with Visual Studio / MSBuild

For usage with command line MSBuild or in Visual Studio, BuildCache must be configured to be compatible with MSBuild's FileTracker.

* Set `BUILDCACHE_DIR` environment variable to `C:\ProgramData\buildcache`.
  * or [one of the folders ignored by file tracking](https://github.com/microsoft/msbuild/blob/9eb5d09e6cd262375e37a15a779d56ab274167c8/src/Utilities/TrackedDependencies/FileTracker.cs#L208).
* Create a symlink named `cl.exe` pointing to your `buildcache.exe`.
  * Alternatively, set `BUILDCACHE_IMPERSONATE` to `cl.exe`.

Additionally, several default project settings have to be changed:

* Change object file names from `$(IntDir)` to `$(IntDir)%(Filename).obj` to get one compiler invocation per source file.
  * Can be set by opening a project's properties, then *Configuration Properties*, *C/C++*, *Output Files* page, *Object File Name* setting,
  * Alternatively define the `<ObjectFileName>` property inside the `<ClCompile>` ItemDefinitionGroup in your `vcxproj` file.
* Change Debug information format to `C7 Compatible` / `OldStyle` to get all debugging information in generated obj file.
  * Can be set by opening a project's properties, then *Configuration Properties*, *C/C++*, *General* page, *Debug Information Format* setting, to `C7 Compatible (/Z7)`
  * Alternatively define the `<DebugInformationFormat>` property inside the `<ClCompile>` ItemDefinitionGroup in your `vcxproj` file to `OldStyle`.
* Since the previous step turns off compiler level parallelism, restore performance using [`MultiToolTask`](https://devblogs.microsoft.com/cppblog/improved-parallelism-in-msbuild/).
  * Can be turned on using the `<UseMultiToolTask>` property inside the `"Globals"` PropertyGroup in your `vcxproj`.
* Set `<CLToolExe>` property to the symlink created previously.
  * Also placed inside the `"Globals"` PropertyGroup in your `vcxproj`.

## Using with Cargo

To use BuildCache when compiling Rust crates with Cargo the following steps are needed:

- Set either the environment variable `RUSTC_WRAPPER`, or the key `rustc-workspace-wrapper` in the `[build]` section of the `config.toml` to `buildcache`.
- Set either the environment variable `CARGO_INCREMENTAL` to `0`, or the key `incremental` in the `[build]` section of the `config.toml` to `false`.

See https://doc.rust-lang.org/cargo/reference/config.html and https://doc.rust-lang.org/cargo/reference/environment-variables.html for further information.

Additionally, since buildcache will cache the output of building a crate, the
cached data may be significantly larger than when caching files for e.g. a C++
project. To be able to handle this, the following might be required:

- Enable `BUILDCACHE_COMPRESS`
- Increase the value of `BUILDCACHE_MAX_CACHE_SIZE`
- Increase the value of `BUILDCACHE_MAX_LOCAL_ENTRY_SIZE`.

## Statistics

Run `buildcache --show-stats` to display cache hit/miss counters. In addition
to the overall totals, statistics are tracked separately per wrapper type (e.g.
`rust`, `lua-gcc`) and per session ID (see `BUILDCACHE_STAT_ID` in
[configuration](configuration.md)).

### Filtering the output

Both `--show-stats` and `--zero-stats` accept an optional `PATTERN` argument,
an [ERE](https://www.gnu.org/software/grep/manual/grep.html#Regular-Expressions)
regular expression matched against session IDs and wrapper names. Only entries
whose name matches the pattern are shown or cleared; overall totals are always
included.

```bash
# Show stats only for entries matching "rust" or the session "ci-build"
buildcache --show-stats 'rust|ci-build'

# Zero only the stats accumulated under session ID "my-feature-branch"
buildcache --zero-stats my-feature-branch
```

Omitting the filter argument shows or zeros all statistics as usual.
