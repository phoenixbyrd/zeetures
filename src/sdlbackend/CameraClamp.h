// CameraClamp.h -- horizontal camera clamp for the Android port
// (c2-android10, James 2026-12-27): Albia's ends join in the
// simulation, but the view must stop at the left/right ends instead
// of looping back round. Vertical already clamps top/bottom.
// Header-only so the host test exercises the exact math Camera uses.
#pragma once

// Clamp a camera x so the view [x, x+viewWidth] stays inside the
// metaroom [roomX, roomX+roomWidth]. A view at least as wide as the
// room (zoomed right out) pins to the room's left edge.
inline int clampCameraX(int x, int roomX, int roomWidth, int viewWidth) {
	int maxX = roomX + roomWidth - viewWidth;
	if (maxX < roomX)
		maxX = roomX;
	if (x < roomX)
		return roomX;
	if (x > maxX)
		return maxX;
	return x;
}
