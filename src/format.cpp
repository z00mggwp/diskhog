#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "diskhog/diskhog.hpp"

namespace diskhog {

bool glob_match(const std::string& pattern, const std::string& name) {
    // iterative matcher with backtracking on the last '*'
    std::size_t p = 0, n = 0, star = std::string::npos, mark = 0;
    auto set_match = [&](std::size_t& pi, char c) -> bool {
        // pattern[pi] == '[' ; advances pi past ']' ; returns whether c is in the set
        std::size_t i = pi + 1;
        bool negate = i < pattern.size() && (pattern[i] == '!' || pattern[i] == '^');
        if (negate) ++i;
        bool found = false;
        bool first = true;
        for (; i < pattern.size() && (first || pattern[i] != ']'); ++i, first = false) {
            if (i + 2 < pattern.size() && pattern[i + 1] == '-' && pattern[i + 2] != ']') {
                if (c >= pattern[i] && c <= pattern[i + 2]) found = true;
                i += 2;
            } else if (pattern[i] == c) {
                found = true;
            }
        }
        if (i >= pattern.size()) return false;  // unclosed: treat as no match
        pi = i + 1;
        return found != negate;
    };
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = n;
            continue;
        }
        if (p < pattern.size() && pattern[p] == '?') {
            ++p;
            ++n;
            continue;
        }
        if (p < pattern.size() && pattern[p] == '[') {
            std::size_t q = p;
            if (set_match(q, name[n])) {
                p = q;
                ++n;
                continue;
            }
        } else if (p < pattern.size() && pattern[p] == name[n]) {
            ++p;
            ++n;
            continue;
        }
        if (star != std::string::npos) {
            p = star + 1;
            n = ++mark;
            continue;
        }
        return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

std::string human_size(std::uint64_t bytes) {
    static const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    if (bytes < 1024) return std::to_string(bytes) + " B";
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 6) {
        v /= 1024.0;
        ++u;
    }
    char buf[32];
    if (u >= 3 && v < 10)
        std::snprintf(buf, sizeof buf, "%.2f %s", v, units[u]);
    else
        std::snprintf(buf, sizeof buf, "%.1f %s", v, units[u]);
    return buf;
}

std::uint64_t parse_size(const std::string& text) {
    std::string s;
    for (char c : text)
        if (!std::isspace(static_cast<unsigned char>(c))) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s.empty()) throw std::invalid_argument("empty size");
    std::size_t i = 0;
    while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.')) ++i;
    if (i == 0) throw std::invalid_argument("size must start with a number: " + text);
    double num = std::stod(s.substr(0, i));
    std::string unit = s.substr(i);
    if (!unit.empty() && unit.back() == 'b') unit.pop_back();
    if (unit.size() == 2 && unit[1] == 'i') unit.pop_back();  // KiB -> k
    double mul = 1;
    if (unit.empty()) mul = 1;
    else if (unit == "k") mul = 1024.0;
    else if (unit == "m") mul = 1024.0 * 1024;
    else if (unit == "g") mul = 1024.0 * 1024 * 1024;
    else if (unit == "t") mul = 1024.0 * 1024 * 1024 * 1024;
    else throw std::invalid_argument("unknown size unit in " + text);
    double v = num * mul;
    if (!(v >= 0) || v > 1.8e19) throw std::invalid_argument("size out of range: " + text);
    return static_cast<std::uint64_t>(std::llround(v));
}

std::string bar(double fraction, int width, bool ascii) {
    if (width <= 0) return "";
    fraction = std::clamp(fraction, 0.0, 1.0);
    std::string out;
    if (ascii) {
        int full = static_cast<int>(std::lround(fraction * width));
        out.append(static_cast<std::size_t>(full), '#');
        out.append(static_cast<std::size_t>(width - full), '.');
        return out;
    }
    static const char* eighths[] = {"", "\u258F", "\u258E", "\u258D", "\u258C", "\u258B", "\u258A", "\u2589"};
    int cells = static_cast<int>(std::lround(fraction * width * 8));
    int full = cells / 8, rest = cells % 8;
    for (int i = 0; i < full; ++i) out += "\u2588";
    int used = full;
    if (rest && used < width) {
        out += eighths[rest];
        ++used;
    }
    for (; used < width; ++used) out += ' ';
    return out;
}

namespace {

const char* const RESET = "\x1b[0m";

std::string pct(double f) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%5.1f%%", f * 100);
    return buf;
}

std::string pad_left(const std::string& s, std::size_t w) { return s.size() >= w ? s : std::string(w - s.size(), ' ') + s; }

const char* size_color(double f) {
    if (f >= 0.5) return "\x1b[1;31m";
    if (f >= 0.2) return "\x1b[33m";
    if (f >= 0.05) return "\x1b[36m";
    return "\x1b[2m";
}

void render(const Node& n, const RenderOptions& ro, std::uint64_t total, int level, const std::string& prefix, std::string& out) {
    if (level >= ro.depth) return;
    std::vector<const Node*> kids;
    std::uint64_t hidden_size = 0, hidden_count = 0;
    for (const auto& c : n.children) {
        if (kids.size() < ro.top && c.size >= ro.min_size) kids.push_back(&c);
        else {
            hidden_size += c.size;
            ++hidden_count;
        }
    }
    for (std::size_t i = 0; i < kids.size(); ++i) {
        const Node& c = *kids[i];
        bool last = i + 1 == kids.size() && hidden_count == 0;
        double f = total ? static_cast<double>(c.size) / static_cast<double>(total) : 0;
        std::string branch = ro.ascii ? (last ? "`-- " : "|-- ") : (last ? "\u2514\u2500 " : "\u251C\u2500 ");
        std::string size = pad_left(human_size(c.size), 10);
        if (ro.color) out += size_color(f);
        out += size;
        if (ro.color) out += RESET;
        out += ' ' + pct(f) + ' ' + bar(f, ro.bar_width, ro.ascii) + ' ' + prefix + branch;
        if (ro.color && c.is_dir) out += "\x1b[1;34m";
        out += c.name;
        if (c.is_dir) out += '/';
        if (ro.color && c.is_dir) out += RESET;
        out += '\n';
        if (c.is_dir) render(c, ro, total, level + 1, prefix + (last ? "   " : (ro.ascii ? "|  " : "\u2502  ")), out);
    }
    if (hidden_count) {
        double f = total ? static_cast<double>(hidden_size) / static_cast<double>(total) : 0;
        if (ro.color) out += "\x1b[2m";
        out += pad_left(human_size(hidden_size), 10) + ' ' + pct(f) + ' ' + bar(f, ro.bar_width, ro.ascii) + ' ' + prefix +
               (ro.ascii ? "`-- " : "\u2514\u2500 ") + "(" + std::to_string(hidden_count) + " more)";
        if (ro.color) out += RESET;
        out += '\n';
    }
}

}  // namespace

std::string render_tree(const Node& root, const RenderOptions& ro) {
    std::string out;
    if (ro.color) out += "\x1b[1m";
    out += pad_left(human_size(root.size), 10) + ' ' + pct(1) + ' ' + bar(1, ro.bar_width, ro.ascii) + ' ' + root.name;
    if (ro.color) out += RESET;
    out += '\n';
    render(root, ro, root.size, 0, "", out);
    return out;
}

std::string render_files(const std::vector<FileEntry>& files, std::uint64_t total, const RenderOptions& ro) {
    std::string out;
    for (const auto& f : files) {
        if (f.size < ro.min_size) continue;
        double frac = total ? static_cast<double>(f.size) / static_cast<double>(total) : 0;
        if (ro.color) out += size_color(frac);
        out += pad_left(human_size(f.size), 10);
        if (ro.color) out += RESET;
        out += ' ' + pct(frac) + ' ' + bar(frac, ro.bar_width, ro.ascii) + ' ' + f.path + '\n';
    }
    return out;
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

namespace {
void node_json(const Node& n, int depth, std::string& out) {
    out += "{\"name\":\"" + json_escape(n.name) + "\",\"size\":" + std::to_string(n.size) + ",\"files\":" + std::to_string(n.files) +
           ",\"dir\":" + (n.is_dir ? "true" : "false");
    if (n.is_dir && depth > 0 && !n.children.empty()) {
        out += ",\"children\":[";
        for (std::size_t i = 0; i < n.children.size(); ++i) {
            if (i) out += ',';
            node_json(n.children[i], depth - 1, out);
        }
        out += ']';
    }
    out += '}';
}
}  // namespace

std::string to_json(const Result& r, int depth) {
    std::string out = "{\"root\":";
    node_json(r.root, depth, out);
    out += ",\"largest_files\":[";
    for (std::size_t i = 0; i < r.largest_files.size(); ++i) {
        if (i) out += ',';
        out += "{\"path\":\"" + json_escape(r.largest_files[i].path) + "\",\"size\":" + std::to_string(r.largest_files[i].size) + '}';
    }
    char secs[32];
    std::snprintf(secs, sizeof secs, "%.3f", r.stats.seconds);
    out += "],\"stats\":{\"dirs\":" + std::to_string(r.stats.dirs) + ",\"files\":" + std::to_string(r.stats.files) +
           ",\"errors\":" + std::to_string(r.stats.errors) + ",\"seconds\":" + secs + "}}";
    return out;
}

}  // namespace diskhog
