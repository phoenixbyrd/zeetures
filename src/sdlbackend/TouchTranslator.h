#pragma once

// Android touch translation (port): finger events become the mouse events
// the engine already understands, with a real mouse's timing. James's
// scheme (2026-12-26, replacing android4's one-finger-drag pan):
//
//   one-finger swipe       move the Hand itself like a virtual mouse
//                          (c2-android42, James): the Hand does NOT
//                          jump to the finger; finger movement moves
//                          it by the same delta from wherever it is,
//                          like a trackpad. A swipe starting on the
//                          left half is the floating joystick
//                          instead (c2-android66, James: the pad
//                          keeps its look and home location but
//                          jumps to wherever the thumb lands on
//                          the left side): past the slop the pad
//                          centres on the touch-down place and the
//                          drag pans push-direction; release
//                          returns it home and sends no click or
//                          drop. A left tap still selects/clicks
//                          and a still left long hold still grabs
//                          (the pad takes the touch only once it
//                          is a drag); a right-side swipe moves
//                          the Hand. Dragging never clicks: a press
//                          already sent is cancelled first, and a
//                          swipe whose movement only arrives in the
//                          lift coordinates (motion coalesced on a
//                          fast swipe) is still a swipe at lift,
//                          never a tap click or a carrying drop
//                          (c2-android43, James: lifting after
//                          swiping the Hand to a creature triggered
//                          touch on it). A swipe
//                          past the slop breaks camera follow, so
//                          follow-centring cannot snap the Hand back
//                          onto the followed creature. Tap, long
//                          hold and two-finger tap click at the
//                          Hand's place, as a mouse click does.
//   tap / long hold while  drop: if the Hand is already carrying
//     carrying               (picked up by two-finger tap, or the
//                          pickup script landed after a grab lift),
//                          a world tap or still long hold sends the
//                          right press that drops it (script 5)
//                          instead of a left click on the held thing
//                          (c2-android27: James could not drop an
//                          object in hand; his log is repeated left
//                          clicks on the carried agent)
//   long hold              grab/pickup: finger roughly still for
//                          kGrabMs picks up what is under the Hand
//                          (the engine's pickup is a right-button
//                          press: PointerAgent sends script 4, and a
//                          second right press drops, script 5; left
//                          press is activate/tickle and button-up is
//                          ignored by the Hand). Dragging then carries
//                          it with the Hand, lifting drops it.
//   double tap             double click: two quick taps near the same
//                          spot. The engine has no double-click event
//                          or IMSK flag (checked: BackendEvent,
//                          PointerAgent, IMSK flags end at mouse
//                          wheel), so as on a desktop it is two left
//                          clicks in quick succession, the second
//                          press marked clicks=2; scripts and raw
//                          mouse down/up see the timing. No tap delay
//                          is added waiting for a second tap.
//   tap                    left click on lift only (c2-android44,
//                          James: tap down to start swiping the Hand
//                          also caused a touch action on whatever
//                          was under it). Touch-down alone never
//                          clicks: the old press landing 70 ms after
//                          touch-down fired before a swipe could be
//                          known. A genuine tap (still, lifted before
//                          the long-hold threshold) clicks at the
//                          Hand on release; a still long hold grabs
//                          (below), unchanged.
//   two-finger tap         right click at the Hand on lift (pick up /
//                          drop), same rule: no press while the
//                          fingers are still down
//   two-finger drag        nothing (c2-android12: James replaced
//                          two-finger pan with the translucent left
//                          joystick pad, TouchControls.h); movement
//                          past the slop still distinguishes it from
//                          a two-finger tap, and a right press
//                          already sent is cancelled first
//   pinch                  in the world: smooth continuous zoom
//                          (c2-android70, James: "Add pinch to
//                          zoom back but make sure it's smooth"):
//                          every motion past a small engagement
//                          threshold emits its exact spread ratio
//                          anchored at the pinch midpoint; the
//                          +/- buttons still step 25/50/75/100%.
//                          On a kit canvas (c2-android22, Brain
//                          Viewer): pinch zoom + midpoint pan,
//                          fed to the interface as what=6.
//
// Holding still past kGrabMs is the grab above; a swipe that moves
// past the slop before then is only a cursor move, never a grab. A touch that starts on the
// interface is the interface's (the caller decides, and feeds ImGui);
// it never reaches the world. This header is the whole state machine,
// free of SDL so host tests can drive it (tests/TouchTranslatorTest.cpp
// in the Android port).

#include "common/backend/BackendEvent.h"
#include "TouchControls.h" // floating joystick state (c2-android66)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

// One ImGui window as the touch router sees it (SDLBackend fills these
// in). wasActive, not active: ImGui resets every window's Active flag in
// NewFrame, and touch events are polled during the engine tick, before
// any window's Begin that frame -- so Active is false for every window
// at touch time, and routing on it sent every touch to the world,
// including touches on the keyboard icon and the kits (android7).
struct TouchWindowRect {
	float x, y, w, h;
	bool wasActive, hidden, noInputs, child, mainViewport;
	std::string name; // window title (c2-android4 routing)
	bool popup = false; // menu/combo/dialog popup (c2-android7)
	bool tooltip = false; // hover decoration, never a touch target
};

// Is the interface under this point? Child windows ride on their
// parent's rectangle, no-input windows are decoration, and a window
// covering (nearly) the whole display is not a kit the finger meant:
// it must not swallow every world touch.
inline bool touchOverAnyWindow(const std::vector<TouchWindowRect>& windows, float x, float y,
	float displayw, float displayh, int* which = nullptr) {
	// Topmost first (ImGui keeps windows in z-order, last on top):
	// a kit over the toolbar must win the tap.
	for (size_t ii = windows.size(); ii-- > 0;) {
		const TouchWindowRect& w = windows[ii];
		// Popups (menus, combos, dialogs) always route: they are
		// the topmost thing on screen and exist to be tapped.
		// James's File > Exit taps routed to the world because
		// the menu popup carries NoNavFocus and the caller tested
		// the composite NoInputs flag (any bit) instead of
		// NoMouseInputs alone (c2-android7, host-reproduced:
		// ##Menu_00 flags include NoNavFocus, no NoMouseInputs).
		// Tooltips never route (hover decoration; a tap that
		// raises one must still reach what is under it).
		if (!w.wasActive || w.hidden || w.tooltip || !w.mainViewport)
			continue;
		if (!w.popup && (w.noInputs || w.child))
			continue;
		// A window covering (nearly) the whole display must not
		// swallow every world touch -- UNLESS it is a named kit
		// window. The Hatchery auto-resizes to fill most of a
		// phone screen, and refusing it by size routed James's
		// Hatchery double taps to the world (c2-android4).
		// Unnamed/background windows (##..., Debug##Default) keep
		// the size refusal.
		// Visible title before any ###id suffix: C2 kits are
		// "Breeder's Kit###kit_breeders", Breed Builder likewise;
		// requiring no "##" anywhere classified every fullscreen
		// kit unnamed and refused it, routing scrollbar taps to
		// the world (c2-android18, James's log x797-812).
		const size_t idpos = w.name.find("###");
		const std::string title = w.name.substr(0, idpos);
		const bool named = !title.empty() && title.rfind("##", 0) != 0;
		if (!named && !w.popup && displayw > 0 && displayh > 0 &&
			w.w >= displayw * 0.98f && w.h >= displayh * 0.98f)
			continue;
		if (x >= w.x && x < w.x + w.w && y >= w.y && y < w.y + w.h) {
			if (which)
				*which = (int)ii;
			return true;
		}
	}
	return false;
}

struct TouchTranslator {
	enum class Finger { down, motion, up, canceled };
	enum class Mode { idle, pending, pressed, grabbing, dragging, joystick, twofinger, ui, uipinch, ignore };

	// caller-provided: is the interface under this point? feed ImGui a
	// synthetic mouse event (0 motion, 1 button down, 2 button up)
	std::function<bool(float, float)> overInterface;
	// caller-provided (c2-android77, James: "No automatic keyboard
	// popping up, tap to type, tap outside keyboard to make it
	// vanish"): a touch-down that is only dismissing the on-screen
	// keyboard -- return true and the whole touch is inert (no world
	// click, select, drop, or control activation on down, drag, or
	// lift; a second finger stays inert too). Unset means never.
	std::function<bool(float, float)> consumeTouchDown;
	// caller-provided: is the Hand already carrying something? A grab
	// must not start then (its right press would drop the carried
	// thing), and a grab that picked up nothing must not end with a
	// right press that picks up whatever the drag ended over.
	std::function<bool()> handCarrying;
	// caller-provided: the Hand's current place in render
	// coordinates (virtual mouse, c2-android42). Synced on every
	// world touch-down, because follow-centring, the action
	// buttons, joystick panning and zoom can all move the Hand
	// on screen between touches. False: keep the last known
	// place (first touch ever: the finger's place).
	std::function<bool(float&, float&)> handScreenPos;
	// caller-provided: a world swipe past the slop started --
	// break camera follow (see header). Unset means nothing.
	std::function<void()> onSwipeDrag;
	// caller-provided: may a still hold on the interface become a
	// long-press right click? Unset means allowed.
	std::function<bool()> uiLongPressAllowed;
	// caller-provided: may a drag starting at this interface point
	// become a touch-scroll of the kit content (c2-android17)?
	// Args: start x/y, total dx/dy so far. Unset means no.
	std::function<bool(float, float, float, float)> uiScrollAllowed;
	// what: 0 motion, 1 left down, 2 left up, 3 right down,
	// 4 right up, 5 touch-scroll delta (xrel/yrel = finger delta),
	// 6 kit pinch (x/y = midpoint, xrel = scale ratio since last
	// motion, yrel = midpoint dy; midpoint dx rides in clicks'
	// place as a float via pinchDx below -- see imguiPinch)
	std::function<void(int, float, float, float, float, int)> toImGui;
	std::function<void(float, float)> onDoubleTap;
	// caller-provided (c2-android51, James: tapping a creature
	// selects it regardless of where the Hand is): a genuine
	// world tap at this finger place; return true when it hit a
	// creature and selected it, consuming the tap so no Hand
	// click lands elsewhere. False preserves the Hand click.
	// Args: finger x/y, whether this is a double tap.
	std::function<bool(float, float, bool)> onWorldTap;
	// caller-provided (c2-android70, James: tapping or touching
	// a creature only selects and follows it, all actions are
	// done with the action bar): a still long hold or a
	// two-finger tap whose finger is on a creature; return true
	// when it selected+followed, consuming the gesture so no
	// grab/drop/right press lands at the Hand.
	std::function<bool(float, float)> onWorldCreatureTouch;
	// kit pinch: scale ratio, midpoint pan dx/dy, midpoint x/y
	std::function<void(float, float, float, float, float)> onUiPinch; // logging (c2-android2) // what,x,y,xrel,yrel,clicks

	std::deque<BackendEvent> queue;
	Mode mode = Mode::idle;
	uint32_t window_id = 0;
	int yoffset = 0;
	// Virtual-mouse Hand place, render coordinates. displayW/H
	// clamp it on screen when set (caller, each touch).
	float handx = 0, handy = 0;
	bool handKnown = false;
	float displayW = 0, displayH = 0;
	// Floating joystick (c2-android66): a world touch starting
	// on the left half is a candidate; it engages only when it
	// becomes a drag past the slop, centred on the touch-down
	// place. Until then tap/long-hold keep their meanings and
	// the Hand does not drift with the thumb.
	bool floatingCandidate = false;
	bool floatingEngaged = false;
	float floatingCentreX = 0, floatingCentreY = 0;

	static constexpr float kSlop = 18; // render points before a touch is a drag
	static constexpr uint64_t kTwoFingerTapMs = 400;
	static constexpr uint64_t kGrabMs = 400; // still this long: grab/pickup
	static constexpr uint64_t kDoubleTapMs = 600; // second tap down within this of the first
	static constexpr float kDoubleTapDist = 56; // ...and this near it: double click
	static constexpr float kPinchTapRatio = 0.15f; // spread change that makes it a pinch, not a tap
	static constexpr uint64_t kUiLongPressMs = 500; // still hold on the interface: right click (context)
	// Cancelled left release (scroll/long-press/pinch/system
	// cancel): MousePos is parked far offscreen before the left
	// up, so ImGui cannot activate the widget under the finger
	// on that release. SDLBackend recognises this sentinel and
	// queues the parked position ahead of the button event.
	static constexpr float kParkedMousePos = -10000.0f;

	void tick(uint64_t now) {
		// One-finger pinch proof: spread stayed changed ~50ms
		// with no second-finger motion restoring it (a
		// two-finger drag moves fingers sequentially, spread
		// transiently changing then returning; engaging on the
		// first motion would zoom-flicker on every such drag).
		if (mode == Mode::twofinger && !pinchEngaged && pinchCandidateSince &&
				now - pinchCandidateSince >= 50 && pinchdist0 > 1 && pinchdist > 1 &&
				std::fabs(pinchdist / pinchdist0 - 1) > 0.02f) {
			pinchEngaged = true;
			twofingermoved = true;
			push(eventpinch, midx, midy, 0, 0, 0, pinchdist / pinchdist0);
		}
		// Deferred drop (c2-android27): a grab lift before the queued
		// pickup script ran left the thing in hand with no finger
		// down. If carrying appears shortly after such a lift, drop
		// it at the lift point. Empty grabs never become carrying,
		// so they still cannot pick up whatever they ended over.
		if (pendingDropUntil) {
			if (handCarrying && handCarrying()) {
				move(pendingDropX, pendingDropY);
				press(buttonright, pendingDropX, pendingDropY); // drop (script 5)
				release(buttonright, pendingDropX, pendingDropY);
				handx = pendingDropX; handy = pendingDropY; handKnown = true;
				pendingDropUntil = 0;
			} else if (now > pendingDropUntil) {
				pendingDropUntil = 0;
			}
		}
		if (mode == Mode::ui && !uiRightSent && !uiScrolling && now - starttime >= kUiLongPressMs &&
			uiMaxExcursion <= kSlop &&
			std::hypot(lastx - startx, lasty - starty) <= kSlop &&
			(!uiLongPressAllowed || uiLongPressAllowed())) {
			// Android long-press = context/right click inside kits
			// and menus (right-click-only kit actions stay
			// reachable by touch; a drag past the slop is a scroll
			// instead and never fires this)
			uiRightSent = true;
			cancelUiLeft(); // left up parked offscreen: no widget activation
			imgui(3, lastx, lasty); // right down
			imgui(4, lastx, lasty); // right up
		}
		if (mode == Mode::pending && !grabchecked && now - starttime >= kGrabMs &&
			std::hypot(lastx - startx, lasty - starty) <= kSlop) {
			// long hold, roughly still: grab what is under the Hand.
			// Pickup is a right-button press in this engine (see the
			// header comment); no left press has landed (tap clicks
			// on lift only), so nothing to release first and no
			// touch action precedes the grab. Already carrying: a still long hold
			// drops it (c2-android27) -- the right press is the
			// engine's drop; dragging still moves the Hand and
			// what it carries, two-finger tap still drops too.
			grabchecked = true;
			clearFloating(); // still hold is a grab/drop, not the pad
			if (onWorldCreatureTouch && onWorldCreatureTouch(startx, starty)) {
				// finger held on a creature: select+follow only
				// (c2-android70); grab is the action bar's job.
				// Remaining finger inert till lift, no click.
				mode = Mode::ignore;
				lastTapValid = false;
				return;
			}
			if (handCarrying && handCarrying()) {
				move(handx, handy);
				press(buttonright, handx, handy); // drop (script 5)
				release(buttonright, handx, handy);
				dropSentThisTouch = true;
				carryingAtDown = false;
			} else {
				mode = Mode::grabbing;
				grabtime = now;
				move(handx, handy);
				press(buttonright, handx, handy); // pickup (script 4)
			}
		}
	}

	void handle(Finger type, int64_t id, float x, float y, uint64_t now) {
		switch (type) {
			case Finger::down:
				// A new finger takes over from a grab whose pickup
				// script had not landed at lift: the deferred drop
				// must not fire under this touch (its own tap /
				// long hold / two-finger press decides). With no
				// new finger, a late pickup from that same grab
				// still drops in tick() as before. (A second
				// finger ending a grab re-arms it in endGrab,
				// below, after this clear.)
				pendingDropUntil = 0;
				if (mode == Mode::idle) {
					if (consumeTouchDown && consumeTouchDown(x, y)) {
						// keyboard-dismiss tap: inert till lift
						finger = id;
						startx = lastx = x;
						starty = lasty = y;
						starttime = now;
						lastTapValid = false;
						clearFloating();
						mode = Mode::ignore;
						break;
					}
					finger = id;
					startx = lastx = x;
					starty = lasty = y;
					starttime = now;
					grabchecked = false;
					dropSentThisTouch = false;
					carryingAtDown = handCarrying && handCarrying();
					thisDouble = lastTapValid && now - lastTapTime <= kDoubleTapMs &&
						std::hypot(x - lastTapX, y - lastTapY) <= kDoubleTapDist;
					const bool over = overInterface && overInterface(x, y);
					if (thisDouble && onDoubleTap)
						onDoubleTap(x, y); // after routing, so the log names the window
					if (over) {
						clearFloating(); // interface touch: kits/bars/home pad win
						mode = Mode::ui;
						uiRightSent = false;
						uiScrolling = false;
						uiScrollDecided = false;
						uiMaxExcursion = 0;
						imgui(0, x, y);
						imgui(1, x, y, 0, 0, thisDouble ? 2 : 1);
					} else {
						mode = Mode::pending;
						floatingCandidate = floatingJoystickCandidate(x, displayW);
						floatingEngaged = false;
						floatingCentreX = x;
						floatingCentreY = y;
						floatingJoystickState().active = false;
						syncHand(x, y);
						imgui(0, handx, handy);
						move(handx, handy); // virtual mouse: no jump to the finger
					}
				} else if (mode == Mode::ui && id != finger) {
					// second finger on a kit: pinch zoom/pan the
					// canvas (c2-android22 Brain Viewer). Cancel
					// the click/scroll the first finger started.
					lastTapValid = false;
					if (!uiRightSent && !uiScrolling)
						cancelUiLeft(); // pinch cancels the click, parked
					uiScrolling = false;
					mode = Mode::uipinch;
					finger2 = id;
					x1 = lastx; y1 = lasty; x2 = x; y2 = y;
					pinchdist = pinchdist0 = std::hypot(x2 - x1, y2 - y1);
					midx = midx0 = (x1 + x2) / 2;
					midy = midy0 = (y1 + y2) / 2;
					pinchtime = now;
				} else if ((mode == Mode::pending || mode == Mode::pressed || mode == Mode::grabbing || mode == Mode::dragging || mode == Mode::joystick) && id != finger) {
					// a second finger: two-finger tap (right click) or
					// pinch zoom (c2-android70); plain two-finger
					// drag no longer pans (joystick does, c2-android12).
					// Pinch boundaries trigger nothing else (James):
					// first finger down sends no press, second finger
					// cancels without click/select/drop, and once a
					// pinch engages both lifts are inert.
					lastTapValid = false; // two fingers: not a double tap
					const bool wasJoystick = mode == Mode::joystick;
					const bool wasGrabbing = mode == Mode::grabbing;
					const bool wasDragging = mode == Mode::dragging;
					clearFloating();
					if (mode == Mode::pressed && !carryingAtDown && !dropSentThisTouch)
						release(buttonleft, handx, handy);
					else if (mode == Mode::grabbing) {
						// second finger cancels the grab WITHOUT
						// dropping (c2-android70: pinch first/last
						// touch triggers nothing else): release the
						// button state only, keep whatever the Hand
						// picked up, arm no deferred drop
						release(buttonright, handx, handy);
						pendingDropUntil = 0;
					}
					mode = Mode::twofinger;
					finger2 = id;
					x1 = lastx;
					y1 = lasty;
					x2 = x;
					y2 = y;
					pinchdist = pinchdist0 = std::hypot(x2 - x1, y2 - y1);
					midx = midx0 = (x1 + x2) / 2;
					midy = midy0 = (y1 + y2) / 2;
					pinchtime = now;
					rightpressed = false;
					pinchEngaged = false;
					pinchCandidateSince = 0;
					pinchMoved1 = pinchMoved2 = false;
					// a second finger during a floating-pad pan
					// cancels the pan; it must not become a
					// two-finger-tap right click/drop on lift
					// a swipe (dragging) or a long-hold drop already
					// used this touch: a second finger must not turn
					// its lift into a two-finger-tap pickup/drop
					// (c2-android72 audit)
					twofingermoved = wasJoystick || wasGrabbing || wasDragging || dropSentThisTouch;
					move(handx, handy);
				} else if (mode != Mode::idle && id != finger && id != finger2) {
					// a third (or re-grip) finger: tracked only so
					// the gesture stays inert until every finger
					// lifts -- untracked, its lift left the mode
					// idle with a finger still down, and a fourth
					// finger could tap-click under it (android72)
					if (extraCount < 8)
						extraIds[extraCount++] = id;
				}
				break;
			case Finger::motion:
				if (mode == Mode::ui && id == finger) {
					// Long-press excursion latch: wandering past the
					// slop and coming back is still a drag, never a
					// still hold, however still the finger is at
					// the long-press threshold.
					uiMaxExcursion = std::max(uiMaxExcursion,
						std::hypot(x - startx, y - starty));
					// Touch-drag scrolls kit content (c2-android17):
					// ImGui only scrolls via scrollbar/wheel, and the
					// scrollbar alone was unusable by finger. Past
					// the slop, if the caller allows it for this
					// start point/direction, the click is cancelled
					// (left up) and finger deltas scroll instead.
					if (!uiScrollDecided && !uiRightSent &&
						std::hypot(x - startx, y - starty) > kSlop) {
						uiScrollDecided = true;
						if (uiScrollAllowed && uiScrollAllowed(startx, starty, x - startx, y - starty)) {
							uiScrolling = true;
							cancelUiLeft(); // cancel the click, parked offscreen
							imgui(5, x, y, x - startx, y - starty);
						}
					} else if (uiScrolling) {
						imgui(5, x, y, x - lastx, y - lasty);
					}
					imgui(0, x, y, x - lastx, y - lasty);
					lastx = x;
					lasty = y;
				} else if (mode == Mode::joystick && id == finger) {
					// floating pad owns this drag: publish the
					// thumb place for C2ToolBar's pan; the Hand
					// does not move and nothing clicks
					lastx = x;
					lasty = y;
					publishFloating(x, y);
					imgui(0, handx, handy);
				} else if (mode == Mode::pending && floatingCandidate && id == finger) {
					lastx = x;
					lasty = y;
					if (std::hypot(x - startx, y - starty) > kSlop) {
						// left-side drag: the pad jumps to where
						// the thumb landed and pans from there
						mode = Mode::joystick;
						floatingEngaged = true;
						publishFloating(x, y);
						lastTapValid = false;
					}
					// under the slop the Hand does not drift
					// with the thumb, so a tap/long hold that
					// follows is exactly as before
					imgui(0, handx, handy);
				} else if ((mode == Mode::pending || mode == Mode::pressed || mode == Mode::grabbing || mode == Mode::dragging) && id == finger) {
					const float dx = x - lastx, dy = y - lasty;
					lastx = x;
					lasty = y;
					// virtual mouse (c2-android42): the swipe delta
					// moves the Hand itself from wherever it is;
					// the joystick, not the swipe, pans the camera
					handx += dx;
					handy += dy;
					clampHand();
					imgui(0, handx, handy, dx, dy);
					if ((mode == Mode::pending || mode == Mode::pressed) && std::hypot(x - startx, y - starty) > kSlop) {
						if (mode == Mode::pressed && !carryingAtDown && !dropSentThisTouch)
							release(buttonleft, handx, handy); // the press was a swipe after all
						mode = Mode::dragging;
						if (onSwipeDrag)
							onSwipeDrag(); // follow must not snap the Hand back
					}
					// while grabbing the motion carries the
					// right-button state and the carried thing
					// follows the Hand (PointerAgent tick); a plain
					// swipe has no button and no pan
					move(handx, handy, mode == Mode::pressed ? buttonleft :
						mode == Mode::grabbing ? buttonright : 0);
				} else if (mode == Mode::uipinch && (id == finger || id == finger2)) {
					if (id == finger) { x1 = x; y1 = y; } else { x2 = x; y2 = y; }
					const float dist = std::hypot(x2 - x1, y2 - y1);
					const float nmidx = (x1 + x2) / 2, nmidy = (y1 + y2) / 2;
					const float ratio = pinchdist > 1 ? dist / pinchdist : 1.0f;
					if (onUiPinch)
						onUiPinch(ratio, nmidx - midx, nmidy - midy, nmidx, nmidy);
					pinchdist = dist; midx = nmidx; midy = nmidy;
					lastx = midx; lasty = midy;
					imgui(0, midx, midy);
				} else if (mode == Mode::twofinger && (id == finger || id == finger2)) {
					if (id == finger) {
						if (std::hypot(x - x1, y - y1) > 1) pinchMoved1 = true;
						x1 = x;
						y1 = y;
					} else {
						if (std::hypot(x - x2, y - y2) > 1) pinchMoved2 = true;
						x2 = x;
						y2 = y;
					}
					const float dist = std::hypot(x2 - x1, y2 - y1);
					const float nmidx = (x1 + x2) / 2, nmidy = (y1 + y2) / 2;
					if (pinchdist0 <= 1 && dist > 8) {
						// fingers landed on top of each other: adopt
						// the first real spread as the baseline, or
						// the whole pinch is dead (android72)
						pinchdist0 = dist;
						pinchdist = dist;
					}
					if (!twofingermoved && (std::hypot(nmidx - midx0, nmidy - midy0) > kSlop ||
						(pinchdist0 > 1 && std::fabs(dist / pinchdist0 - 1) > kPinchTapRatio))) {
						// no longer a tap: a drag and/or pinch (zoom)
						twofingermoved = true;
						if (rightpressed) {
							release(buttonright, handx, handy);
							rightpressed = false;
						}
					}
					// Smooth pinch zoom (c2-android70): engage once
					// the spread has changed ~2% from touch-down
					// (so a two-finger tap's jitter never zooms),
					// emitting the whole accumulated ratio then;
					// after that every motion emits its exact
					// incremental ratio, anchored at the current
					// midpoint -- 1:1 with the fingers, no steps.
					// Midpoint movement alone still does not pan
					// (joystick pad pans, c2-android12).
					if (pinchdist0 > 1 && dist > 1) {
						const bool spreadChanged = std::fabs(dist / pinchdist0 - 1) > 0.02f;
						if (!pinchEngaged && spreadChanged &&
								((pinchMoved1 && pinchMoved2) ||
								 (pinchCandidateSince && now - pinchCandidateSince >= 50))) {
							pinchEngaged = true;
							twofingermoved = true;
							push(eventpinch, nmidx, nmidy, 0, 0, 0, dist / pinchdist0);
						} else if (!pinchEngaged && spreadChanged && !pinchCandidateSince) {
							pinchCandidateSince = now;
						} else if (!pinchEngaged && !spreadChanged) {
							pinchCandidateSince = 0; // was a drag, spread restored
						} else if (pinchEngaged && pinchdist > 1 && dist != pinchdist) {
							push(eventpinch, nmidx, nmidy, 0, 0, 0, dist / pinchdist);
						}
					}
					if (rightpressed && !twofingermoved) {
						move(handx, handy, buttonright);
					}
					if (dist > 1)
						pinchdist = dist; // keep last valid baseline
					midx = nmidx;
					midy = nmidy;
					lastx = midx;
					lasty = midy;
				}
				break;
			case Finger::up:
			case Finger::canceled: {
				const bool canceled = type == Finger::canceled;
				bool wasExtra = false;
				for (int i = 0; i < extraCount; i++)
					if (extraIds[i] == id) {
						extraIds[i] = extraIds[--extraCount];
						wasExtra = true;
						break;
					}
				if (wasExtra) {
					if (mode == Mode::ignore && finger == -1 && extraCount == 0)
						mode = Mode::idle;
					break;
				}
				if (mode == Mode::uipinch && (id == finger || id == finger2)) {
					lastTapValid = false;
					finger = id == finger ? finger2 : finger;
					mode = Mode::ignore; // remaining finger inert till lift
				} else if (mode == Mode::ui && id == finger) {
					if (canceled) {
						// system cancel is not a release on the
						// widget: park MousePos before the left up
						// so nothing activates, and arm no double tap
						if (!uiRightSent && !uiScrolling)
							cancelUiLeft();
						else
							imgui(0, kParkedMousePos, kParkedMousePos);
						lastTapValid = false;
					} else {
						imgui(0, x, y);
						if (!uiRightSent && !uiScrolling)
							imgui(2, x, y, 0, 0, thisDouble ? 2 : 1);
						if (uiRightSent || uiScrolling)
							lastTapValid = false; // a long-press/scroll is not a tap
						else
							recordTap(x, y);
					}
					uiScrolling = false;
					mode = Mode::idle;
				} else if (mode == Mode::twofinger && (id == finger || id == finger2)) {
					if (rightpressed) {
						pendingDropUntil = 0; // this press decides, no deferred drop after it
						move(handx, handy, buttonright);
						release(buttonright, handx, handy);
						rightpressed = false;
					} else if (!canceled && !pinchEngaged && pinchdist0 > 1 && pinchdist > 1 &&
							std::fabs(pinchdist / pinchdist0 - 1) > 0.02f) {
						// a quick/small pinch that never engaged (one
						// finger still, lift inside the proof window):
						// it is a zoom, never a two-finger-tap
						// pickup/drop (c2-android72 audit)
						push(eventpinch, midx, midy, 0, 0, 0, pinchdist / pinchdist0);
					} else if (!canceled && !twofingermoved && now - pinchtime < kTwoFingerTapMs && stillTap()) {
						// a very quick two-finger tap: the press never
						// landed, click at the Hand now. It is the
						// player's own pickup/drop, so a deferred
						// drop armed by the grab this gesture ended
						// must not add a second right press after it.
						pendingDropUntil = 0;
						// a finger on a creature: select+follow
						// only, no pickup/drop (c2-android70)
						if (!(onWorldCreatureTouch &&
								(onWorldCreatureTouch(x1, y1) || onWorldCreatureTouch(x2, y2)))) {
							move(handx, handy);
							press(buttonright, handx, handy);
							release(buttonright, handx, handy);
						}
					}
					// the finger still down does nothing until it lifts
					finger = id == finger ? finger2 : finger;
					mode = Mode::ignore;
				} else if (mode == Mode::joystick && id == finger) {
					// floating-pad release/cancel: pad returns
					// home, no click, no carrying drop, Hand
					// untouched
					clearFloating();
					lastx = x;
					lasty = y;
					imgui(0, handx, handy);
					lastTapValid = false;
					mode = Mode::idle;
				} else if (mode == Mode::pending && floatingCandidate && id == finger &&
					std::hypot(x - startx, y - starty) > kSlop) {
					// left drag whose movement arrived only in
					// the lift coordinates (coalesced motion):
					// it was a joystick drag, not a tap -- no
					// click/drop and the Hand does not jump
					clearFloating();
					lastx = x;
					lasty = y;
					imgui(0, handx, handy);
					lastTapValid = false;
					mode = Mode::idle;
				} else if (id == finger) {
					// final finger delta moves the Hand too, so a
					// quick swipe's last step is not lost; a tap's
					// tiny drift is mouse drift, click at the Hand
					const float finaldx = x - lastx, finaldy = y - lasty;
					if ((mode == Mode::pending && !floatingCandidate) || mode == Mode::pressed ||
						mode == Mode::grabbing || mode == Mode::dragging) {
						handx += finaldx;
						handy += finaldy;
						clampHand();
						lastx = x;
						lasty = y;
					}
					imgui(0, handx, handy); // ImGui's mouse ends at the Hand
					// Swipe lift never clicks (c2-android43): the
					// motion handler turns a touch into a drag past
					// the slop, but a fast swipe's movement can
					// arrive mostly in the lift coordinates (motion
					// coalesced), leaving the touch pending/pressed
					// -- lift then sent the tap click (or the
					// carrying drop) at the Hand's new place, on
					// whatever James had just swiped it to. Total
					// displacement past the slop at lift is a swipe:
					// register the Hand's final place, cancel a
					// press already sent, send no click and no drop.
					if ((mode == Mode::pending || mode == Mode::pressed) &&
						std::hypot(x - startx, y - starty) > kSlop) {
						if (mode == Mode::pressed && !carryingAtDown && !dropSentThisTouch) {
							move(handx, handy, buttonleft);
							release(buttonleft, handx, handy);
						} else {
							move(handx, handy);
						}
						if (onSwipeDrag)
							onSwipeDrag(); // follow must not snap the Hand back
						lastTapValid = false;
					} else if (!canceled && (mode == Mode::pending || mode == Mode::pressed) &&
						!dropSentThisTouch &&
						(carryingAtDown || (handCarrying && handCarrying())) &&
						onWorldTap && onWorldTap(x, y, thisDouble)) {
						// tap on a creature while carrying: select+
						// follow only, no drop (c2-android70 rule,
						// tap was the inconsistent path, android72)
						if (mode == Mode::pressed && !carryingAtDown) {
							move(handx, handy, buttonleft);
							release(buttonleft, handx, handy);
						}
						recordTap(x, y);
					} else if (!canceled && (mode == Mode::pending || mode == Mode::pressed) &&
						!dropSentThisTouch &&
						(carryingAtDown || (handCarrying && handCarrying()))) {
						// Tap while carrying drops (c2-android27),
						// including carrying that only appeared
						// during this tap (pickup script landing
						// late). A left press that already landed
						// is released first.
						if (mode == Mode::pressed && !carryingAtDown) {
							move(handx, handy, buttonleft);
							release(buttonleft, handx, handy);
						}
						move(handx, handy);
						press(buttonright, handx, handy); // drop (script 5)
						release(buttonright, handx, handy);
						lastTapValid = false;
					} else if (!canceled && mode == Mode::pending && dropSentThisTouch) {
						// still long hold already dropped it; lift
						// sends nothing more (no tap click)
						lastTapValid = false;
					} else if (!canceled && mode == Mode::pending) {
						// Genuine tap on release only (touch-down
						// alone never clicks). A finger tap directly
						// on a creature selects that creature
						// wherever the Hand is (c2-android51) and is
						// consumed; anywhere else the tap clicks at
						// the Hand as before.
						if (!(onWorldTap && onWorldTap(x, y, thisDouble))) {
							move(handx, handy);
							press(buttonleft, handx, handy, thisDouble ? 2 : 1);
							release(buttonleft, handx, handy);
						}
						recordTap(x, y);
					} else if (mode == Mode::pressed) {
						if (!carryingAtDown && !dropSentThisTouch) {
							move(handx, handy, buttonleft);
							release(buttonleft, handx, handy);
						}
						recordTap(x, y);
					} else if (mode == Mode::grabbing) {
						endGrab(handx, handy, now); // lift drops it at the Hand
						lastTapValid = false;
					} else {
						// a drag is not a tap: no click on lift, but
						// the final segment still moves the Hand
						if (mode == Mode::dragging && (finaldx != 0 || finaldy != 0))
							move(handx, handy);
						lastTapValid = false;
					}
					clearFloating();
					if (mode == Mode::ignore && extraCount > 0)
						finger = -1; // extras still down: stay inert
					else
						mode = Mode::idle;
				}
				break;
			}
		}
	}

  private:
	int64_t finger = 0, finger2 = 0;
	float startx = 0, starty = 0, lastx = 0, lasty = 0;
	uint64_t starttime = 0;
	uint64_t grabtime = 0;
	bool grabchecked = false; // long-hold grab decided for this touch
	bool carryingAtDown = false; // Hand was carrying at touch-down: tap drops
	bool dropSentThisTouch = false; // long-hold drop already sent this touch
	uint64_t pendingDropUntil = 0; // deferred drop deadline after a grab lift
	float pendingDropX = 0, pendingDropY = 0;
	bool uiRightSent = false; // long-press right click sent for this UI touch
	bool uiScrolling = false; // this UI touch became a content scroll-drag
	bool uiScrollDecided = false; // scroll-drag decided for this UI touch
	float uiMaxExcursion = 0; // farthest this UI touch strayed from its start (long-press latch)
	bool thisDouble = false; // this touch is the second tap of a double tap
	bool lastTapValid = false;
	uint64_t lastTapTime = 0; // first tap's finger-down time
	float lastTapX = 0, lastTapY = 0;
	// A completed tap arms double-tap detection; a completed double
	// tap disarms it, so a third tap starts a new pair.
	void recordTap(float x, float y) {
		if (thisDouble) {
			lastTapValid = false;
			thisDouble = false;
		} else {
			lastTapValid = true;
			lastTapTime = starttime;
			lastTapX = x;
			lastTapY = y;
		}
	}
	float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	float pinchdist = 0, pinchdist0 = 0, midx0 = 0, midy0 = 0, midx = 0, midy = 0;
	uint64_t pinchtime = 0;
	bool rightpressed = false; // two-finger right press has landed
	bool twofingermoved = false; // two fingers are dragging/pinching, not tapping
	bool pinchEngaged = false; // world pinch passed its engagement threshold (c2-android70)
	uint64_t pinchCandidateSince = 0; // spread crossed threshold, awaiting proof it is not a two-finger drag
	bool pinchMoved1 = false, pinchMoved2 = false; // each finger has moved since two-finger start
	int64_t extraIds[8] = {}; // third/re-grip fingers, tracked to lift only
	int extraCount = 0;

	// Publish/clear the floating pad for C2ToolBar's drawing
	// and panning. Clearing returns the pad to its home
	// location above the kit bar.
	void publishFloating(float fx, float fy) {
		FloatingJoystickState& s = floatingJoystickState();
		s.active = floatingEngaged;
		s.centreX = floatingCentreX;
		s.centreY = floatingCentreY;
		s.fingerX = fx;
		s.fingerY = fy;
	}
	void clearFloating() {
		floatingCandidate = false;
		floatingEngaged = false;
		floatingJoystickState().active = false;
	}
	void clampHand() {
		if (displayW > 0) {
			if (handx < 0) handx = 0;
			if (handx > displayW - 1) handx = displayW - 1;
		}
		if (displayH > 0) {
			if (handy < 0) handy = 0;
			if (handy > displayH - 1) handy = displayH - 1;
		}
	}
	// World touch-down: take the Hand's real screen place from
	// the caller (follow/pan/zoom may have moved it); without a
	// caller answer keep the last known place, and the very
	// first touch starts at the finger.
	void syncHand(float fx, float fy) {
		float hx = 0, hy = 0;
		if (handScreenPos && handScreenPos(hx, hy)) {
			handx = hx;
			handy = hy;
			handKnown = true;
		} else if (!handKnown) {
			handx = fx;
			handy = fy;
			handKnown = true;
		}
		clampHand();
	}
	// End a grab at this place: right-button up, then -- only if the
	// Hand is actually carrying (or the pickup script may not have
	// run yet, just after the grab) -- a second right press, which
	// is the engine's drop (script 5). A grab that picked up nothing
	// ends with just the up, so it cannot pick up whatever the drag
	// happened to end over.
	void endGrab(float x, float y, uint64_t now) {
		move(x, y, buttonright);
		release(buttonright, x, y);
		if (handCarrying && handCarrying()) {
			press(buttonright, x, y); // drop (script 5)
			release(buttonright, x, y);
		} else {
			// Pickup script may not have run yet (it is queued):
			// if carrying appears within the window, tick() drops
			// it at this point instead of leaving it in hand.
			pendingDropUntil = now + 1500;
			pendingDropX = x;
			pendingDropY = y;
		}
	}
	bool stillTap() const {
		return std::hypot(midx - midx0, midy - midy0) < kSlop &&
			pinchdist0 > 1 && std::fabs(pinchdist / pinchdist0 - 1) <= 0.02f; // past 2% it was a pinch (above)
	}
	void push(eventtype type, float x, float y, unsigned int button = 0, int xrel = 0, int yrel = 0, float pinch = 1, int clicks = 1) {
		BackendEvent e{};
		e.window_id = window_id;
		e.type = type;
		e.x = x;
		e.y = y - yoffset;
		e.button = button;
		e.xrel = xrel;
		e.yrel = yrel;
		e.pinch = pinch;
		e.clicks = clicks;
		queue.push_back(e);
	}
	void move(float x, float y, unsigned int button = 0) {
		push(eventmousemove, x, y, button);
	}
	void press(unsigned int button, float x, float y, int clicks = 1) {
		push(eventmousebuttondown, x, y, button, 0, 0, 1, clicks);
	}
	void release(unsigned int button, float x, float y) {
		push(eventmousebuttonup, x, y, button);
	}
	// Cancel the interface left press without activating the
	// widget under the finger: park MousePos offscreen, then
	// release there. (SDLBackend queues the parked position
	// ahead of the button event and holds it until ImGui has
	// processed the release; a plain release at the finger
	// place is a click on that widget.)
	void cancelUiLeft() {
		imgui(0, kParkedMousePos, kParkedMousePos);
		imgui(2, kParkedMousePos, kParkedMousePos);
	}
	void imgui(int what, float x, float y, float xrel = 0, float yrel = 0, int clicks = 1) {
		if (toImGui)
			toImGui(what, x, y, xrel, yrel, clicks);
	}
};

// Double-tap delivery to ImGui (c2-android3): James's log showed
// "double tap detected" 27 times and no double-click action. The
// translator detects the double tap on the second finger-down, but
// ImGui re-derives it from queued mouse events, and its input
// trickling spreads one tap over several frames (pos, down, the SDL
// backend's global-state release, pos, up -- a touchscreen button
// after a pos event is held to the next frame), so on a busy frame
// rate the second click can land outside ImGui's double-click
// window even though the taps were quick. The translator already
// knows: arm this on detection, and the backend marks the next
// ImGui left-click frame as a double click (MouseClickedCount=2),
// which is exactly what IsMouseDoubleClicked reads in the kits.
struct DoubleTapDelivery {
	bool pending = false;
	float x = 0, y = 0;
	uint64_t armed = 0;
	std::string window; // interface window the double tap was on
	static constexpr uint64_t kExpireMs = 700;
	static constexpr float kMaxDist = 56;
	void arm(float ax, float ay, uint64_t now, const std::string& win = "") {
		pending = true;
		x = ax;
		y = ay;
		armed = now;
		window = win;
	}
	// 1: force this clicked frame to a double click. -1: expired
	// undelivered (log it). -2: a click arrived but somewhere else
	// (different window / far away) -- never leak a world double
	// tap into an unrelated later interface click (James's log:
	// world 301,209 delivered to MainMenuBar 40,70 two seconds
	// later). 0: keep waiting.
	int apply(bool imguiClicked, uint64_t now, float cx = 0, float cy = 0,
		const std::string& clickWindow = "") {
		if (!pending)
			return 0;
		if (now - armed > kExpireMs) {
			pending = false;
			return -1;
		}
		if (!imguiClicked)
			return 0;
		pending = false;
		// same window, or a child of it (c2-android5: James's log
		// armed on "Hatchery" but the click frame hovered its
		// child "Hatchery/nursery_..." at the same spot and was
		// rejected as unrelated)
		auto sameFamily = [](const std::string& a, const std::string& b) {
			if (a == b) return true;
			if (a.size() < b.size())
				return b.compare(0, a.size(), a) == 0 && b[a.size()] == '/';
			return a.compare(0, b.size(), b) == 0 && a[b.size()] == '/';
		};
		if ((!window.empty() && !sameFamily(window, clickWindow)) ||
			std::hypot(cx - x, cy - y) > kMaxDist)
			return -2;
		return 1;
	}
};

// Quit gate (android8): Zeetures saves C1/C2 worlds on quit, but Exodus
// (version 3) worlds cannot be saved at all -- WorldSave is the C1/C2
// format and CAOS SAVE/LOAD are stubs -- so an in-game quit there would
// silently throw the world away. On Android, a quit request in a
// version-3 game is held here until the player confirms in a dialog
// that says so plainly; C1/C2 quits (which save) go straight through.
struct QuitGate {
	bool pending = false; // waiting on the player's answer
	bool confirmed = false; // quit may go through (saved, or quit anyway)
	std::string saveError; // why the Tier A save failed (dialog text)

	// A quit was requested. True: quit now. False: held, ask first.
	// (android14: Engine saves Exodus creatures first and only holds
	// the quit here when that save failed.)
	bool requestQuit(int version) {
		if (version < 3 || confirmed)
			return true;
		pending = true;
		return false;
	}
	void holdForSaveFailure(const std::string& error) {
		saveError = error;
		pending = true;
	}
	void stay() { pending = false; saveError.clear(); }
	void confirm() {
		pending = false;
		confirmed = true;
	}
	// The backend draws the warning exactly while this is true. Keeping
	// the predicate here lets host tests pin pending -> dialog drawn
	// without an ImGui frame.
	bool dialogVisible() const { return pending; }
};

// Android system quit (SDL_EVENT_QUIT from back/recents/system) must go
// through the same gate as every other quit. The event watcher only
// records it; the backend loop routes it into engine.done and keeps
// running, so Engine::tick can hold an Exodus quit and the warning can
// be drawn. (android9 broke out of the loop on the watcher flag before
// the dialog draw, so a system quit exited with no warning.)
inline bool routeSystemQuit(bool& systemQuit, bool& done) {
	if (!systemQuit)
		return false;
	systemQuit = false;
	done = true;
	return true;
}

// CAOS SAVE in a version-3 game (android14) writes the Tier A
// creature save. The request also completes at the next world tick
// (SaveStub below) so a save-then-leave script sequence proceeds. Leaving the request
// pending forever (the old world.saving flag was set and never
// cleared) breaks any script sequence that saves and then goes on --
// Docking Station's quit confirmation is exactly that shape. So a
// save request completes as a no-op at the start of the next world
// tick; nothing is written and nothing pretends otherwise.
struct SaveStub {
	bool pending = false;
	void request() { pending = true; }
	// True once, at the tick that completes the request.
	bool completeAtTick() {
		if (!pending)
			return false;
		pending = false;
		return true;
	}
};

// CAOS LOAD (android13): in c2e, LOAD worldname leaves the current
// world at the start of the next tick -- LOAD "menu" returns to the
// world switcher, LOAD <name> switches worlds. The documented quit
// sequence is SAVE then LOAD menu (or SAVE then QUIT) in an INST.
// James's android12 log proved Docking Station's quit dialogue is
// exactly SAVE -> LOAD -> KILL self, with no QUIT anywhere: both
// stubs did nothing, the dialogue killed itself, and the world kept
// running ("game quit system does nothing"). This app runs one
// world, so leaving it is exiting to the setup screen: in a
// version-3 game any LOAD is a leave-world request and routes
// through world.quitting -> engine.done -> the Exodus warning gate,
// whatever the worldname. C1/C2 keep the old stub exactly (their
// world switching/saving is Zeetures' own). When Exodus saving
// (Tier A) lands, the save plugs into that same gate/exit path --
// the SAVE that precedes LOAD in the dialogue is its trigger point.
inline bool caosLoadLeavesWorld(int version, const char* /*worldname*/) {
	return version >= 3;
}

// Unselect (android18): James: "Need a way to unselect a selected
// norn". C3/DS selection is script-driven (creature click scripts set
// CAOS NORN; PointerAgent only selects by click in C1/C2) and nothing
// in the engine or the DS scripts clears it -- a left click on empty
// ground only queues Pointer Clicked Background (script 116) on the
// Hand. So on Android that background tap also clears the selection
// (World::selectCreature(nullptr), which notifies scripts with the
// selected-creature-changed script 120, exactly as a script setting
// NORN to null would); script 116 still fires. Tapping the selected
// creature again is NOT the toggle: that tap is tickle/slap
// (praise/punish), and double tap / long-hold grab / two-finger
// right keep their meanings. C1/C2 keep their selection exactly
// (their kits expect a selected creature).
inline bool unselectOnBackgroundTap(int version, bool hasSelection) {
	return version >= 3 && hasSelection;
}

// Camera follow release (android19): James deselected the Norn
// (android18 works) but still could not pan away -- the view kept
// forcing it to stay in view. Selection and camera tracking are
// separate state: DS scripts TRCK the selected creature (CAOS TRCK
// sets Camera::trackedagent), Camera::tick() re-centres on it every
// tick, and nothing cleared it on unselect. Worse, the middle-drag
// pan (two-finger drag) only broke tracking in C1/C2, so in Exodus
// each pan move was snapped back next tick. Fixes, Android v3:
// unselecting releases tracking of that creature, and a user pan
// breaks tracking outright (the C1/C2 rule). Selecting still
// follows/centres exactly as the scripts intend; re-select to
// resume following. C1/C2 behaviour is unchanged (pan already
// broke tracking there; selection is never cleared by tap).
inline bool releaseTrackingOnUnselect(int version, bool trackedIsPreviouslySelected) {
	return version >= 3 && trackedIsPreviouslySelected;
}
inline bool panBreaksCameraTracking(int version, bool hasTrackedAgent, bool moved) {
	return version >= 3 && hasTrackedAgent && moved;
}

// NO SCRIPT log cap (android13): James's log was 1168 lines, nearly
// all "message ... NO SCRIPT (dropped)" -- deduped per
// classifier+event, but a docked world has that many classifiers.
// Show the first few (they can still name a missing script), then
// count silently and say once that the rest are suppressed.
struct NoScriptLogCap {
	int shown = 0;
	int suppressed = 0;
	static constexpr int kMaxShown = 20;
	// True: log this one. False: count it only.
	bool shouldLog() {
		if (shown < kMaxShown) {
			shown++;
			return true;
		}
		suppressed++;
		return false;
	}
	// True exactly once, when suppression starts (log a summary then).
	bool suppressionStarted() const { return suppressed == 1; }
};

// (c2-android5: the top-right keyboard icon is gone -- Android
// raises its keyboard by itself for text fields, James confirmed;
// the quit/power icon went in c2-android2. No overlay icons remain.)
// Android back button (c2-android7): Android-centric semantics --
// close the topmost thing first (menu/combo/dialog popup, then the
// on-screen keyboard, then the topmost kit), and only when nothing
// is open does Back save and exit to the Play screen.
enum class BackAction { closePopup, dismissKeyboard, closeKit, closeEyeView, quit };
inline BackAction androidBackAction(bool popupOpen, bool textInput, bool kitOpen,
	bool eyeViewOpen = false) {
	if (popupOpen)
		return BackAction::closePopup;
	if (textInput)
		return BackAction::dismissKeyboard;
	if (kitOpen)
		return BackAction::closeKit;
	// Eye View floats over the world under the kits: Back
	// closes it before it ever means quit.
	if (eyeViewOpen)
		return BackAction::closeEyeView;
	return BackAction::quit;
}

struct IconRect { float x, y, w, h; };
// c2-android49 (James): the hamburger menu button is gone (kits
// live on the kit bar, Preferences behind the top-left settings
// gear, TouchControls.h settingsOverlayRect); the toolbar stays
// collapsed on Android -- height 0, world gets the full height.
inline int collapsedToolbarHeight() { return 0; }

