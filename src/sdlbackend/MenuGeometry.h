#pragma once
// c2-android6: File > Exit itself must be reachable on a phone
// render (832x384). Menu popups are height-clamped to the screen
// (ImGui then shows a scrollbar) and menu rows are compacted so
// the whole File menu fits without scrolling in the first place.
// (Separate header: TouchTranslator.h rides in via Engine.h, so
// touching it rebuilds the world.)
inline float menuPopupMaxHeight(float displayH, float popupTop) {
	float h = displayH - popupTop - 4.0f;
	return h < 80.0f ? 80.0f : h;
}
// c2-android7: finger-sized menu rows (~22pt at the default font:
// full-size text, real padding) -- c2-android6's compact 13pt rows
// fit but were mouse-sized. The File menu (12 items, 4 separators)
// still fits a 384pt-high render without scrolling; longer menus
// (Creatures with many creatures) scroll inside the clamp.
inline constexpr float kMenuFontScale = 1.0f;
inline constexpr float kMenuFramePadY = 3.5f;
inline constexpr float kMenuItemSpacingY = 2.0f;
inline float compactMenuRowHeight(float fontSize) {
	return fontSize * kMenuFontScale + 2.0f * kMenuFramePadY + kMenuItemSpacingY;
}
inline float compactMenuContentHeight(int items, int separators, float fontSize) {
	return items * compactMenuRowHeight(fontSize) + separators * 5.0f + 8.0f;
}
