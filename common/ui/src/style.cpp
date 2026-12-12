// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// The style and type-scale functions of the media player's src/ui/TransportUI.cpp (at
// d10a520), promoted into displayxr::ui, plus the kit's type scale.
#include "dxr_ui/style.h"

#include "dxr_ui/theme.h"
#include "dxr_ui/ui_scale.h"

#include <cmath>

namespace dxr::ui {

void ApplyMediaPlayerStyle(float k) {
    if (!(k > 0.0f)) k = 1.0f;
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();  // start from defaults so re-applying at a new UI scale never compounds
    ImGui::StyleColorsDark();

    // ---- identical on every leg ----
    s.WindowRounding = 16.0f;
    s.FrameRounding = 10.0f;
    s.GrabRounding = 10.0f;
    s.PopupRounding = 10.0f;
    s.WindowBorderSize = 0.0f;
    s.FrameBorderSize = 0.0f;

    // ---- the one divergence: metrics scale, design does not ----
    s.WindowPadding = ImVec2(18.0f * k, 14.0f * k);
    s.FramePadding = ImVec2(14.0f * k, 9.0f * k);
    s.ItemSpacing = ImVec2(12.0f * k, 10.0f * k);
    s.GrabMinSize = 18.0f * k;
    // Hit-only padding: enlarges the grab/press rectangles, draws nothing.
    s.TouchExtraPadding = (k > 1.0f) ? ImVec2(10.0f, 14.0f) : ImVec2(0.0f, 0.0f);

    const ImVec4 accent(0.20f, 0.65f, 1.00f, 1.00f);
    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.05f, 0.06f, 0.08f, 0.62f);
    c[ImGuiCol_FrameBg] = ImVec4(1.0f, 1.0f, 1.0f, 0.06f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(1.0f, 1.0f, 1.0f, 0.12f);
    c[ImGuiCol_FrameBgActive] = ImVec4(1.0f, 1.0f, 1.0f, 0.16f);
    c[ImGuiCol_Button] = ImVec4(1.0f, 1.0f, 1.0f, 0.07f);
    c[ImGuiCol_ButtonHovered] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    c[ImGuiCol_ButtonActive] = ImVec4(accent.x, accent.y, accent.z, 0.55f);
    c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.40f, 0.78f, 1.00f, 1.00f);
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_Text] = ImVec4(0.92f, 0.94f, 0.97f, 1.00f);

    s.ScaleAllSizes(g_uiScale);
}

float UiFontPx(float k) {
    return std::ceil((k > 1.0f ? 30.0f : 16.0f) * g_uiScale * g_fontScale - 0.001f);
}

float SwitchFontPx(float k) { return std::ceil(UiFontPx(k) * 1.2f - 0.001f); }

float TextStylePx(TextStyle style, float k) {
    if (!(k > 1.0f)) return UiFontPx(k);  // desktop: one size
    const float dp = style == TextStyle::Title ? 22.0f : style == TextStyle::Row ? 18.0f : 14.0f;
    return std::ceil(Dp(dp) * g_fontScale - 0.001f);
}

float DeskTextPx(DeskText style) {
    static const float kPx[] = {15.0f, 14.0f, 13.0f, 12.0f, 11.0f};
    return std::ceil(kPx[(int)style] * g_uiScale - 0.001f);
}

ImFont* StyleFont(TextStyle style) {
    switch (style) {
        case TextStyle::Title: return g_titleFont;
        case TextStyle::Row: return g_rowFont;
        case TextStyle::Small: return g_smallFont;
    }
    return nullptr;
}

float KitTextDp(KitText style) {
    const Theme& t = DefaultTheme();
    switch (style) {
        case KitText::Small: return t.textSmall;
        case KitText::Label: return t.textLabel;
        case KitText::Title: return t.textTitle;
        case KitText::SheetTitle: return t.textSheetTitle;
        case KitText::Heading: return t.textHeading;
        case KitText::Count: break;
    }
    return t.textLabel;
}

float KitTextPx(KitText style) {
    return std::ceil(KitTextDp(style) * PxPerDp() * g_fontScale - 0.001f);
}

}  // namespace dxr::ui
