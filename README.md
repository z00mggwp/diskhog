> **Note:** This project is no longer actively developed. The code and releases stay available.

# diskhog

[![CI](https://github.com/z00mggwp/diskhog/actions/workflows/ci.yml/badge.svg)](https://github.com/z00mggwp/diskhog/actions/workflows/ci.yml)
[![license](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Find what is eating your disk, in seconds.** A fast, multi-threaded disk usage tree for Windows, Linux and macOS. One small binary, no dependencies, written in C++17.

```text
$ diskhog ~/projects -d 2
   41.2 GiB 100.0% ████████████████████ /home/me/projects
   28.9 GiB  70.1% ██████████████       ├─ game-engine/
   21.4 GiB  52.0% ██████████▍          │  ├─ build/
    6.1 GiB  14.8% ██▉                  │  ├─ assets/
    1.4 GiB   3.3% ▋                    │  └─ (12 more)
    9.7 GiB  23.5% ████▋                ├─ ml-experiments/
    8.8 GiB  21.4% ████▎                │  ├─ checkpoints/
  912.0 MiB   2.2% ▍                    │  └─ (4 more)
    2.6 GiB   6.4% █▎                   └─ (31 more)

48213 files, 5120 folders in 0.41s
```

- Scans subfolders in parallel on every core.
- Sizes, percentages and bars, biggest first; coloured by how much space they take.
- `-f` lists the biggest **files** anywhere below a folder.
- Skip things with `-x node_modules -x "*.log"`, hide small stuff with `-m 1G`.
- `--json` for scripts. Unreadable folders are skipped and counted, never a crash.

## Install

Download the binary for your system from the [latest release](https://github.com/z00mggwp/diskhog/releases/latest) and put it on your PATH.

Or build it (any C++17 compiler and CMake 3.16+):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release
```

## Usage

```text
diskhog [path] [options]

  -d, --depth <n>      levels of folders to show (default 1)
  -n, --top <n>        entries per folder (default 20)
      --sort <key>     order tree entries by size (default) or files
  -f, --files [n]      list the n largest files instead (default 20)
  -x, --exclude <pat>  skip names matching a pattern (*, ?, [a-z])
  -m, --min <size>     hide entries smaller than this: 100M, 1.5G
  -j, --threads <n>    scanning threads (default: all cores)
  -L, --follow         follow symbolic links
      --json           machine-readable output
      --ascii          plain ASCII bars and lines
      --no-color       no colours (also when NO_COLOR is set)
```

Sizes are the apparent file sizes (what `ls -l` shows), counted once per directory entry.

Use `diskhog . --sort files -d 2` to find folders with many small files.
At each level, entries with more files (including those in subfolders) come first.
Ties use the usual order: larger size first, then name. The JSON tree follows
the same order and includes the counts. Bars, percentages and `-f` still use size.

## License

MIT
