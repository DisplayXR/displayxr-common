// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// Library: the item list the browser shows. It groups the items into sources and answers
// what a source, or one of its folders, holds under the view options. Pure logic, render
// thread.
//
// The sources are declared by the host or its provider (SetSources): each holds the items
// that carry its bit in Item::sources (a source with no bit holds every item), and is
// browsed flat, as a folder tree under one or more roots, or grouped by folder. With none
// declared there is one source, "All", holding everything the host can open.
//
// Moved from the media player's src/browser/MediaLibrary.h (displayxr-demo-mediaplayer).
// Changes: the player's built-in Android sources (Camera, Downloads... worked out from the
// MediaStore folders) became something its provider declares like any other; "can the app
// open this" is the host's callback (SetSupported) instead of the player's MediaSource;
// Source::kind became the host's own `tag` plus the one flag the library acts on,
// `unsupported`; the media type filter became a kind mask.
#pragma once

#include "dxr_browser/item.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dxr::browser {

// How a source is browsed.
enum class SourceMode {
    Flat,     // one list
    Tree,     // folders under `folder` (one root, browsed from inside), or under `roots` (listed first)
    Grouped,  // one tile per folder that holds something, no nesting; a "Newest" tile first
};

struct Source {
    std::string name;
    int count = 0;  // what it holds (no view options applied); filled in by the library
    // Browsed as folders from here (Downloads: "Download/"), or empty: one flat list, or
    // (Tree with several roots, Grouped) the list of folders.
    std::string folder;
    int bit = -1;  // the Item::sources bit it holds (0..63); -1: every item
    SourceMode mode = SourceMode::Flat;
    std::vector<std::string> roots;  // Tree with several roots: the folders listed first
    bool dateSections = false;       // grouped into "Today", "October 2026"... (DateBucket)
    bool byOrder = false;            // in Item::order, not by date (Recents)
    int newest = 0;                  // Grouped: the "Newest" tile's item count (0 = none)
    // Holds the items the host cannot open (SetSupported), and only those, so the formats
    // still to do stay findable. Every other source leaves them out.
    bool unsupported = false;
    // The host's own value for the source (its icon, a behaviour such as "pinned"). The
    // library never reads it.
    int tag = 0;
};

struct Folder {
    std::string name;    // e.g. "HolidayPics"
    std::string path;    // e.g. "Download/MEDIA/HolidayPics/"
    int count = 0;       // what it and its sub-folders hold under the view options
    std::string detail;  // a second line, e.g. the parent folder of a grouped folder
};

enum class SortOrder { NewestFirst, OldestFirst };

struct ViewOptions {
    uint32_t kinds = kAllKinds;  // the ItemKinds shown, KindBit() bits
    SortOrder order = SortOrder::NewestFirst;
};

// A Grouped source's "Newest" tile: the folder path that stands for it.
extern const char* const kNewestFolder;

class Library {
public:
    // Declare the sources. Empty: one source (SetDefaultSource; "All" by date unless set)
    // with every supported item. Takes effect at the next SetItems().
    void SetSources(std::vector<Source> sources) { declared_ = std::move(sources); }
    // The one source used when none are declared: its name ("All" until set, e.g.
    // "Samples") and whether it lists items in Item::order (the provider's order, e.g.
    // bundled samples as authored) instead of by date. Takes effect at the next SetItems().
    void SetDefaultSource(std::string name, bool byOrder = false) {
        defaultName_ = std::move(name);
        defaultByOrder_ = byOrder;
    }
    // Whether the host can open an item. Unset: everything. Takes effect at the next
    // SetItems().
    void SetSupported(std::function<bool(const Item&)> supported) { isSupported_ = std::move(supported); }
    void SetItems(std::vector<Item> items);

    const std::vector<Item>& Items() const { return items_; }
    // The item with `id`, or null.
    const Item* Find(int64_t id) const;
    // The list given to SetSources (or the one "All"), with counts.
    const std::vector<Source>& Sources() const { return sources_; }
    // Whether the host can open Items()[item].
    bool Supported(size_t item) const { return supported_[item] != 0; }
    // Indices into Items() of what `source` holds under `options`, in display order. With a
    // `folder`, only what is directly in it.
    std::vector<size_t> Query(const Source& source, const ViewOptions& options,
                              const std::string& folder = std::string()) const;
    // What a slideshow of `folder` plays: what `source` holds under `options` in it
    // and its sub-folders, as its folder tile counts them. Folder by folder (the files directly
    // in a folder, then each sub-folder by name, depth first; a Tree's roots in their order),
    // each folder's files in the view's sort. A Grouped source's group or Newest tile, and a
    // Flat source, give Query()'s list; a Grouped source's top gives every group, by name.
    // Empty for an unsupported source (nothing there opens).
    std::vector<size_t> QueryTree(const Source& source, const ViewOptions& options, const std::string& folder) const;
    // The sub-folders of `folder` that hold something of `source` under `options`, by name.
    std::vector<Folder> Folders(const Source& source, const ViewOptions& options, const std::string& folder) const;
    // For each of `folders` (as Folders() gave them), up to `max` of what it shows a preview
    // of: the files in it and its sub-folders (a Grouped source's: in it only; the Newest
    // tile: its own), local files before cloud-only ones, then newest first. One pass over
    // the items.
    std::vector<std::vector<size_t>> FolderPreviews(const Source& source, const ViewOptions& options,
                                                    const std::vector<Folder>& folders, size_t max) const;
    // The folder one up from `folder` in `source` (`source.folder` at the top).
    std::string Parent(const Source& source, const std::string& folder) const;
    // The parts of `folder` under the source, for the title: "MEDIA", "HolidayPics".
    std::vector<std::string> Breadcrumb(const Source& source, const std::string& folder) const;

private:
    bool Holds(const Source& source, const ViewOptions& options, size_t item) const;
    void Sort(const Source& source, const ViewOptions& options, std::vector<size_t>& out) const;

    std::vector<Source> declared_;
    std::string defaultName_ = "All";
    bool defaultByOrder_ = false;
    std::function<bool(const Item&)> isSupported_;
    std::vector<Item> items_;
    std::vector<char> supported_;               // per item: Supported()
    std::unordered_map<int64_t, size_t> byId_;  // id -> index into items_
    std::vector<Source> sources_;
};

}  // namespace dxr::browser
