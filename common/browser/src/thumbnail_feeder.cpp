// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
#include "dxr_browser/thumbnail_feeder.h"

#include <algorithm>

namespace dxr::browser {

void ThumbnailFeeder::Reset(int slots) {
    cache_.Reset(slots);
    missing_.clear();
    held_.clear();
    asked_.clear();
    askedEdge_ = 0;
    askedOnce_ = false;
}

void ThumbnailFeeder::Forget(int64_t id) {
    cache_.Remove(id);
    missing_.erase(id);
    held_.erase(std::remove_if(held_.begin(), held_.end(), [id](const Thumbnail& t) { return t.id == id; }),
                held_.end());
}

void ThumbnailFeeder::Pump(ContentProvider& provider, const std::vector<VisibleTile>& tiles, const IdOf& idOf,
                           uint32_t maxEdge, size_t maxTake, const Upload& upload) {
    window_.clear();
    int64_t id = 0;
    for (const VisibleTile& t : tiles)
        if (idOf && idOf(t.position, id)) window_.push_back(id);
    const std::vector<int64_t> window = window_;  // Pump may not alias the scratch it is given
    Pump(provider, window, maxEdge, maxTake, upload);
}

void ThumbnailFeeder::Pump(ContentProvider& provider, const std::vector<int64_t>& window, uint32_t maxEdge,
                           size_t maxTake, const Upload& upload) {
    const std::unordered_set<int64_t> inWindow(window.begin(), window.end());

    // What the window still lacks: not placed, not known missing, not already taken.
    std::unordered_set<int64_t> heldIds;
    for (const Thumbnail& t : held_) heldIds.insert(t.id);
    std::vector<int64_t> wanted;
    for (int64_t id : window)
        if (!cache_.Contains(id) && !missing_.count(id) && !heldIds.count(id) &&
            std::find(wanted.begin(), wanted.end(), id) == wanted.end())
            wanted.push_back(id);
    // The list replaces the provider's, so send it only when it changed: a provider working
    // through it is not restarted every frame.
    if (!askedOnce_ || wanted != asked_ || maxEdge != askedEdge_) {
        std::vector<ThumbnailRequest> requests;
        requests.reserve(wanted.size());
        for (int64_t id : wanted) {
            ThumbnailRequest r;
            r.id = id;
            r.maxEdge = maxEdge;
            requests.push_back(r);
        }
        provider.WantThumbnails(requests);
        asked_ = wanted;
        askedEdge_ = maxEdge;
        askedOnce_ = true;
    }

    Thumbnail t;
    for (size_t n = 0; n < maxTake && provider.TakeThumbnail(t); ++n) held_.push_back(std::move(t));

    // Place what was taken, in order, until the host's budget or the free slots run out.
    for (auto it = held_.begin(); it != held_.end();) {
        if (!inWindow.count(it->id) || cache_.Contains(it->id)) {
            it = held_.erase(it);  // scrolled away meanwhile, or a duplicate
            continue;
        }
        const bool fits =
            it->width > 0 && it->height > 0 && it->rgba.size() >= (size_t)it->width * it->height * 4;
        if (!fits) {
            missing_.insert(it->id);
            it = held_.erase(it);
            continue;
        }
        int slot = -1;
        if (!cache_.Assign(it->id, slot)) break;  // every slot was drawn this frame
        if (!upload || !upload(slot, *it)) {
            cache_.Remove(it->id);  // the host's budget is spent: the rest wait for the next frame
            break;
        }
        it = held_.erase(it);
    }
}

}  // namespace dxr::browser
