#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include "diskhog/diskhog.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#define ISATTY _isatty
#define FILENO _fileno
#else
#include <unistd.h>
#define ISATTY isatty
#define FILENO fileno
#endif

#ifndef DISKHOG_VERSION
#define DISKHOG_VERSION "0.0.0"
#endif

namespace {

const char* USAGE = R"(diskhog - find what is eating your disk

Usage: diskhog [path] [options]

  -d, --depth <n>      levels of folders to show (default 1)
  -n, --top <n>        entries per folder (default 20)
      --sort <key>     order tree entries by size (default) or files
  -f, --files [n]      list the n largest files instead (default 20)
  -x, --exclude <pat>  skip names matching a pattern, e.g. -x node_modules -x "*.log"
  -m, --min <size>     hide entries smaller than this, e.g. 100M, 1.5G
  -j, --threads <n>    scanning threads (default: all cores)
  -L, --follow         follow symbolic links
      --json           machine-readable output
      --ascii          plain ASCII bars and lines
      --no-color       no colours (also when NO_COLOR is set)
  -v, --version        print the version
  -h, --help           show this help

Examples:
  diskhog                      what is big in this folder
  diskhog ~ -d 2 -m 1G         two levels deep, only things over 1 GiB
  diskhog C:\Users -f 30       the 30 biggest files
)";

int to_int(const char* flag, const std::string& v, int lo, int hi) {
    try {
        std::size_t used = 0;
        int n = std::stoi(v, &used);
        if (used != v.size() || n < lo || n > hi) throw std::out_of_range("range");
        return n;
    } catch (const std::exception&) {
        std::cerr << "diskhog: " << flag << " must be a number from " << lo << " to " << hi << ", got \"" << v << "\"\n";
        std::exit(2);
    }
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode)) SetConsoleMode(h, mode | 0x0004 /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */);
#endif
    diskhog::Options opts;
    diskhog::RenderOptions ro;
    std::string path = ".";
    bool path_set = false, json = false, files_mode = false;
    bool color = ISATTY(FILENO(stdout)) && std::getenv("NO_COLOR") == nullptr;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "diskhog: " << a << " needs a value\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") {
            std::cout << USAGE;
            return 0;
        } else if (a == "-v" || a == "--version") {
            std::cout << DISKHOG_VERSION << "\n";
            return 0;
        } else if (a == "-d" || a == "--depth") {
            ro.depth = to_int("--depth", value(), 0, 64);
        } else if (a == "-n" || a == "--top") {
            ro.top = static_cast<std::size_t>(to_int("--top", value(), 1, 100000));
        } else if (a == "--sort") {
            std::string key = value();
            if (key != "size" && key != "files") {
                std::cerr << "diskhog: --sort must be size or files, got \"" << key << "\"\n";
                return 2;
            }
            opts.sort_by_files = key == "files";
        } else if (a == "-f" || a == "--files") {
            files_mode = true;
            opts.top_files = 20;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9')
                opts.top_files = static_cast<std::size_t>(to_int("--files", argv[++i], 1, 100000));
        } else if (a == "-x" || a == "--exclude") {
            opts.excludes.push_back(value());
        } else if (a == "-m" || a == "--min") {
            std::string v = value();
            try {
                ro.min_size = diskhog::parse_size(v);
            } catch (const std::exception& e) {
                std::cerr << "diskhog: --min: " << e.what() << "\n";
                return 2;
            }
        } else if (a == "-j" || a == "--threads") {
            opts.threads = static_cast<unsigned>(to_int("--threads", value(), 1, 1024));
        } else if (a == "-L" || a == "--follow") {
            opts.follow_symlinks = true;
        } else if (a == "--json") {
            json = true;
        } else if (a == "--ascii") {
            ro.ascii = true;
        } else if (a == "--no-color") {
            color = false;
        } else if (!a.empty() && a[0] == '-' && a != "-") {
            std::cerr << "diskhog: unknown option " << a << " (see --help)\n";
            return 2;
        } else if (!path_set) {
            path = a;
            path_set = true;
        } else {
            std::cerr << "diskhog: only one path, got \"" << path << "\" and \"" << a << "\"\n";
            return 2;
        }
    }
    ro.color = color && !json;
    opts.keep_depth = json ? std::max(ro.depth, 1) : ro.depth;

    diskhog::Result res;
    try {
        res = diskhog::scan(diskhog::fs::u8path(path), opts);
    } catch (const std::exception& e) {
        std::cerr << "diskhog: " << e.what() << "\n";
        return 1;
    }

    if (json) {
        std::cout << diskhog::to_json(res, opts.keep_depth) << "\n";
        return 0;
    }
    if (files_mode)
        std::cout << diskhog::render_files(res.largest_files, res.root.size, ro);
    else
        std::cout << diskhog::render_tree(res.root, ro);

    char summary[160];
    std::snprintf(summary, sizeof summary, "\n%llu files, %llu folders in %.2fs", static_cast<unsigned long long>(res.stats.files),
                  static_cast<unsigned long long>(res.stats.dirs), res.stats.seconds);
    std::cerr << summary;
    if (res.stats.errors) std::cerr << " (" << res.stats.errors << " unreadable, skipped)";
    std::cerr << "\n";
    return 0;
}
