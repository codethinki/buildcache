# Configuration

BuildCache can be configured via environment variables and a per-cache JSON
configuration file. The optional configuration file is located in the cache
root directory, and is called `config.json` (e.g.
`$HOME/.buildcache/config.json`).

The following options control the behavior of BuildCache:

| Env | JSON | Description | Default |
| --- | --- | --- | --- |
| `BUILDCACHE_ACCURACY` | `accuracy` | Caching accuracy (see below) | DEFAULT |
| `BUILDCACHE_CACHE_LINK_COMMANDS` | `cache_link_commands` | Enable caching of link commands | false |
| `BUILDCACHE_CACHE_ON_FAILURE` | `cache_on_failure` | Cache commands even if they exit with a failure status (non-zero exit code) | false |
| `BUILDCACHE_COMPRESS` | `compress` | Allow the use of compression when caching (overrides hard links) | true |
| `BUILDCACHE_COMPRESS_FORMAT` | `compress_format` | Cache compresion format (see below) | DEFAULT |
| `BUILDCACHE_COMPRESS_LEVEL` | `compress_level` | Cache compresion level (see below) | -1 |
| `BUILDCACHE_DEBUG` | `debug` | Debug level | None |
| `BUILDCACHE_DIR` | - | The cache root directory | `$HOME/.buildcache` |
| `BUILDCACHE_DIRECT_MODE` | `direct_mode` | Enable direct mode | true |
| `BUILDCACHE_DISABLE` | `disable` | Disable caching (bypass BuildCache) | false |
| `BUILDCACHE_HARD_LINKS` | `hard_links` | Allow the use of hard links when caching | false |
| `BUILDCACHE_HASH_EXTRA_FILES` | `hash_extra_files` | Extra file(s) whose content to add to the hash | None |
| `BUILDCACHE_IMPERSONATE` | `impersonate` | Explicitly set the executable to wrap | None |
| `BUILDCACHE_LOG_FILE` | `log_file` | Log file path (empty for stdout) | None |
| `BUILDCACHE_LUA_PATH` | `lua_paths` | Extra path(s) to Lua wrappers | None |
| `BUILDCACHE_MAX_CACHE_SIZE` | `max_cache_size` | Cache size limit in bytes | 5368709120 |
| `BUILDCACHE_MAX_LOCAL_ENTRY_SIZE` | `max_local_entry_size` | Local cache entry size limit in bytes (uncompressed) | 134217728 |
| `BUILDCACHE_MAX_REMOTE_ENTRY_SIZE` | `max_remote_entry_size` | Remote cache entry size limit in bytes (uncompressed) | 134217728 |
| `BUILDCACHE_PERF` | `perf` | Enable performance logging | false |
| `BUILDCACHE_PERF_FILE` | `perf_file` | Perf report file path (falls back to `BUILDCACHE_LOG_FILE` if unset; empty means stderr) | None |
| `BUILDCACHE_PREFIX` | `prefix` | Prefix command for cache misses | None |
| `BUILDCACHE_READ_ONLY` | `read_only` | Only read and use the cache without updating it | false |
| `BUILDCACHE_READ_ONLY_REMOTE` | `read_only_remote` | Only read and use the remote cache without updating it (implied by `BUILDCACHE_READ_ONLY`) | false |
| `BUILDCACHE_REDIS_USERNAME` | `redis_username` | Redis auth username | None |
| `BUILDCACHE_REDIS_PASSWORD` | `redis_password` | Redis auth password (username optional) | None |
| `BUILDCACHE_REMOTE` | `remote` | Address of remote cache server (`protocol://host:port/path`, where `protocol` can be `http`, `redis` or `s3`, and `port` and `path` are optional) | None |
| `BUILDCACHE_REMOTE_LOCKS` | `remote_locks` | Use a (potentially slower) file locking mechanism that is safe if the local cache is on a fileshare | false |
| `BUILDCACHE_S3_ACCESS` | `s3_access` | S3 access key (will fallback to AWS_ACCESS_KEY_ID) | None |
| `BUILDCACHE_S3_SECRET` | `s3_secret` | S3 secret key (will fallback to AWS_SECRET_ACCESS_KEY) | None |
| `BUILDCACHE_S3_SIGNATURE_VERSION` | `s3_signature_version` | Use S3 signature version v2 (2) or v4 (4) | 4 |
| `BUILDCACHE_STAT_ID` | `stat_id` | Stat ID for per-session statistics partitioning | None |
| `BUILDCACHE_TERMINATE_ON_MISS` | `terminate_on_miss` | Stop building if not found entry in a cache | false |

Note: Currently, only the TI C6x back end supports the `cache_link_commands`
option.

An example configuration file:

```json
{
  "max_cache_size": 10000000000,
  "prefix": "icecc",
  "remote": "redis://my-server:6379",
  "debug": 3,
  "lua_paths": [
    "/home/myname/buildcache-lua",
    "/opt/buildcache-lua"
  ],
  "compress_format": "ZSTD"
}
```

To see the configuration options that are in effect, run:

```bash
$ buildcache --show-config
```

## Debugging

To get debug output from a BuildCache run, set the environment variable
`BUILDCACHE_DEBUG` to the desired debug level (debug output is disabled by
default):

| BUILDCACHE_DEBUG | Level   | Comment              |
| ---------------- | ------- | -------------------- |
| 1                | DEBUG   | Maximum printouts    |
| 2                | INFO    |                      |
| 3                | WARNING |                      |
| 4                | ERROR   |                      |
| 5                | FATAL   |                      |
| -1               | -       | Disable debug output |

For instance:

```bash
$ BUILDCACHE_DEBUG=2 buildcache g++ -c -O2 hello.cpp -o hello.o
```

It is also possible to redirect the log output to a file using the
`BUILDCACHE_LOG_FILE` setting.

## Direct mode

In direct mode BuildCache will try to find a cache hit based on the hash of
the input file and its indirect input files (e.g. C/C++ include files),
without running the preprocessor step. This can be significantly faster than
the standard method of running the preprocessor to get a hash.

The direct mode is enabled when `BUILDCACHE_DIRECT_MODE` is set to true.

## Caching accuracy

With the caching accuracy setting, `BUILDCACHE_ACCURACY`, it is possible to
control how strict BuildCache is when checking for cache hits. This gives an
opportunity to trade correctness for performance.

| BUILDCACHE_ACCURACY | Comment                                       |
| ------------------- | --------------------------------------------- |
| STRICT              | Maximum correctness                           |
| DEFAULT             | A balance between performance and correctness |
| SLOPPY              | Optimize for maximum cache hit ratio          |

The default accuracy mode is `DEFAULT`.

### STRICT

In `STRICT` accuracy mode, the cache lookup will consider absolute file paths
and line numbers whenever debugging symbols or coverage info is generated. This
means that when your build includes debugging symbols or coverage info, you will
get a cache miss if the absolute file path or any line number has changed.

This mode is suitable if you intend to use the final executable for running code
coverage tests or for debugging. The downside is that you may often get cache
misses, especially in a shared centralized cache that contains objects from
different machines with different build paths.

### DEFAULT

The `DEFAULT` mode is similar to the `STRICT` mode, except that it will ignore
file path and line number information for debug builds.

Note that in many situations it is still possible to use the generated
executables for debugging. For instance, with GDB you can
[specify a custom source code path](https://sourceware.org/gdb/current/onlinedocs/gdb/Source-Path.html)
during a debugging session.

Binaries built with this mode can be used for code coverage generation.

### SLOPPY

With the `SLOPPY` mode, absolute file paths and line number information are
always ignored during cache lookup, which improves cache hit ratio. The downside
is that you may not be able to use the binaries for code coverage.

## Cache compression format

With the cache compression format setting, `BUILDCACHE_COMPRESS_FORMAT`, it is
possible to control how the generated caches are compressed.

| BUILDCACHE_COMPRESS_FORMAT   | Comment                                                            |
| ---------------------------- | ------------------------------------------------------------------ |
| LZ4                          | Utilize LZ4 compression (faster compression, larger cache sizes)   |
| ZSTD                         | Utilize ZSTD compression (slower compression, smaller cache sizes) |
| DEFAULT                      | Utilize LZ4 compresson                                             |

The default compression format is `DEFAULT`.

Note: The "compress" setting must be set to true in order to utilize this
setting.

## Cache compression level

With the cache compression level setting, `BUILDCACHE_COMPRESS_LEVEL`, it is
possible to control the effort exerted by the compressor in order to produce
smaller cache files. See the documentation of your chosen compressor for more
information.

The default compression level is -1, which will utilize the default compression
level for the compressor.

Note: The "compress" setting must be set to true in order to utilize this
setting.

## BUILDCACHE_HASH_EXTRA_FILES

When calculating the hash of a translation unit, buildcache tries to take all
factors affecting the output into account. This includes things like the command line
or the preprocessed source. But sometimes there are additional factors
buildcache does not know about.

For example the Clang compiler has an option to read an exclusion list for
the sanitizers (`-fsanitize-blacklist`). This file affects the compilation
output but buildcache is not aware of that. By passing the file
name in the `BUILDCACHE_HASH_EXTRA_FILES` configuration option, its content
will be added to the translation unit hash and taken into account when
doing a cache lookup.

Another use case is the versioning of the cache content. Using the above example,
you may have tainted your cache as you forgot about the sanitizer
exclusion list in your first run. One solution would now be to drop the whole cache.
But in case of a shared remote cache, this might affect other caching tools and you
might not even be able to zap the remote cache. Creating a text file with a simple
versioning number and adding that to the `BUILDCACHE_HASH_EXTRA_FILES` will then
effectively abandon the previous cache output.

## BUILDCACHE_STAT_ID

Set `BUILDCACHE_STAT_ID` to a non-empty string to attribute cache lookups to a
named stat ID. Statistics are accumulated separately for each distinct stat ID,
making it easy to compare hit rates across different build configurations or
CI jobs that share the same cache directory.

```bash
export BUILDCACHE_STAT_ID=my-feature-branch
buildcache g++ -c foo.cpp -o foo.o
```

See `--show-stats` and `--zero-stats` in [usage](usage.md) for how to filter
the statistics output by session ID or wrapper name.

## S3 Authentication

BuildCache supports AWS S3 authentication with both v2 and v4 signature methods:

### Signature Version 4 (Default - Recommended)

AWS Signature Version 4 is the modern, secure authentication method and is used by default.

#### Configuration:
The AWS region is automatically detected from the S3 endpoint URL specified in `BUILDCACHE_REMOTE`:

```bash
# Examples of region auto-detection:
export BUILDCACHE_REMOTE="s3://my-bucket.s3.eu-west-1.amazonaws.com"      # → eu-west-1
export BUILDCACHE_REMOTE="s3://s3.us-west-2.amazonaws.com/my-bucket"      # → us-west-2
export BUILDCACHE_REMOTE="s3://s3-ap-southeast-1.amazonaws.com/bucket"    # → ap-southeast-1
export BUILDCACHE_REMOTE="s3://my-bucket.s3.amazonaws.com"                # → us-east-1 (default)
export BUILDCACHE_REMOTE="s3://localhost:9000/bucket"                     # → us-east-1 (non-AWS)
```

### Signature Version 2 (Legacy)

For compatibility with older S3-compatible services or specific requirements, you can enable v2 signatures:

```bash
export BUILDCACHE_S3_SIGNATURE_VERSION=2
```

### Credentials

BuildCache supports both specific and standard AWS credential formats:

#### Option 1: BuildCache-specific credentials
```bash
export BUILDCACHE_S3_ACCESS="your_access_key"
export BUILDCACHE_S3_SECRET="your_secret_key"
```

#### Option 2: Standard AWS credentials (automatic fallback)
```bash
export AWS_ACCESS_KEY_ID="your_access_key"
export AWS_SECRET_ACCESS_KEY="your_secret_key"
```

If both are set, BuildCache-specific credentials take priority.

### Complete Example

```bash
# Modern setup with v4 signature (recommended)
export AWS_ACCESS_KEY_ID="AKIAIOSFODNN7EXAMPLE"
export AWS_SECRET_ACCESS_KEY="wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY"
export BUILDCACHE_REMOTE="s3://my-build-cache.s3.eu-central-1.amazonaws.com"

# Legacy setup with v2 signature
export BUILDCACHE_S3_ACCESS="AKIAIOSFODNN7EXAMPLE"
export BUILDCACHE_S3_SECRET="wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY"
export BUILDCACHE_S3_SIGNATURE_VERSION=2
export BUILDCACHE_REMOTE="s3://my-build-cache.s3.amazonaws.com"
```
