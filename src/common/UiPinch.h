#pragma once

// A touchpad pinch over the interface (owner, 2026-11-16: zoom the Owner's
// Kit's relationship map by pinching). When the pointer is over an ImGui
// window the SDL backend keeps pinch events from the world (which would
// zoom the view of Albia) and adds their scale here instead; a widget that
// zooms takes it with TakeUiPinch().
//
// Only two consumers exist (Brain Viewer canvas, Owner's Kit
// Relationships map), and each takes the gesture on the frame it is
// drawn. A pinch anywhere else must never sit pending and then jump
// one of those canvases when it is opened later: the backend gates
// finger pinches to those windows (GestureWindowAllowed), and a
// pending gesture older than kMaxAgeMs is discarded, at Add time
// and at Take time, whoever added it.

#include <chrono>
#include <cmath>
#include <cstring>

namespace UiPinch {

// the pinches since last taken, as the log of their combined scale
inline float& pending() {
	static float logScale = 0;
	return logScale;
}

// when the current pending gesture started accumulating; a gesture
// no consumer took promptly is stale, not a later zoom
inline std::chrono::steady_clock::time_point& pendingSince() {
	static std::chrono::steady_clock::time_point since{};
	return since;
}
inline constexpr long long kMaxAgeMs = 300;

// c2-android22: a finger pinch on a kit canvas also pans by its
// midpoint (Brain Viewer); scale, pan and pinch centre travel together.
inline float& pendingPanX() { static float v = 0; return v; }
inline float& pendingPanY() { static float v = 0; return v; }
inline float& pendingCenterX() { static float v = 0; return v; }
inline float& pendingCenterY() { static float v = 0; return v; }

inline void Clear() {
	pending() = 0;
	pendingPanX() = pendingPanY() = 0;
	pendingSince() = std::chrono::steady_clock::time_point{};
}

inline bool stale() {
	return pendingSince() != std::chrono::steady_clock::time_point{} &&
		std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - pendingSince()).count() > kMaxAgeMs;
}

// the only windows whose canvases consume a pinch: Brain Viewer
// (gesture zoom/pan) and the Owner's Kit (Relationships map).
// Child windows of either count (desktop hover names them
// "Parent/child_..."), as does the relationship map's own child.
inline bool GestureWindowAllowed(const char* name) {
	if (!name || !*name)
		return false;
	if (std::strcmp(name, "Brain Viewer") == 0 ||
		std::strncmp(name, "Brain Viewer/", 13) == 0 ||
		std::strncmp(name, "Owner's Kit", 11) == 0)
		return true;
	return std::strstr(name, "/relmapview") != nullptr;
}

inline void Add(float scale) {
	if (scale <= 0)
		return;
	if (stale())
		Clear(); // leftovers nobody took: never merge into a new pinch
	if (pendingSince() == std::chrono::steady_clock::time_point{})
		pendingSince() = std::chrono::steady_clock::now();
	pending() += std::log(scale);
}

inline void AddGesture(float scale, float dx, float dy, float cx, float cy) {
	if (stale())
		Clear();
	Add(scale);
	pendingPanX() += dx;
	pendingPanY() += dy;
	pendingCenterX() = cx;
	pendingCenterY() = cy;
}

struct Gesture { float scale, dx, dy, cx, cy; };
inline Gesture TakeGesture() {
	if (stale()) {
		Clear();
		return Gesture{1.0f, 0, 0, pendingCenterX(), pendingCenterY()};
	}
	Gesture g{std::exp(pending()), pendingPanX(), pendingPanY(),
		pendingCenterX(), pendingCenterY()};
	Clear();
	return g;
}

inline float Take() {
	// legacy scale-only consumer (relationship map): clear the pan
	// too so it cannot jump a canvas opened later
	return TakeGesture().scale;
}

} // namespace UiPinch
