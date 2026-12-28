// app_style.h - how ELFiles looks, in one place: the colors, sizes and corners that all windows and panes share. The
// elements made of them (button, switch, slider, field, check box, scrollbar, tip, plate) are App::draw_* in app_style.cpp.
// The rules in words: ui-kit/UI_STYLE.md.
#pragma once
#include <algorithm>
#include <cstdint>

namespace app_style {

// --- colors, 0xAARRGGBB ---

constexpr uint32_t kDanger = 0xFFE5484Du;       // fills and borders; the cross of the window has its own C42B1C
constexpr uint32_t kChosenDark = 0xFF5C5C62u;   // the chosen part of a switch or a plate: always lighter than its ground
constexpr uint32_t kChosenLine = 0x1C000000u;   // around it in the light theme

// Buttons, focus, progress, switched-on toggles. The paler App::accent_ is for selected files only.
constexpr uint32_t blue(bool dark) { return dark ? 0xFF3584E4u : 0xFF0078D4u; }
constexpr uint32_t link(bool dark) { return dark ? 0xFF6CB4FFu : 0xFF0078D4u; }
constexpr uint32_t danger_text(bool dark) { return dark ? 0xFFFF7B80u : 0xFFC42B1Cu; }
constexpr uint32_t warn_text(bool dark) { return dark ? 0xFFFFC65Cu : 0xFF9A5B00u; }
constexpr uint32_t warn_band(bool dark) { return dark ? 0xFF3A3220u : 0xFFFDF3DCu; }
constexpr uint32_t tip_ground(bool dark) { return dark ? 0xFF242428u : 0xFFFFFFFFu; }
constexpr uint32_t field_ground(bool dark) { return dark ? 0x30000000u : 0xFFFFFFFFu; }
constexpr uint32_t field_line(bool dark) { return dark ? 0x1FFFFFFFu : 0x1C000000u; }

// --- sizes, DIP ---

constexpr float kRowR = 4.0f, kInnerR = 6.0f, kButtonR = 8.0f, kPlateR = 10.0f, kCardR = 12.0f, kWindowR = 14.0f;
constexpr float kFieldH = 34.0f, kPlateFieldH = 28.0f;          // in a window; on a plate and in a pane
constexpr float kToggleW = 46.0f, kToggleH = 26.0f;
constexpr float kSegH = 26.0f, kSegIn = 3.0f, kSegPadX = 9.0f;  // a segmented switch on a plate; its words are 12 px
constexpr float kPaneTabH = 26.0f;
constexpr float kLineBar = 4.0f;                                // a slider, progress
constexpr float kKnob = 16.0f;
constexpr float kSepH = 20.0f;                                  // between the tools of a plate
constexpr float kTipH = 24.0f;
constexpr float kScrollW = 4.0f, kScrollHotW = 6.0f, kScrollLeast = 32.0f;

// The length of a scrollbar's thumb in `track` when `view` of `total` is seen; never longer than the track.
constexpr float thumb_length(float track, float view, float total) {
    if (!(track > 0.0f)) return 0.0f;
    if (!(total > view) || !(total > 0.0f)) return track;
    return std::min(track, std::max(kScrollLeast, track * view / total));
}

}  // namespace app_style
