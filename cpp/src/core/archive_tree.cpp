#include "core/archive_tree.h"

#include "core/natural_order.h"

#include <algorithm>
#include <map>
#include <utility>

namespace fileem::archive_tree {

namespace {

/// "a\\b/./c/" -> {"a", "b", "c"}; empty pieces and "." dropped.
std::vector<std::string> split(const std::string& path) {
    std::vector<std::string> out;
    std::string piece;
    auto flush = [&] {
        if (!piece.empty() && piece != ".") {
            out.push_back(piece);
        }
        piece.clear();
    };
    for (const char c : path) {
        if (c == '/' || c == '\\') {
            flush();
        } else {
            piece += c;
        }
    }
    flush();
    return out;
}

/// The width of a UTF-8 text in characters (continuation bytes don't count).
std::size_t width(const std::string& s) {
    return static_cast<std::size_t>(std::count_if(s.begin(), s.end(), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }));
}

}  // namespace

Tree build(const Listing& listing) {
    Tree tree;
    tree.nodes.emplace_back();
    tree.nodes[0].directory = true;
    // (parent, name) -> the first node of that name; a file and a folder of one name are two rows
    std::map<std::pair<std::size_t, std::string>, std::size_t> by_name;
    std::int64_t total = 0;
    bool total_known = true;
    for (const Item& item : listing.items) {
        const auto parts = split(item.path);
        if (parts.empty()) {
            continue;
        }
        std::size_t at = 0;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const bool last = i + 1 == parts.size();
            const bool dir = !last || item.directory;
            const auto it = by_name.find({at, parts[i]});
            if (it == by_name.end() || tree.nodes[it->second].directory != dir) {
                Node node;
                node.name = parts[i];
                node.path = at == 0 ? parts[i] : tree.nodes[at].path + "/" + parts[i];
                node.directory = dir;
                node.parent = at;
                const std::size_t index = tree.nodes.size();
                tree.nodes.push_back(std::move(node));
                tree.nodes[at].children.push_back(index);
                if (it == by_name.end()) {
                    by_name.emplace(std::pair{at, parts[i]}, index);
                }
                if (dir) {
                    ++tree.folders;
                }
                at = index;
            } else {
                at = it->second;
            }
            if (last) {
                Node& n = tree.nodes[at];
                n.entry = item.path;
                n.size = item.size;
                n.modified = item.modified;
                n.link = item.link;
                n.encrypted = item.encrypted;
            }
        }
        if (!item.directory) {
            ++tree.files;
            if (item.size) {
                total += *item.size;
            } else {
                total_known = false;
            }
        }
    }
    for (Node& n : tree.nodes) {
        std::sort(n.children.begin(), n.children.end(), [&tree](std::size_t a, std::size_t b) {
            const Node& x = tree.nodes[a];
            const Node& y = tree.nodes[b];
            if (x.directory != y.directory) {
                return x.directory;
            }
            return natural_order::compare(x.name, y.name) < 0;
        });
    }
    tree.summary = listing.format + " archive · " + formats::count(static_cast<std::int64_t>(tree.files)) +
                   (tree.files == 1 ? " file, " : " files, ") +
                   formats::count(static_cast<std::int64_t>(tree.folders)) +
                   (tree.folders == 1 ? " folder" : " folders");
    if (tree.files > 0 && total_known) {
        tree.summary += " · " + formats::size(total);
    }
    if (listing.truncated) {
        tree.summary += " (only the first " + formats::count(static_cast<std::int64_t>(listing.items.size())) +
                        " entries)";
    }
    return tree;
}

std::string to_text(const Listing& listing) {
    const Tree tree = build(listing);
    // the lines in tree order, without recursion: a stack of (node, depth), children pushed in reverse
    struct Line {
        std::string name, size, date;
    };
    std::vector<Line> lines;
    std::vector<std::pair<std::size_t, std::size_t>> stack;
    auto push_children = [&stack, &tree](std::size_t n, std::size_t depth) {
        const auto& kids = tree.nodes[n].children;
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            stack.emplace_back(*it, depth);
        }
    };
    push_children(0, 0);
    while (!stack.empty()) {
        const auto [index, depth] = stack.back();
        stack.pop_back();
        const Node& node = tree.nodes[index];
        Line l;
        l.name = std::string(depth * 2, ' ') + node.name + (node.directory ? "/" : "");
        if (!node.entry.empty()) {
            if (node.link) {
                l.name += " (link)";
            }
            if (node.encrypted) {
                l.name += " (encrypted)";
            }
            if (!node.directory && !node.link && node.size) {
                l.size = formats::size(*node.size);
            }
            l.date = formats::date(node.modified);
        }
        lines.push_back(std::move(l));
        if (node.directory) {
            push_children(index, depth + 1);
        }
    }

    std::string out = tree.summary + "\n\n";
    if (lines.empty()) {
        out += "(empty)\n";
        return out;
    }
    std::size_t name_w = 0, size_w = 0;
    for (const Line& l : lines) {
        name_w = std::max(name_w, std::min<std::size_t>(width(l.name), 60));
        size_w = std::max(size_w, width(l.size));
    }
    for (const Line& l : lines) {
        std::string row = l.name;
        if (!l.size.empty() || !l.date.empty()) {
            const std::size_t w = width(l.name);
            row += std::string(w < name_w ? name_w - w : 0, ' ') + "  ";
            row += std::string(size_w - width(l.size), ' ') + l.size;
            if (!l.date.empty()) {
                row += "  " + l.date;
            }
        }
        while (!row.empty() && row.back() == ' ') {
            row.pop_back();
        }
        out += row;
        out += '\n';
    }
    return out;
}

}  // namespace fileem::archive_tree
