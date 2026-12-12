// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  The kit's icon names, with no drawing attached (displayxr::ui_layout).
 *
 * The set is the media player's hand-drawn icon set (#180, promoted with it), plus
 * the viewer controls the kit's dock needs. Drawing lives in icons.h
 * (displayxr::ui, Dear ImGui); this header is here so a control list can name its
 * icon in code that never links ImGui (the headless layout tests, an app's
 * platform-neutral control table).
 */
#pragma once

namespace dxr::ui {

enum class Glyph {
    None,  //!< no icon: a text-only control
    // The player's transport.
    Play,
    Pause,
    Loop,
    Slideshow,
    Speaker,
    SpeakerMuted,
    SkipBack,     // an arrow turning back round "10"
    SkipForward,  // an arrow turning forward round "10"
    Info,         // a circled "i"
    // Navigation.
    Back,         // a left arrow: the player's way back to the browser, a folder up
    Menu,         // three bars: the sources
    More,         // three dots, stacked: the view options
    Close,        // a cross: leave select mode
    Delete,       // a bin
    // Sources and tiles.
    AllMedia,     // four tiles
    Camera,
    Download,
    Unsupported,  // a barred circle
    Files,        // a document: "Other files..."
    Image,        // Pictures, and a tile with no thumbnail
    Video,        // Movies, and a video tile with no thumbnail
    Folder,
    Recent,       // a clock: Recents
    Pin,          // a pushpin: pinned folders
    Cloud,        // a file kept in the cloud
    Forward,      // a right arrow
    Up,           // an up arrow
    Search,       // a magnifier
    Grid,         // nine squares: the grid view
    List,         // rows: the details view
    // The desktop top bar.
    Fullscreen,      // four corners pointing out
    ExitFullscreen,  // four corners pointing in
    Help,            // a circled "?": the shortcuts panel
    Settings,        // a gear
    // The viewer kit (displayxr::ui chrome).
    MoreHorizontal,  // three dots in a row: "More"
    ChevronLeft,     // the top bar's way back
    ChevronDown,     // a menu that opens a list
    Open,            // an open folder: "Open"
    AutoRotate,      // a circular arrow: turntable on/off
    Reset,           // a target: reset the view
    Lighting,        // a sun: lighting, exposure, tone
    SeeThrough,      // a dashed square: see-through background
    Window,          // a plain square: back to the normal window
    Rig,             // a cube: Object / Scene rig
    Check,           // a tick: the choice in force
    Minus,
    Plus,
};

}  // namespace dxr::ui
