#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <system_error>
#include <thread>

#include "diskhog/diskhog.hpp"

namespace diskhog {

namespace {

std::string utf8(const fs::path& p) {
    return p.u8string();  // std::string in C++17
}

struct Shared {
    const Options& opts;
    std::atomic<std::uint64_t> dirs{0};
    std::atomic<std::uint64_t> files{0};
    std::atomic<std::uint64_t> errors{0};
    std::mutex top_mutex;
    std::vector<FileEntry> top;  // min-heap by size, at most opts.top_files

    explicit Shared(const Options& o) : opts(o) {}

    bool excluded(const std::string& name) const {
        for (const auto& pat : opts.excludes)
            if (glob_match(pat, name)) return true;
        return false;
    }
};

bool smaller(const FileEntry& a, const FileEntry& b) { return a.size > b.size; }  // for a min-heap

// Per-thread buffer of large files, merged into Shared at the end to keep locking rare.
struct LocalTop {
    std::size_t limit;
    std::vector<FileEntry> heap;
    void offer(std::uint64_t size, const fs::path& rel) {
        if (limit == 0) return;
        if (heap.size() < limit) {
            heap.push_back({utf8(rel), size});
            std::push_heap(heap.begin(), heap.end(), smaller);
        } else if (size > heap.front().size) {
            std::pop_heap(heap.begin(), heap.end(), smaller);
            heap.back() = {utf8(rel), size};
            std::push_heap(heap.begin(), heap.end(), smaller);
        }
    }
};

void merge_top(Shared& sh, LocalTop& local) {
    if (sh.opts.top_files == 0) return;
    std::lock_guard<std::mutex> lock(sh.top_mutex);
    for (auto& f : local.heap) {
        LocalTop tmp{sh.opts.top_files, std::move(sh.top)};
        tmp.offer(f.size, fs::u8path(f.path));
        sh.top = std::move(tmp.heap);
    }
}

void sort_children(Node& n, bool by_files) {
    std::sort(n.children.begin(), n.children.end(), [by_files](const Node& a, const Node& b) {
        if (by_files && a.files != b.files) return a.files > b.files;
        if (a.size != b.size) return a.size > b.size;
        return a.name < b.name;
    });
}

// Scans `dir` into `node`. `depth` is the level of `node` (root = 0).
void scan_dir(Shared& sh, LocalTop& top, const fs::path& dir, const fs::path& rel, Node& node, int depth) {
    sh.dirs.fetch_add(1, std::memory_order_relaxed);
    if (depth > 512) {  // a symlink loop when following links
        sh.errors.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    std::error_code ec;
    auto opts = fs::directory_options::skip_permission_denied;
    if (sh.opts.follow_symlinks) opts |= fs::directory_options::follow_directory_symlink;
    fs::directory_iterator it(dir, opts, ec), end;
    if (ec) {
        sh.errors.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const bool keep = depth < sh.opts.keep_depth;
    for (; it != end; it.increment(ec)) {
        if (ec) {
            sh.errors.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        const auto& entry = *it;
        std::string name = utf8(entry.path().filename());
        if (sh.excluded(name)) continue;
        std::error_code sec;
        auto st = sh.opts.follow_symlinks ? entry.status(sec) : entry.symlink_status(sec);
        if (sec) {
            sh.errors.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        if (fs::is_directory(st)) {
            Node child;
            child.name = std::move(name);
            child.is_dir = true;
            scan_dir(sh, top, entry.path(), rel / entry.path().filename(), child, depth + 1);
            node.size += child.size;
            node.files += child.files;
            if (keep) {
                sort_children(child, sh.opts.sort_by_files);
                node.children.push_back(std::move(child));
            }
        } else if (fs::is_regular_file(st)) {
            std::uint64_t size = entry.file_size(sec);
            if (sec) {
                sh.errors.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            sh.files.fetch_add(1, std::memory_order_relaxed);
            node.size += size;
            node.files += 1;
            top.offer(size, rel / entry.path().filename());
            if (keep) {
                Node f;
                f.name = std::move(name);
                f.size = size;
                f.files = 1;
                node.children.push_back(std::move(f));
            }
        }
        // sockets, fifos, devices and (unfollowed) symlinks take no space worth counting
    }
}

}  // namespace

Result scan(const fs::path& root, const Options& opts) {
    auto t0 = std::chrono::steady_clock::now();
    Result res;
    Shared sh(opts);
    std::error_code ec;
    res.root.name = utf8(root);
    auto st = fs::status(root, ec);
    if (ec || !fs::exists(st)) throw fs::filesystem_error("cannot open", root, ec ? ec : std::make_error_code(std::errc::no_such_file_or_directory));

    if (!fs::is_directory(st)) {
        res.root.size = fs::file_size(root, ec);
        res.root.files = 1;
        res.stats.files = 1;
        if (opts.top_files) res.largest_files.push_back({utf8(root.filename()), res.root.size});
    } else {
        res.root.is_dir = true;
        sh.dirs.fetch_add(1);
        // First level: list entries, then scan subdirectories on a pool of threads.
        std::vector<fs::path> subdirs;
        LocalTop rootTop{opts.top_files, {}};
        auto dopts = fs::directory_options::skip_permission_denied;
        if (opts.follow_symlinks) dopts |= fs::directory_options::follow_directory_symlink;
        fs::directory_iterator it(root, dopts, ec), end;
        if (ec) throw fs::filesystem_error("cannot read", root, ec);
        for (; it != end; it.increment(ec)) {
            if (ec) {
                sh.errors.fetch_add(1);
                break;
            }
            std::string name = utf8(it->path().filename());
            if (sh.excluded(name)) continue;
            std::error_code sec;
            auto est = opts.follow_symlinks ? it->status(sec) : it->symlink_status(sec);
            if (sec) {
                sh.errors.fetch_add(1);
                continue;
            }
            if (fs::is_directory(est)) {
                subdirs.push_back(it->path());
            } else if (fs::is_regular_file(est)) {
                auto size = it->file_size(sec);
                if (sec) {
                    sh.errors.fetch_add(1);
                    continue;
                }
                sh.files.fetch_add(1);
                res.root.size += size;
                res.root.files += 1;
                rootTop.offer(size, it->path().filename());
                if (opts.keep_depth > 0) {
                    Node f;
                    f.name = std::move(name);
                    f.size = size;
                    f.files = 1;
                    res.root.children.push_back(std::move(f));
                }
            }
        }
        merge_top(sh, rootTop);

        std::vector<Node> nodes(subdirs.size());
        std::atomic<std::size_t> next{0};
        unsigned n = opts.threads ? opts.threads : std::max(1u, std::thread::hardware_concurrency());
        n = static_cast<unsigned>(std::min<std::size_t>(n, std::max<std::size_t>(1, subdirs.size())));
        auto worker = [&]() {
            LocalTop top{opts.top_files, {}};
            for (std::size_t i; (i = next.fetch_add(1)) < subdirs.size();) {
                nodes[i].name = utf8(subdirs[i].filename());
                nodes[i].is_dir = true;
                scan_dir(sh, top, subdirs[i], subdirs[i].filename(), nodes[i], 1);
                sort_children(nodes[i], opts.sort_by_files);
            }
            merge_top(sh, top);
        };
        std::vector<std::thread> pool;
        for (unsigned i = 1; i < n; ++i) pool.emplace_back(worker);
        worker();
        for (auto& t : pool) t.join();

        for (auto& d : nodes) {
            res.root.size += d.size;
            res.root.files += d.files;
            if (opts.keep_depth > 0) res.root.children.push_back(std::move(d));
        }
        sort_children(res.root, opts.sort_by_files);
        res.largest_files = std::move(sh.top);
        std::sort(res.largest_files.begin(), res.largest_files.end(), [](const FileEntry& a, const FileEntry& b) {
            if (a.size != b.size) return a.size > b.size;
            return a.path < b.path;
        });
    }
    res.stats.dirs = sh.dirs.load();
    res.stats.files = std::max<std::uint64_t>(res.stats.files, sh.files.load());
    res.stats.errors = sh.errors.load();
    res.stats.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

}  // namespace diskhog
