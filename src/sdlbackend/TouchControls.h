// TouchControls.h -- Android touch overlay controls: creature
// selector, hand action bar (bottom right) and kit bar (bottom
// left, c2-android48 -- the joystick pad is gone; the left side
// of the screen pans, the right side controls the cursor).
// Header-only pure math/geometry so the host test exercises
// exactly what C2ToolBar draws and uses.
#pragma once

#include <cmath>

struct TouchRect {
	float x, y, w, h;
};

// Prev / name / Next creature selector: top center
// (c2-android47, James: "move creature selector to top center").
// Professional compact remake (c2-android45): one segmented
// 172x40 pill; the eye button lives in the action bar.
inline TouchRect creatureNavRect(float displayW, float displayH, float statusH) {
	(void)displayH;
	(void)statusH;
	const float w = 172.0f, h = 40.0f;
	float x = (displayW - w) / 2.0f;
	if (x < 0)
		x = 0;
	return {x, 4.0f, w, h};
}

// Long-press creature list (c2-android47, James): a smaller
// window under the top-center selector, sized to its rows. It
// only scrolls when there are enough creatures that the rows
// overflow the space above the status bar; otherwise it fits
// exactly and has no scrollbar.
inline constexpr float kCreatureListRowH = 44.0f;
inline constexpr float kCreatureListRowPitch = 52.0f; // row + spacing
inline constexpr float kCreatureListChrome = 56.0f; // title bar + padding
inline float creatureListNeededH(int count) {
	if (count < 1)
		count = 1;
	return kCreatureListChrome + count * kCreatureListRowPitch;
}
inline float creatureListMaxH(float displayH, float statusH) {
	TouchRect nav = creatureNavRect(0, displayH, statusH);
	float maxH = displayH - statusH - 10.0f - (nav.y + nav.h + 8.0f);
	return maxH > 80.0f ? maxH : 80.0f;
}
inline bool creatureListScrollable(float displayH, float statusH, int count) {
	return creatureListNeededH(count) > creatureListMaxH(displayH, statusH);
}
inline TouchRect creatureListRect(float displayW, float displayH, float statusH, int count) {
	float w = 340.0f;
	if (w > displayW - 20.0f)
		w = displayW - 20.0f;
	if (w < 120.0f)
		w = 120.0f;
	float h = creatureListNeededH(count);
	float maxH = creatureListMaxH(displayH, statusH);
	if (h > maxH)
		h = maxH;
	TouchRect nav = creatureNavRect(displayW, displayH, statusH);
	float x = (displayW - w) / 2.0f;
	if (x < 0)
		x = 0;
	return {x, nav.y + nav.h + 8.0f, w, h};
}

// Creature's Eye View (c2-android24, James: "small box above
// joystick"; c2-android48 the joystick is gone): compact fixed
// box anchored just above the bottom-left kit bar, clear of the
// action bar (bottom-right) and the hamburger/power/zoom
// overlays (top-right). Width 176pt
// (160pt picture + padding); height is title + 4:3 picture +
// caption. Shrinks to fit shorter displays.
inline TouchRect eyeViewRect(float displayW, float displayH, float statusH) {
	// anchor: the collapsed kit bar at bottom left (52 tall)
	TouchRect joy{10.0f, displayH - statusH - 10.0f - 52.0f, 52.0f, 52.0f};
	if (joy.y < 0)
		joy.y = 0;
	const float gap = 8.0f, padW = 16.0f, padH = 62.0f;
	float w = 176.0f;
	if (w > displayW - 20.0f)
		w = displayW - 20.0f;
	// height available above the kit bar (4pt top margin)
	float availH = joy.y - gap - 4.0f;
	float picW = w - padW;
	if (picW * 3.0f / 4.0f + padH > availH) {
		picW = (availH - padH) * 4.0f / 3.0f;
		if (picW < 80.0f)
			picW = 80.0f;
		w = picW + padW;
	}
	float h = picW * 3.0f / 4.0f + padH;
	float y = joy.y - gap - h;
	if (y < 0)
		y = 0;
	return {joy.x, y, w, h};
}

// Next/Prev creature cycling: current is the selected creature's
// index in the living list, or -1 when none/other is selected.
// Wraps at both ends; -1 result means the list is empty.
inline int creatureCycleIndex(int current, int count, int dir) {
	if (count <= 0)
		return -1;
	if (current < 0 || current >= count)
		return dir < 0 ? count - 1 : 0;
	int next = (current + (dir < 0 ? -1 : 1)) % count;
	if (next < 0)
		next += count;
	return next;
}

// Zoom overlay (c2-android13, James: "+ and then a - button under
// menu, get rid of pinch, increments of 25% to 100% only"):
// levels are exactly 25/50/75/100 percent.
inline float zoomStepLevel(float current, int dir) {
    static const float levels[] = {0.25f, 0.5f, 0.75f, 1.0f};
    int i = 0;
    while (i < 3 && levels[i] < current - 0.001f) i++;
    i += dir > 0 ? 1 : dir < 0 ? -1 : 0;
    if (i < 0) i = 0;
    if (i > 3) i = 3;
    return levels[i];
}
inline float clampZoomLevel(float z) {
    if (z < 0.25f) return 0.25f;
    if (z > 1.0f) return 1.0f;
    return z;
}
// Power button right of menu overlay; + / - stack under power.
// c2-android15 (James: "make the power button and zoom buttons
// a bit smaller and more square"): 44x44 squares, right-aligned.
inline TouchRect powerOverlayRect(float displayW) { return {displayW - 48, 4, 44, 44}; }
inline TouchRect zoomPlusRect(float displayW) { return {displayW - 48, 52, 44, 44}; }
inline TouchRect zoomMinusRect(float displayW) { return {displayW - 48, 100, 44, 44}; }

// Fullscreen kit windows (c2-android16): kit fills the display,
// X close button top-right of the title bar (frame padding 12x9
// around a ~20pt font gives a ~38pt tall title bar), overlays hide
// while a kit is open so nothing covers the X.
inline TouchRect fullscreenKitRect(float displayW, float displayH) { return {0, 0, displayW, displayH}; }
inline TouchRect kitCloseRect(float displayW) { return {displayW - 44, 0, 44, 38}; }

// Hand action bar (c2-android41 panel; c2-android47, James:
// selector to top center, "action bar drops to bottom right
// where selector lived"). It lives at the bottom right, above
// the status bar. Collapsed it is one 44x44
// toggle (same square size as the power/zoom buttons), its
// chevron pointing left (tap: extends left). Expanded, the
// six action buttons slide out to its left in one row -- grab,
// drop, touch, tickle, spank, eye (c2-android45) -- and the toggle chevron points
// right (tap: retracts right). progress 0..1 animates the slide;
// action buttons are anchored to the toggle, so they are revealed
// nearest-first as the panel extends.
inline constexpr float kActionBtn = 44.0f, kActionGap = 5.0f, kActionPad = 4.0f;
inline constexpr int kActionCount = 6; // grab drop touch tickle spank eye
inline TouchRect actionPanelRect(float displayW, float displayH, float statusH, float progress) {
    if (progress < 0) progress = 0;
    if (progress > 1) progress = 1;
    const float collapsedW = kActionPad * 2 + kActionBtn;
    const float fullW = kActionPad * 2 + kActionBtn * (kActionCount + 1) + kActionGap * kActionCount;
    const float w = collapsedW + progress * (fullW - collapsedW);
    const float h = kActionPad * 2 + kActionBtn;
    float right = displayW - 10.0f; // bottom right, where the selector lived
    float y = displayH - statusH - 10.0f - h;
    if (y < 0) y = 0;
    float x = right - w;
    if (x < 0) x = 0;
    return {x, y, w, h};
}
// Toggle button position inside the panel (rightmost slot).
inline TouchRect actionPanelToggleLocal(float panelW) {
    return {panelW - kActionPad - kActionBtn, kActionPad, kActionBtn, kActionBtn};
}
// Action button i (0 grab .. 5 eye) inside the panel, anchored
// to the toggle so the row slides out to the left. x < pad means
// not yet revealed by the slide.
inline TouchRect actionButtonLocal(float panelW, int i) {
    float toggleX = panelW - kActionPad - kActionBtn;
    return {toggleX - (kActionCount - i) * (kActionBtn + kActionGap),
            kActionPad, kActionBtn, kActionBtn};
}
// Active when a creature is selected AND being followed, or when
// the Hand is hovering over a creature (c2-android36, James).
inline bool tickleSpankEnabled(bool selected, bool following, bool hovering) {
    return hovering || (selected && following);
}
// Grab (c2-android39): only with an empty Hand and something
// pickable under it, or a selected+followed creature to pick up.
inline bool grabEnabled(bool carrying, bool pickableUnderHand, bool selectedFollowing) {
    return !carrying && (pickableUnderHand || selectedFollowing);
}
// Drop (c2-android39): only while the Hand is carrying something.
inline bool dropEnabled(bool carrying) { return carrying; }
// Touch (c2-android39): only with an empty Hand and something
// touchable under it, or a selected+followed creature.
inline bool touchEnabled(bool carrying, bool touchableUnderHand, bool selectedFollowing) {
    return !carrying && (touchableUnderHand || selectedFollowing);
}

// Kit bar (c2-android48, James: "at bottom on left side opposite
// action bar, make a similar bar extending to the right that
// opens the kits, so each kit gets its own icon on the bar"):
// mirror of the action bar. Collapsed it is one 44x44 toggle at
// the bottom left, chevron pointing right (tap: extends right);
// expanded, one 44x44 icon per kit slides out to its right and
// the chevron points left (tap: retracts left). count is the
// number of kit icons (Cryolab joins once unlocked).
inline TouchRect kitPanelRect(float displayW, float displayH, float statusH, float progress, int count) {
    (void)displayW;
    if (progress < 0) progress = 0;
    if (progress > 1) progress = 1;
    if (count < 0) count = 0;
    const float collapsedW = kActionPad * 2 + kActionBtn;
    const float fullW = kActionPad * 2 + kActionBtn * (count + 1) + kActionGap * count;
    const float w = collapsedW + progress * (fullW - collapsedW);
    const float h = kActionPad * 2 + kActionBtn;
    float y = displayH - statusH - 10.0f - h;
    if (y < 0) y = 0;
    return {10.0f, y, w, h};
}
// Toggle button position inside the kit panel (leftmost slot).
inline TouchRect kitPanelToggleLocal() {
    return {kActionPad, kActionPad, kActionBtn, kActionBtn};
}
// Kit button i inside the panel, anchored to the toggle so the
// row slides out to the right; revealed once the slide uncovers
// it (kitButtonRevealed).
inline TouchRect kitButtonLocal(int i) {
    return {kActionPad + (i + 1) * (kActionBtn + kActionGap),
            kActionPad, kActionBtn, kActionBtn};
}
inline bool kitButtonRevealed(float panelW, int i) {
    TouchRect b = kitButtonLocal(i);
    return b.x + b.w <= panelW - kActionPad + 0.5f;
}
