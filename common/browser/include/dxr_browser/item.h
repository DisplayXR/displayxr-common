// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// Item: one entry the content browser lists, as a ContentProvider reports it. A photo, a
// video, a 3D model, a splat file or anything else a viewer opens: the browser only needs a
// name, an id, what kind of thing it is, where it sits and how to order it. What the id or
// `uri` mean is the provider's business (a MediaStore row, a file path, an APK asset).
//
// Moved from the media player's src/browser/MediaItem.h (displayxr-demo-mediaplayer); the
// media-only `MediaType` became the open `ItemKind`, and `title`, `uri` and `tags` were
// added for the other viewers.
#pragma once

#include <cstdint>
#include <string>

namespace dxr::browser {

// What an item is. The browser filters on it (ViewOptions::kinds) and a host picks an icon
// from it; nothing else depends on it. The values may cross a JNI boundary (the media
// player's MediaStoreProvider.kt sends 0 and 1): append only.
enum class ItemKind : uint32_t { Image = 0, Video = 1, Model = 2, Splat = 3, Other = 4 };

// The ViewOptions::kinds bit of `kind`. A value past 31 (from a newer peer over JNI) counts
// as Other.
constexpr uint32_t KindBit(ItemKind kind) {
    return (uint32_t)kind < 32u ? 1u << (uint32_t)kind : 1u << (uint32_t)ItemKind::Other;
}
constexpr uint32_t kAllKinds = 0xffffffffu;

struct Item {
    int64_t id = 0;          // the provider's id, unique within the provider
    std::string name;        // file name, e.g. "IMG_0042_2x1.jpg" or "Fox.glb"
    std::string title;       // what a tile says; empty: the name
    std::string uri;         // opaque to the browser: the provider's path, URL or asset name
    ItemKind kind = ItemKind::Other;
    uint32_t tags = 0;       // host-defined bits (e.g. "3D", "sample"); the browser never reads them
    int64_t dateMs = 0;      // when it was taken or made, else when last modified: the sort key
    int64_t modified = 0;    // last modified, seconds since the epoch
    int64_t bytes = 0;
    int64_t durationMs = 0;  // videos only; 0 otherwise
    std::string folder;      // its folder, '/'-separated with a trailing '/', e.g. "DCIM/Camera/"
    // The picture's size in px, upright (a photo, a video frame). 0 x 0: unknown, which is
    // what a kind with no picture of its own (a model, a splat) reports; the browser never
    // needs it, a host may use it to size a thumbnail request.
    uint32_t width = 0, height = 0;
    // The provider-declared sources it belongs to: bit i = Source::bit i
    // (Library::SetSources).
    uint64_t sources = 0;
    // Its place in a source sorted by the provider (Source::byOrder; Recents: 0 = opened last).
    int order = 0;
    // A cloud placeholder: reading its bytes would download it, so the browser never does.
    bool cloudOnly = false;

    // What a tile says: the title, else the name.
    const std::string& Caption() const { return title.empty() ? name : title; }
};

}  // namespace dxr::browser
