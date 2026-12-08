#include "core/archive_tree.h"

#include "core/natural_order.h"

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

namespace fileem::archive_tree {

namespace {

struct Node {
    std::string name;
    bool directory = false;
    const Item* item = nullptr;  // the entry itself; nullptr for a folder only implied by its contents
    std::vector<std::unique_ptr<Node>> children;
    std::map<std::string, Node*> by_name;
};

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

std::string to_text(const Listing& listing) {
    Node root;
    root.directory = true;
    std::size_t files = 0, folders = 0;
    std::int64_t total = 0;
    bool total_known = true;
    for (const Item& item : listing.items) {
        const auto parts = split(item.path);
        if (parts.empty()) {
            continue;
        }
        Node* at = &root;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const bool last = i + 1 == parts.size();
            const bool dir = !last || item.directory;
            auto it = at->by_name.find(parts[i]);
            if (it == at->by_name.end() || it->second->directory != dir) {
                auto node = std::make_unique<Node>();
                node->name = parts[i];
                node->directory = dir;
                Node* raw = node.get();
                at->children.push_back(std::move(node));
                if (it == at->by_name.end()) {
                    at->by_name.emplace(parts[i], raw);
                }
                if (dir) {
                    ++folders;
                }
                at = raw;
            } else {
                at = it->second;
            }
            if (last) {
                at->item = &item;
            }
        }
        if (!item.directory) {
            ++files;
            if (item.size) {
                total += *item.size;
            } else {
                total_known = false;
            }
        }
    }

    // the lines in tree order, without recursion: a stack of (node, depth), children pushed in reverse
    struct Line {
        std::string name, size, date;
    };
    std::vector<Line> lines;
    std::vector<std::pair<const Node*, std::size_t>> stack;
    auto push_children = [&stack](const Node& n, std::size_t depth) {
        std::vector<const Node*> kids;
        kids.reserve(n.children.size());
        for (const auto& c : n.children) {
            kids.push_back(c.get());
        }
        std::sort(kids.begin(), kids.end(), [](const Node* a, const Node* b) {
            if (a->directory != b->directory) {
                return a->directory;
            }
            return natural_order::compare(a->name, b->name) < 0;
        });
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            stack.emplace_back(*it, depth);
        }
    };
    push_children(root, 0);
    while (!stack.empty()) {
        const auto [node, depth] = stack.back();
        stack.pop_back();
        Line l;
        l.name = std::string(depth * 2, ' ') + node->name + (node->directory ? "/" : "");
        if (node->item != nullptr) {
            if (node->item->link) {
                l.name += " (link)";
            }
            if (node->item->encrypted) {
                l.name += " (encrypted)";
            }
            if (!node->directory && !node->item->link && node->item->size) {
                l.size = formats::size(*node->item->size);
            }
            l.date = formats::date(node->item->modified);
        }
        lines.push_back(std::move(l));
        if (node->directory) {
            push_children(*node, depth + 1);
        }
    }

    std::string out = listing.format + " archive · " + formats::count(static_cast<std::int64_t>(files)) +
                      (files == 1 ? " file, " : " files, ") + formats::count(static_cast<std::int64_t>(folders)) +
                      (folders == 1 ? " folder" : " folders");
    if (files > 0 && total_known) {
        out += " · " + formats::size(total);
    }
    if (listing.truncated) {
        out += " (only the first " + formats::count(static_cast<std::int64_t>(listing.items.size())) +
               " entries)";
    }
    out += "\n\n";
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
