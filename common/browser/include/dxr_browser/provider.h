// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// ContentProvider: where the browser's items come from. Each host implements it over its
// platform's content: the media player over Android's MediaStore or the Windows shell, the
// model viewer over the models bundled in its APK, a picker over a folder. The browser never
// touches a file itself, so nothing here assumes a file system.
//
// Render thread only: an implementation does its slow work on its own threads and hands the
// results back through the Take* calls, which the browser makes once a frame.
//
// Moved from the media player's src/browser/MediaProvider.h (displayxr-demo-mediaplayer).
// What only the player's 3D grid needs (the file check for a 3D badge, the open file for a
// second view) became host-defined `flags` on the request and the thumbnail.
#pragma once

#include "dxr_browser/item.h"
#include "dxr_browser/library.h"

#include <cstdint>
#include <string>
#include <vector>

namespace dxr::browser {

// Whether the browser may list the provider's content. The values may cross a JNI boundary
// (the media player's MediaStoreProvider.kt): keep them in step.
enum class AccessState {
    Unknown = 0,  // not reported yet
    None = 1,     // not granted; RequestAccess() shows the system prompt
    Partial = 2,  // only the items the user picked (Android 14+ photo access)
    Full = 3,
    Denied = 4,   // refused for good; RequestAccess() opens the app's settings
};

struct ThumbnailRequest {
    int64_t id = 0;
    // Make it to fit in maxEdge x maxEdge (0: the provider's own size).
    uint32_t maxEdge = 0;
    // Host-defined asks, passed through untouched (the media player: also read the file for
    // a 3D verdict; also hand the open file over).
    uint32_t flags = 0;
};

struct Thumbnail {
    int64_t id = 0;
    uint32_t width = 0, height = 0;  // 0 x 0: no thumbnail could be made
    std::vector<uint8_t> rgba;       // width * height * 4 bytes, rows packed, straight alpha
    // Host-defined results, passed through untouched (the media player: the file is 3D; the
    // file was read).
    uint32_t flags = 0;
    // When a request flag asked for it: the file, open (-1 if not), and its size. Whoever
    // takes the thumbnail owns the descriptor and closes it.
    int file = -1;
    uint64_t fileSize = 0;
};

class ContentProvider {
public:
    virtual ~ContentProvider() = default;

    // Whether the content may be listed. A provider with nothing to ask permission for
    // (bundled samples) leaves this Full.
    virtual AccessState Access() const { return AccessState::Full; }
    // Ask the user for access, or for more of it when access is partial.
    virtual void RequestAccess() {}
    // Read the content again. The list arrives through TakeItems().
    virtual void Refresh() = 0;
    // The latest list, if a new one arrived since the last call.
    virtual bool TakeItems(std::vector<Item>& out) = 0;
    // The sources the provider declares (Library::SetSources), if new ones arrived; taken
    // just before TakeItems(). Default: none, so the library shows one source with
    // everything.
    virtual bool TakeSources(std::vector<Source>& out) {
        (void)out;
        return false;
    }
    // The thumbnails wanted, most wanted first. Replaces the previous list, so an id that
    // drops out is not made. Lists only ids not yet received, or received smaller than the
    // maxEdge now asked for (a sharper one is then made).
    virtual void WantThumbnails(const std::vector<ThumbnailRequest>& wanted) = 0;
    // One finished thumbnail. One whose width or height is 0 means none can be made.
    virtual bool TakeThumbnail(Thumbnail& out) = 0;
    // Hand the item to the app.
    virtual void Open(int64_t id) = 0;
    // Whether Delete() can work here.
    virtual bool CanDelete() const { return false; }
    // Delete the items once the user confirms; the platform asks. The new list arrives
    // through TakeItems().
    virtual void Delete(const std::vector<int64_t>& ids) { (void)ids; }
    // A short haptic tick, e.g. a long press starting select mode. Optional.
    virtual void Haptic() {}
    // A line the browser shows over the grid, e.g. that a search index is off. Optional.
    virtual std::string Notice() const { return std::string(); }
};

}  // namespace dxr::browser
