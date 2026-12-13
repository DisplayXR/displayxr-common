// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  The viewer kit's design tokens (displayxr::ui_layout, header-only).
 *
 * One place for every colour and size the kit draws with. Sizes are dp
 * (density-independent pixels: 1 dp = 1 px at 100 % desktop scaling, 1/160 inch on
 * Android) and become HUD pixels through the frame's px-per-dp (scale.h). Colours are
 * display-referred RGBA (what ImGui draws), from the "dark glass" look the media player
 * already ships: 78 % opaque backing so chrome stays readable over a woven 3D picture,
 * one accent, 2 dp strokes, text never under 14 dp.
 */
#pragma once

namespace dxr::ui {

struct Color {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;
};

constexpr Color Rgb(unsigned hex, float a = 1.0f) {
    return Color{((hex >> 16) & 0xFF) / 255.0f, ((hex >> 8) & 0xFF) / 255.0f, (hex & 0xFF) / 255.0f, a};
}

struct Theme {
    // ---- Colours ----
    Color glass = Rgb(0x0D0F14, 0.78f);        //!< bars and the dock
    Color glassStroke = Rgb(0xFFFFFF, 0.10f);  //!< their 1 dp rim
    Color sheet = Rgb(0x15181D, 0.97f);        //!< sheets and popovers
    Color scrim = Rgb(0x000000, 0.40f);        //!< behind a bottom sheet (touch)
    Color tooltip = Rgb(0x0B0D11, 0.96f);
    Color tooltipStroke = Rgb(0xFFFFFF, 0.14f);
    Color accent = Rgb(0x33A6FF);              //!< the selected segment, primary actions
    Color onAccent = Rgb(0x06121F);            //!< text on the accent
    Color text = Rgb(0xEBEFF5);
    Color textSubtle = Rgb(0xC3CAD4);          //!< an unselected segment
    Color textMuted = Rgb(0xA9B1BC);           //!< key names, secondary text
    Color textFaint = Rgb(0x8D96A3);           //!< "1 of 3", durations
    Color control = Rgb(0xFFFFFF, 0.08f);      //!< a filled control, the segment track
    Color controlHover = Rgb(0xFFFFFF, 0.14f);
    Color controlPressed = Rgb(0xFFFFFF, 0.20f);
    Color toggleOn = Rgb(0x33A6FF, 0.18f);     //!< a toggle that is on
    Color toggleOnText = Rgb(0x8FCBFF);
    Color separator = Rgb(0xFFFFFF, 0.14f);
    Color disabledText = Rgb(0x6B7380);

    // ---- Sizes, dp ----
    float button = 40.0f;           //!< a top-bar button, desktop
    float buttonTouch = 48.0f;      //!< ... on touch
    float dockButton = 44.0f;       //!< a dock button, desktop
    float dockButtonTouch = 48.0f;  //!< ... on touch
    float iconBox = 24.0f;          //!< the box a glyph is drawn in (its art spans ~60-80 %)
    float barPadding = 6.0f;        //!< inside the top bar and the dock
    float gap = 6.0f;               //!< between neighbouring controls
    float separatorInset = 4.0f;    //!< each side of a 1 dp divider
    float labelPadding = 14.0f;     //!< a labelled control's side padding
    float iconLabelGap = 8.0f;
    float segmentPadding = 16.0f;   //!< a 2D / 3D segment's side padding (Compact: 12)
    float marginCompact = 8.0f;     //!< window edge to chrome, Compact
    float marginWide = 16.0f;       //!< ... Medium and Expanded
    float dockBottomWide = 24.0f;   //!< the floating dock's distance from the bottom edge
    float radiusControl = 10.0f;
    float radiusBar = 14.0f;
    float radiusDock = 18.0f;
    float radiusSheet = 22.0f;
    float stroke = 2.0f;            //!< every outline glyph
    float minTitle = 64.0f;         //!< the title never gets narrower than this
    float popoverWidth = 320.0f;    //!< the desktop More / clip popover
    float sheetRow = 56.0f;         //!< a row in a sheet (touch)
    float popoverRow = 40.0f;       //!< ... in a popover (desktop)
    float railGap = 8.0f;           //!< the rail's clearance below the top bar
    float chipHeight = 36.0f;       //!< the setting chip: the dock's pill, a size smaller
    float chipGap = 8.0f;           //!< ... below the top bar (or the top safe edge)

    // ---- Text, dp (never below textSmall) ----
    float textSmall = 14.0f;
    float textLabel = 15.0f;
    float textTitle = 16.0f;
    float textSheetTitle = 18.0f;
    float textHeading = 26.0f;

    // ---- Size classes (size_class.h) ----
    float compactBelow = 600.0f;    //!< width dp: Compact under this
    float expandedFrom = 1024.0f;   //!< width dp: Expanded from this
    float shortBelow = 480.0f;      //!< height dp: top bar + dock merge under this (portrait / square
                                    //!< only: a landscape window docks on the right rail instead)

    // ---- Behaviour ----
    float autoHideSeconds = 4.0f;   //!< 3D only; never in 2D
    float fadeSeconds = 0.25f;
    float tooltipDelaySeconds = 0.5f;
    float chipFadeInSeconds = 0.15f;   //!< the setting chip (chip.h)
    float chipHoldSeconds = 1.2f;
    float chipFadeOutSeconds = 0.3f;
};

inline const Theme& DefaultTheme() {
    static const Theme t;
    return t;
}

}  // namespace dxr::ui
