// TouchControls.h -- Android touch overlay controls: creature
// selector, hand action bar (bottom right), kit bar (bottom
// left, c2-android48) and the joystick pad above the kit bar
// (back c2-android49, James: "Actually add joystick back in
// preferred it" -- it pans; swiping moves the Hand).
// Header-only pure math/geometry so the host test exercises
// exactly what C2ToolBar draws and uses.
#pragma once

#include <cmath>
#include <string>

struct TouchRect {
	float x, y, w, h;
};

// Joystick pad (c2-android12; back c2-android49 above the kit
// bar so the two never overlap): translucent, finger-sized,
// pans/travels the map -- push up, camera goes up; down, down;
// left, left; right, right. Kit bar is 52 tall at the bottom
// left (kitPanelRect); the pad sits 8pt above it. That is its
// initial/home location (c2-android66, James: "Keeping the
// joystick look as it currently is, have its initial location
// where it is, but let it jump wherever peoples thumb
// comfortably lands on the left side there"): a left-side world
// drag makes the same pad jump so its centre is where the thumb
// landed, and release returns it home. A left tap still
// selects/clicks and a still long hold still grabs -- the pad
// only takes the touch once it becomes a drag, so those keep
// their meanings; a right-side swipe still moves the Hand.
inline constexpr float kJoystickSize = 124.0f;
inline TouchRect joystickRect(float displayW, float displayH, float statusH) {
	(void)displayW;
	const float margin = 10.0f;
	float y = displayH - statusH - margin - 52.0f - 8.0f - kJoystickSize;
	if (y < 0)
		y = 0;
	return {margin, y, kJoystickSize, kJoystickSize};
}
// Left half of the display is floating-joystick territory;
// the exact middle belongs to the Hand (right-side cursor).
inline bool floatingJoystickCandidate(float x, float displayW) {
	return displayW > 0 && x >= 0 && x < displayW / 2.0f;
}
// Same 124pt pad, centred exactly where the thumb landed. It
// may extend past a screen edge if the thumb lands right at
// one; the centre (and the knob's travel from it) is the
// thumb's place, never shifted.
inline TouchRect floatingJoystickRect(float centreX, float centreY) {
	return {centreX - kJoystickSize / 2.0f, centreY - kJoystickSize / 2.0f,
		kJoystickSize, kJoystickSize};
}
// Shared between the touch translator (which owns the finger)
// and the overlay drawing/panning in C2ToolBar. active only
// while a left-side drag has engaged the pad; inactive means
// the pad is drawn at its home location above the kit bar.
struct FloatingJoystickState {
	bool active = false;
	float centreX = 0, centreY = 0; // where the thumb landed
	float fingerX = 0, fingerY = 0; // where the thumb is now
};
inline FloatingJoystickState& floatingJoystickState() {
	static FloatingJoystickState state;
	return state;
}

struct JoyVec {
	float x, y;
};

// Analog deflection from pad centre: dx/dy in render points,
// radius is the pad's travel radius. Inside the deadzone the
// stick is centred; past it deflection rescales 0..1 and the
// magnitude clamps at 1 (dragging beyond the pad still means
// full tilt). Sign is the push direction: up is negative y,
// and the camera travels that way (up is up).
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
// width/height per second (same feel at every zoom), capped so
// a very wide view cannot fling the camera. World pixels, in
// the direction pushed.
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

// Creature's Eye View (c2-android51, James: "Move view window
// over more so we can make it larger, being able to move window
// itself and resize is also ok"): the default is moved right,
// clear of the settings gear and joystick, below the creature
// selector, and larger than the old 176pt fixed box. It opens
// at that default position every time (c2-android53, James:
// "can be moved anywhere, just opens where asked") and can
// then be dragged by its title bar anywhere on the usable
// screen and resized only from the small blue triangle in
// its bottom-right corner (c2-android55, James: "Only that
// small blue triangle bottom right should be used to
// resize" -- no edges, no other corner); the clamp below
// only keeps the whole window on the display above the status
// bar, nothing tighter. Height is always title + 4:3 picture
// + caption, so resizing keeps the picture's shape.
// The window's ImGui name carries the creature's name before the
// ###id ("Mark###Creature's View"), so match the id suffix. A
// title-bar drag on it is a window move, never a kit content
// scroll or a long-press right click (c2-android54, James: "I
// can resize eye window but still can't move it" -- a vertical
// title drag was classified as content scroll and cancelled
// the click, and a still hold became a right click).
inline bool isEyeViewWindowName(const std::string& name) {
	return name.find("###Creature's View") != std::string::npos;
}
// ImGui's io.ConfigWindowsResizeFromEdges, scoped to the Eye
// View's Begin() only (c2-android55): false makes ImGui
// create exactly one resize grip -- the bottom-right
// triangle -- and no resize borders or lower-left grip.
// Every other window keeps the global true (drag any
// edge/corner by touch, c2-android7).
inline constexpr bool kEyeViewResizeFromEdges = false;
inline constexpr float kEyeViewPadW = 16.0f;
inline constexpr float kEyeViewPadH = 62.0f;
inline constexpr float kEyeViewMinW = 176.0f;
inline float eyeViewHeightForWidth(float w) {
	return (w - kEyeViewPadW) * 3.0f / 4.0f + kEyeViewPadH;
}
inline float eyeViewMaxWidth(float displayW, float displayH, float statusH) {
	float byWidth = displayW - 8.0f;
	float availH = displayH - statusH - 8.0f;
	float byHeight = (availH - kEyeViewPadH) * 4.0f / 3.0f + kEyeViewPadW;
	float maxW = byWidth < byHeight ? byWidth : byHeight;
	return maxW > kEyeViewMinW ? maxW : kEyeViewMinW;
}
inline TouchRect clampEyeViewRect(TouchRect r, float displayW, float displayH, float statusH) {
	float maxW = eyeViewMaxWidth(displayW, displayH, statusH);
	if (r.w < kEyeViewMinW)
		r.w = kEyeViewMinW;
	if (r.w > maxW)
		r.w = maxW;
	r.h = eyeViewHeightForWidth(r.w);
	float maxX = displayW - r.w;
	float maxY = displayH - statusH - r.h;
	if (maxX < 0)
		maxX = 0;
	if (maxY < 0)
		maxY = 0;
	if (r.x < 0)
		r.x = 0;
	if (r.x > maxX)
		r.x = maxX;
	if (r.y < 0)
		r.y = 0;
	if (r.y > maxY)
		r.y = maxY;
	return r;
}
inline TouchRect eyeViewRect(float displayW, float displayH, float statusH) {
	TouchRect joy = joystickRect(displayW, displayH, statusH);
	TouchRect nav = creatureNavRect(displayW, displayH, statusH);
	// Right of the joystick (and the gear above it), below the
	// selector. On a narrow display fall back toward the left so
	// the larger default still fits.
	float x = joy.x + joy.w + 6.0f;
	float w = 292.0f;
	if (x + w > displayW - 4.0f)
		x = displayW - w - 4.0f;
	if (x < 56.0f)
		x = 56.0f;
	return clampEyeViewRect({x, nav.y + nav.h + 8.0f, w, eyeViewHeightForWidth(w)},
		displayW, displayH, statusH);
}
// A resize drag can pull any edge: take whichever of the desired
// width/height moved farther from the previous size, then put
// the height back to the picture's 4:3 shape and clamp on-screen.
inline TouchRect normalizeEyeViewResize(TouchRect prev, TouchRect desired,
	float displayW, float displayH, float statusH) {
	float widthFromHeight = (desired.h - kEyeViewPadH) * 4.0f / 3.0f + kEyeViewPadW;
	float dw = desired.w - prev.w;
	if (dw < 0)
		dw = -dw;
	float dh = widthFromHeight - prev.w;
	if (dh < 0)
		dh = -dh;
	TouchRect r = desired;
	if (dh > dw)
		r.w = widthFromHeight;
	return clampEyeViewRect(r, displayW, displayH, statusH);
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
    // Buttons step to the next 25/50/75/100 level; pinch zoom
    // is continuous (c2-android70), so from between levels +
    // goes to the next level above and - to the next below.
    static const float levels[] = {0.25f, 0.5f, 0.75f, 1.0f};
    if (dir > 0) {
        for (float l : levels) if (l > current + 0.001f) return l;
        return 1.0f;
    }
    if (dir < 0) {
        for (int i = 3; i >= 0; i--) if (levels[i] < current - 0.001f) return levels[i];
        return 0.25f;
    }
    return current;
}
inline float clampZoomLevel(float z) {
    if (z < 0.25f) return 0.25f;
    if (z > 1.0f) return 1.0f;
    return z;
}
// Zoom +/- buttons anchor on the Hand (c2-android75, James:
// "Change zoom + and - buttons to zoom directly where the
// hand is at"): the new camera coordinate (one axis) that
// keeps the world point under the anchor's screen place
// under that same screen place at the new zoom. Camera
// bounds (wrap at Albia's seam, clamp top/bottom) still
// apply to the result in Camera::moveTo/checkBounds.
inline float zoomAnchoredCamera(float cam, float anchorScreen,
                                float oldZoom, float newZoom) {
    return cam + anchorScreen / oldZoom - anchorScreen / newZoom;
}
// Settings gear top-left (c2-android49, James: "Top left add a
// setting icon that opens preferences"; the hamburger menu
// button next to power is gone -- kits live on the kit bar).
inline TouchRect settingsOverlayRect() { return {4, 4, 44, 44}; }
// Guide ? button right of the settings gear (c2-android69,
// James: "? button that opens the guide fullscreen with an x
// to close keeping the same theme... to the right of the
// settings button"): same 44x44 square, 4pt gap.
inline TouchRect helpOverlayRect() { return {52, 4, 44, 44}; }
// Power button top-right; + / - stack under power.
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
// thirteen action buttons slide out to its left in one row --
// grab, drop, touch, tickle, spank, push, eye, invisible hand,
// say, halo, unfollow, export, import (c2-android71: the
// missing actions James asked to add) -- and the toggle chevron points
// right (tap: retracts right). progress 0..1 animates the slide;
// action buttons are anchored to the toggle, so they are revealed
// nearest-first as the panel extends.
inline constexpr float kActionBtn = 44.0f, kActionGap = 5.0f, kActionPad = 4.0f;
inline constexpr int kActionCount = 13; // grab drop touch tickle spank push eye invisible say halo unfollow export import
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
// Action button i (0 grab .. 12 import) inside the panel, anchored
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
// Push (c2-android71): same target rule as tickle/spank, and the
// Hand must be empty (the original push hand shoves only with
// nothing carried).
inline bool pushEnabled(bool carrying, bool selected, bool following, bool hovering) {
    return !carrying && tickleSpankEnabled(selected, following, hovering);
}
// Say (c2-android71, entry c2-android73): tap opens the word
// entry so the Hand can say new words (teach norns, give
// commands); it must work before the Hand has ever spoken, so
// it needs only the Hand itself, not a speech history. Repeat
// and history live inside the entry / on long-hold.
inline bool sayEnabled(bool handPresent) { return handPresent; }
// A typed line is sendable only with a real character in it:
// empty or all-whitespace sends nothing.
inline bool sayTextSendable(const char* text) {
    if (!text)
        return false;
    for (const char* p = text; *p; p++)
        if (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
            return true;
    return false;
}
// Say entry panel (c2-android73): anchored to the top centre
// so the Android keyboard, which covers the bottom of the
// landscape screen, never covers the entry field or the
// Send button under it.
inline TouchRect sayEntryRect(float displayW, float displayH) {
    float w = displayW * 0.94f;
    if (w > 680.0f)
        w = 680.0f;
    float h = 196.0f;
    if (h > displayH * 0.52f)
        h = displayH * 0.52f;
    return {(displayW - w) / 2.0f, 8.0f, w, h};
}
// Unfollow (c2-android71): only while the camera is following.
inline bool unfollowEnabled(bool following) { return following; }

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
// Action bar and kit bar are mutually exclusive (c2-android53,
// James): opening one closes the other if it is open, so the
// two expanded bars never overlap in the middle.
inline void toggleBarExclusive(bool& thisOpen, bool& otherOpen) {
    thisOpen = !thisOpen;
    if (thisOpen)
        otherOpen = false;
}

// Independent nested scrolling (c2-android60, tightened
// c2-android64, James: "All scrollable areas everywhere must
// scroll independently of the parent window"). One drag has
// exactly one owner: the innermost scrollable area under the
// finger where the drag started. That owner consumes the whole
// drag on both axes; leftover delta at its limit is discarded,
// never chained to its parent or any ancestor, so an inner
// area reaching its end cannot move the window around it (his
// Mind Kit log: the options pane hit its 36pt limit and the
// leftover scrolled the parent kit). The parent scrolls only
// when the drag starts on the parent itself or on a child with
// no scroll range of its own (not a scrollable area), in which
// case the first scrollable ancestor is the owner.
struct ScrollPaneRange {
    float maxX;
    float maxY;
    bool scrollable; // false: NoScrollWithMouse / not a scroll area
};
inline int independentScrollOwner(const ScrollPaneRange* panes, int count) {
    for (int i = 0; i < count; i++)
        if (panes[i].scrollable && (panes[i].maxX > 0 || panes[i].maxY > 0))
            return i;
    return -1;
}
// fingerDelta is the finger's movement on one axis; content
// moves with the finger, so scroll changes by -fingerDelta,
// clamped to the owner's own extent. remainingFingerDelta is
// reported for the tests/log; the caller discards it.
struct ScrollConsume {
    float scroll;
    float remainingFingerDelta;
};
inline ScrollConsume consumeScrollDelta(float scroll, float scrollMax, float fingerDelta) {
    if (scrollMax < 0)
        scrollMax = 0;
    if (scroll < 0)
        scroll = 0;
    if (scroll > scrollMax)
        scroll = scrollMax;
    const float wanted = scroll - fingerDelta;
    const float next = wanted < 0 ? 0 : wanted > scrollMax ? scrollMax : wanted;
    return {next, fingerDelta + (next - scroll)};
}
