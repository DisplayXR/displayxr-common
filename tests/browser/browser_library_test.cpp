// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// Contract test for browser/library.h (displayxr::browser): what counts as unsupported
// (the host's callback), the one default source, the kind mask and sort orders, a folder
// tree, and the declared sources: membership by bit, provider order, several roots, the
// Grouped Newest tile, folder previews and the slideshow order. Moved with the library from
// the media player's tests/media_library_test.cpp. Pure logic.

#include "dxr_browser/library.h"

#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

using dxr::browser::Item;
using dxr::browser::ItemKind;
using dxr::browser::KindBit;
using dxr::browser::Library;
using dxr::browser::SortOrder;
using dxr::browser::Source;
using dxr::browser::ViewOptions;

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                            \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "  FAIL: %s  (%s:%d)\n", msg, __FILE__, __LINE__); \
            ++g_failures;                                                           \
        }                                                                           \
    } while (0)

// The host's own source tags (the media player's SourceKind values, here just numbers).
enum { kAll = 1, kRecents, kPictures, kFolders, kDownloads };

// What this test's host opens: .jpg .png .mpo .mp4 .mkv .glb, any case.
bool Opens(const Item& item) {
    const size_t dot = item.name.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = item.name.substr(dot + 1);
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    return ext == "jpg" || ext == "png" || ext == "mpo" || ext == "mp4" || ext == "mkv" || ext == "glb";
}

Item Make(int64_t id, const std::string& name, ItemKind kind, int64_t dateMs, const std::string& folder) {
    Item item;
    item.id = id;
    item.name = name;
    item.kind = kind;
    item.dateMs = dateMs;
    item.folder = folder;
    return item;
}

std::vector<int64_t> Ids(const Library& library, const std::vector<size_t>& indices) {
    std::vector<int64_t> ids;
    for (size_t i : indices) ids.push_back(library.Items()[i].id);
    return ids;
}

void TestDefaultSource() {
    Library library;
    library.SetItems({Make(1, "a.glb", ItemKind::Model, 1, ""), Make(2, "b.spz", ItemKind::Splat, 2, "")});
    CHECK(library.Sources().size() == 1 && library.Sources()[0].name == "All", "no declared sources: one, All");
    CHECK(library.Sources()[0].count == 2, "with no SetSupported every item opens");
    CHECK(library.Supported(0) && library.Supported(1), "Supported");
    CHECK((Ids(library, library.Query(library.Sources()[0], ViewOptions{})) == std::vector<int64_t>{2, 1}),
          "newest first");
    CHECK(library.Items()[0].Caption() == "a.glb", "the caption is the name with no title");

    Library samples;
    samples.SetDefaultSource("Samples", true);
    Item first = Make(1, "z.glb", ItemKind::Model, 0, ""), second = Make(2, "a.glb", ItemKind::Model, 0, "");
    first.order = 0, second.order = 1;
    samples.SetItems({second, first});
    CHECK(samples.Sources().size() == 1 && samples.Sources()[0].name == "Samples", "the default source's name");
    CHECK((Ids(samples, samples.Query(samples.Sources()[0], ViewOptions{})) == std::vector<int64_t>{1, 2}),
          "and, asked for, the provider's order");
}

void TestSupportedSet() {
    std::vector<Source> declared(2);
    declared[0].name = "All media";  // bit -1: every item it can open
    declared[1].name = "Unsupported", declared[1].unsupported = true;
    Library library;
    library.SetSources(declared);
    library.SetSupported(Opens);
    library.SetItems({
        Make(1, "a.jpg", ItemKind::Image, 1, ""),
        Make(2, "b.HEIC", ItemKind::Image, 2, ""),
        Make(3, "c.mpo", ItemKind::Image, 3, ""),
        Make(4, "d.mp4", ItemKind::Video, 4, ""),
        Make(5, "e.webp", ItemKind::Image, 5, ""),
        Make(6, "no_extension", ItemKind::Image, 6, ""),
        Make(7, "f_2x1.PNG", ItemKind::Image, 7, ""),
    });
    const std::vector<Source>& s = library.Sources();
    CHECK(library.Items().size() == 7, "keeps every item");
    CHECK(s[0].count == 4, "All media: jpg, mpo, mp4 and png");
    CHECK(s[1].count == 3, "Unsupported: heic, webp, no extension");
    CHECK(!library.Supported(1) && library.Supported(0), "Supported");
    CHECK(library.Find(2) && library.Find(2)->name == "b.HEIC", "finds an unsupported item by id");
    CHECK(!library.Find(99), "no unknown item");
    CHECK((Ids(library, library.Query(s[0], ViewOptions{})) == std::vector<int64_t>{7, 4, 3, 1}),
          "All media leaves out what the host cannot open");
    CHECK((Ids(library, library.Query(s[1], ViewOptions{})) == std::vector<int64_t>{6, 5, 2}), "Unsupported");

    library.SetItems({});
    CHECK(library.Sources().size() == 2 && library.Sources()[0].count == 0, "an empty library keeps its sources");
}

void TestQueryAndKinds() {
    std::vector<Source> declared(2);
    declared[0].name = "All", declared[0].tag = kAll;
    declared[1].name = "Camera", declared[1].bit = 0;
    Library library;
    library.SetSources(declared);
    library.SetSupported(Opens);
    std::vector<Item> items = {
        Make(1, "cam1.jpg", ItemKind::Image, 10, "DCIM/Camera/"),
        Make(2, "cam2.mp4", ItemKind::Video, 30, "DCIM/Camera/"),
        Make(3, "cam3.jpg", ItemKind::Image, 20, "DCIM/Camera/"),
        Make(4, "same_date_a.jpg", ItemKind::Image, 20, "Pictures/Art/"),
        Make(5, "art.mp4", ItemKind::Video, 5, "Pictures/Art/"),
        Make(6, "doc.jpg", ItemKind::Image, 1, "Documents/"),
        Make(7, "fox.glb", ItemKind::Model, 2, "Models/"),
    };
    for (int i = 0; i < 3; ++i) items[(size_t)i].sources = 1;
    library.SetItems(items);
    const Source& all = library.Sources()[0];
    const Source& camera = library.Sources()[1];
    CHECK(all.tag == kAll && camera.count == 3, "the tag is kept; a bit source counts its items");

    ViewOptions options;
    CHECK((Ids(library, library.Query(all, options)) == std::vector<int64_t>{2, 4, 3, 1, 5, 7, 6}),
          "newest first; equal dates by id, highest first");
    options.order = SortOrder::OldestFirst;
    CHECK((Ids(library, library.Query(all, options)) == std::vector<int64_t>{6, 7, 5, 1, 3, 4, 2}),
          "oldest first; equal dates by id, lowest first");

    options = ViewOptions{};
    options.kinds = KindBit(ItemKind::Video);
    CHECK((Ids(library, library.Query(all, options)) == std::vector<int64_t>{2, 5}), "videos only");
    options.kinds = KindBit(ItemKind::Image);
    CHECK((Ids(library, library.Query(camera, options)) == std::vector<int64_t>{3, 1}), "Camera images only");
    options.kinds = KindBit(ItemKind::Model) | KindBit(ItemKind::Splat);
    CHECK((Ids(library, library.Query(all, options)) == std::vector<int64_t>{7}), "models and splats");
    options.kinds = 0;
    CHECK(library.Query(all, options).empty(), "no kind: nothing");
}

void TestFolders() {
    std::vector<Source> declared(2);
    declared[0].name = "All";
    declared[1].name = "Downloads", declared[1].bit = 0, declared[1].mode = dxr::browser::SourceMode::Tree;
    declared[1].folder = "Download/";
    Library library;
    library.SetSources(declared);
    library.SetSupported(Opens);
    std::vector<Item> items = {
        Make(1, "top.jpg", ItemKind::Image, 10, "Download/"),
        Make(2, "a.jpg", ItemKind::Image, 20, "Download/MEDIA/HolidayPics/"),
        Make(3, "b.mp4", ItemKind::Video, 30, "Download/MEDIA/HolidayPics/"),
        Make(4, "c.jpg", ItemKind::Image, 40, "Download/MEDIA/"),
        Make(5, "d.jpg", ItemKind::Image, 50, "Download/apps/"),
        Make(6, "e.webp", ItemKind::Image, 60, "Download/webp/"),
        Make(7, "f.jpg", ItemKind::Image, 70, "Download/zoo/"),
        Make(8, "pic.jpg", ItemKind::Image, 80, "Pictures/"),
    };
    for (Item& item : items)
        if (item.folder.compare(0, 9, "Download/") == 0) item.sources = 1;
    library.SetItems(items);
    const Source& downloads = library.Sources()[1];
    CHECK(downloads.folder == "Download/", "Downloads is browsed as folders from Download/");
    CHECK(library.Sources()[0].folder.empty(), "All is one flat list");

    ViewOptions options;
    std::vector<dxr::browser::Folder> f = library.Folders(downloads, options, downloads.folder);
    CHECK(f.size() == 3, "MEDIA, apps and zoo; the webp folder holds nothing the host opens");
    if (f.size() == 3) {
        CHECK(f[0].name == "apps" && f[1].name == "MEDIA" && f[2].name == "zoo", "by name, case ignored");
        CHECK(f[1].path == "Download/MEDIA/", "the path ends in a slash");
        CHECK(f[1].count == 3, "a count takes in the sub-folders");
    }
    CHECK((Ids(library, library.Query(downloads, options, "Download/")) == std::vector<int64_t>{1}),
          "a folder holds only what is directly in it");
    CHECK((Ids(library, library.Query(downloads, options)) == std::vector<int64_t>{7, 5, 4, 3, 2, 1}),
          "no folder: the whole source");

    f = library.Folders(downloads, options, "Download/MEDIA/");
    CHECK(f.size() == 1 && f[0].name == "HolidayPics" && f[0].path == "Download/MEDIA/HolidayPics/", "one level down");
    CHECK(library.Folders(downloads, options, "Download/MEDIA/HolidayPics/").empty(), "a leaf has no sub-folders");
    CHECK(library.Parent(downloads, "Download/MEDIA/") == "Download/", "up one");
    CHECK((library.Breadcrumb(downloads, "Download/MEDIA/HolidayPics/") == std::vector<std::string>{"MEDIA", "HolidayPics"}),
          "the breadcrumb under the source's folder");

    options.kinds = KindBit(ItemKind::Video);
    f = library.Folders(downloads, options, "Download/");
    CHECK(f.size() == 1 && f[0].name == "MEDIA" && f[0].count == 1, "the kind filter applies to folders");
}

void TestBadBit() {
    std::vector<Source> declared(1);
    declared[0].name = "Out of range", declared[0].bit = 64;
    Library library;
    library.SetSources(declared);
    Item item = Make(1, "a.jpg", ItemKind::Image, 1, "");
    item.sources = ~0ull;
    library.SetItems({item});
    CHECK(library.Sources()[0].count == 0 && library.Query(library.Sources()[0], ViewOptions{}).empty(),
          "a bit past 63 holds nothing (no undefined shift)");
}

// Declared sources (the media player's desktop sources, displayxr-demo-mediaplayer#252):
// membership by bit, Recents in provider order, a Tree
// with several roots, a Grouped source with its Newest tile, and the unsupported routing.
Item Desk(int64_t id, const std::string& name, ItemKind type, int64_t dateMs, const std::string& folder,
               uint64_t bits, int order = 0) {
    Item item = Make(id, name, type, dateMs, folder);
    item.sources = bits;
    item.order = order;
    return item;
}

void TestDeclaredSources() {
    using dxr::browser::Folder;
    using dxr::browser::kNewestFolder;
    using dxr::browser::SourceMode;
    std::vector<Source> declared(5);
    declared[0].tag = kRecents, declared[0].name = "Recents", declared[0].bit = 0, declared[0].byOrder = true;
    declared[1].tag = kPictures, declared[1].name = "Pictures", declared[1].bit = 1;
    declared[1].mode = SourceMode::Tree, declared[1].roots = {"C:/P/", "D:/OneDrive/Pictures/"};
    declared[2].tag = kFolders, declared[2].name = "Media folders", declared[2].bit = 2;
    declared[2].mode = SourceMode::Grouped, declared[2].newest = 2;
    declared[3].tag = kDownloads, declared[3].name = "Downloads", declared[3].bit = 3;
    declared[3].mode = SourceMode::Tree, declared[3].folder = "C:/Dl/";
    declared[4].unsupported = true, declared[4].name = "Unsupported";
    Library library;
    library.SetSupported(Opens);
    library.SetSources(declared);
    library.SetItems({
        Desk(1, "a.jpg", ItemKind::Image, 10, "C:/P/", 0b0011, 1),
        Desk(2, "b.jpg", ItemKind::Image, 20, "C:/P/trip/", 0b0010),
        Desk(3, "c.mp4", ItemKind::Video, 30, "D:/OneDrive/Pictures/", 0b0111, 0),
        Desk(4, "d.jpg", ItemKind::Image, 40, "E:/Team/MEDIA/", 0b0100),
        Desk(5, "e.jpg", ItemKind::Image, 50, "F:/Other/MEDIA/", 0b0100),
        Desk(6, "f.xyz", ItemKind::Image, 60, "C:/Dl/", 0b1000),
        Desk(7, "g.jpg", ItemKind::Image, 70, "C:/Dl/sub/", 0b1000),
    });
    const std::vector<Source>& s = library.Sources();
    CHECK(s.size() == 5 && s[0].count == 2 && s[1].count == 3 && s[2].count == 3 && s[3].count == 1 &&
              s[4].count == 1,
          "declared sources count by bit; the unsupported file only in Unsupported");
    const ViewOptions all;
    CHECK((Ids(library, library.Query(s[0], all)) == std::vector<int64_t>{3, 1}), "Recents in provider order");

    // Pictures: two roots, listed first; inside a root, a normal tree.
    CHECK(library.Query(s[1], all).empty(), "a multi-root top shows only its roots");
    std::vector<Folder> roots = library.Folders(s[1], all, "");
    CHECK(roots.size() == 2 && roots[0].path == "C:/P/" && roots[0].count == 2 && roots[1].name == "Pictures",
          "the roots, with their counts");
    CHECK((Ids(library, library.Query(s[1], all, "C:/P/")) == std::vector<int64_t>{1}), "a root's own files");
    std::vector<Folder> sub = library.Folders(s[1], all, "C:/P/");
    CHECK(sub.size() == 1 && sub[0].name == "trip", "a root's sub-folders");
    CHECK(library.Parent(s[1], "C:/P/trip/") == "C:/P/" && library.Parent(s[1], "C:/P/").empty(),
          "up from a root goes to the roots");
    CHECK((library.Breadcrumb(s[1], "C:/P/trip/") == std::vector<std::string>{"P", "trip"}), "breadcrumb from a root");

    // Media folders: one tile per folder, Newest first; folders that share a name tell apart.
    std::vector<Folder> groups = library.Folders(s[2], all, "");
    CHECK(groups.size() == 4 && groups[0].path == kNewestFolder && groups[0].count == 2, "the Newest tile first");
    CHECK(groups[1].name == "MEDIA" && groups[2].name == "MEDIA" && groups[1].detail != groups[2].detail,
          "same-named folders differ in detail");
    CHECK((Ids(library, library.Query(s[2], all, kNewestFolder)) == std::vector<int64_t>{5, 4}),
          "Newest: the newest few, newest first");
    CHECK((Ids(library, library.Query(s[2], all, "E:/Team/MEDIA/")) == std::vector<int64_t>{4}), "a group's files");
    CHECK(library.Folders(s[2], all, "E:/Team/MEDIA/").empty(), "a group has no sub-folders");
    CHECK(library.Parent(s[2], "E:/Team/MEDIA/").empty(), "up from a group goes to the list");

    // Downloads: one root, browsed from inside it (as on Android).
    CHECK((Ids(library, library.Query(s[3], all, "C:/Dl/")).empty()), "the unsupported file is not in Downloads");
    CHECK(library.Folders(s[3], all, "C:/Dl/").size() == 1, "Downloads' sub-folder");
    CHECK(!library.Supported(5) && library.Supported(0), "Supported");
}

// Folder previews (the player's desktop cards): what a folder card shows a mosaic of.
void TestFolderPreviews() {
    using dxr::browser::Folder;
    using dxr::browser::kNewestFolder;
    using dxr::browser::SourceMode;
    std::vector<Source> declared(2);
    declared[0].tag = kPictures, declared[0].name = "Pictures", declared[0].bit = 0;
    declared[0].mode = SourceMode::Tree, declared[0].folder = "C:/P/";
    declared[1].tag = kFolders, declared[1].name = "Media folders", declared[1].bit = 1;
    declared[1].mode = SourceMode::Grouped, declared[1].newest = 3;
    Library library;
    library.SetSupported(Opens);
    library.SetSources(declared);
    Item cloud = Desk(4, "d.jpg", ItemKind::Image, 90, "C:/P/trip/", 0b01);
    cloud.cloudOnly = true;
    library.SetItems({
        Desk(1, "a.jpg", ItemKind::Image, 10, "C:/P/trip/", 0b11),
        Desk(2, "b.jpg", ItemKind::Image, 30, "C:/P/trip/day1/", 0b11),
        Desk(3, "c.mp4", ItemKind::Video, 20, "C:/P/trip/", 0b11),
        cloud,
        Desk(5, "e.jpg", ItemKind::Image, 50, "C:/P/trip/", 0b01),
        Desk(6, "f.jpg", ItemKind::Image, 60, "C:/P/work/", 0b01),
        Desk(7, "g.xyz", ItemKind::Image, 70, "C:/P/work/", 0b01),
    });
    const std::vector<Source>& s = library.Sources();
    const ViewOptions all;
    const std::vector<Folder> tree = library.Folders(s[0], all, "C:/P/");
    std::vector<std::vector<size_t>> p = library.FolderPreviews(s[0], all, tree, 4);
    CHECK(tree.size() == 2 && p.size() == 2, "one preview per folder");
    CHECK((Ids(library, p[0]) == std::vector<int64_t>{5, 2, 3, 1}), "a tree: its sub-folders too, local first, newest first");
    CHECK((Ids(library, p[1]) == std::vector<int64_t>{6}), "an unsupported file is never a preview");
    p = library.FolderPreviews(s[0], all, tree, 5);
    CHECK((Ids(library, p[0]) == std::vector<int64_t>{5, 2, 3, 1, 4}), "a cloud-only file after the local ones");
    ViewOptions videos;
    videos.kinds = KindBit(ItemKind::Video);
    CHECK((Ids(library, library.FolderPreviews(s[0], videos, tree, 4)[0]) == std::vector<int64_t>{3}),
          "under the type filter");
    const std::vector<Folder> groups = library.Folders(s[1], all, "");
    p = library.FolderPreviews(s[1], all, groups, 4);
    CHECK(groups.size() == 3 && groups[0].path == kNewestFolder, "Newest, day1, trip");
    CHECK((Ids(library, p[0]) == std::vector<int64_t>{2, 3, 1}), "the Newest tile: its own");
    CHECK((Ids(library, p[1]) == std::vector<int64_t>{2}) && (Ids(library, p[2]) == std::vector<int64_t>{3, 1}),
          "a group: only the files directly in it");
    CHECK(library.FolderPreviews(s[0], all, tree, 0)[0].empty(), "max 0: none");
}

// A folder's slideshow: what QueryTree() plays.
void TestQueryTree() {
    using dxr::browser::kNewestFolder;
    using dxr::browser::SourceMode;
    std::vector<Source> declared(4);
    declared[0].tag = kPictures, declared[0].name = "Pictures", declared[0].bit = 0;
    declared[0].mode = SourceMode::Tree, declared[0].roots = {"C:/P/", "D:/A/"};
    declared[1].tag = kFolders, declared[1].name = "Media folders", declared[1].bit = 1;
    declared[1].mode = SourceMode::Grouped, declared[1].newest = 2;
    declared[2].tag = kRecents, declared[2].name = "Recents", declared[2].bit = 2, declared[2].byOrder = true;
    declared[3].unsupported = true, declared[3].name = "Unsupported";
    Library library;
    library.SetSupported(Opens);
    library.SetSources(declared);
    Item cloud = Desk(8, "h.jpg", ItemKind::Image, 80, "C:/P/trip/", 0b001);
    cloud.cloudOnly = true;
    library.SetItems({
        Desk(1, "a.jpg", ItemKind::Image, 10, "C:/P/", 0b011),
        Desk(2, "b.jpg", ItemKind::Image, 20, "C:/P/trip/day2/", 0b011),
        Desk(3, "c.mp4", ItemKind::Video, 30, "C:/P/trip/", 0b011),
        Desk(4, "d.jpg", ItemKind::Image, 40, "C:/P/trip/Day1/", 0b001),
        Desk(5, "e.jpg", ItemKind::Image, 50, "C:/P/", 0b101, 1),
        Desk(6, "f.jpg", ItemKind::Image, 60, "D:/A/", 0b101, 0),
        Desk(7, "g.xyz", ItemKind::Image, 70, "C:/P/trip/", 0b001),
        cloud,
        Desk(9, "i.jpg", ItemKind::Image, 90, "C:/P/trip2/", 0b001),
    });
    const std::vector<Source>& s = library.Sources();
    const ViewOptions all;
    CHECK((Ids(library, library.QueryTree(s[0], all, "C:/P/trip/")) == std::vector<int64_t>{8, 3, 4, 2}),
          "a folder: its own files first (newest first, the cloud file too), then each sub-folder by name, any case");
    CHECK((Ids(library, library.QueryTree(s[0], all, "C:/P/")) == std::vector<int64_t>{5, 1, 8, 3, 4, 2, 9}),
          "depth first: trip and everything in it before trip2; the unsupported file left out");
    CHECK((Ids(library, library.QueryTree(s[0], all, "")) == std::vector<int64_t>{5, 1, 8, 3, 4, 2, 9, 6}),
          "the top of a multi-root tree: every root, in the roots' order");
    ViewOptions oldest;
    oldest.order = SortOrder::OldestFirst;
    CHECK((Ids(library, library.QueryTree(s[0], oldest, "C:/P/")) == std::vector<int64_t>{1, 5, 3, 8, 4, 2, 9}),
          "the view's sort inside each folder");
    ViewOptions videos;
    videos.kinds = KindBit(ItemKind::Video);
    CHECK((Ids(library, library.QueryTree(s[0], videos, "C:/P/")) == std::vector<int64_t>{3}), "under the type filter");
    CHECK((Ids(library, library.QueryTree(s[1], all, "C:/P/trip/")) == std::vector<int64_t>{3}),
          "a group: only the files directly in it");
    CHECK((Ids(library, library.QueryTree(s[1], all, kNewestFolder)) == std::vector<int64_t>{3, 2}),
          "the Newest tile: its own");
    CHECK((Ids(library, library.QueryTree(s[1], all, "")) == std::vector<int64_t>{2, 1, 3}),
          "a Grouped top: every group by name, any case (day2, P, trip)");
    CHECK((Ids(library, library.QueryTree(s[2], all, "")) == std::vector<int64_t>{6, 5}), "a flat source: its list");
    CHECK(library.QueryTree(s[3], all, "").empty(), "nothing plays from Unsupported");
    CHECK(library.QueryTree(s[0], all, "C:/Nowhere/").empty(), "an empty folder");
}

}  // namespace

int main() {
    TestDefaultSource();
    TestSupportedSet();
    TestQueryAndKinds();
    TestFolders();
    TestBadBit();
    TestDeclaredSources();
    TestFolderPreviews();
    TestQueryTree();
    if (g_failures) {
        std::fprintf(stderr, "browser_library_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("browser_library_test: all passed\n");
    return 0;
}
