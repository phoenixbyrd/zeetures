// TouchControls.h -- Android touch overlay controls (c2-android12,
// James 2026-12-27): a translucent left joystick pad pans/travels
// the map instead of two-finger drag, and Prev/Next buttons select
// and go to the next creature. Header-only pure math/geometry so
// the host test exercises exactly what C2ToolBar draws and uses.
#pragma once

#include <cmath>

struct TouchRect {
	float x, y, w, h;
};

// Joystick pad: bottom-left, above the status bar, finger-sized.
inline TouchRect joystickRect(float displayW, float displayH, float statusH) {
	(void)displayW;
	const float size = 124.0f, margin = 10.0f;
	float y = displayH - statusH - margin - size;
	if (y < 0)
		y = 0;
	return {margin, y, size, size};
}

// Prev / name / Next / eye creature bar: bottom-right, above
// status bar (eye button right of Next, c2-android23).
inline TouchRect creatureNavRect(float displayW, float displayH, float statusH) {
	const float w = 248.0f, h = 48.0f, margin = 10.0f;
	float x = displayW - margin - w;
	if (x < 0)
		x = 0;
	float y = displayH - statusH - margin - h;
	if (y < 0)
		y = 0;
	return {x, y, w, h};
}

// Creature's Eye View (c2-android24, James: "small box above
// joystick"): compact fixed box anchored just above the joystick
// pad, clear of the creature selector (bottom-right) and the
// hamburger/power/zoom overlays (top-right). Width 176pt
// (160pt picture + padding); height is title + 4:3 picture +
// caption. Shrinks to fit shorter displays.
inline TouchRect eyeViewRect(float displayW, float displayH, float statusH) {
	TouchRect joy = joystickRect(displayW, displayH, statusH);
	const float gap = 8.0f, padW = 16.0f, padH = 62.0f;
	float w = 176.0f;
	if (w > displayW - 20.0f)
		w = displayW - 20.0f;
	// height available above the joystick (4pt top margin)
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

struct JoyVec {
	float x, y;
};

// Analog deflection from pad centre: dx/dy in render points,
// radius is the pad's travel radius. Inside the deadzone the stick
// is centred; past it deflection rescales 0..1 and the magnitude
// clamps at 1 (dragging beyond the pad still means full tilt).
inline JoyVec joystickDeflection(float dx, float dy, float radius) {
	if (radius <= 0)
		return {0, 0};
	const float dead = 0.18f; // fraction of radius
	float mag = std::hypot(dx, dy) / radius;
	if (mag <= dead)
		return {0, 0};
	float scaled = (mag - dead) / (1.0f - dead);
	if (scaled > 1.0f)
		scaled = 1.0f;
	float ux = dx / (mag * radius), uy = dy / (mag * radius);
	return {ux * scaled, uy * scaled};
}

// Camera travel for one frame: full tilt moves about one view
// width/height per second (so it feels the same at every zoom --
// fast across Albia zoomed out, precise zoomed in), capped so a
// very wide view cannot fling the camera. Returns world pixels.
inline JoyVec joystickPanDelta(JoyVec defl, float viewW, float viewH, float dtSec) {
	if (dtSec <= 0)
		return {0, 0};
	if (dtSec > 0.1f)
		dtSec = 0.1f; // a stalled frame must not jump the camera
	float speedX = viewW * 0.95f, speedY = viewH * 0.95f;
	const float cap = 3200.0f;
	if (speedX > cap)
		speedX = cap;
	if (speedY > cap)
		speedY = cap;
	return {defl.x * speedX * dtSec, defl.y * speedY * dtSec};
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

// Hand action panel (c2-android41, James: the grab/drop/touch/
// tickle/spank cluster "really sucks" -- "place them in an action
// panel that lives centered between eye and - icon, you tap the
// action panel icon and it extends out to the left and retracts
// back to the right when clicked again, show direction of action
// panel button for each direction it will go when tapped").
// Collapsed it is one 44x44 toggle (same square size as the
// power/zoom buttons on the right) at the right edge, centred
// vertically between the zoom "-" button and the eye button,
// its chevron pointing left (tap: extends left). Expanded, the
// five action buttons slide out to its left in one row -- grab,
// drop, touch, tickle, spank -- and the toggle chevron points
// right (tap: retracts right). progress 0..1 animates the slide;
// action buttons are anchored to the toggle, so they are revealed
// nearest-first as the panel extends.
inline constexpr float kActionBtn = 44.0f, kActionGap = 5.0f, kActionPad = 4.0f;
inline constexpr int kActionCount = 5; // grab drop touch tickle spank
inline TouchRect actionPanelRect(float displayW, float displayH, float statusH, float progress) {
    if (progress < 0) progress = 0;
    if (progress > 1) progress = 1;
    const float collapsedW = kActionPad * 2 + kActionBtn;
    const float fullW = kActionPad * 2 + kActionBtn * (kActionCount + 1) + kActionGap * kActionCount;
    const float w = collapsedW + progress * (fullW - collapsedW);
    const float h = kActionPad * 2 + kActionBtn;
    TouchRect zm = zoomMinusRect(displayW);
    TouchRect nav = creatureNavRect(displayW, displayH, statusH);
    float minusCentre = zm.y + zm.h / 2.0f;
    float eyeCentre = nav.y + nav.h / 2.0f;
    float y = (minusCentre + eyeCentre) / 2.0f - h / 2.0f;
    if (y < zm.y + zm.h) y = zm.y + zm.h;
    if (y + h > nav.y) y = nav.y - h;
    return {displayW - 4.0f - w, y, w, h};
}
// Toggle button position inside the panel (rightmost slot).
inline TouchRect actionPanelToggleLocal(float panelW) {
    return {panelW - kActionPad - kActionBtn, kActionPad, kActionBtn, kActionBtn};
}
// Action button i (0 grab .. 4 spank) inside the panel, anchored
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
