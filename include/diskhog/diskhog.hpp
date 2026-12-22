// diskhog: find what is eating your disk.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace diskhog {

namespace fs = std::filesystem;

struct Node {
    std::string name;  // UTF-8
    std::uint64_t size = 0;
    std::uint64_t files = 0;  // regular files below (or 1 for a file)
    bool is_dir = false;
    std::vector<Node> children;  // in scan order by size or file count, down to Options::keep_depth
};

struct FileEntry {
    std::string path;  // UTF-8, relative to the scanned root
    std::uint64_t size = 0;
};

struct Options {
    int keep_depth = 1;           // how many levels of children to keep in the tree
    bool follow_symlinks = false;
    bool one_filesystem = false;  // reserved; see issue tracker
    std::vector<std::string> excludes;  // glob patterns matched against names, e.g. "node_modules", "*.log"
    unsigned threads = 0;         // 0: hardware concurrency
    std::size_t top_files = 0;    // also collect the N largest files
    bool sort_by_files = false;   // order children by recursive file count instead of size
};

struct Stats {
    std::uint64_t dirs = 0;
    std::uint64_t files = 0;
    std::uint64_t errors = 0;  // entries we could not read (permissions, races)
    double seconds = 0;
};

struct Result {
    Node root;
    std::vector<FileEntry> largest_files;  // biggest first
    Stats stats;
};

// Scans a directory (or a single file). Never throws for unreadable entries: they are counted.
Result scan(const fs::path& root, const Options& opts);

// Shell-style match of a whole name: * any run, ? one character, [abc] / [a-z] sets. Case-sensitive.
bool glob_match(const std::string& pattern, const std::string& name);

// "0 B", "999 B", "1.0 KiB", "12.3 MiB", "1.50 GiB" (two decimals under 10 for G and above).
std::string human_size(std::uint64_t bytes);

// Parses "500", "10k", "1.5M", "2G", "3TB" (binary multiples). Throws std::invalid_argument.
std::uint64_t parse_size(const std::string& text);

struct RenderOptions {
    int depth = 1;            // levels to print
    std::size_t top = 20;     // children per directory
    std::uint64_t min_size = 0;
    bool ascii = false;       // plain ASCII bars and tree lines
    bool color = false;
    int bar_width = 20;
};

std::string render_tree(const Node& root, const RenderOptions& ro);
std::string render_files(const std::vector<FileEntry>& files, std::uint64_t total, const RenderOptions& ro);
std::string to_json(const Result& result, int depth);
std::string json_escape(const std::string& s);

// A bar of `width` cells filled to `fraction` (0..1), using eighth blocks unless ascii.
std::string bar(double fraction, int width, bool ascii);

}  // namespace diskhog
