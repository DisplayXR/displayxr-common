// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// ThumbnailFeeder: gets the thumbnails of the tiles on screen from the ContentProvider into
// the host's texture slots. Once a frame it asks the provider for what the visible tiles
// still lack, takes a few finished thumbnails, gives each a slot (ThumbnailCache: least
// recently drawn first, never one drawn this frame) and hands it to the host's upload
// callback with that slot. The upload is the host's: a Vulkan atlas page, a Direct2D
// bitmap, an OpenGL texture. Pure logic, render thread.
//
//   feeder.Reset(16);                                // once, the host has 16 slots
//   feeder.NextFrame();                              // each frame, before drawing
//   feeder.Pump(provider, visibleIds, 512, 4, [&](int slot, const Thumbnail& t) {
//       return atlas.Upload(slot, t.rgba.data(), t.width, t.height);  // false: try next frame
//   });
//   int slot;
//   if (feeder.Use(id, slot)) drawThumb(slot); else drawPlaceholder();
//
// The feeder asks with no request flags, so a provider hands it no open file. A host that
// needs more per thumbnail (the media player's 3D grid crops each eye) keeps its own loop
// over ThumbnailCache.
#pragma once

#include "browser/provider.h"
#include "browser/thumbnail_cache.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <unordered_set>
#include <vector>

namespace dxr::browser {

class ThumbnailFeeder {
public:
    // Put `thumbnail` in `slot`. False when the host cannot take it this frame (its upload
    // budget is spent): the feeder keeps the thumbnail and offers it again next frame.
    using Upload = std::function<bool(int slot, const Thumbnail& thumbnail)>;

    // `slots` empty slots. Forgets every thumbnail, held or placed.
    void Reset(int slots);
    // Start a frame (ThumbnailCache::NextFrame).
    void NextFrame() { cache_.NextFrame(); }

    // `window`: the ids of the tiles on screen, most wanted first. Asks the provider for
    // those with no thumbnail yet (at `maxEdge`), takes up to `maxTake` finished ones, and
    // uploads those still in the window. A thumbnail for an id no longer in the window is
    // dropped; one the provider could not make (0 x 0) marks the id Missing().
    void Pump(ContentProvider& provider, const std::vector<int64_t>& window, uint32_t maxEdge, size_t maxTake,
              const Upload& upload);

    // The slot holding `id`'s thumbnail, now marked drawn this frame. False: none yet.
    bool Use(int64_t id, int& slot) { return cache_.Use(id, slot); }
    // The provider has no thumbnail for `id`: draw a placeholder, it is not asked again.
    bool Missing(int64_t id) const { return missing_.count(id) != 0; }
    // Forget `id`'s thumbnail (the item changed): it is asked for again.
    void Forget(int64_t id);

    const ThumbnailCache& Cache() const { return cache_; }

private:
    ThumbnailCache cache_;
    std::unordered_set<int64_t> missing_;
    std::deque<Thumbnail> held_;   // taken from the provider, not yet uploaded
    std::vector<int64_t> asked_;   // the ids of the last WantThumbnails() list
    uint32_t askedEdge_ = 0;
    bool askedOnce_ = false;
};

}  // namespace dxr::browser
