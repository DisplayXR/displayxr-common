// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
#include "dxr_browser/library.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace dxr::browser {

const char* const kNewestFolder = "\x01newest/";

namespace {

bool Under(const Item& item, const std::string& folder) {
    return item.folder.compare(0, folder.size(), folder) == 0;
}

// A source's bit, if it has a valid one.
bool HasBit(const Source& s) { return s.bit >= 0 && s.bit < 64; }

bool LessNoCase(const std::string& a, const std::string& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower((unsigned char)x) < std::tolower((unsigned char)y);
    });
}

// The last part of a folder path ("a/b/c/" -> "c"); a drive root keeps its colon ("C:").
std::string LastPart(const std::string& folder) {
    if (folder.empty()) return folder;
    const size_t end = folder.back() == '/' ? folder.size() - 1 : folder.size();
    const size_t cut = folder.rfind('/', end ? end - 1 : 0);
    return folder.substr(cut == std::string::npos ? 0 : cut + 1, end - (cut == std::string::npos ? 0 : cut + 1));
}

// The folder one up ("a/b/c/" -> "a/b/"), or "" at the top.
std::string UpOne(const std::string& folder) {
    if (folder.size() < 2) return std::string();
    const size_t cut = folder.rfind('/', folder.size() - 2);
    return cut == std::string::npos ? std::string() : folder.substr(0, cut + 1);
}

bool ListsFolders(const Source& s) {
    return s.mode == SourceMode::Grouped || (s.mode == SourceMode::Tree && !s.roots.empty());
}

} // namespace

void Library::SetItems(std::vector<Item> items) {
    items_ = std::move(items);
    supported_.clear();
    byId_.clear();
    if (declared_.empty()) {
        Source all;
        all.name = defaultName_;
        all.byOrder = defaultByOrder_;
        sources_ = {all};
    } else {
        sources_ = declared_;
    }
    for (Source& s : sources_) s.count = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        byId_[items_[i].id] = i;
        const bool supported = !isSupported_ || isSupported_(items_[i]);
        supported_.push_back(supported ? 1 : 0);
        for (Source& s : sources_) {
            if (s.unsupported ? !supported
                              : supported && (s.bit < 0 || (HasBit(s) && (items_[i].sources >> s.bit & 1u))))
                ++s.count;
        }
    }
}

const Item* Library::Find(int64_t id) const {
    const auto it = byId_.find(id);
    return it == byId_.end() ? nullptr : &items_[it->second];
}

bool Library::Holds(const Source& source, const ViewOptions& options, size_t i) const {
    const Item& item = items_[i];
    if (!(options.kinds & KindBit(item.kind))) return false;
    if (source.unsupported) return !supported_[i];
    if (!supported_[i]) return false;
    return source.bit < 0 || (HasBit(source) && (item.sources >> source.bit & 1u));
}

void Library::Sort(const Source& source, const ViewOptions& options, std::vector<size_t>& out) const {
    if (source.byOrder) {
        std::sort(out.begin(), out.end(), [&](size_t a, size_t b) { return items_[a].order < items_[b].order; });
        return;
    }
    const bool newest = options.order == SortOrder::NewestFirst;
    std::sort(out.begin(), out.end(), [&](size_t a, size_t b) {
        const Item& x = items_[a];
        const Item& y = items_[b];
        if (x.dateMs != y.dateMs) return newest ? x.dateMs > y.dateMs : x.dateMs < y.dateMs;
        return newest ? x.id > y.id : x.id < y.id;  // a stable order for equal dates
    });
}

std::vector<size_t> Library::Query(const Source& source, const ViewOptions& options,
                                        const std::string& folder) const {
    std::vector<size_t> out;
    if (folder.empty() && ListsFolders(source)) return out;  // the top lists folders only
    if (source.mode == SourceMode::Grouped && folder == kNewestFolder) {
        for (size_t i = 0; i < items_.size(); ++i)
            if (Holds(source, options, i)) out.push_back(i);
        Sort(source, ViewOptions{options.kinds, SortOrder::NewestFirst}, out);
        if (out.size() > (size_t)std::max(0, source.newest)) out.resize((size_t)std::max(0, source.newest));
        return out;
    }
    for (size_t i = 0; i < items_.size(); ++i) {
        if (!folder.empty() && items_[i].folder != folder) continue;
        if (Holds(source, options, i)) out.push_back(i);
    }
    Sort(source, options, out);
    return out;
}

std::vector<size_t> Library::QueryTree(const Source& source, const ViewOptions& options,
                                            const std::string& folder) const {
    if (source.unsupported) return {};
    if (source.mode == SourceMode::Flat || (source.mode == SourceMode::Grouped && !folder.empty()))
        return Query(source, options, folder);
    std::vector<size_t> out;
    for (size_t i = 0; i < items_.size(); ++i)
        if ((folder.empty() || Under(items_[i], folder)) && Holds(source, options, i)) out.push_back(i);
    Sort(source, options, out);
    // Then folder by folder, keeping the sort inside each.
    const bool grouped = source.mode == SourceMode::Grouped;
    auto rootOf = [&](const std::string& path) {
        for (size_t r = 0; r < source.roots.size(); ++r)
            if (path.compare(0, source.roots[r].size(), source.roots[r]) == 0) return r;
        return source.roots.size();
    };
    // Depth first: a folder's parts compared one by one, any case; a folder before the
    // folders inside it.
    auto treeLess = [](const std::string& a, const std::string& b) {
        size_t i = 0, j = 0;
        while (i < a.size() && j < b.size()) {
            const size_t ea = std::min(a.find('/', i), a.size()), eb = std::min(b.find('/', j), b.size());
            const std::string pa = a.substr(i, ea - i), pb = b.substr(j, eb - j);
            if (LessNoCase(pa, pb)) return true;
            if (LessNoCase(pb, pa)) return false;
            if (pa != pb) return pa < pb;
            i = ea + 1;
            j = eb + 1;
        }
        return a.size() - std::min(a.size(), i) < b.size() - std::min(b.size(), j);
    };
    std::stable_sort(out.begin(), out.end(), [&](size_t x, size_t y) {
        const std::string& a = items_[x].folder;
        const std::string& b = items_[y].folder;
        if (a == b) return false;
        if (grouped) {
            const std::string na = LastPart(a), nb = LastPart(b);
            if (LessNoCase(na, nb)) return true;
            if (LessNoCase(nb, na)) return false;
            return LessNoCase(a, b);
        }
        if (!source.roots.empty()) {
            const size_t ra = rootOf(a), rb = rootOf(b);
            if (ra != rb) return ra < rb;
        }
        return treeLess(a, b);
    });
    return out;
}

std::vector<Folder> Library::Folders(const Source& source, const ViewOptions& options,
                                          const std::string& folder) const {
    std::vector<Folder> out;
    if (source.mode == SourceMode::Grouped) {
        if (!folder.empty()) return out;
        std::map<std::string, int> counts;  // by path
        for (size_t i = 0; i < items_.size(); ++i)
            if (Holds(source, options, i)) ++counts[items_[i].folder];
        for (const auto& c : counts) {
            const std::string parent = UpOne(c.first);
            std::string detail = LastPart(parent);
            const std::string grand = LastPart(UpOne(parent));
            if (!grand.empty() && !detail.empty()) detail = grand + "/" + detail;
            out.push_back(Folder{LastPart(c.first), c.first, c.second, detail});
        }
        std::sort(out.begin(), out.end(), [](const Folder& a, const Folder& b) {
            return LessNoCase(a.name, b.name) || (!LessNoCase(b.name, a.name) && LessNoCase(a.path, b.path));
        });
        if (source.newest > 0 && !out.empty()) {
            int total = 0;
            for (const Folder& f : out) total += f.count;
            out.insert(out.begin(), Folder{"Newest", kNewestFolder, std::min(total, source.newest), ""});
        }
        return out;
    }
    if (folder.empty() && source.mode == SourceMode::Tree && !source.roots.empty()) {
        for (const std::string& root : source.roots) {
            int count = 0;
            for (size_t i = 0; i < items_.size(); ++i)
                if (Under(items_[i], root) && Holds(source, options, i)) ++count;
            // A root with nothing in it still shows (a pinned folder emptied meanwhile).
            out.push_back(Folder{LastPart(root), root, count, LastPart(UpOne(root))});
        }
        return out;
    }
    std::map<std::string, int> counts;  // by name
    for (size_t i = 0; i < items_.size(); ++i) {
        const std::string& path = items_[i].folder;
        if (path.size() <= folder.size() || !Under(items_[i], folder) || !Holds(source, options, i)) continue;
        const size_t slash = path.find('/', folder.size());
        ++counts[path.substr(folder.size(), slash == std::string::npos ? std::string::npos : slash - folder.size())];
    }
    for (const auto& c : counts) out.push_back(Folder{c.first, folder + c.first + "/", c.second, ""});
    std::sort(out.begin(), out.end(), [](const Folder& a, const Folder& b) { return LessNoCase(a.name, b.name); });
    return out;
}

std::vector<std::vector<size_t>> Library::FolderPreviews(const Source& source, const ViewOptions& options,
                                                              const std::vector<Folder>& folders, size_t max) const {
    std::vector<std::vector<size_t>> out(folders.size());
    if (max == 0 || folders.empty()) return out;
    std::unordered_map<std::string, size_t> byPath;
    for (size_t f = 0; f < folders.size(); ++f) {
        if (source.mode == SourceMode::Grouped && folders[f].path == kNewestFolder)
            out[f] = Query(source, options, kNewestFolder);
        else
            byPath.emplace(folders[f].path, f);
    }
    const bool exact = source.mode == SourceMode::Grouped;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (!Holds(source, options, i)) continue;
        // The folder tile it falls under: its own folder, or (a tree) one above it.
        for (std::string p = items_[i].folder; !p.empty(); p = UpOne(p)) {
            const auto it = byPath.find(p);
            if (it != byPath.end()) {
                out[it->second].push_back(i);
                break;
            }
            if (exact) break;
        }
    }
    const auto before = [&](size_t a, size_t b) {
        const Item& x = items_[a];
        const Item& y = items_[b];
        if (x.cloudOnly != y.cloudOnly) return !x.cloudOnly;
        if (x.dateMs != y.dateMs) return x.dateMs > y.dateMs;
        return x.id > y.id;
    };
    for (std::vector<size_t>& v : out) {
        const size_t keep = std::min(max, v.size());
        std::partial_sort(v.begin(), v.begin() + (ptrdiff_t)keep, v.end(), before);
        v.resize(keep);
    }
    return out;
}

std::string Library::Parent(const Source& source, const std::string& folder) const {
    if (folder == source.folder) return folder;
    if (source.mode == SourceMode::Grouped) return source.folder;
    if (std::find(source.roots.begin(), source.roots.end(), folder) != source.roots.end())
        return source.folder;
    return UpOne(folder);
}

std::vector<std::string> Library::Breadcrumb(const Source& source, const std::string& folder) const {
    std::vector<std::string> out;
    if (folder == source.folder) return out;
    if (source.mode == SourceMode::Grouped) {
        out.push_back(folder == kNewestFolder ? "Newest" : LastPart(folder));
        return out;
    }
    size_t i = source.folder.size();
    if (!source.roots.empty()) {
        for (const std::string& root : source.roots) {
            if (folder.compare(0, root.size(), root) != 0) continue;
            out.push_back(LastPart(root));
            i = root.size();
            break;
        }
    }
    for (size_t slash; (slash = folder.find('/', i)) != std::string::npos; i = slash + 1)
        out.push_back(folder.substr(i, slash - i));
    return out;
}

}  // namespace dxr::browser
