// Small self-contained test runner: no dependencies to download.
#include <cstdio>
#include <fstream>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "diskhog/diskhog.hpp"

using namespace diskhog;

static int failures = 0;
static std::vector<std::pair<const char*, std::function<void()>>>& registry() {
    static std::vector<std::pair<const char*, std::function<void()>>> r;
    return r;
}
struct Reg {
    Reg(const char* n, std::function<void()> f) { registry().emplace_back(n, std::move(f)); }
};
#define TEST(name)                       \
    static void name();                  \
    static Reg reg_##name(#name, name);  \
    static void name()
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "  %s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)
#define CHECK_EQ(a, b)                                                                                     \
    do {                                                                                                   \
        auto va = (a);                                                                                     \
        auto vb = (b);                                                                                     \
        if (!(va == vb)) {                                                                                 \
            std::fprintf(stderr, "  %s:%d: %s == %s failed\n", __FILE__, __LINE__, #a, #b);                \
            ++failures;                                                                                    \
        }                                                                                                  \
    } while (0)

// A temporary folder tree, removed at the end.
struct TempTree {
    fs::path root;
    TempTree() {
        std::random_device rd;
        root = fs::temp_directory_path() / ("diskhog-test-" + std::to_string(rd()));
        fs::create_directories(root);
    }
    ~TempTree() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void file(const std::string& rel, std::size_t bytes) {
        auto p = root / fs::u8path(rel);
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << std::string(bytes, 'x');
    }
};

TEST(human_sizes) {
    CHECK_EQ(human_size(0), std::string("0 B"));
    CHECK_EQ(human_size(1023), std::string("1023 B"));
    CHECK_EQ(human_size(1024), std::string("1.0 KiB"));
    CHECK_EQ(human_size(1536), std::string("1.5 KiB"));
    CHECK_EQ(human_size(10ull * 1024 * 1024), std::string("10.0 MiB"));
    CHECK_EQ(human_size(1610612736ull), std::string("1.50 GiB"));
    CHECK_EQ(human_size(20ull * 1024 * 1024 * 1024 * 1024), std::string("20.0 TiB"));
}

TEST(parse_sizes) {
    CHECK_EQ(parse_size("500"), 500ull);
    CHECK_EQ(parse_size("10k"), 10240ull);
    CHECK_EQ(parse_size("1.5M"), 1572864ull);
    CHECK_EQ(parse_size("2 GB"), 2147483648ull);
    CHECK_EQ(parse_size("1GiB"), 1073741824ull);
    bool threw = false;
    try {
        parse_size("lots");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
        parse_size("5 parsecs");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}

TEST(globs) {
    CHECK(glob_match("node_modules", "node_modules"));
    CHECK(!glob_match("node_modules", "node_modules2"));
    CHECK(glob_match("*.log", "server.log"));
    CHECK(!glob_match("*.log", "server.log.gz"));
    CHECK(glob_match("*.log*", "server.log.gz"));
    CHECK(glob_match("file?.txt", "file1.txt"));
    CHECK(!glob_match("file?.txt", "file10.txt"));
    CHECK(glob_match("[Tt]emp", "Temp"));
    CHECK(glob_match("[a-c]x", "bx"));
    CHECK(!glob_match("[!a-c]x", "bx"));
    CHECK(glob_match("*", ""));
    CHECK(glob_match("a*b*c", "aXXbYYc"));
    CHECK(!glob_match("a*b*c", "aXXbYY"));
    CHECK(!glob_match("[abc", "a"));
}

TEST(bars) {
    CHECK_EQ(bar(0.5, 10, true), std::string("#####....."));
    CHECK_EQ(bar(2.0, 4, true), std::string("####"));
    CHECK_EQ(bar(-1, 4, true), std::string("...."));
    std::string full = bar(1.0, 3, false);
    CHECK_EQ(full, std::string("\u2588\u2588\u2588"));
    // half a cell uses an eighth block, and the bar always fills its width
    std::string half = bar(0.5 / 3, 3, false);
    CHECK_EQ(half, std::string("\u258C  "));
}

TEST(json_escaping) {
    CHECK_EQ(json_escape("a\"b\\c\nd\x01"), std::string("a\\\"b\\\\c\\nd\\u0001"));
    CHECK_EQ(json_escape("caf\xC3\xA9"), std::string("caf\xC3\xA9"));
}

TEST(scans_a_tree) {
    TempTree t;
    t.file("big/a.bin", 5000);
    t.file("big/deeper/b.bin", 3000);
    t.file("small/c.txt", 100);
    t.file("top.txt", 10);
    t.file("node_modules/pkg/index.js", 99999);
    t.file("logs/x.log", 700);
    t.file("caf\xC3\xA9/d.txt", 1);

    Options o;
    o.keep_depth = 2;
    o.top_files = 3;
    o.threads = 3;
    o.excludes = {"node_modules", "*.log"};
    Result r = scan(t.root, o);

    CHECK_EQ(r.root.size, 5000ull + 3000 + 100 + 10 + 1);
    CHECK_EQ(r.root.files, 5ull);
    CHECK(r.stats.files >= 5);
    CHECK_EQ(r.stats.errors, 0ull);
    // biggest first; "logs" is still listed but empty since x.log is excluded
    CHECK_EQ(r.root.children.front().name, std::string("big"));
    CHECK_EQ(r.root.children.front().size, 8000ull);
    bool has_nm = false, has_cafe = false;
    for (auto& c : r.root.children) {
        if (c.name == "node_modules") has_nm = true;
        if (c.name == "caf\xC3\xA9") has_cafe = true;
    }
    CHECK(!has_nm);
    CHECK(has_cafe);
    // depth 2 keeps big/deeper but not its contents
    const Node& big = r.root.children.front();
    CHECK_EQ(big.children.size(), 2u);
    CHECK_EQ(big.children[0].name, std::string("a.bin"));
    CHECK_EQ(big.children[1].name, std::string("deeper"));
    CHECK(big.children[1].children.empty());
    CHECK_EQ(big.children[1].size, 3000ull);

    CHECK_EQ(r.largest_files.size(), 3u);
    CHECK_EQ(r.largest_files[0].size, 5000ull);
    CHECK_EQ(r.largest_files[1].size, 3000ull);
    CHECK_EQ(r.largest_files[2].size, 100ull);
    CHECK_EQ(fs::u8path(r.largest_files[1].path), fs::path("big") / "deeper" / "b.bin");
}

TEST(sorts_tree_by_recursive_file_count) {
    TempTree t;
    t.file("large/image", 1000);
    t.file("cache/index", 100);
    t.file("cache/shard/index", 10);
    t.file("cache/shard/entries/a", 1);
    t.file("cache/shard/entries/b", 1);
    t.file("extra", 50);

    Options o;
    o.keep_depth = 3;
    o.top_files = 1;
    CHECK_EQ(scan(t.root, o).root.children.at(0).name, std::string("large"));

    o.sort_by_files = true;
    Result r = scan(t.root, o);
    const Node& cache = r.root.children.at(0);
    CHECK_EQ(cache.name, std::string("cache"));
    CHECK_EQ(cache.files, 4ull);
    CHECK_EQ(cache.children.at(0).name, std::string("shard"));
    CHECK_EQ(cache.children.at(0).children.at(0).name, std::string("entries"));
    // Both remaining entries count as one file, so the larger one comes first.
    CHECK_EQ(r.root.children.at(1).name, std::string("large"));
    CHECK_EQ(r.largest_files.at(0).size, 1000ull);
}

TEST(same_result_with_one_or_many_threads) {
    TempTree t;
    for (int i = 0; i < 40; ++i) t.file("d" + std::to_string(i % 7) + "/f" + std::to_string(i), static_cast<std::size_t>(i * 37 + 1));
    Options one;
    one.threads = 1;
    one.top_files = 5;
    Options many = one;
    many.threads = 8;
    Result a = scan(t.root, one), b = scan(t.root, many);
    CHECK_EQ(a.root.size, b.root.size);
    CHECK_EQ(a.root.files, 40ull);
    CHECK_EQ(a.root.children.size(), b.root.children.size());
    for (std::size_t i = 0; i < a.root.children.size(); ++i) CHECK_EQ(a.root.children[i].name, b.root.children[i].name);
    for (std::size_t i = 0; i < 5; ++i) CHECK_EQ(a.largest_files[i].size, b.largest_files[i].size);
}

TEST(single_file_and_missing_path) {
    TempTree t;
    t.file("one.bin", 1234);
    Result r = scan(t.root / "one.bin", Options{});
    CHECK_EQ(r.root.size, 1234ull);
    CHECK(!r.root.is_dir);
    bool threw = false;
    try {
        scan(t.root / "nope", Options{});
    } catch (const fs::filesystem_error&) {
        threw = true;
    }
    CHECK(threw);
}

TEST(renders) {
    Node root;
    root.name = "proj";
    root.is_dir = true;
    root.size = 1000;
    Node a;
    a.name = "src";
    a.is_dir = true;
    a.size = 750;
    Node b;
    b.name = "README.md";
    b.size = 250;
    root.children = {a, b};
    RenderOptions ro;
    ro.ascii = true;
    ro.bar_width = 4;
    std::string out = render_tree(root, ro);
    CHECK(out.find("proj") != std::string::npos);
    CHECK(out.find("|-- src/") != std::string::npos);
    CHECK(out.find("`-- README.md") != std::string::npos);
    CHECK(out.find(" 75.0%") != std::string::npos);
    CHECK(out.find("\x1b[") == std::string::npos);
    ro.top = 1;
    std::string limited = render_tree(root, ro);
    CHECK(limited.find("(1 more)") != std::string::npos);
    ro.depth = 0;
    CHECK(render_tree(root, ro).find("src") == std::string::npos);

    Result r;
    r.root = root;
    r.largest_files = {{"src/main.cpp", 700}};
    std::string j = to_json(r, 1);
    CHECK(j.rfind("{\"root\":{\"name\":\"proj\",\"size\":1000", 0) == 0);
    CHECK(j.find("\"children\":[{\"name\":\"src\"") != std::string::npos);
    CHECK(j.find("\"largest_files\":[{\"path\":\"src/main.cpp\",\"size\":700}]") != std::string::npos);
    CHECK(to_json(r, 0).find("children") == std::string::npos);

    std::string files = render_files(r.largest_files, 1000, ro);
    CHECK(files.find("src/main.cpp") != std::string::npos);
}

int main() {
    for (auto& [name, fn] : registry()) {
        int before = failures;
        try {
            fn();
        } catch (const std::exception& e) {
            std::fprintf(stderr, "  threw: %s\n", e.what());
            ++failures;
        }
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
    }
    std::printf("\n%s\n", failures ? "FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
