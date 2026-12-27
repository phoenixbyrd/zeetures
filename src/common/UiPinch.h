#pragma once

// A touchpad pinch over the interface (owner, 2026-11-16: zoom the Owner's
// Kit's relationship map by pinching). When the pointer is over an ImGui
// window the SDL backend keeps pinch events from the world (which would
// zoom the view of Albia) and adds their scale here instead; a widget that
// zooms takes it with TakeUiPinch().

#include <cmath>

namespace UiPinch {

// the pinches since last taken, as the log of their combined scale
inline float& pending() {
	static float logScale = 0;
	return logScale;
}

inline void Add(float scale) {
	if (scale > 0)
		pending() += std::log(scale);
}

// the combined scale since last taken (1: none), and clears it
// c2-android22: a finger pinch on a kit canvas also pans by its
// midpoint (Brain Viewer); scale, pan and pinch centre travel together.
inline float& pendingPanX() { static float v = 0; return v; }
inline float& pendingPanY() { static float v = 0; return v; }
inline float& pendingCenterX() { static float v = 0; return v; }
inline float& pendingCenterY() { static float v = 0; return v; }

inline void AddGesture(float scale, float dx, float dy, float cx, float cy) {
	Add(scale);
	pendingPanX() += dx;
	pendingPanY() += dy;
	pendingCenterX() = cx;
	pendingCenterY() = cy;
}

struct Gesture { float scale, dx, dy, cx, cy; };
inline Gesture TakeGesture() {
	Gesture g{std::exp(pending()), pendingPanX(), pendingPanY(),
		pendingCenterX(), pendingCenterY()};
	pending() = 0;
	pendingPanX() = pendingPanY() = 0;
	return g;
}

inline float Take() {
	// legacy scale-only consumer (relationship map): clear the pan
	// too so it cannot jump a canvas opened later
	return TakeGesture().scale;
}

} // namespace UiPinch
