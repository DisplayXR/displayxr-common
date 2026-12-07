// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// displayxr::browser — the content browser shared by the DisplayXR viewers: one header for
// all of it. See the README's "Content browser" section.
//
//   item.h              Item, ItemKind: one entry, of any kind
//   provider.h          ContentProvider: where items and thumbnails come from
//   library.h           Library: items under sources and folders, filtered and sorted
//   layout.h            GridLayout and the pure layout rules (columns, rail, date sections)
//   touch_scroller.h    TouchScroller: drag, fling, tap, long press
//   grid_view.h         GridView: the drawing seam (visible tiles, hit testing, scroll)
//   thumbnail_cache.h   ThumbnailCache: item -> host texture slot, least recently drawn
//   thumbnail_feeder.h  ThumbnailFeeder: provider -> cache -> the host's upload
//   grid_3d.h           the 3D grid: pair crops, depth shift, border fade, view maths, mode borrow
#pragma once

#include "dxr_browser/grid_3d.h"
#include "dxr_browser/grid_view.h"
#include "dxr_browser/item.h"
#include "dxr_browser/layout.h"
#include "dxr_browser/library.h"
#include "dxr_browser/provider.h"
#include "dxr_browser/thumbnail_cache.h"
#include "dxr_browser/thumbnail_feeder.h"
#include "dxr_browser/touch_scroller.h"
