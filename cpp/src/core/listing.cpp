#include "core/listing.h"

#include <algorithm>

#include "core/natural_order.h"

namespace fileem::listing {

namespace fs = std::filesystem;

namespace {

template <class Keep>
Result read_folder(const fs::path& dir, std::stop_token cancel, Keep keep) {
    Result result;
    std::error_code ec;
    fs::directory_iterator it(dir, ec);
    if (ec) {
        result.error = ec;
        return result;
    }
    for (; it != fs::directory_iterator(); it.increment(ec)) {
        if (cancel.stop_requested()) {
            result.cancelled = true;
            return result;
        }
        if (ec) {
            break;
        }
        // an entry that vanished or can't be read still gets a row from its path
        FileEntry entry = FileEntry::read(it->path());
        if (keep(entry)) {
            result.entries.push_back(std::move(entry));
        }
    }
    if (ec) {
        result.error = ec;
    }
    return result;
}

int sign(long long v) {
    return v < 0 ? -1 : v > 0 ? 1 : 0;
}

}  // namespace

Result list(const fs::path& dir, std::stop_token cancel) {
    return read_folder(dir, cancel, [](const FileEntry&) { return true; });
}

Result subfolders(const fs::path& dir, bool show_hidden, std::stop_token cancel) {
    Result result = read_folder(
        dir, cancel, [show_hidden](const FileEntry& e) { return e.is_directory() && (show_hidden || !e.is_hidden()); });
    std::sort(result.entries.begin(), result.entries.end(),
              [](const FileEntry& a, const FileEntry& b) { return natural_order::compare(a.name(), b.name()) < 0; });
    return result;
}

const char* id(SortKey key) {
    switch (key) {
        case SortKey::Name:
            return "name";
        case SortKey::Size:
            return "size";
        case SortKey::Type:
            return "type";
        case SortKey::Modified:
            return "modified";
        case SortKey::Created:
            return "created";
        case SortKey::Extension:
            return "extension";
    }
    return "name";
}

std::optional<SortKey> from_id(const std::string& id_text) {
    for (const SortKey k : kSortKeys) {
        if (id_text == id(k)) {
            return k;
        }
    }
    return std::nullopt;
}

const char* title(SortKey key) {
    switch (key) {
        case SortKey::Name:
            return "Name";
        case SortKey::Size:
            return "Size";
        case SortKey::Type:
            return "Type";
        case SortKey::Modified:
            return "Date modified";
        case SortKey::Created:
            return "Date created";
        case SortKey::Extension:
            return "Extension";
    }
    return "Name";
}

int compare(const FileEntry& a, const FileEntry& b, SortKey key, bool ascending) {
    if (a.is_directory() != b.is_directory()) {
        return a.is_directory() ? -1 : 1;
    }
    int by_key = 0;
    switch (key) {
        case SortKey::Name:
            break;
        case SortKey::Size:
            by_key = sign(a.size() - b.size());
            break;
        case SortKey::Type:
            by_key = natural_order::compare(a.type(), b.type());
            break;
        case SortKey::Modified:
            by_key = a.modified() < b.modified() ? -1 : b.modified() < a.modified() ? 1 : 0;
            break;
        case SortKey::Created:
            by_key = a.created() < b.created() ? -1 : b.created() < a.created() ? 1 : 0;
            break;
        case SortKey::Extension:
            by_key = natural_order::compare(a.extension(), b.extension());
            break;
    }
    const int ord = by_key != 0 ? by_key : natural_order::compare(a.name(), b.name());
    return ascending ? ord : -ord;
}

bool less(const FileEntry& a, const FileEntry& b, SortKey key, bool ascending) {
    return compare(a, b, key, ascending) < 0;
}

}  // namespace fileem::listing
