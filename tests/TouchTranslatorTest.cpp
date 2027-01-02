// Host test for the Android touch translator (the real state machine in
// zeetures-src/src/sdlbackend/TouchTranslator.h): finger sequences in,
// synthesized mouse events out. James's scheme (android5): one finger
// moves the cursor, tap left-clicks, two-finger tap right-clicks,
// joystick pans (back c2-android49), two-finger tap right-clicks,
// pinch zooms where applicable. Build:
//   g++ -std=c++17 -I zeetures-src/src tests/TouchTranslatorTest.cpp -o /tmp/touchtest
#include "sdlbackend/TouchTranslator.h"
#include "sdlbackend/MenuGeometry.h"
#include "sdlbackend/CameraClamp.h"
#include "sdlbackend/TouchControls.h"
#include "sdlbackend/ZLog.h"
#include "openc2e/ExodusSaveFormat.h"
#include "openc2e/CalendarDay.h"
#include "common/UiPinch.h"
#include <chrono>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static int failures = 0, checks = 0;
static void check(bool ok, const char* what) {
	checks++;
	if (!ok) {
		failures++;
		std::printf("FAIL: %s\n", what);
	}
}

using Finger = TouchTranslator::Finger;
struct Rig {
	TouchTranslator t;
	std::vector<std::string> imgui;
	struct ImEv { int what; float x, y; int clicks; };
	std::vector<ImEv> imguiEv;
	Rig() {
		t.overInterface = [](float x, float y) { return x > 900 && y < 100; }; // fake kit corner
		t.toImGui = [this](int what, float x, float y, float, float, int clicks) {
			imgui.push_back(what == 1 ? "down" : what == 2 ? "up" : what == 3 ? "rdown" : what == 4 ? "rup" : what == 5 ? "scroll" : "motion");
			imguiEv.push_back({what, x, y, clicks});
		};
	}
	std::vector<BackendEvent> drain() {
		std::vector<BackendEvent> out(t.queue.begin(), t.queue.end());
		t.queue.clear();
		return out;
	}
};
static bool is(const BackendEvent& e, eventtype type, unsigned int button = 0) {
	return e.type == type && e.button == button;
}
static bool anyButton(const std::vector<BackendEvent>& ev, unsigned int button) {
	for (auto& e : ev)
		if (e.button & button)
			return true;
	return false;
}

int main() {
	// tap (c2-android44): touch-down alone never clicks -- no press
	// while the finger is down, however long before the long-hold
	// threshold; a genuine tap clicks on release only
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 200, 0);
		auto ev = r.drain();
		check(ev.size() == 1 && is(ev[0], eventmousemove), "finger down moves hand only");
		r.t.tick(100);
		check(r.drain().empty(), "touch-down alone: no press at 100ms (no touch action)");
		r.t.tick(300);
		check(r.drain().empty(), "touch-down alone: still no press before long-hold threshold");
		r.t.handle(Finger::up, 1, 100, 200, 320);
		ev = r.drain();
		check(ev.size() == 3 && is(ev[0], eventmousemove) && ev[0].x == 100 && ev[0].y == 200 &&
				is(ev[1], eventmousebuttondown, buttonleft) && ev[1].x == 100 && ev[1].y == 200 &&
				is(ev[2], eventmousebuttonup, buttonleft),
			"genuine tap clicks at the hand on release only");
		check(r.t.mode == TouchTranslator::Mode::idle, "idle after tap");
	}
	// finger tap on a creature (c2-android51): selects wherever
	// the Hand is and is consumed (no Hand click elsewhere);
	// double tap reports double; tap elsewhere clicks at Hand
	{
		Rig r;
		r.t.handScreenPos = [](float& x, float& y) { x = 100; y = 100; return true; };
		int taps = 0;
		bool sawDouble = false;
		r.t.onWorldTap = [&](float x, float y, bool dbl) {
			taps++;
			sawDouble = dbl;
			return x > 400 && y < 200; // creature under the finger there
		};
		r.t.handle(Finger::down, 1, 500, 100, 0);
		r.drain();
		r.t.handle(Finger::up, 1, 500, 100, 100);
		check(taps == 1 && !sawDouble && r.drain().empty(),
			"finger tap on creature consumed, no Hand click");
		r.t.handle(Finger::down, 1, 504, 104, 300);
		r.drain();
		r.t.handle(Finger::up, 1, 504, 104, 400);
		check(taps == 2 && sawDouble && r.drain().empty(),
			"finger double tap on creature consumed as double");
		r.t.handle(Finger::down, 1, 200, 300, 800);
		r.drain();
		r.t.handle(Finger::up, 1, 200, 300, 900);
		auto ev = r.drain();
		check(taps == 3 && ev.size() == 3 &&
				is(ev[1], eventmousebuttondown, buttonleft) &&
				ev[1].x == 100 && ev[1].y == 100,
			"tap elsewhere still clicks at the Hand");
	}
	// very quick tap: click on lift
	{
		Rig r;
		r.t.handle(Finger::down, 1, 50, 50, 0);
		r.drain();
		r.t.handle(Finger::up, 1, 50, 50, 30);
		auto ev = r.drain();
		check(ev.size() == 3 && is(ev[1], eventmousebuttondown, buttonleft) && is(ev[2], eventmousebuttonup, buttonleft), "quick tap clicks on lift");
	}
	// long hold still (android17): at the grab threshold a right
	// press picks up, with no left touch before it (engine pickup is a right
	// press, PointerAgent script 4); drag carries with right-button
	// motion; lift drops with a second right press (script 5)
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100);
		check(!anyButton(r.drain(), buttonleft), "long hold: no left touch before grab");
		r.t.tick(399);
		check(r.drain().empty(), "no grab before long-hold threshold");
		r.t.tick(400);
		auto ev = r.drain();
		check(ev.size() == 2 && is(ev[0], eventmousemove) &&
				is(ev[1], eventmousebuttondown, buttonright),
			"long hold grabs: hand at finger, right down (pickup), no left touch");
		check(r.t.mode == TouchTranslator::Mode::grabbing, "grabbing mode after long hold");
		carrying = true; // pickup script ran
		r.t.handle(Finger::motion, 1, 220, 180, 600); // drag far past slop
		ev = r.drain();
		check(ev.size() == 1 && is(ev[0], eventmousemove, buttonright) && ev[0].x == 220,
			"grab drag carries: motion with right button held, no cancel");
		r.t.handle(Finger::up, 1, 220, 180, 900);
		ev = r.drain();
		check(ev.size() == 4 && is(ev[0], eventmousemove, buttonright) &&
				is(ev[1], eventmousebuttonup, buttonright) &&
				is(ev[2], eventmousebuttondown, buttonright) &&
				is(ev[3], eventmousebuttonup, buttonright),
			"lift drops: right up, right down (drop), right up");
		check(r.t.mode == TouchTranslator::Mode::idle, "idle after grab drop");
	}
	// swipe before the threshold is a cursor move, never a grab, even
	// if the finger then stays still past the threshold time
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100);
		r.drain();
		r.t.handle(Finger::motion, 1, 160, 100, 200); // past slop: dragging
		r.drain();
		r.t.tick(600);
		check(r.drain().empty(), "swipe then still: no grab");
		r.t.handle(Finger::up, 1, 160, 100, 700);
		check(r.drain().empty(), "swipe lift sends nothing");
	}
	// tap is unchanged: lift before the grab threshold, no right press
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100);
		r.drain();
		r.t.handle(Finger::up, 1, 100, 100, 300);
		auto ev = r.drain();
		check(ev.size() == 3 && is(ev[1], eventmousebuttondown, buttonleft) &&
				is(ev[2], eventmousebuttonup, buttonleft) &&
				!anyButton(ev, buttonright), "tap before threshold: left click on release only");
	}
	// double tap (android17): two quick taps near the same spot, second
	// press marked clicks=2, no delay added to the first tap
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::up, 1, 100, 100, 100);
		auto ev = r.drain();
		check(ev.size() == 4 && ev[2].clicks == 1, "first tap press clicks=1, on release");
		r.t.handle(Finger::down, 1, 108, 104, 300); // within 450ms, near
		r.t.tick(380);
		check(!anyButton(r.drain(), buttonleft), "second tap down: no touch before release");
		r.t.handle(Finger::up, 1, 108, 104, 400);
		ev = r.drain();
		check(ev.size() == 3 && is(ev[1], eventmousebuttondown, buttonleft) && ev[1].clicks == 2,
			"second quick tap press clicks=2 (double click)");
		// third tap starts a new pair
		r.t.handle(Finger::down, 1, 100, 100, 550);
		r.t.handle(Finger::up, 1, 100, 100, 650);
		ev = r.drain();
		check(ev.size() == 4 && ev[2].clicks == 1, "third tap clicks=1 (new pair)");
	}
	// two slow taps are two singles
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::up, 1, 100, 100, 150);
		r.drain();
		r.t.handle(Finger::down, 1, 100, 100, 800); // past double window
		r.t.handle(Finger::up, 1, 100, 100, 900);
		auto ev = r.drain();
		check(ev.size() == 4 && ev[2].clicks == 1, "slow second tap clicks=1");
	}
	// quick taps far apart are two singles
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100);
		r.drain();
		r.t.handle(Finger::up, 1, 100, 100, 150);
		r.drain();
		r.t.handle(Finger::down, 1, 400, 300, 300);
		r.t.handle(Finger::up, 1, 400, 300, 400);
		auto ev = r.drain();
		check(ev.size() == 4 && ev[2].clicks == 1, "far second tap clicks=1");
	}
	// double tap then long hold still grabs; two-finger tap still right
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::up, 1, 100, 100, 50); // quick tap
		r.drain();
		r.t.handle(Finger::down, 1, 100, 100, 200); // second, held
		r.t.tick(600); // grab threshold from second down
		auto ev = r.drain();
		bool grabbed = false;
		for (auto& e : ev)
			if (is(e, eventmousebuttondown, buttonright))
				grabbed = true;
		check(grabbed && r.t.mode == TouchTranslator::Mode::grabbing,
			"held second tap still grabs");
		carrying = true;
		r.t.handle(Finger::up, 1, 100, 100, 900);
		r.drain();
		r.t.handle(Finger::down, 1, 100, 100, 1000);
		r.t.handle(Finger::down, 2, 200, 100, 1050);
		r.t.tick(1200);
		check(!anyButton(r.drain(), buttonright), "two-finger down alone: no right touch");
		r.t.handle(Finger::up, 2, 200, 100, 1250);
		ev = r.drain();
		bool righted = false;
		for (auto& e : ev)
			if (is(e, eventmousebuttondown, buttonright))
				righted = true;
		check(righted, "two-finger tap still right-clicks after double/grab");
	}
	// c2-android2: finger-sized double tap (600ms / 56pt, matching
	// ImGui thresholds) and menu collapse handle geometry
	{
		Rig r;
		int doubles = 0;
		r.t.onDoubleTap = [&](float, float) { doubles++; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::up, 1, 100, 100, 80);
		r.drain();
		r.t.handle(Finger::down, 1, 140, 130, 550); // 550ms, 50pt away
		r.t.handle(Finger::up, 1, 140, 130, 650);
		auto ev = r.drain();
		check(doubles == 1 && ev.size() >= 2 && ev[ev.size()-2].clicks == 2,
			"finger double tap 550ms/50pt is double click");
		check(settingsOverlayRect().w >= 44 && collapsedToolbarHeight() == 0,
			"settings gear touch target, collapsed world full height");
	}
	// c2-android3: double-tap delivery to ImGui. Detection worked
	// (27 in James's log) but ImGui re-deriving it from trickled
	// queued events lost it; the backend now marks the next ImGui
	// click frame as the double click.
	{
		DoubleTapDelivery d;
		check(d.apply(true, 100) == 0, "no double tap armed: nothing forced");
		d.arm(383, 218, 1000, "Hatchery");
		check(d.apply(false, 1050) == 0 && d.pending, "armed double tap waits for the click frame");
		check(d.apply(true, 1400, 390, 220, "Hatchery") == 1 && !d.pending,
			"same-window near click frame is forced double");
		check(d.apply(true, 1450, 390, 220, "Hatchery") == 0, "delivered once only");
		// c2-android4: James's world double tap at 301,209 leaked
		// into MainMenuBar at 40,70 two seconds later. Never again:
		d.arm(301, 209, 3000, "(world)");
		check(d.apply(true, 3100, 40, 70, "MainMenuBar") == -2 && !d.pending,
			"unrelated window/coords click does not receive the double tap");
		d.arm(301, 209, 4000, "Hatchery");
		check(d.apply(true, 4100, 40, 70, "Hatchery") == -2,
			"far click in same window does not receive it either");
		d.arm(100, 100, 5000, "Hatchery");
		check(d.apply(true, 5000 + DoubleTapDelivery::kExpireMs + 1, 100, 100, "Hatchery") == -1,
			"late click past expiry is not forced");
		d.arm(100, 100, 2000);
		check(d.apply(false, 2000 + DoubleTapDelivery::kExpireMs + 1) == -1 && !d.pending,
			"undelivered double tap expires and reports");
	}
	// long hold on empty world: pickup took nothing, so lift must not
	// right-press (that would pick up whatever the drag ended over)
	{
		Rig r;
		r.t.handCarrying = [] { return false; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(400);
		r.drain(); // grab fired, nothing carried
		r.t.handle(Finger::motion, 1, 250, 100, 700);
		r.drain();
		r.t.handle(Finger::up, 1, 250, 100, 1000);
		auto ev = r.drain();
		check(ev.size() == 2 && is(ev[1], eventmousebuttonup, buttonright),
			"empty grab lift: right up only, no accidental pickup");
	}
	// already carrying (c2-android27): tap drops, no left click on
	// the held thing (James's log: repeated left clicks on the
	// carried agent, no way to drop)
	{
		Rig r;
		r.t.handCarrying = [] { return true; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100);
		auto ev = r.drain();
		check(!anyButton(ev, buttonleft), "carrying tap: no left press lands");
		r.t.handle(Finger::up, 1, 100, 100, 200);
		ev = r.drain();
		check(anyButton(ev, buttonright) && !anyButton(ev, buttonleft),
			"carrying tap lift drops: right press only");
	}
	// already carrying: still long hold drops at the threshold
	{
		Rig r;
		r.t.handCarrying = [] { return true; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100);
		r.drain();
		r.t.tick(400);
		auto ev = r.drain();
		check(anyButton(ev, buttonright) && !anyButton(ev, buttonleft),
			"carrying long hold drops: right press, no left");
		r.t.handle(Finger::up, 1, 100, 100, 700);
		check(!anyButton(r.drain(), buttonright),
			"carrying long-hold lift does not drop twice");
	}
	// carrying appears during a tap (pickup script landed late):
	// lift drops instead of left-clicking the held thing
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100); // no press lands (release-only click)
		r.drain();
		carrying = true;
		r.t.handle(Finger::up, 1, 100, 100, 200);
		auto ev = r.drain();
		check(anyButton(ev, buttonright), "late pickup: tap lift drops");
	}
	// grab lift before pickup script ran: deferred drop when
	// carrying appears, at the lift point; empty grab expires
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(400); // grab fires, pickup queued not run
		r.drain();
		r.t.handle(Finger::up, 1, 100, 100, 1000);
		auto ev = r.drain();
		check(!anyButton(ev, buttonright) || ev.size() == 2,
			"grab lift before pickup: no immediate second right press");
		carrying = true; // pickup script ran after lift
		r.t.tick(1100);
		ev = r.drain();
		check(anyButton(ev, buttonright), "deferred drop fires when carrying appears");
		r.t.tick(1200);
		check(r.drain().empty(), "deferred drop fires once");
	}
	{
		Rig r;
		r.t.handCarrying = [] { return false; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(400);
		r.drain();
		r.t.handle(Finger::up, 1, 100, 100, 1000);
		r.drain();
		r.t.tick(3000); // past deferred window, never carried
		check(r.drain().empty(), "empty grab deferred drop expires silently");
	}
	// second finger during a grab cancels it WITHOUT dropping
	// (c2-android70 pinch boundaries), then two-finger takes over
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(400);
		r.drain();
		carrying = true;
		r.t.handle(Finger::motion, 1, 150, 100, 600);
		r.drain();
		r.t.handle(Finger::down, 2, 250, 100, 700);
		auto ev = r.drain();
		check(!anyButton(ev, buttonright) || ev[0].type == eventmousebuttonup,
			"second finger during grab: no drop press");
		bool dropPress = false;
		for (auto& e : ev)
			if (e.type == eventmousebuttondown && (e.button & buttonright)) dropPress = true;
		check(!dropPress, "second finger during grab drops nothing");
		check(r.t.mode == TouchTranslator::Mode::twofinger, "then two-finger mode");
	}
	// one-finger drag: cursor follows, motion only, no pan, no click
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.drain();
		r.t.handle(Finger::motion, 1, 130, 100, 30); // past slop
		auto ev = r.drain();
		check(ev.size() == 1 && is(ev[0], eventmousemove) && ev[0].x == 130, "drag moves cursor, no button");
		check(!anyButton(ev, buttonmiddle), "one-finger drag never pans");
		r.t.handle(Finger::motion, 1, 200, 160, 60);
		ev = r.drain();
		check(ev.size() == 1 && is(ev[0], eventmousemove) && ev[0].x == 200 && ev[0].y == 160, "cursor keeps following finger");
		r.t.handle(Finger::up, 1, 200, 160, 90);
		check(r.drain().empty(), "drag lift sends nothing (no click)");
		check(r.t.mode == TouchTranslator::Mode::idle, "idle after drag");
	}
	// tap down then swipe (c2-android44, James): starting a swipe
	// must not touch whatever is under the Hand -- no press at
	// touch-down, none when the swipe begins, none on lift
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(200); // finger down, not yet moved
		check(!anyButton(r.drain(), buttonleft), "swipe start: touch-down alone sends no touch");
		r.t.handle(Finger::motion, 1, 140, 100, 250);
		auto ev = r.drain();
		check(ev.size() == 1 && is(ev[0], eventmousemove) && !anyButton(ev, buttonleft),
			"swipe moves cursor, no touch action");
		check(!anyButton(ev, buttonmiddle), "swipe drag does not pan");
		r.t.handle(Finger::up, 1, 140, 100, 300);
		check(!anyButton(r.drain(), buttonleft), "swipe lift: no touch");
	}
	// two-finger tap, normal duration: no press while both fingers
	// are down (touch-down alone never clicks); right click on lift
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 50);
		auto ev = r.drain();
		check(ev.size() == 2 && ev[1].x == 100 && is(ev[1], eventmousemove), "second finger: hand stays put (virtual mouse, c2-android42)");
		r.t.tick(200);
		check(r.drain().empty(), "two fingers down alone: no right press");
		r.t.handle(Finger::up, 2, 200, 100, 250);
		ev = r.drain();
		check(ev.size() == 3 && is(ev[1], eventmousebuttondown, buttonright) && ev[1].x == 100 &&
				is(ev[2], eventmousebuttonup, buttonright), "two-finger tap right-clicks at the hand on lift");
		r.t.handle(Finger::motion, 1, 300, 100, 300);
		check(r.drain().empty(), "remaining finger ignored");
		r.t.handle(Finger::up, 1, 300, 100, 350);
		check(r.t.mode == TouchTranslator::Mode::idle, "idle after both lift");
	}
	// very quick two-finger tap: right click on lift
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 20);
		r.drain();
		r.t.handle(Finger::up, 2, 200, 100, 60);
		auto ev = r.drain();
		check(ev.size() == 3 && ev[0].x == 100 && is(ev[1], eventmousebuttondown, buttonright) && is(ev[2], eventmousebuttonup, buttonright), "quick two-finger tap right-clicks at the hand on lift");
	}
	// two-finger drag: no pan (joystick pad pans, c2-android12),
	// no right click
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 10);
		r.drain();
		// both fingers move right 40: midpoint 150 -> 190, past slop
		r.t.handle(Finger::motion, 1, 140, 100, 50);
		r.t.handle(Finger::motion, 2, 240, 100, 55);
		auto ev = r.drain();
		bool panned = false, righted = false;
		for (auto& e : ev) {
			if (is(e, eventmousemove, buttonmiddle))
				panned = true;
			if (e.button & buttonright)
				righted = true;
		}
		check(!panned, "two-finger drag does not pan");
		check(!righted, "two-finger drag is not a right click");
		int total = 0;
		for (int i = 1; i <= 10; i++) {
			r.t.handle(Finger::motion, 1, 140 + i * 0.4f, 100, 55 + i * 16);
			r.t.handle(Finger::motion, 2, 240 + i * 0.4f, 100, 55 + i * 16);
			for (auto& e : r.drain())
				if (e.button & buttonmiddle)
					total += e.xrel;
		}
		check(total == 0, "slow two-finger drag emits no pan");
		r.t.handle(Finger::up, 2, 244, 100, 400);
		check(r.drain().empty(), "two-finger drag lift sends nothing");
	}
	// two-finger drag: no press ever landed (release-only click),
	// drag sends nothing (no pan, no touch)
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 10);
		r.t.tick(110);
		check(!anyButton(r.drain(), buttonright), "two-finger down alone: no right touch");
		r.t.handle(Finger::motion, 1, 160, 100, 200);
		r.t.handle(Finger::motion, 2, 260, 100, 205);
		auto ev = r.drain();
		check(ev.empty(), "two-finger drag: nothing at all, no touch");
		bool panned = false;
		for (auto& e : ev)
			if (is(e, eventmousemove, buttonmiddle))
				panned = true;
		check(!panned, "then does not pan");
	}
	// pinch: smooth continuous zoom (c2-android70), no pan, no click on lift
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 10);
		r.drain();
		r.t.handle(Finger::motion, 2, 300, 100, 100);
		r.t.tick(160); // pinch proof (50ms sustained spread)
		auto ev = r.drain();
		bool zoomed = false, panned = false, righted = false;
		for (auto& e : ev) {
			if (e.type == eventpinch && e.pinch > 1.4f)
				zoomed = true;
			if (is(e, eventmousemove, buttonmiddle))
				panned = true;
			if (e.button & buttonright)
				righted = true;
		}
		check(zoomed, "pinch emits zoom ratio (c2-android70)");
		check(!panned, "pinch does not pan by midpoint");
		check(!righted, "pinch is not a right click");
		r.t.handle(Finger::up, 2, 300, 100, 600);
		check(r.drain().empty(), "pinch lift is not a tap");
	}
	// pinch after fingers held down: no press landed, zoom only, no touch
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 10);
		r.t.tick(110);
		check(!anyButton(r.drain(), buttonright), "pinch start: fingers down alone send no touch");
		r.t.handle(Finger::motion, 2, 300, 100, 200); // spread 100 -> 200
		r.t.tick(260);
		auto ev = r.drain();
		check(ev.size() == 1 && ev[0].type == eventpinch && ev[0].pinch > 1.9f,
			"pinch: one zoom event, no touch");
	}
	// smooth pinch: incremental ratios multiply to the total spread,
	// anchored at the midpoint; tap jitter under 2% never zooms
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 10);
		r.drain();
		r.t.handle(Finger::motion, 2, 201, 100, 30); // 1% jitter
		check(r.drain().empty(), "pinch jitter under threshold: no zoom");
		float total = 1;
		int pinches = 0;
		for (int i = 1; i <= 10; i++) {
			r.t.handle(Finger::motion, 2, 200 + i * 10, 100, 30 + i * 16);
			for (auto& e : r.drain())
				if (e.type == eventpinch) { total *= e.pinch; pinches++; }
		}
		check(pinches >= 5, "smooth pinch: a zoom event per motion");
		check(total > 1.95f && total < 2.05f, "smooth pinch ratios multiply to total spread");
		r.t.handle(Finger::up, 2, 300, 100, 300);
		check(r.drain().empty(), "smooth pinch lift: no tap/right click");
	}
	// pinch boundaries trigger nothing else: grab, then second
	// finger + pinch + lifts = no drop, no click, no select
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(500); // long hold grab
		carrying = true; // pickup script ran
		auto grab = r.drain();
		check(anyButton(grab, buttonright), "pinch boundary setup: long hold grabbed");
		r.t.handle(Finger::down, 2, 200, 100, 510);
		auto second = r.drain();
		int rightPresses = 0;
		for (auto& e : second)
			if (e.type == eventmousebuttondown && (e.button & buttonright)) rightPresses++;
		check(rightPresses == 0, "pinch second finger: no drop press");
		r.t.handle(Finger::motion, 2, 300, 100, 560);
		r.t.tick(620);
		auto pinch = r.drain();
		bool zoomed = false, pressed = false;
		for (auto& e : pinch) {
			if (e.type == eventpinch) zoomed = true;
			if (e.type == eventmousebuttondown) pressed = true;
		}
		check(zoomed && !pressed, "pinch after grab: zoom only, no press");
		r.t.handle(Finger::up, 2, 300, 100, 700);
		r.t.handle(Finger::up, 1, 100, 100, 720);
		check(r.drain().empty(), "pinch lifts: no click/select/drop/touch");
	}
	// finger held on a creature: select+follow only, no grab press
	{
		Rig r;
		int touches = 0;
		r.t.onWorldCreatureTouch = [&](float, float) { touches++; return true; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.drain();
		r.t.tick(500); // long hold threshold
		check(touches == 1, "long hold on creature: creature touch consulted");
		check(r.drain().empty(), "long hold on creature: no grab press");
		r.t.handle(Finger::up, 1, 100, 100, 600);
		check(r.drain().empty(), "long hold on creature lift: no click/drop");
	}
	// two-finger tap on a creature: select+follow only, no right press
	{
		Rig r;
		r.t.onWorldCreatureTouch = [](float x, float) { return x == 100; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 10);
		r.drain();
		r.t.handle(Finger::up, 2, 200, 100, 100);
		check(!anyButton(r.drain(), buttonright),
			"two-finger tap on creature: no pickup/drop press");
	}
	// second finger during a cursor drag: becomes two-finger, no click
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::motion, 1, 160, 100, 30);
		r.drain();
		r.t.handle(Finger::down, 2, 260, 100, 60);
		auto ev = r.drain();
		check(ev.size() == 1 && is(ev[0], eventmousemove) && ev[0].x == 160, "second finger during swipe: hand stays where swipe put it, no click");
		r.t.handle(Finger::up, 2, 260, 100, 600); // 540 ms: too slow for a tap
		check(r.drain().empty(), "slow second-finger lift is not a tap");
	}
	// interface touch: goes to ImGui only, never the world
	{
		Rig r;
		r.t.handle(Finger::down, 1, 950, 50, 0);
		r.t.handle(Finger::motion, 1, 960, 60, 50);
		r.t.handle(Finger::up, 1, 960, 60, 100);
		check(r.drain().empty(), "interface touch sends no world events");
		check(r.imgui.size() == 5 && r.imgui[1] == "down" && r.imgui[4] == "up", "interface touch feeds ImGui press");
	}
	// canceled touch: no press ever landed, nothing to release, no click
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(100);
		r.drain();
		r.t.handle(Finger::canceled, 1, 100, 100, 150);
		auto ev = r.drain();
		check(!anyButton(ev, buttonleft), "cancel sends no touch");
		check(r.t.mode == TouchTranslator::Mode::idle, "idle after cancel");
	}
	// canceled two-finger touch: no press landed, no click
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::down, 2, 200, 100, 10);
		r.t.tick(110);
		r.drain();
		r.t.handle(Finger::canceled, 2, 200, 100, 150);
		auto ev = r.drain();
		check(!anyButton(ev, buttonright), "cancel two-finger sends no touch");
	}
	// window routing (android7): WasActive windows count, Active-only
	// ones do not (Active is reset in NewFrame, before touch is polled);
	// no-input, child, hidden, other-viewport and whole-display windows
	// never swallow a world touch
	{
		using W = TouchWindowRect;
		auto win = [](float x, float y, float w, float h) {
			return W{x, y, w, h, true, false, false, false, true};
		};
		std::vector<W> keys = {win(760, 8, 64, 48)}; // keyboard icon, top right (android8)
		check(touchOverAnyWindow(keys, 780, 30, 832, 384), "touch on keyboard icon routes to interface");
		check(!touchOverAnyWindow(keys, 780, 270, 832, 384), "touch below keyboard icon does not route");
		// quit icon beside it (android9): DisplaySize.x-144, 64x48
		std::vector<W> icons = {win(688, 8, 64, 48), win(760, 8, 64, 48)};
		check(touchOverAnyWindow(icons, 720, 30, 832, 384), "touch on quit icon routes to interface");
		check(!touchOverAnyWindow(icons, 756, 30, 832, 384), "touch in gap between icons does not route");
		check(!touchOverAnyWindow(icons, 720, 270, 832, 384), "touch below quit icon does not route");
		check(!touchOverAnyWindow(keys, 294, 203, 832, 384), "touch on world does not route to interface");
		std::vector<W> inactive = {win(0, 0, 832, 384)};
		inactive[0].wasActive = false;
		check(!touchOverAnyWindow(inactive, 294, 203, 832, 384), "not-WasActive window does not route");
		std::vector<W> whole = {win(0, 0, 832, 384)};
		check(!touchOverAnyWindow(whole, 294, 203, 832, 384), "whole-display window does not swallow world touch");
		std::vector<W> diag = {win(4, 4, 320, 70)};
		diag[0].noInputs = true;
		check(!touchOverAnyWindow(diag, 100, 30, 832, 384), "no-input window does not route");
		std::vector<W> kit = {win(100, 100, 300, 200)};
		int which = -1;
		check(touchOverAnyWindow(kit, 200, 150, 832, 384, &which) && which == 0, "open kit routes, index reported");
		kit[0].child = true;
		check(!touchOverAnyWindow(kit, 200, 150, 832, 384), "child window rides on parent, does not route alone");
		// c2-android4: the Hatchery auto-resizes to fill most of a
		// phone screen; refusing it by size routed James's Hatchery
		// double taps (301,209) to the world. Named kit windows
		// route regardless of size; unnamed whole-display windows
		// still do not swallow world touches. Topmost wins.
		std::vector<W> hatch = {win(0, 0, 832, 384)};
		hatch[0].name = "Hatchery";
		int hw = -1;
		check(touchOverAnyWindow(hatch, 301, 209, 832, 384, &hw) && hw == 0,
			"whole-display Hatchery routes to interface");
		std::vector<W> bg = {win(0, 0, 832, 384)};
		bg[0].name = "##Background";
		check(!touchOverAnyWindow(bg, 301, 209, 832, 384),
			"unnamed whole-display background does not swallow");
		std::vector<W> stack = {win(0, 0, 832, 60), win(10, 10, 820, 370)};
		stack[0].name = "MainMenuBar";
		stack[1].name = "Hatchery";
		int sw = -1;
		check(touchOverAnyWindow(stack, 301, 209, 832, 384, &sw) && sw == 1,
			"topmost kit wins over toolbar behind it");
		// c2-android18: fullscreen C2 kits carry ###id suffixes;
		// scrollbar taps (x797-812) routed to world because the
		// named check rejected any name containing "##".
		std::vector<W> breeders = {win(0, 0, 832, 126), win(0, 0, 832, 384)};
		breeders[0].name = "MainMenuBar";
		breeders[1].name = "Breeder's Kit###kit_breeders";
		int bw = -1;
		check(touchOverAnyWindow(breeders, 808, 180, 832, 384, &bw) && bw == 1,
			"fullscreen ### kit scrollbar routes to kit, not world");
		breeders[1].name = "Breed Builder###breedbuilderkit";
		check(touchOverAnyWindow(breeders, 808, 180, 832, 384),
			"fullscreen Breed Builder routes to interface");
		breeders[1].name = "###breedbuilderkit";
		check(!touchOverAnyWindow(breeders, 808, 180, 832, 384) ||
			touchOverAnyWindow(breeders, 808, 180, 832, 384, &bw) && bw == 0,
			"title-less ### window does not swallow world touch");
	}
	// ImGui's mouse ends where the finger lifted (android7)
	{
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::motion, 1, 160, 120, 30);
		r.t.handle(Finger::up, 1, 160, 120, 60);
		check(!r.imgui.empty() && r.imgui.back() == "motion", "world lift feeds ImGui motion at lift point");
	}
	// quit gate (android8): C1/C2 quits save and go through; an Exodus
	// quit is held for the plain no-save confirmation
	{
		QuitGate g;
		check(g.requestQuit(2) && !g.pending, "C2 quit goes straight through (it saves)");
		check(g.requestQuit(1) && !g.pending, "C1 quit goes straight through");
		check(!g.requestQuit(3) && g.pending, "Exodus quit held for confirmation");
		check(!g.requestQuit(3) && g.pending, "second Exodus quit still held");
		g.stay();
		check(!g.pending && !g.confirmed, "stay clears the hold");
		check(!g.requestQuit(3) && g.pending, "Exodus quit held again after stay");
		g.confirm();
		check(!g.pending && g.confirmed, "confirm clears hold and confirms");
		check(g.requestQuit(3), "confirmed Exodus quit goes through");
	}
	// android10: pending -> warning dialog drawn (backend predicate)
	{
		QuitGate g;
		check(!g.dialogVisible(), "no warning dialog before a quit request");
		check(!g.requestQuit(3) && g.dialogVisible(), "held Exodus quit shows the warning dialog");
		g.stay();
		check(!g.dialogVisible(), "stay hides the warning dialog");
		check(!g.requestQuit(3) && g.dialogVisible(), "quit again shows the warning again");
		g.confirm();
		check(!g.dialogVisible() && g.requestQuit(3), "quit anyway hides dialog and exits");
	}
	// android10: system quit routes into done, loop keeps running for gate
	{
		bool systemQuit = false, done = false;
		check(!routeSystemQuit(systemQuit, done) && !done, "no system quit, nothing routed");
		systemQuit = true;
		check(routeSystemQuit(systemQuit, done) && done && !systemQuit,
			"system quit routed to engine.done, watcher flag cleared");
		check(!routeSystemQuit(systemQuit, done), "routed system quit does not re-fire");
		// and the routed quit is held by the Exodus gate like any other
		QuitGate g;
		check(done && !g.requestQuit(3) && g.dialogVisible(),
			"routed system quit held for Exodus warning");
	}
	// android10: CAOS SAVE stub completes at next tick, exactly once
	{
		SaveStub save;
		check(!save.completeAtTick(), "no save request, nothing to complete");
		save.request();
		check(save.pending, "save request pending until tick");
		check(save.completeAtTick() && !save.pending, "save completes as no-op at tick");
		check(!save.completeAtTick(), "save completion does not repeat");
		save.request();
		save.request();
		check(save.completeAtTick() && !save.pending, "repeated save requests complete together");
	}
	// c2-android49: settings gear pinned top-left (hamburger
	// menu button removed), and a double tap armed on a kit
	// delivers to its child window
	{
		TouchRect m = settingsOverlayRect();
		check(m.x == 4 && m.y == 4 && m.w == 44 && m.h == 44,
			"settings gear rect top-left 44x44 square");
		// c2-android69: guide ? right of the settings gear
		TouchRect h = helpOverlayRect();
		check(h.x == m.x + m.w + 4 && h.y == m.y && h.w == 44 && h.h == 44,
			"guide ? rect right of settings gear, same 44x44 square");
		DoubleTapDelivery d;
		d.arm(325, 141, 1000, "Hatchery");
		check(d.apply(true, 1100, 324, 141, "Hatchery/nursery_814CB4A6") == 1,
			"double tap delivers to child window of armed kit");
		DoubleTapDelivery d2;
		d2.arm(325, 141, 1000, "Hatchery");
		check(d2.apply(true, 1100, 324, 141, "Hatchery2") == -2,
			"double tap not delivered to similarly-named other window");
	}
	// android11: diagnostic log writes timestamped, flushed,
	// one-event-per-line entries to ZEETURES_LOG_PATH
	{
		const char* lp = "/tmp/zeetures-zlog-test.log";
		std::remove(lp);
		setenv("ZEETURES_LOG_PATH", lp, 1);
		zlog::logf("session start %d", 11);
		zlog::logf("script error: line one\nline two");
		std::ifstream in(lp);
		std::stringstream ss;
		ss << in.rdbuf();
		std::string body = ss.str();
		check(body.find("session start 11") != std::string::npos,
			"zlog writes the event");
		check(body.find("line one line two") != std::string::npos,
			"zlog flattens multi-line events to one line");
		check(body.size() > 22 && body[0] == '[' && body[5] == '-',
			"zlog lines are timestamped");
		int lines = 0;
		for (char c : body)
			if (c == '\n')
				lines++;
		check(lines == 2, "zlog wrote exactly two lines");
		unsetenv("ZEETURES_LOG_PATH");
		std::remove(lp);
	}
	// android12: log saved automatically to Downloads, with the
	// android11 app-folder path as fallback if Downloads is unwritable
	{
		check(std::string(zlog::primaryPath()) == "/sdcard/Download/zeetures.log",
			"zlog primary path is Download/zeetures.log");
		check(std::string(zlog::fallbackPath()) == "/sdcard/Creatures2/zeetures.log",
			"zlog fallback path is Zeetures/zeetures.log");
		// writable primary wins, parent folder created as needed
		std::remove("/tmp/zeetures-zlog-primary/zeetures.log");
		std::remove("/tmp/zeetures-zlog-primary");
		std::string chosen = zlog::chooseWritablePath(
			"/tmp/zeetures-zlog-primary/zeetures.log",
			"/tmp/zeetures-zlog-fallback.log");
		check(chosen == "/tmp/zeetures-zlog-primary/zeetures.log",
			"zlog chooses writable primary and creates its folder");
		std::remove("/tmp/zeetures-zlog-primary/zeetures.log");
		std::remove("/tmp/zeetures-zlog-primary");
		// primary under a regular file can never be created -> fallback
		{
			std::ofstream blocker("/tmp/zeetures-zlog-blocker");
			blocker << "not a folder";
		}
		std::remove("/tmp/zeetures-zlog-fallback.log");
		chosen = zlog::chooseWritablePath(
			"/tmp/zeetures-zlog-blocker/zeetures.log",
			"/tmp/zeetures-zlog-fallback.log");
		check(chosen == "/tmp/zeetures-zlog-fallback.log",
			"zlog falls back when primary is unwritable");
		std::remove("/tmp/zeetures-zlog-fallback.log");
		// neither writable -> no log, no crash
		chosen = zlog::chooseWritablePath(
			"/tmp/zeetures-zlog-blocker/zeetures.log",
			"/tmp/zeetures-zlog-blocker/also-zeetures.log");
		check(chosen.empty(), "zlog gives up cleanly when neither path is writable");
		std::remove("/tmp/zeetures-zlog-blocker");
	}
	// android13: DS quit dialogue is SAVE -> LOAD -> KILL self (log
	// evidence, no QUIT anywhere). LOAD leaves the world in c2e
	// (LOAD "menu" = world switcher), so in v3 any LOAD routes to
	// the Exodus gate; C1/C2 keep the stub. SAVE alone never quits.
	{
		check(caosLoadLeavesWorld(3, "menu"), "v3 LOAD menu leaves world (DS quit sequence)");
		check(caosLoadLeavesWorld(3, ""), "v3 LOAD empty leaves world");
		check(caosLoadLeavesWorld(3, "Some World"), "v3 LOAD named world leaves current world");
		check(!caosLoadLeavesWorld(2, "menu"), "C2 LOAD unchanged (stub, own world chooser)");
		check(!caosLoadLeavesWorld(1, "menu"), "C1 LOAD unchanged");
		// the full DS sequence through the gate: SAVE completes,
		// LOAD requests leave, gate holds, Stay resumes, repeat
		SaveStub save; QuitGate g; bool quitting = false;
		save.request();
		check(save.completeAtTick() && !quitting, "SAVE alone completes, does not quit");
		if (caosLoadLeavesWorld(3, "menu")) quitting = true;
		check(quitting && !g.requestQuit(3) && g.dialogVisible(),
			"SAVE+LOAD v3 held by Exodus warning gate");
		g.stay(); quitting = false;
		check(!g.dialogVisible() && !g.confirmed, "Stay resumes after DS quit dialogue");
		if (caosLoadLeavesWorld(3, "menu")) quitting = true;
		check(quitting && !g.requestQuit(3), "DS quit again held again after Stay");
		g.confirm();
		check(g.requestQuit(3), "Quit anyway exits after DS quit");
		// C2 SAVE+LOAD: neither leaves nor gates (saves on quit as before)
		QuitGate g2;
		check(!caosLoadLeavesWorld(2, "menu") && g2.requestQuit(2) && !g2.pending,
			"C2 sequence unaffected by LOAD gate");
	}
	// android18: tap empty ground unselects in Exodus only; C1/C2
	// selection (kits expect a selected creature) untouched, and a
	// background tap with nothing selected is a no-op
	{
		check(unselectOnBackgroundTap(3, true), "Exodus background tap unselects selected norn");
		check(!unselectOnBackgroundTap(3, false), "Exodus background tap, nothing selected: no-op");
		check(!unselectOnBackgroundTap(2, true), "C2 background tap keeps selection");
		check(!unselectOnBackgroundTap(1, true), "C1 background tap keeps selection");
	}
	// android19: unselect releases camera tracking of that creature
	// (DS TRCKs the selected Norn; selection alone left the view
	// forced onto it), and a user pan breaks tracking in Exodus as
	// it already did in C1/C2 -- pan away stays. Tracking some
	// other agent is not released by unselect; C1/C2 unchanged.
	{
		check(releaseTrackingOnUnselect(3, true), "Exodus unselect releases tracking of deselected norn");
		check(!releaseTrackingOnUnselect(3, false), "Exodus unselect keeps tracking of other agent");
		check(!releaseTrackingOnUnselect(2, true), "C2 unselect path unchanged");
		check(!releaseTrackingOnUnselect(1, true), "C1 unselect path unchanged");
		check(panBreaksCameraTracking(3, true, true), "Exodus pan breaks camera tracking");
		check(!panBreaksCameraTracking(3, true, false), "Exodus pan with no movement keeps tracking");
		check(!panBreaksCameraTracking(3, false, true), "Exodus pan, nothing tracked: no-op");
		check(!panBreaksCameraTracking(2, true, true), "C2 pan tracking rule is the existing one");
	}
	// android13: NO SCRIPT log cap -- first 20 shown, rest counted,
	// suppression announced exactly once
	{
		NoScriptLogCap cap;
		int logged = 0, announced = 0;
		for (int i = 0; i < 1168; i++) {
			if (cap.shouldLog()) logged++;
			else if (cap.suppressionStarted()) announced++;
		}
		check(logged == 20, "NO SCRIPT cap shows first 20");
		check(cap.suppressed == 1148, "NO SCRIPT cap counts the rest");
		check(announced == 1, "NO SCRIPT suppression announced once");
	}
	// android14: Exodus Tier A save format round-trip (synthetic
	// creature + egg + GAME vars), corrupt-save rejection, and the
	// save-failure quit gate (save succeeds -> no dialog; fails ->
	// dialog with the error, Stay clears it)
	{
		using namespace exodussave;
		SaveData d;
		d.saved = "2026-12-26 12:40:00";
		d.hasCamera = true; d.cameraX = 1200; d.cameraY = 3400; d.cameraZoom = 1.0f;
		d.worldtick = 123456;
		Var gv; gv.index = -1; gv.name = "ds_norn_count"; gv.type = 'i'; gv.i = 3;
		d.gamevars.push_back(gv);
		Var gs; gs.index = -1; gs.name = "world_name"; gs.type = 's'; gs.s = "Docking \\ Station";
		d.gamevars.push_back(gs);
		CreatureRecord c;
		c.genome = "c0.gen"; c.family = 4; c.genus = 1; c.species = 2;
		c.plane = 500; c.sprite = "norn"; c.firstimg = 0; c.imagecount = 100;
		c.female = true; c.variant = 3; c.stage = 4; c.age = 99999; c.ticks = 100000;
		c.asleep = true; c.selected = true; c.x = 1234.5f; c.y = 5678.25f;
		c.attr = 123; c.actv = 2; c.timerrate = 20;
		c.moniker = "abc-def"; c.name = "Astro Norn"; c.mother = "m1"; c.father = "f1";
		c.chemicals = {{10, 0.5f}, {200, 0.25f}};
		c.drives[0] = 0.75f; c.drives[19] = 0.125f;
		c.organs = {{1.0f, 0.9f, 0.8f}, {0.5f, 0.4f, 0.3f}};
		Lobe lobe; lobe.id = "decn";
		lobe.neurons.push_back({0.1f,0.2f,0.3f,0.4f,0.5f,0.6f,0.7f,0.8f,0.9f});
		lobe.neurons.push_back({1,0,0,0,0,0,0,0,0.5f});
		c.lobes.push_back(lobe);
		Tract tract; tract.index = 2;
		tract.dendrites.push_back({0.11f,0.22f,0.33f,0.44f,0.55f,0.66f,0.77f,0.88f});
		c.tracts.push_back(tract);
		Var ov; ov.index = 5; ov.type = 'f'; ov.f = 2.5; c.vars.push_back(ov);
		Var nv; nv.index = -1; nv.name = "my_name"; nv.type = 's'; nv.s = "Astro";
		c.namevars.push_back(nv);
		d.creatures.push_back(c);
		EggRecord e;
		e.genome = "e0.gen"; e.genomeslot = 0; e.family = 3; e.genus = 4; e.species = 1;
		e.plane = 400; e.sprite = "egg"; e.firstimg = 0; e.imagecount = 20; e.pose = 3;
		e.x = 100; e.y = 200; e.attr = 65; e.timerrate = 100;
		Var ev; ev.index = 0; ev.type = 'i'; ev.i = 42; e.vars.push_back(ev);
		d.eggs.push_back(e);

		std::stringstream ss;
		writeSave(ss, d);
		SaveData back; std::string err;
		check(parseSave(ss, back, err), "Exodus save parses back");
		check(back.creatures.size() == 1 && back.eggs.size() == 1, "creature+egg counts round-trip");
		check(back.gamevars.size() == 2 && back.gamevars[0].i == 3 &&
			back.gamevars[1].s == "Docking \\ Station", "GAME vars round-trip incl escapes");
		const CreatureRecord& b = back.creatures[0];
		check(b.female && b.variant == 3 && b.stage == 4 && b.age == 99999 &&
			b.asleep && b.selected, "creature identity/stage/age round-trip");
		check(b.name == "Astro Norn" && b.moniker == "abc-def" &&
			b.mother == "m1" && b.father == "f1", "creature name/moniker/parents round-trip");
		check(b.chemicals.size() == 2 && b.chemicals[1].first == 200, "chemicals round-trip");
		check(b.drives[0] == 0.75f && b.drives[19] == 0.125f, "drives round-trip");
		check(b.organs.size() == 2 && b.organs[1][2] == 0.3f, "organ lifeforce round-trip");
		check(b.lobes.size() == 1 && b.lobes[0].id == "decn" &&
			b.lobes[0].neurons.size() == 2 && b.lobes[0].neurons[0][8] == 0.9f,
			"brain lobe neurons round-trip");
		check(b.tracts.size() == 1 && b.tracts[0].index == 2 &&
			b.tracts[0].dendrites[0][7] == 0.88f, "brain tract dendrites round-trip");
		check(b.vars.size() == 1 && b.vars[0].f == 2.5 && b.namevars[0].s == "Astro",
			"creature vars round-trip");
		check(back.eggs[0].timerrate == 100 && back.eggs[0].vars[0].i == 42,
			"egg record round-trip");
		check(back.hasCamera && back.cameraX == 1200 && back.worldtick == 123456,
			"camera/worldtick round-trip");
		// corrupt saves are rejected (caller sets them aside)
		SaveData junk; std::string jerr;
		std::stringstream bad1("not a save\n");
		check(!parseSave(bad1, junk, jerr), "corrupt save header rejected");
		std::stringstream bad2("zeetures-exodus-save 1\ncreature\ngenome c0.gen\n");
		check(!parseSave(bad2, junk, jerr), "truncated save rejected");
		std::stringstream bad3("zeetures-exodus-save 1\ncreature\nend\n");
		check(!parseSave(bad3, junk, jerr), "creature without genome/sprite rejected");
		// quit gate: save failure holds with error, Stay clears
		QuitGate g;
		g.holdForSaveFailure("disk full");
		check(g.pending && g.dialogVisible() && g.saveError == "disk full",
			"save failure holds quit with error for dialog");
		g.stay();
		check(!g.pending && g.saveError.empty(), "Stay clears save-failure dialog");
		g.holdForSaveFailure("again");
		g.confirm();
		check(g.requestQuit(3), "Quit anyway after save failure exits");
	}
	// android15: James's log -- DS GAME variable names contain spaces,
	// android14 wrote them raw and its own save was rejected ("bad
	// gamevar line") and set aside. Hostile names/values must
	// round-trip; a malformed var line is skipped, never fatal;
	// android14-format spaced names recover; empty saves never
	// clobber a populated one; creature classification decisions.
	{
		using namespace exodussave;
		SaveData d;
		auto gv = [&](const std::string& name, char type, long long i,
				double f, const std::string& s) {
			Var v; v.index = -1; v.name = name; v.type = type;
			v.i = i; v.f = f; v.s = s; d.gamevars.push_back(v);
		};
		gv("DS norn count", 'i', 3, 0, "");
		gv("name with \"quotes\" and =equals", 's', 0, 0, "value with spaces");
		gv("", 's', 0, 0, "");
		gv("empty value", 's', 0, 0, "");
		gv("tricky", 's', 0, 0, "has s inside\\backslash\nnewline\ttab");
		gv("float var", 'f', 0, 2.5, "");
		gv("inf var", 'f', 0, 1.0 / 0.0, "");
		CreatureRecord c;
		c.genome = "c0.gen";
		Var nv; nv.index = -1; nv.name = "my name var"; nv.type = 's';
		nv.s = "Astro Norn"; c.namevars.push_back(nv);
		d.creatures.push_back(c);
		std::stringstream ss;
		writeSave(ss, d);
		SaveData back; std::string err;
		check(parseSave(ss, back, err), "hostile GAME vars parse back");
		check(back.gamevars.size() == 7 && back.skippedVarLines == 0,
			"all hostile GAME vars kept, none skipped");
		check(back.gamevars[0].name == "DS norn count" && back.gamevars[0].i == 3,
			"GAME var name with spaces round-trips (android14 bug)");
		check(back.gamevars[1].name == "name with \"quotes\" and =equals" &&
			back.gamevars[1].s == "value with spaces",
			"quotes/equals in name, spaces in value round-trip");
		check(back.gamevars[2].name.empty() && back.gamevars[2].s.empty(),
			"empty name and empty value round-trip");
		check(back.gamevars[4].s == "has s inside\\backslash\nnewline\ttab",
			"backslash/newline/tab in value round-trip");
		check(back.gamevars[5].f == 2.5 && back.gamevars[6].f == 0,
			"float round-trips, inf clamps to 0");
		check(back.creatures[0].namevars[0].name == "my name var" &&
			back.creatures[0].namevars[0].s == "Astro Norn",
			"namevar with spaces round-trips");
		// android14-format save: spaced names raw -- must recover
		std::stringstream legacy(
			"zeetures-exodus-save 1\n"
			"gamevar DS norn count i 3\n"
			"gamevar world name s Docking Station\n"
			"gamevar plain f 1.5\n"
			"creature\ngenome c0.gen\nend\n");
		SaveData lb;
		check(parseSave(legacy, lb, err), "android14 spaced-name save recovers");
		check(lb.gamevars.size() == 3 && lb.gamevars[0].name == "DS norn count" &&
			lb.gamevars[0].i == 3 && lb.gamevars[1].name == "world name" &&
			lb.gamevars[1].s == "Docking Station" && lb.gamevars[2].f == 1.5,
			"legacy spaced names/values recovered exactly");
		check(lb.creatures.size() == 1, "legacy save creatures survive recovery");
		// malformed var lines: skipped and counted, save still loads
		std::stringstream corrupt(
			"zeetures-exodus-save 1\n"
			"gamevar good i 1\n"
			"gamevar broken x 9\n"
			"gamevar alsobroken i notanumber\n"
			"creature\ngenome c0.gen\nvar 999 i 1\nvar 5 i 7\nend\n");
		SaveData cb;
		check(parseSave(corrupt, cb, err), "malformed var lines do not reject save");
		check(cb.gamevars.size() == 1 && cb.skippedVarLines == 3 &&
			cb.creatures.size() == 1 && cb.creatures[0].vars.size() == 1,
			"bad vars skipped+counted, good vars and creature kept");
		// empty-save guard
		check(emptySaveWouldClobber(0, 0, 2, 0), "empty save would clobber creatures");
		check(emptySaveWouldClobber(0, 0, 0, 1), "empty save would clobber eggs");
		check(!emptySaveWouldClobber(0, 0, -1, -1), "empty save, no previous: fine");
		check(!emptySaveWouldClobber(0, 0, 0, 0), "empty over empty: fine");
		check(!emptySaveWouldClobber(1, 0, 2, 0), "populated save always writes");
		check(!emptySaveWouldClobber(0, 1, 2, 0), "egg-only save always writes");
		// creature classification (engine glue logs these counts)
		check(classifyAgent(true, true, true, true, true, true) ==
			AgentClass::SaveableCreature, "live c2e creature is saveable");
		check(classifyAgent(true, true, true, false, true, true) ==
			AgentClass::DeadCreature, "dead creature counted, not saved");
		check(classifyAgent(true, true, true, true, false, false) ==
			AgentClass::NoGenome, "genomeless creature counted, not saved");
		check(classifyAgent(true, true, false, false, false, true) ==
			AgentClass::CreatureAgentOnly, "CreatureAgent without c2e creature");
		check(classifyAgent(true, false, false, false, false, true) ==
			AgentClass::Family4Only, "family 4 without CreatureAgent");
		check(classifyAgent(false, false, false, false, false, true) ==
			AgentClass::EggCandidate, "genome-carrying agent is egg candidate");
		check(classifyAgent(false, false, false, false, false, false) ==
			AgentClass::Other, "ordinary agent ignored");
	}

	// android16: full-world agents -- machines/interface/vehicles
	// with parts, identity references, ports; bootstrap matching;
	// one malformed agent never rejects the save (Tier A fallback).
	{
		using namespace exodussave;
		SaveData d;
		CreatureRecord c;
		c.id = 0; c.genome = "c0.gen"; c.carrying = 2;
		d.creatures.push_back(c);
		AgentRecord machine;
		machine.id = 1; machine.kind = "comp";
		machine.family = 2; machine.genus = 13; machine.species = 7;
		machine.plane = 500; machine.sprite = "mach"; machine.firstimg = 0; machine.imagecount = 40;
		machine.x = 1234.5f; machine.y = 678; machine.velx = 1.5f;
		machine.attr = 199; machine.actv = 2; machine.timerrate = 20; machine.timerphase = 7;
		machine.clac[0] = 1; machine.clac[1] = 2; machine.clac[2] = 3; machine.clik = 4;
		machine.paused = false; machine.visible = true; machine.bhvr = 21; machine.imsk = 48;
		machine.carrying = 2; machine.objp = 0;
		Var ref; ref.index = 10; ref.type = 'a'; ref.agent = 0; machine.vars.push_back(ref);
		Var hand; hand.index = 11; hand.type = 'a'; hand.agent = -2; machine.vars.push_back(hand);
		Var bytes; bytes.index = 12; bytes.type = 'b'; bytes.bytes = {0, 1, 255, 42}; machine.vars.push_back(bytes);
		Var vec; vec.index = 13; vec.type = 'v'; vec.vx = 3.5; vec.vy = -2.25; machine.vars.push_back(vec);
		Var named; named.index = -1; named.name = "my target"; named.type = 'a'; named.agent = 2;
		machine.namevars.push_back(named);
		machine.genomeslots.push_back({1, "g1_1.gen"});
		PartRecord p0;
		p0.id = 0; p0.type = "dull"; p0.sprite = "mach"; p0.firstimg = 0; p0.imagecount = 40;
		p0.base = 10; p0.pose = 3; p0.framerate = 2; p0.animation = {0, 1, 2, 255};
		machine.parts.push_back(p0);
		PartRecord btn;
		btn.id = 1; btn.type = "button"; btn.x = 20; btn.y = 30; btn.z = 2; btn.alpha = 200;
		btn.sprite = "butt"; btn.firstimg = 5; btn.messageid = 1000; btn.option = 1;
		btn.hoveranimation = {5, 6, 255};
		machine.parts.push_back(btn);
		PartRecord txt;
		txt.id = 2; txt.type = "textentry"; txt.sprite = "text"; txt.fontsprite = "font chars";
		txt.text = "Hello\nworld \\ name"; txt.messageid = 1001; txt.caretpos = 5;
		txt.margins[0] = 4; txt.horzalign = 1;
		machine.parts.push_back(txt);
		PartRecord cam;
		cam.id = 3; cam.type = "camera"; cam.sprite = "cam";
		cam.viewwidth = 320; cam.viewheight = 240; cam.camerawidth = 160; cam.cameraheight = 120;
		machine.parts.push_back(cam);
		PortRecord in;
		in.input = true; in.id = 0; in.x = 10; in.y = 20; in.messageno = 200;
		in.source = 2; in.sourceid = 0; in.name = "power in"; in.description = "takes power";
		machine.ports.push_back(in);
		PortRecord out;
		out.input = false; out.id = 0; out.name = "signal"; out.dests.push_back({2, 0});
		machine.ports.push_back(out);
		d.agents.push_back(machine);
		AgentRecord lift;
		lift.id = 2; lift.kind = "vhcl";
		lift.family = 3; lift.genus = 1; lift.species = 2; lift.sprite = "lift";
		lift.hasCabin = true; lift.cabin[2] = 100; lift.cabin[3] = 200; lift.capacity = 4;
		lift.passengers.push_back(0);
		PartRecord lp; lp.id = 0; lp.type = "dull"; lp.sprite = "lift";
		lift.parts.push_back(lp);
		d.agents.push_back(lift);
		std::stringstream ss;
		writeSave(ss, d);
		SaveData back; std::string err;
		check(parseSave(ss, back, err), "full-world save parses back");
		check(back.agents.size() == 2 && back.creatures.size() == 1,
			"world agents + creature counts round-trip");
		const AgentRecord& m = back.agents[0];
		check(m.id == 1 && m.kind == "comp" && m.family == 2 && m.species == 7 &&
			m.x == 1234.5f && m.attr == 199 && m.timerrate == 20 && m.timerphase == 7,
			"agent identity/place/attr/timer round-trip");
		check(m.carrying == 2 && m.objp == 0 && back.creatures[0].carrying == 2,
			"carrying/objp identity refs round-trip");
		check(m.vars.size() == 4 && m.vars[0].type == 'a' && m.vars[0].agent == 0 &&
			m.vars[1].agent == -2, "agent + Hand reference vars round-trip");
		check(m.vars[2].type == 'b' && m.vars[2].bytes.size() == 4 && m.vars[2].bytes[2] == 255 &&
			m.vars[3].type == 'v' && m.vars[3].vx == 3.5 && m.vars[3].vy == -2.25,
			"bytestring + vector vars round-trip");
		check(m.namevars.size() == 1 && m.namevars[0].name == "my target" &&
			m.namevars[0].agent == 2, "named agent-reference var round-trips");
		check(m.genomeslots.size() == 1 && m.genomeslots[0].second == "g1_1.gen",
			"agent genome slot round-trips");
		check(m.parts.size() == 4 && m.parts[0].base == 10 && m.parts[0].pose == 3 &&
			m.parts[0].animation.size() == 4, "dull part + animation round-trip");
		check(m.parts[1].type == "button" && m.parts[1].messageid == 1000 &&
			m.parts[1].option == 1 && m.parts[1].hoveranimation.size() == 3 &&
			m.parts[1].alpha == 200, "button part round-trips");
		check(m.parts[2].type == "textentry" && m.parts[2].text == "Hello\nworld \\ name" &&
			m.parts[2].fontsprite == "font chars" && m.parts[2].caretpos == 5,
			"text entry part + hostile text round-trip");
		check(m.parts[3].type == "camera" && m.parts[3].viewwidth == 320 &&
			m.parts[3].cameraheight == 120, "camera part round-trips");
		check(m.ports.size() == 2 && m.ports[0].input && m.ports[0].source == 2 &&
			m.ports[0].name == "power in" && !m.ports[1].input &&
			m.ports[1].dests.size() == 1 && m.ports[1].dests[0].first == 2,
			"ports + connections round-trip");
		check(back.agents[1].kind == "vhcl" && back.agents[1].hasCabin &&
			back.agents[1].capacity == 4 && back.agents[1].passengers.size() == 1 &&
			back.agents[1].passengers[0] == 0, "vehicle cabin + passenger round-trip");
		// bootstrap matching: occurrence by fingerprint, no duplicates
		auto match = matchSavedAgents(
			{"comp 1 2 8 0:dull 1:button", "simp 2 6 1 0:dull", "simp 2 6 1 0:dull",
			 "simp 2 6 1 0:dull", "comp 9 9 9 0:dull"},
			{"simp 2 6 1 0:dull", "comp 1 2 8 0:dull 1:button", "simp 2 6 1 0:dull"});
		check(match.size() == 5 && match[0] == 1 && match[1] == 0 && match[2] == 2 &&
			match[3] == -1 && match[4] == -1,
			"bootstrap matching by fingerprint occurrence; extras created");
		// malformed agent record: skipped, creatures still restore
		std::stringstream corrupt(
			"zeetures-exodus-save 1\n"
			"creature\nid 0 refs -1 -1 -1\ngenome c0.gen\nend\n"
			"agent\nid 1 kind comp\nclassifier nope\nend\n"
			"agent\nid 2 kind simp\nclassifier 2 6 1\nsprite food 0 10\nend\n");
		SaveData cb;
		check(parseSave(corrupt, cb, err), "malformed agent does not reject save");
		check(cb.creatures.size() == 1 && cb.agents.size() == 1 && cb.skippedAgents == 1 &&
			cb.agents[0].id == 2, "bad agent skipped+counted, Tier A creature kept");
		// truncated last agent: skipped, rest kept
		std::stringstream trunc(
			"zeetures-exodus-save 1\ncreature\ngenome c0.gen\nend\n"
			"agent\nid 1 kind simp\nclassifier 2 6 1\n");
		SaveData tb;
		check(parseSave(trunc, tb, err) && tb.creatures.size() == 1 &&
			tb.agents.empty() && tb.skippedAgents == 1,
			"truncated agent skipped, creature kept");
	}
	// android20: HIST NEXT/PREV moniker iteration (DS creature
	// window list; was a stub returning "" for everyone)
	{
		using namespace exodussave;
		std::vector<std::string> mons = {"001-clay", "001-lake", "002-fern"};
		check(nextMoniker(mons, "") == "001-clay", "HIST NEXT \"\" gives first");
		check(nextMoniker(mons, "001-clay") == "001-lake", "HIST NEXT walks forward");
		check(nextMoniker(mons, "002-fern") == "", "HIST NEXT at end gives empty");
		check(prevMoniker(mons, "") == "002-fern", "HIST PREV \"\" gives last");
		check(prevMoniker(mons, "001-lake") == "001-clay", "HIST PREV walks back");
		check(prevMoniker(mons, "001-clay") == "", "HIST PREV at start gives empty");
		check(nextMoniker({}, "") == "" && prevMoniker({}, "x") == "",
			"HIST NEXT/PREV empty history");
		check(nextMoniker(mons, "nope") == "" && prevMoniker(mons, "nope") == "",
			"HIST NEXT/PREV unknown moniker");
	}
	// android21: CAOS null comparison + TRCK log dedupe
	{
		using namespace exodussave;
		check(caosIntEqualsAgent(0, true), "int 0 = null agent");
		check(!caosIntEqualsAgent(0, false), "int 0 != live agent");
		check(!caosIntEqualsAgent(5, true), "nonzero int != null agent");
		check(!caosIntEqualsAgent(-1, true), "int -1 != null agent");
		TrckLogDedupe d;
		check(d.shouldLog(3, 8, 50, 2), "TRCK first log");
		check(!d.shouldLog(3, 8, 50, 2), "TRCK repeat suppressed");
		check(!d.shouldLog(3, 8, 50, 2), "TRCK repeat suppressed again");
		check(d.shouldLog(4, 1, 1, 1), "TRCK change logs");
		check(d.shouldLog(-1, -1, -1, 0), "TRCK clear logs");
		check(!d.shouldLog(-1, -1, -1, 0), "TRCK clear repeat suppressed");
		check(d.shouldLog(3, 8, 50, 2), "TRCK re-track logs");
	}
	// c2-android6/7: File menu fits phone render, Exit reachable,
	// with finger-sized rows (default font 13pt)
	{
		float maxH = menuPopupMaxHeight(384, 30);
		check(maxH == 350, "menu popup clamped below menu bar");
		check(menuPopupMaxHeight(384, 380) == 80, "menu popup min height");
		check(compactMenuContentHeight(12, 4, 13) < maxH,
			"File menu fits 832x384 at default font");
		check(compactMenuRowHeight(13) >= 20, "menu row is finger-sized");
	}
	// c2-android7: menu/combo popups route to ImGui (James's File >
	// Exit taps at 42-61,143-151 routed to world: popup carries
	// NoNavFocus, caller tested composite NoInputs); tooltips never
	{
		using W = TouchWindowRect;
		std::vector<W> menu = {W{3, 19, 154, 185, true, false, false, false, true, "##Menu_00", true, false}};
		int which = -1;
		check(touchOverAnyWindow(menu, 50, 147, 832, 384, &which) && which == 0,
			"File menu popup routes Exit tap to interface");
		check(!touchOverAnyWindow(menu, 400, 147, 832, 384),
			"outside menu popup is world");
		std::vector<W> combo = {W{176, 50, 260, 63, true, false, true, true, true, "##Combo_00", true, false}};
		check(touchOverAnyWindow(combo, 200, 70, 832, 384),
			"combo popup routes even as child/no-inputs");
		std::vector<W> tip = {W{100, 100, 200, 40, true, false, false, false, true, "##Tooltip_00", true, true}};
		check(!touchOverAnyWindow(tip, 150, 120, 832, 384),
			"tooltip never swallows a tap");
		std::vector<W> stack = {W{0, 0, 832, 116, true, false, false, false, true, "MainMenuBar"},
			W{3, 19, 154, 185, true, false, false, false, true, "##Menu_00", true, false}};
		int sw = -1;
		check(touchOverAnyWindow(stack, 50, 100, 832, 384, &sw) && sw == 1,
			"menu popup wins over toolbar under it");
	}
	// c2-android7: Back closes topmost layer first, quit last
	{
		check(androidBackAction(true, true, true) == BackAction::closePopup, "Back closes popup first");
		check(androidBackAction(false, true, true) == BackAction::dismissKeyboard, "Back dismisses keyboard next");
		check(androidBackAction(false, false, true) == BackAction::closeKit, "Back closes kit next");
		check(androidBackAction(false, false, false) == BackAction::quit, "Back quits when nothing open");
	}
	// c2-android7: long-press on interface = right click; a scroll
	// drag does not fire it; lift after long-press sends no left up
	{
		Rig r; // fake kit corner x>900,y<100
		r.t.handle(Finger::down, 1, 950, 50, 0);
		r.t.tick(600);
		r.t.handle(Finger::up, 1, 950, 50, 650);
		bool rd = false, ru = false; int ups = 0;
		for (auto& s : r.imgui) { rd |= s == "rdown"; ru |= s == "rup"; ups += s == "up"; }
		check(rd && ru, "long-press in kit sends right click");
		check(ups == 1, "long-press lift sends no second left up");
		Rig r2;
		r2.t.handle(Finger::down, 1, 950, 50, 0);
		r2.t.handle(Finger::motion, 1, 950, 90, 100); // scroll drag
		r2.t.tick(700);
		bool rd2 = false;
		for (auto& s : r2.imgui) rd2 |= s == "rdown";
		check(!rd2, "scroll drag in kit is not a long-press");
	}
	// world scroll bars removed -- screen edges are world (no
	// dead touch zones); the top-left settings gear routes to
	// the interface.
	{
		using W = TouchWindowRect;
		TouchRect m = settingsOverlayRect();
		std::vector<W> stack = {
			W{m.x, m.y, m.w, m.h, true, false, false, false, true, "##settingsoverlay"}};
		int which = -1;
		check(touchOverAnyWindow(stack, m.x + 22, m.y + 22, 832, 384, &which) && which == 0,
			"settings gear routes to interface");
		check(!touchOverAnyWindow(stack, 818, 220, 832, 384),
			"right edge below overlay is world (no vertical scroll bar)");
		check(!touchOverAnyWindow(stack, 400, 370, 832, 384),
			"bottom edge is world (no horizontal scroll bar)");
		check(!touchOverAnyWindow(stack, 790, 220, 832, 384),
			"world near right edge stays world");
	}
	// c2-android10: horizontal camera stops at the world ends, no
	// loop wrap, at every zoom (view width = render width / zoom;
	// Albia is 8352 wide, render 832). Vertical unchanged.
	{
		const int W = 8352;
		// 100% zoom, view 832: pan past either end stops at the end
		check(clampCameraX(-500, 0, W, 832) == 0, "camera stops at left end (100%)");
		check(clampCameraX(9000, 0, W, 832) == W - 832, "camera stops at right end (100%)");
		check(clampCameraX(4000, 0, W, 832) == 4000, "camera mid-world untouched (100%)");
		check(clampCameraX(0, 0, W, 832) == 0, "camera exactly at left end stays");
		check(clampCameraX(W - 832, 0, W, 832) == W - 832, "camera exactly at right end stays");
		// 50% / 25% zoom out, 200% / 300% zoom in
		check(clampCameraX(9000, 0, W, 1664) == W - 1664, "camera stops at right end (50%)");
		check(clampCameraX(-9000, 0, W, 3328) == 0, "camera stops at left end (25%)");
		check(clampCameraX(9000, 0, W, 416) == W - 416, "camera stops at right end (200%)");
		check(clampCameraX(9000, 0, W, 277) == W - 277, "camera stops at right end (300%)");
		// view as wide as / wider than the room pins to the left edge
		check(clampCameraX(100, 0, W, W) == 0, "full-width view pins left");
		check(clampCameraX(100, 0, 600, 832) == 0, "view wider than room pins left");
		// a metaroom not starting at x=0
		check(clampCameraX(0, 1000, W, 832) == 1000, "offset room left end");
		check(clampCameraX(99999, 1000, W, 832) == 1000 + W - 832, "offset room right end");
	}

	// c2-android48 kit bar + c2-android49 joystick-back geometry and
	// Prev/Next creature cycling (TouchControls.h, exact math
	// the overlay uses)
	{
		// kit bar: collapsed one toggle bottom-left opposite the
		// action bar; extends right, one 44x44 icon per kit
		TouchRect kc = kitPanelRect(832, 384, 35, 0, 13);
		TouchRect ke = kitPanelRect(832, 384, 35, 1, 13);
		TouchRect kh = kitPanelRect(832, 384, 35, 0.5f, 13);
		check(kc.x == 10 && kc.w == 52 && kc.h == 52 && kc.y + kc.h == 384 - 35 - 10,
			"kit bar collapsed is one 44x44 toggle at bottom left");
		check(ke.x == 10 && ke.w == 8 + 44 * 14 + 5 * 13 && ke.y == kc.y &&
			ke.x + ke.w < 832 - 10,
			"kit bar extends right with an icon per kit, clear of action toggle");
		check(kh.w > kc.w && kh.w < ke.w && kh.x == 10,
			"kit bar slide keeps left edge anchored");
		TouchRect ktog = kitPanelToggleLocal();
		check(ktog.x == 4 && ktog.w == 44 && ktog.h == 44,
			"kit bar toggle leftmost 44x44, matching action bar");
		bool krowOk = true;
		for (int i = 0; i < 13; i++) {
			TouchRect b = kitButtonLocal(i);
			krowOk &= b.w == 44 && b.h == 44 && b.y == ktog.y &&
				b.x == 4 + (i + 1) * 49 && kitButtonRevealed(ke.w, i);
		}
		check(krowOk, "kit icons row of 44x44 squares right of toggle, 5px gaps");
		check(!kitButtonRevealed(kc.w, 0) && kitButtonRevealed(ke.w, 12),
			"kit icons hidden collapsed, revealed expanded");
		check(kitPanelRect(832, 384, 35, 1, 14).x + kitPanelRect(832, 384, 35, 1, 14).w < 832 - 62,
			"kit bar with Cryolab still clear of collapsed action toggle");
		TouchRect n = creatureNavRect(832, 384, 35);
		check(n.x == (832 - 172) / 2 && n.y == 4 && n.w == 172 && n.h == 40,
			"compact creature selector top center (c2-android47)");
		// long-press list: smaller window under selector, fits
		// exactly (not scrollable) with few creatures, scrolls
		// only when a lot overflow (c2-android47)
		TouchRect list4 = creatureListRect(832, 384, 35, 4);
		check(list4.w == 340 && list4.x == (832 - 340) / 2 && list4.y == n.y + n.h + 8 &&
			!creatureListScrollable(384, 35, 4) &&
			list4.h == creatureListNeededH(4),
			"creature list smaller window fits 4, not scrollable");
		TouchRect list20 = creatureListRect(832, 384, 35, 20);
		check(creatureListScrollable(384, 35, 20) &&
			list20.h == creatureListMaxH(384, 35) &&
			list20.y + list20.h <= 384 - 35 - 10,
			"creature list scrollable only when many overflow");
		check(!creatureListScrollable(384, 35, 0) &&
			creatureListRect(832, 384, 35, 0).h == creatureListNeededH(0),
			"creature list empty fits, not scrollable");
		check(kc.y > n.y + n.h, "kit bar and creature nav do not overlap");
		// joystick back above kit bar (c2-android49): pad clear
		// of kit bar and action bar, direction up=up etc.
		TouchRect joy = joystickRect(832, 384, 35);
		check(joy.x == 10 && joy.w == 124 && joy.h == 124 && joy.y + joy.h == kc.y - 8,
			"joystick pad above kit bar, no overlap");
		check(joy.x + joy.w < 832 - 62, "joystick clear of action bar");
		JoyVec d0 = joystickDeflection(5, -5, 58);
		check(d0.x == 0 && d0.y == 0, "joystick deadzone centres");
		check(joystickDeflection(58, 0, 58).x > 0.99f, "joystick push right deflects right");
		check(joystickDeflection(-58, 0, 58).x < -0.99f, "joystick push left deflects left");
		check(joystickDeflection(0, -58, 58).y < -0.99f, "joystick push up deflects up");
		check(joystickDeflection(0, 58, 58).y > 0.99f, "joystick push down deflects down");
		JoyVec up = joystickPanDelta(joystickDeflection(0, -58, 58), 832, 384, 0.016f);
		JoyVec down = joystickPanDelta(joystickDeflection(0, 58, 58), 832, 384, 0.016f);
		JoyVec left = joystickPanDelta(joystickDeflection(-58, 0, 58), 832, 384, 0.016f);
		JoyVec right = joystickPanDelta(joystickDeflection(58, 0, 58), 832, 384, 0.016f);
		check(up.y < 0 && down.y > 0 && left.x < 0 && right.x > 0,
			"joystick camera travel up=up down=down left=left right=right");
		check(joystickPanDelta(right, 832, 384, 0).x == 0, "joystick no dt no travel");
		// floating joystick (c2-android66): same pad centred
		// where the thumb landed on the left side; exact middle
		// and right side stay Hand territory
		TouchRect fj = floatingJoystickRect(200, 180);
		check(fj.w == joy.w && fj.h == joy.h && fj.x + fj.w / 2 == 200 &&
				fj.y + fj.h / 2 == 180,
			"floating joystick same size, centred on thumb landing");
		check(floatingJoystickCandidate(0, 832) &&
				floatingJoystickCandidate(415, 832) &&
				!floatingJoystickCandidate(416, 832) &&
				!floatingJoystickCandidate(700, 832),
			"floating joystick left half only, middle is Hand");
		// eye view moved over + larger, movable/resizable
		// (c2-android51): default right of gear/joystick, below
		// selector, 292 wide; clamp/resize keep it on-screen
		// above the status bar with the 4:3 picture shape
		TouchRect e = eyeViewRect(832, 384, 35);
		check(e.x == joy.x + joy.w + 6 && e.y == n.y + n.h + 8,
			"eye view default moved right, below selector");
		check(e.w == 292 && e.h == eyeViewHeightForWidth(292) && e.w > 176,
			"eye view default larger than old 176 box");
		check(e.x > 48 && e.y + e.h <= 384 - 35 &&
				e.x + e.w < 832 - 96,
			"eye view clear of gear, status bar, top-right overlays");
		TouchRect moved = clampEyeViewRect({700, 300, 292, 0}, 832, 384, 35);
		check(moved.x + moved.w == 832 && moved.y + moved.h == 384 - 35,
			"eye view drag clamps on-screen above status bar");
		TouchRect grown = normalizeEyeViewResize(e,
			{e.x, e.y, 360, e.h}, 832, 384, 35);
		check(grown.w == 360 && grown.h == eyeViewHeightForWidth(360),
			"eye view resize by width keeps 4:3 picture");
		TouchRect grownH = normalizeEyeViewResize(e,
			{e.x, e.y, e.w, eyeViewHeightForWidth(340)}, 832, 384, 35);
		check(grownH.w == 340 && grownH.h == eyeViewHeightForWidth(340),
			"eye view resize by height keeps 4:3 picture");
		TouchRect shrunk = normalizeEyeViewResize(e,
			{e.x, e.y, 80, 80}, 832, 384, 35);
		check(shrunk.w == kEyeViewMinW,
			"eye view resize clamps to minimum width");
		TouchRect e2 = eyeViewRect(640, 300, 35);
		check(e2.x >= 0 && e2.y >= 0 && e2.x + e2.w <= 640 &&
				e2.y + e2.h <= 300 - 35,
			"eye view default fits shorter display");
		// movable anywhere on the usable screen (c2-android53):
		// corners and edges are reachable, clamp only keeps the
		// whole window on the display above the status bar
		TouchRect corner = clampEyeViewRect({0, 0, 292, 0}, 832, 384, 35);
		check(corner.x == 0 && corner.y == 0,
			"eye view can move to the top-left corner");
		TouchRect far = clampEyeViewRect({832 - 292, 384 - 35 - e.h, 292, 0},
			832, 384, 35);
		check(far.x == 832 - 292 && far.y + far.h == 384 - 35,
			"eye view can move to the bottom-right of the usable screen");
		// c2-android54 (James: "I can resize eye window but
		// still can't move it"): the title carries the
		// creature's name before the ###id; that window's
		// drags are window moves -- never content scroll,
		// never long-press right click
		check(isEyeViewWindowName("Mark###Creature's View") &&
			isEyeViewWindowName("Creature's View###Creature's View") &&
			!isEyeViewWindowName("Breeder's Kit###kit_breeders") &&
			!isEyeViewWindowName("##actionpanel"),
			"eye view window name matched by ###id suffix");
		{
			Rig r;
			r.t.uiScrollAllowed = [](float, float, float, float) {
				return !isEyeViewWindowName("Mark###Creature's View");
			};
			r.t.uiLongPressAllowed = [] {
				return !isEyeViewWindowName("Mark###Creature's View");
			};
			r.t.handle(Finger::down, 1, 950, 50, 0); // title bar
			r.t.tick(600); // still hold: no right click
			r.t.handle(Finger::motion, 1, 950, 140, 700); // vertical drag
			r.t.handle(Finger::motion, 1, 1010, 200, 750);
			r.t.handle(Finger::up, 1, 1010, 200, 800);
			int scrolls = 0, ups = 0, downs = 0; bool rd = false;
			for (auto& s : r.imgui) {
				scrolls += s == "scroll"; ups += s == "up";
				downs += s == "down"; rd |= s == "rdown";
			}
			check(downs == 1 && ups == 1 && scrolls == 0 && !rd,
				"eye view title drag keeps native press, no scroll/long-press");
		}
		// c2-android55 (James: "Only that small blue
		// triangle bottom right should be used to
		// resize"): Eye View's Begin() runs with
		// resize-from-edges off, so ImGui makes only
		// the bottom-right grip -- no borders, no
		// lower-left corner; title move untouched
		check(!kEyeViewResizeFromEdges,
			"eye view resizes only from bottom-right triangle");
		TouchRect gripGrown = normalizeEyeViewResize(e,
			{e.x, e.y, 320, eyeViewHeightForWidth(320)}, 832, 384, 35);
		check(gripGrown.x == e.x && gripGrown.y == e.y && gripGrown.w == 320,
			"eye view triangle resize keeps top-left anchored");
		// action/kit bars mutually exclusive (c2-android53)
		bool kitOpen = false, actionOpen = false;
		toggleBarExclusive(kitOpen, actionOpen);
		check(kitOpen && !actionOpen, "kit bar opens");
		toggleBarExclusive(actionOpen, kitOpen);
		check(actionOpen && !kitOpen, "opening action bar closes kit bar");
		toggleBarExclusive(kitOpen, actionOpen);
		check(kitOpen && !actionOpen, "opening kit bar closes action bar");
		toggleBarExclusive(kitOpen, actionOpen);
		check(!kitOpen && !actionOpen, "toggling open bar closes it, other stays closed");
		// routing: pad and nav are interface, world between is world
		using W = TouchWindowRect;
		std::vector<W> stack = {
			W{kc.x, kc.y, kc.w, kc.h, true, false, false, false, true, "##kitpanel"},
			W{n.x, n.y, n.w, n.h, true, false, false, false, true, "##creaturenav"}};
		int which = -1;
		check(touchOverAnyWindow(stack, kc.x + 26, kc.y + 26, 832, 384, &which) && which == 0,
			"kit bar routes to interface, not world/Hand");
		check(touchOverAnyWindow(stack, n.x + 150, n.y + 20, 832, 384, &which) && which == 1,
			"creature nav routes to interface");
		check(!touchOverAnyWindow(stack, 416, 300, 832, 384),
			"world between kit bar and nav stays world");
		// cycling: wrap both ways, none-selected, empty, single
		check(creatureCycleIndex(0, 3, +1) == 1, "next creature advances");
		check(creatureCycleIndex(2, 3, +1) == 0, "next creature wraps to first");
		check(creatureCycleIndex(0, 3, -1) == 2, "prev creature wraps to last");
		check(creatureCycleIndex(2, 3, -1) == 1, "prev creature goes back");
		check(creatureCycleIndex(-1, 3, +1) == 0, "next with none selected picks first");
		check(creatureCycleIndex(-1, 3, -1) == 2, "prev with none selected picks last");
		check(creatureCycleIndex(-1, 0, +1) == -1, "no creatures cycles to none");
		check(creatureCycleIndex(0, 1, +1) == 0, "single creature stays");
		check(creatureCycleIndex(5, 3, +1) == 0, "stale selection restarts at first");
	}
	// zoom overlay levels (c2-android13): exactly 25/50/75/100
	{
		check(zoomStepLevel(0.25f, 1) == 0.5f, "zoom + 25 to 50");
		check(zoomStepLevel(0.5f, 1) == 0.75f, "zoom + 50 to 75");
		check(zoomStepLevel(0.75f, 1) == 1.0f, "zoom + 75 to 100");
		check(zoomStepLevel(1.0f, 1) == 1.0f, "zoom + clamps at 100");
		check(zoomStepLevel(1.0f, -1) == 0.75f, "zoom - 100 to 75");
		check(zoomStepLevel(0.25f, -1) == 0.25f, "zoom - clamps at 25");
		check(zoomStepLevel(0.6f, 1) == 0.75f, "zoom + from pinch 60 to 75");
		check(zoomStepLevel(0.6f, -1) == 0.5f, "zoom - from pinch 60 to 50");
		check(clampZoomLevel(3.0f) == 1.0f && clampZoomLevel(0.1f) == 0.25f, "saved zoom clamps 25-100");
		// +/- buttons zoom at the Hand (c2-android75): the world
		// point under the Hand's screen place stays under it.
		// Hand 600px across, camera 1000, 50% -> 100%: world
		// under hand 1000+1200=2200, new camera 2200-600=1600.
		check(zoomAnchoredCamera(1000, 600, 0.5f, 1.0f) == 1600, "zoom + anchored at hand keeps world point under hand");
		// Hand 100px across, camera 500, 100% -> 25%: world
		// under hand 600, new camera 600-400=200.
		check(zoomAnchoredCamera(500, 100, 1.0f, 0.25f) == 200, "zoom - anchored at hand keeps world point under hand");
		// Hand at the left/top edge: camera does not move.
		check(zoomAnchoredCamera(700, 0, 0.25f, 1.0f) == 700, "zoom anchored at edge hand leaves camera");
		// Hand at the right edge (832), 25% -> 50%: world under
		// hand 3328, new camera 3328-1664=1664 (bounds/wrap in
		// Camera::moveTo then apply to this result).
		check(zoomAnchoredCamera(0, 832, 0.25f, 0.5f) == 1664, "zoom anchored at right-edge hand");
		// Round trip returns the camera exactly.
		check(zoomAnchoredCamera(zoomAnchoredCamera(1234, 456, 0.75f, 0.25f), 456, 0.25f, 0.75f) == 1234, "hand-anchored zoom round trip");
		// Pinch restored to android74 (c2-android76): pinch does
		// not take the Hand-anchor branch -- it anchors at its
		// midpoint through the verbatim android74 setZoom body.
		// The button helper is that same android74 camera math
		// (wx = cam + anchor/oldzoom; cam' = wx - anchor/newzoom)
		// evaluated at the Hand, and a midpoint anchor gives a
		// different camera than a Hand anchor when they differ.
		check(zoomAnchoredCamera(1000, 600, 0.5f, 1.0f) == (1000 + 600 / 0.5f) - 600 / 1.0f,
			"button hand anchor = android74 anchor math at the hand");
		check(zoomAnchoredCamera(1000, 200, 0.5f, 1.0f) != zoomAnchoredCamera(1000, 600, 0.5f, 1.0f),
			"pinch midpoint anchor is not the hand anchor");
		TouchRect zp = zoomPlusRect(832), zm = zoomMinusRect(832);
		TouchRect pw = powerOverlayRect(832);
		check(pw.x == 784 && pw.y == 4 && zp.x == pw.x && zp.y == 52 && zm.y == 100 && pw.w == 44 && pw.h == 44 && zp.w == 44 && zp.h == 44 && zm.w == 44 && zm.h == 44, "power top-right, zoom +/- stacked under power, 44x44 squares");
		TouchRect sg = settingsOverlayRect();
		check(sg.x == 4 && sg.y == pw.y && sg.w == sg.h && sg.x + sg.w < pw.x, "settings gear square top-left, clear of power");
		// action bar (c2-android41/44/45/47): collapsed one 44x44
		// toggle at bottom right where the selector lived;
		// tap extends left revealing grab/drop/touch/tickle/spank/push/eye/
		// invisible/say/halo/unfollow/export/import (c2-android71)
		// in a row, tap again retracts right
		TouchRect nav = creatureNavRect(832, 384, 35);
		TouchRect collapsed = actionPanelRect(832, 384, 35, 0);
		TouchRect expanded = actionPanelRect(832, 384, 35, 1);
		TouchRect half = actionPanelRect(832, 384, 35, 0.5f);
		check(collapsed.w == 52 && collapsed.h == 52 && collapsed.x + collapsed.w == 832 - 10,
			"action bar collapsed is one 44x44 toggle at bottom right");
		check(collapsed.y + collapsed.h == 384 - 35 - 10 &&
			expanded.y == collapsed.y, "action bar bottom right where selector lived");
		check(expanded.w == 8 + 44 * 14 + 5 * 13 && expanded.x + expanded.w == 832 - 10 &&
			expanded.x < collapsed.x, "action bar extends out to the left at bottom right");
		check(half.w > collapsed.w && half.w < expanded.w && half.x + half.w == 832 - 10,
			"action bar slide keeps right edge anchored");
		check(expanded.x > kitPanelRect(832, 384, 35, 0, 13).x + kitPanelRect(832, 384, 35, 0, 13).w,
			"action bar expanded clears collapsed kit bar");
		TouchRect tog = actionPanelToggleLocal(expanded.w);
		check(tog.x + tog.w == expanded.w - 4 && tog.w == 44 && tog.h == 44,
			"action panel toggle rightmost 44x44, matching zoom/power");
		bool rowOk = true;
		for (int i = 0; i < 13; i++) {
			TouchRect b = actionButtonLocal(expanded.w, i);
			rowOk &= b.w == 44 && b.h == 44 && b.y == tog.y &&
				b.x == 4 + i * 49;
		}
		check(rowOk, "thirteen action buttons row of 44x44 squares, 5px gaps");
		check(actionButtonLocal(collapsed.w, 12).x < 4 &&
			actionButtonLocal(expanded.w, 0).x == 4,
			"action buttons hidden collapsed, revealed expanded");
		check(grabEnabled(false, true, false) && grabEnabled(false, false, true) &&
			!grabEnabled(true, true, true) && !grabEnabled(false, false, false),
			"grab only empty-handed with pickable under hand or selected+following");
		check(dropEnabled(true) && !dropEnabled(false), "drop only while carrying");
		check(touchEnabled(false, true, false) && touchEnabled(false, false, true) &&
			!touchEnabled(true, true, true) && !touchEnabled(false, false, false),
			"touch only empty-handed with touchable under hand or selected+following");
		check(tickleSpankEnabled(true, true, false) && !tickleSpankEnabled(true, false, false) &&
			!tickleSpankEnabled(false, true, false) && !tickleSpankEnabled(false, false, false),
			"tickle/spank when selected and following");
		check(tickleSpankEnabled(false, false, true) && tickleSpankEnabled(true, false, true) &&
			tickleSpankEnabled(false, true, true) && tickleSpankEnabled(true, true, true),
			"tickle/spank also when hand hovering over a creature");
		check(pushEnabled(false, true, true, false) && pushEnabled(false, false, false, true) &&
			!pushEnabled(true, true, true, true) && !pushEnabled(false, true, false, false),
			"push empty-handed on selected+following or hovered creature");
		check(sayEnabled(true) && !sayEnabled(false), "say entry needs only the hand, usable before it ever spoke");
		check(sayTextSendable("eat food") && sayTextSendable(" toy ") &&
			!sayTextSendable("") && !sayTextSendable("   ") &&
			!sayTextSendable(nullptr), "say entry: empty/whitespace sends nothing");
		TouchRect se = sayEntryRect(832, 384);
		check(se.y == 8 && se.y + se.h <= 384 * 0.55f &&
			se.x >= 0 && se.x + se.w <= 832 && se.w >= 520,
			"say entry top-anchored, entry+Send clear of the keyboard half");
		check(unfollowEnabled(true) && !unfollowEnabled(false), "unfollow only while following");
	}
	{
		TouchRect kit = fullscreenKitRect(832, 384);
		TouchRect x = kitCloseRect(832);
		check(kit.x == 0 && kit.y == 0 && kit.w == 832 && kit.h == 384, "fullscreen kit fills display");
		check(x.x + x.w == 832 && x.y == 0 && x.w >= 44 && x.h >= 36, "kit X top-right, finger-sized");
		TouchRect kit2 = fullscreenKitRect(3120, 1440);
		check(kit2.w == 3120 && kit2.h == 1440 && kitCloseRect(3120).x + 44 == 3120, "fullscreen kit scales with display");
	}
	// c2-android17: touch-drag scrolls kit content; click cancelled,
	// lift sends no second up, no long-press; disallowed drags and
	// plain taps unchanged
	{
		Rig r;
		r.t.uiScrollAllowed = [](float, float, float, float) { return true; };
		r.t.handle(Finger::down, 1, 950, 50, 0);
		r.t.handle(Finger::motion, 1, 950, 90, 100); // past slop: scroll starts
		r.t.handle(Finger::motion, 1, 950, 60, 150);
		r.t.tick(700); // held past long-press time while scrolling
		r.t.handle(Finger::up, 1, 950, 60, 800);
		int scrolls = 0, ups = 0; bool rd = false;
		for (auto& s : r.imgui) { scrolls += s == "scroll"; ups += s == "up"; rd |= s == "rdown"; }
		check(scrolls == 2, "kit content drag emits scroll deltas");
		check(ups == 1, "scroll drag cancels click once, lift sends no second up");
		check(!rd, "scroll drag is not a long-press right click");
		Rig r2;
		r2.t.uiScrollAllowed = [](float, float, float, float) { return false; };
		r2.t.handle(Finger::down, 1, 950, 50, 0);
		r2.t.handle(Finger::motion, 1, 950, 90, 100);
		r2.t.handle(Finger::up, 1, 950, 90, 150);
		int scrolls2 = 0, ups2 = 0;
		for (auto& s : r2.imgui) { scrolls2 += s == "scroll"; ups2 += s == "up"; }
		check(scrolls2 == 0 && ups2 == 1, "disallowed drag (scrollbar/slider) keeps native press");
		Rig r3;
		r3.t.uiScrollAllowed = [](float, float, float, float) { return true; };
		r3.t.handle(Finger::down, 1, 950, 50, 0);
		r3.t.handle(Finger::up, 1, 950, 50, 100);
		int scrolls3 = 0, ups3 = 0;
		for (auto& s : r3.imgui) { scrolls3 += s == "scroll"; ups3 += s == "up"; }
		check(scrolls3 == 0 && ups3 == 1, "plain kit tap unchanged by scroll-drag");
	}
	// c2-android64: every scrollable area scrolls independently
	// of the parent window -- one drag, one owner (the innermost
	// scrollable area where it started); leftover at its limit
	// is discarded, never chained to the parent. (James's Mind
	// Kit log: options pane hit its 36pt limit and the leftover
	// scrolled the parent kit to 88.)
	{
		// nested scrollable panes: the inner one owns the drag
		ScrollPaneRange nested[] = {{4, 36, true}, {0, 249, true}};
		check(independentScrollOwner(nested, 2) == 0,
			"independent scroll: inner pane owns drag, not parent");
		// a child with no scroll range is not a scrollable area:
		// the parent itself is the owner
		ScrollPaneRange plainChild[] = {{0, 0, true}, {0, 249, true}};
		check(independentScrollOwner(plainChild, 2) == 1,
			"independent scroll: non-scrollable child leaves parent as owner");
		// a NoScrollWithMouse child (Hatchery card) likewise
		ScrollPaneRange noScroll[] = {{80, 120, false}, {0, 249, true}};
		check(independentScrollOwner(noScroll, 2) == 1,
			"independent scroll: NoScrollWithMouse child leaves parent as owner");
		// horizontal-only inner area still owns the whole drag:
		// the parent does not move on the other axis either
		ScrollPaneRange horizOnly[] = {{120, 0, true}, {0, 249, true}};
		check(independentScrollOwner(horizOnly, 2) == 0,
			"independent scroll: horizontal-only pane owns drag outright");
		// nothing scrollable under the finger: no owner
		ScrollPaneRange none[] = {{0, 0, true}, {0, 0, true}};
		check(independentScrollOwner(none, 2) == -1,
			"independent scroll: no scrollable area, no owner");
		// mid-range: the owner takes the whole delta
		ScrollConsume mid = consumeScrollDelta(100, 200, -30);
		check(mid.scroll == 130 && mid.remainingFingerDelta == 0,
			"independent scroll: owner mid-range consumes whole drag");
		// reaching the bottom: owner clamps at its own extent;
		// the leftover is discarded by the caller, parent unmoved
		ScrollConsume bottom = consumeScrollDelta(190, 200, -30);
		check(bottom.scroll == 200 && bottom.remainingFingerDelta == -20,
			"independent scroll: owner clamps at bottom, leftover discarded");
		// at the bottom already: owner stays, nothing chains up
		ScrollConsume atBottom = consumeScrollDelta(200, 200, -30);
		check(atBottom.scroll == 200 && atBottom.remainingFingerDelta == -30,
			"independent scroll: owner at bottom does not pass drag to parent");
		// back to the top: same at the other end
		ScrollConsume top = consumeScrollDelta(10, 200, 30);
		check(top.scroll == 0 && top.remainingFingerDelta == 20,
			"independent scroll: owner clamps at top, leftover discarded");
		// horizontal axis is the same math
		ScrollConsume horiz = consumeScrollDelta(50, 60, -25);
		check(horiz.scroll == 60 && horiz.remainingFingerDelta == -15,
			"independent scroll: horizontal owner clamps, leftover discarded");
	}
	// kit pinch (c2-android22): second finger on interface zooms/pans canvas
	{
		Rig r;
		float ratio = 1, pdx = 0, pdy = 0; int pinches = 0;
		r.t.onUiPinch = [&](float ra, float dx, float dy, float, float) {
			ratio *= ra; pdx += dx; pdy += dy; pinches++;
		};
		r.t.handle(Finger::down, 1, 950, 50, 0);
		r.t.handle(Finger::down, 2, 1050, 50, 10);
		r.t.handle(Finger::motion, 2, 1150, 70, 100);
		check(pinches == 1 && ratio > 1.9f, "kit pinch emits zoom ratio");
		check(pdx > 40 && pdy > 5, "kit pinch emits midpoint pan");
		check(r.drain().empty(), "kit pinch sends no world events");
		r.t.handle(Finger::up, 2, 1150, 70, 200);
		r.t.handle(Finger::up, 1, 950, 50, 250);
		check(r.t.mode == TouchTranslator::Mode::idle, "kit pinch ends idle");
	}
	check(calendarTotalDay(0, 0, 0) == 1, "calendar total day starts at 1");
	check(calendarTotalDay(0, 0, 3) == 4, "calendar day 4 of spring");
	check(calendarTotalDay(0, 1, 0) == 5, "calendar continues past season, no reset to 1");
	check(calendarTotalDay(1, 0, 0) == 17, "calendar continues past year");
	// c2-android28: status total day beside tree-scroll season day (DATE, 0-3)
	check(calendarTotalDay(0, 1, 3) == 8 && calendarSeasonDay(3) == 3, "Day 8 total is Summer day 3 on the tree");
	check(calendarSeasonDay(0) == 0 && calendarSeasonDay(4) == 0, "season day wraps 0-3 like the tree scroll");
	check(calendarTotalDay(0, 2, 0) == 9 && calendarSeasonDay(0) == 0, "total day stays monotonic when season day wraps");
	// virtual mouse (c2-android42, James: "have swiping across
	// screen move the hand icon itself, like a virtual mouse,
	// right side controls cursor, c2-android48): swipe delta moves the Hand from
	// wherever it is, no jump to the finger; tap clicks at the
	// Hand; swipe past slop breaks follow (onSwipeDrag) once.
	{
		Rig r;
		float hx = 400, hy = 200;
		r.t.handScreenPos = [&](float& x, float& y) { x = hx; y = hy; return true; };
		int swipes = 0;
		r.t.onSwipeDrag = [&] { swipes++; };
		r.t.displayW = 832; r.t.displayH = 384;
		r.t.handle(Finger::down, 1, 500, 300, 0);
		auto ev = r.drain();
		check(ev.size() == 1 && ev[0].x == 400 && ev[0].y == 200,
			"virtual mouse: finger down does not move hand to finger");
		r.t.handle(Finger::motion, 1, 560, 260, 50); // delta +60,-40
		ev = r.drain();
		check(ev.size() >= 1 && ev.back().x == 460 && ev.back().y == 160,
			"virtual mouse: swipe delta moves hand itself");
		check(swipes == 1, "virtual mouse: swipe past slop breaks follow once");
		r.t.handle(Finger::motion, 1, 600, 260, 80);
		r.drain();
		check(swipes == 1 && r.t.handx == 500, "virtual mouse: follow-break only at swipe start");
		r.t.handle(Finger::up, 1, 600, 260, 100);
		r.drain();
		// tap elsewhere clicks at the Hand, not the finger; sync
		// takes the caller place (follow/pan moved it meanwhile)
		hx = 500; hy = 160;
		r.t.handle(Finger::down, 1, 50, 50, 1000);
		r.t.tick(1100);
		check(!anyButton(r.drain(), buttonleft), "virtual mouse: tap down alone no touch at hand");
		r.t.handle(Finger::up, 1, 50, 50, 1150);
		ev = r.drain();
		bool clickedHand = false;
		for (auto& e : ev)
			if (is(e, eventmousebuttondown, buttonleft) && e.x == 500 && e.y == 160)
				clickedHand = true;
		check(clickedHand, "virtual mouse: tap clicks at hand on release, not finger");
		// clamp at screen edges
		hx = 820; hy = 10;
		r.t.handle(Finger::down, 1, 500, 200, 2000);
		r.t.handle(Finger::motion, 1, 700, 0, 2050);
		r.drain();
		check(r.t.handx == 831 && r.t.handy == 0, "virtual mouse: hand clamps on screen");
		r.t.handle(Finger::up, 1, 700, 0, 2100);
		r.drain();
	}
	// swipe lift never clicks (c2-android43, James: "Lifting finger
	// off screen after swiping cursor to it triggers touch, it
	// shouldn't do that"): a fast swipe's movement can arrive mostly
	// in the lift coordinates, leaving the touch pending/pressed.
	{
		// quick swipe, motion coalesced: small motion, far lift
		Rig r;
		int swipes = 0;
		r.t.onSwipeDrag = [&] { swipes++; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.drain();
		r.t.handle(Finger::motion, 1, 110, 100, 30); // under slop
		r.drain();
		r.t.handle(Finger::up, 1, 220, 100, 50); // lift far from start
		auto ev = r.drain();
		check(!anyButton(ev, buttonleft) && !anyButton(ev, buttonright),
			"swipe lift (coalesced motion): no click/touch on lift");
		check(swipes == 1 && r.t.handx == 220,
			"swipe lift (coalesced motion): hand ends at lift place, follow breaks");
		check(r.t.mode == TouchTranslator::Mode::idle, "swipe lift: idle after");
		// and it does not arm a double tap for the next tap
		r.t.handle(Finger::down, 1, 220, 100, 200);
		r.t.handle(Finger::up, 1, 220, 100, 250);
		ev = r.drain();
		bool single = false;
		for (auto& e : ev)
			if (is(e, eventmousebuttondown, buttonleft) && e.clicks == 1)
				single = true;
		check(single, "swipe lift: next tap is a single tap, not a double");
	}
	{
		// finger held down a while, then lift far with no motion
		// past slop: no press ever landed, no touch at lift place
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(300);
		check(!anyButton(r.drain(), buttonleft), "held touch-down: no touch before swipe lift");
		r.t.handle(Finger::up, 1, 240, 100, 350);
		auto ev = r.drain();
		check(!anyButton(ev, buttonleft), "swipe lift after held down: no touch at all");
	}
	{
		// carrying: swipe lift must not drop what the Hand holds
		Rig r;
		r.t.handCarrying = [] { return true; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.drain();
		r.t.handle(Finger::up, 1, 240, 100, 50);
		auto ev = r.drain();
		check(!anyButton(ev, buttonright) && !anyButton(ev, buttonleft),
			"swipe lift while carrying: no drop, no click");
		// a still tap while carrying still drops (c2-android27)
		r.t.handle(Finger::down, 1, 240, 100, 1000);
		r.drain();
		r.t.handle(Finger::up, 1, 240, 100, 1050);
		ev = r.drain();
		check(anyButton(ev, buttonright), "tap while carrying still drops");
	}
	{
		// dragging lift: final segment moves the Hand, no click
		Rig r;
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.handle(Finger::motion, 1, 180, 100, 50); // past slop: dragging
		r.drain();
		r.t.handle(Finger::up, 1, 230, 100, 80);
		auto ev = r.drain();
		check(ev.size() == 1 && is(ev[0], eventmousemove) && ev[0].x == 230 &&
				!anyButton(ev, buttonleft),
			"dragging lift: final segment moves hand, no click");
	}
	// c2-android66 (James: joystick look/home unchanged, "let
	// it jump wherever peoples thumb comfortably lands on the
	// left side"): a left-side world drag engages the floating
	// pad centred on touch-down and pans (state published for
	// C2ToolBar); the Hand does not move, release returns the
	// pad home with no click/drop. Left tap still
	// selects/clicks, still long hold still grabs, right swipe
	// still moves the Hand, interface touch never floats.
	{
		Rig r;
		r.t.displayW = 832; r.t.displayH = 384;
		float hx = 400, hy = 200;
		r.t.handScreenPos = [&](float& x, float& y) { x = hx; y = hy; return true; };
		bool carrying = true; // release must not drop either
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 300, 0);
		r.drain();
		check(r.t.floatingCandidate && !floatingJoystickState().active,
			"left touch-down is a floating candidate, pad not yet jumped");
		r.t.handle(Finger::motion, 1, 110, 295, 30); // under slop
		r.drain();
		check(!floatingJoystickState().active && r.t.handx == 400 && r.t.handy == 200,
			"left touch under slop: no pad, Hand does not drift");
		r.t.handle(Finger::motion, 1, 160, 260, 50); // past slop: engage
		auto ev = r.drain();
		check(r.t.mode == TouchTranslator::Mode::joystick &&
				floatingJoystickState().active &&
				floatingJoystickState().centreX == 100 &&
				floatingJoystickState().centreY == 300 &&
				floatingJoystickState().fingerX == 160 &&
				floatingJoystickState().fingerY == 260 &&
				r.t.handx == 400 && r.t.handy == 200 &&
				!anyButton(ev, buttonleft) && !anyButton(ev, buttonright),
			"left drag: pad jumps to thumb landing, Hand untouched, no click");
		r.t.handle(Finger::motion, 1, 500, 200, 80); // cross middle: pad keeps drag
		r.drain();
		check(floatingJoystickState().active &&
				floatingJoystickState().fingerX == 500 &&
				r.t.handx == 400,
			"floating drag crossing middle stays joystick");
		r.t.handle(Finger::up, 1, 500, 200, 100);
		ev = r.drain();
		check(!floatingJoystickState().active && !r.t.floatingCandidate &&
				r.t.mode == TouchTranslator::Mode::idle &&
				!anyButton(ev, buttonleft) && !anyButton(ev, buttonright),
			"floating release: pad home, no click, no carrying drop");
		carrying = false;
		// coalesced left drag: movement only in lift coords
		r.t.handle(Finger::down, 1, 100, 100, 500);
		r.drain();
		r.t.handle(Finger::up, 1, 240, 100, 550);
		ev = r.drain();
		check(!anyButton(ev, buttonleft) && !anyButton(ev, buttonright) &&
				r.t.handx == 400 && !floatingJoystickState().active,
			"left coalesced drag lift: no click/drop, Hand untouched");
		// left tap still clicks at the Hand; long hold grabs
		hx = 400; hy = 200;
		r.t.handle(Finger::down, 1, 100, 100, 1000);
		r.t.handle(Finger::up, 1, 100, 100, 1050);
		ev = r.drain();
		bool clicked = false;
		for (auto& e : ev)
			if (is(e, eventmousebuttondown, buttonleft) && e.x == 400 && e.y == 200)
				clicked = true;
		check(clicked && !floatingJoystickState().active,
			"left tap still clicks at hand, pad stays home");
		r.t.handle(Finger::down, 1, 100, 100, 2000);
		r.t.tick(2500);
		ev = r.drain();
		check(anyButton(ev, buttonright) && !r.t.floatingCandidate,
			"left long hold still grabs, pad stays home");
		r.t.handle(Finger::up, 1, 100, 100, 2600);
		r.drain();
		// right swipe still moves the Hand (virtual mouse)
		hx = 400; hy = 200;
		r.t.handle(Finger::down, 1, 500, 300, 3000);
		r.drain();
		check(!r.t.floatingCandidate, "right touch-down is not a floating candidate");
		r.t.handle(Finger::motion, 1, 560, 260, 3050);
		r.drain();
		check(r.t.handx == 460 && r.t.handy == 160 &&
				!floatingJoystickState().active,
			"right swipe still moves Hand by finger delta");
		r.t.handle(Finger::up, 1, 560, 260, 3100);
		r.drain();
		// interface touch on the left never floats (fake kit
		// corner in Rig is x>900; use a left UI rect here)
		r.t.overInterface = [](float x, float y) { return x < 60 && y < 60; };
		r.t.handle(Finger::down, 1, 30, 30, 4000);
		r.t.handle(Finger::motion, 1, 120, 30, 4050);
		r.drain();
		check(r.t.mode == TouchTranslator::Mode::ui &&
				!floatingJoystickState().active,
			"left interface drag stays interface, no floating pad");
		r.t.handle(Finger::up, 1, 120, 30, 4100);
		r.drain();
		// second finger during a floating pan cancels it and
		// must not become a two-finger-tap right click
		r.t.overInterface = [](float, float) { return false; };
		r.t.handle(Finger::down, 1, 100, 300, 5000);
		r.t.handle(Finger::motion, 1, 170, 300, 5050);
		r.drain();
		check(floatingJoystickState().active, "floating pan engaged before second finger");
		r.t.handle(Finger::down, 2, 600, 300, 5100);
		r.drain();
		check(!floatingJoystickState().active, "second finger cancels floating pad");
		r.t.handle(Finger::up, 2, 600, 300, 5150);
		ev = r.drain();
		check(!anyButton(ev, buttonright),
			"second finger lift after floating pan: no right click");
		r.t.handle(Finger::up, 1, 170, 300, 5200);
		ev = r.drain();
		check(r.t.mode == TouchTranslator::Mode::idle &&
				!anyButton(ev, buttonleft) && !anyButton(ev, buttonright),
			"remaining finger lift after floating cancel: idle, no click");
	}

	// Cancelled left release parks MousePos offscreen (scroll /
	// long-press / pinch / system cancel), so the widget under
	// the finger cannot activate on the release; a genuine tap
	// release still lands at the finger.
	{
		auto parkedUp = [](const Rig& r) {
			for (size_t i = 0; i < r.imguiEv.size(); i++)
				if (r.imguiEv[i].what == 2)
					return r.imguiEv[i].x <= TouchTranslator::kParkedMousePos &&
						i > 0 && r.imguiEv[i - 1].what == 0 &&
						r.imguiEv[i - 1].x <= TouchTranslator::kParkedMousePos;
			return false;
		};
		// scroll cancel
		Rig r;
		r.t.uiScrollAllowed = [](float, float, float, float) { return true; };
		r.t.handle(Finger::down, 1, 950, 50, 0);
		r.t.handle(Finger::motion, 1, 950, 90, 100);
		check(parkedUp(r), "scroll cancel: left up parked offscreen");
		r.t.handle(Finger::up, 1, 950, 90, 200);
		// long-press cancel, then right click at the finger
		Rig r2;
		r2.t.handle(Finger::down, 1, 950, 50, 0);
		r2.t.tick(600);
		check(parkedUp(r2), "long-press: left up parked offscreen");
		bool rightAtFinger = false;
		for (auto& e : r2.imguiEv)
			if (e.what == 3 && e.x == 950 && e.y == 50)
				rightAtFinger = true;
		check(rightAtFinger, "long-press: right press still at the finger");
		r2.t.handle(Finger::up, 1, 950, 50, 700);
		// pinch cancel (second finger on the interface)
		Rig r3;
		r3.t.handle(Finger::down, 1, 950, 50, 0);
		r3.t.handle(Finger::down, 2, 1050, 50, 10);
		check(parkedUp(r3), "ui pinch cancel: left up parked offscreen");
		r3.t.handle(Finger::up, 2, 1050, 50, 100);
		r3.t.handle(Finger::up, 1, 950, 50, 150);
		// system cancel on the interface
		Rig r4;
		r4.t.handle(Finger::down, 1, 950, 50, 0);
		r4.t.handle(Finger::canceled, 1, 950, 50, 100);
		check(parkedUp(r4), "ui system cancel: left up parked offscreen");
		check(r4.t.mode == TouchTranslator::Mode::idle, "idle after ui cancel");
		// a cancel arms no double tap: the next quick tap is single
		r4.t.handle(Finger::down, 1, 950, 50, 200);
		int downClicks = 0;
		for (auto& e : r4.imguiEv)
			if (e.what == 1)
				downClicks = e.clicks;
		check(downClicks == 1, "ui cancel does not arm a double tap");
		r4.t.handle(Finger::up, 1, 950, 50, 300);
		// genuine tap release at the finger, not parked
		Rig r5;
		r5.t.handle(Finger::down, 1, 950, 50, 0);
		r5.t.handle(Finger::up, 1, 950, 50, 100);
		bool genuineUp = false;
		for (auto& e : r5.imguiEv)
			if (e.what == 2 && e.x == 950 && e.y == 50)
				genuineUp = true;
		check(genuineUp && !parkedUp(r5), "genuine ui tap release at the finger");
	}
	// Deferred drop: a new finger down takes over (no deferred
	// drop under the new touch); late pickup from the same grab
	// with no new finger still drops (covered above).
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(400); // grab, pickup queued
		r.drain();
		r.t.handle(Finger::up, 1, 100, 100, 1000); // lift: deferred drop armed
		r.drain();
		r.t.handle(Finger::down, 1, 300, 300, 1100); // new finger takes over
		r.drain();
		carrying = true; // pickup lands under the new touch
		r.t.tick(1200);
		check(r.drain().empty(), "new finger down clears deferred drop");
		// that touch's own tap lift drops it instead
		r.t.handle(Finger::up, 1, 300, 300, 1300);
		check(anyButton(r.drain(), buttonright),
			"takeover tap lift drops the late pickup itself");
	}
	// Second finger ending a grab: no drop, no deferred drop,
	// lifts inert (c2-android70 pinch boundaries).
	{
		Rig r;
		bool carrying = false;
		r.t.handCarrying = [&] { return carrying; };
		r.t.handle(Finger::down, 1, 100, 100, 0);
		r.t.tick(400); // grab, pickup queued
		r.drain();
		r.t.handle(Finger::down, 2, 200, 100, 500); // ends grab: deferred armed
		r.drain();
		r.t.handle(Finger::up, 2, 200, 100, 600); // two-finger tap: right press
		auto ev = r.drain();
		check(ev.empty(), "two-finger lift after grab: no right press/drop");
		carrying = true;
		r.t.tick(700);
		check(r.drain().empty(), "no deferred drop after grab cancelled by second finger");
		r.t.handle(Finger::up, 1, 100, 100, 800);
		r.drain();
	}
	// UI long-press excursion latch: wander past the slop and
	// return still is a drag, not a still hold.
	{
		Rig r; // scroll not allowed: press stays down, no scroll
		r.t.handle(Finger::down, 1, 950, 50, 0);
		r.t.handle(Finger::motion, 1, 950, 95, 100); // past slop
		r.t.handle(Finger::motion, 1, 950, 50, 200); // back to start
		r.t.tick(700);
		bool rd = false;
		for (auto& s : r.imgui) rd |= s == "rdown";
		check(!rd, "ui wander-and-return is not a long-press");
		r.t.handle(Finger::up, 1, 950, 50, 800);
		// small drift within the slop still long-presses
		Rig r2;
		r2.t.handle(Finger::down, 1, 950, 50, 0);
		r2.t.handle(Finger::motion, 1, 958, 56, 100);
		r2.t.tick(600);
		bool rd2 = false;
		for (auto& s : r2.imgui) rd2 |= s == "rdown";
		check(rd2, "ui drift within slop still long-presses");
		r2.t.handle(Finger::up, 1, 958, 56, 700);
	}
	// Back closes Eye View before quit, after popup/keyboard/kit
	{
		check(androidBackAction(false, false, false, true) == BackAction::closeEyeView,
			"Back closes Eye View before quit");
		check(androidBackAction(false, false, true, true) == BackAction::closeKit,
			"Back closes kit over Eye View first");
		check(androidBackAction(true, false, false, true) == BackAction::closePopup,
			"Back closes popup over Eye View first");
		check(androidBackAction(false, false, false, false) == BackAction::quit,
			"Back quits with Eye View closed");
	}
	// Stale UI pinch: only Brain Viewer / Owner's Kit consume;
	// a pending gesture nobody took promptly is discarded.
	{
		check(UiPinch::GestureWindowAllowed("Brain Viewer") &&
			UiPinch::GestureWindowAllowed("Owner's Kit###kit_owners") &&
			UiPinch::GestureWindowAllowed("Owner's Kit###kit_owners/relmapview_1234"),
			"pinch allowed on Brain Viewer and Owner's Kit");
		check(!UiPinch::GestureWindowAllowed("Hatchery") &&
			!UiPinch::GestureWindowAllowed("##zoomoverlay") &&
			!UiPinch::GestureWindowAllowed("") &&
			!UiPinch::GestureWindowAllowed(nullptr),
			"pinch not allowed on other windows/overlays");
		UiPinch::Clear();
		UiPinch::AddGesture(2.0f, 10, 5, 100, 100);
		auto g = UiPinch::TakeGesture();
		check(g.scale > 1.99f && g.scale < 2.01f && g.dx == 10 && g.dy == 5,
			"fresh pinch gesture taken whole");
		UiPinch::AddGesture(2.0f, 10, 5, 100, 100);
		UiPinch::pendingSince() = std::chrono::steady_clock::now() -
			std::chrono::milliseconds(UiPinch::kMaxAgeMs + 1000);
		g = UiPinch::TakeGesture();
		check(g.scale == 1.0f && g.dx == 0 && g.dy == 0,
			"stale pinch discarded at take, not applied later");
		// stale leftovers do not merge into the next pinch
		UiPinch::AddGesture(4.0f, 40, 0, 0, 0);
		UiPinch::pendingSince() = std::chrono::steady_clock::now() -
			std::chrono::milliseconds(UiPinch::kMaxAgeMs + 1000);
		UiPinch::AddGesture(1.5f, 3, 0, 0, 0);
		g = UiPinch::TakeGesture();
		check(g.scale > 1.49f && g.scale < 1.51f && g.dx == 3,
			"stale pinch does not merge into a fresh one");
		UiPinch::Clear();
		check(UiPinch::Take() == 1.0f, "cleared pinch takes as none");
	}

	// android72 audit: swipe + second finger is not a two-finger
	// tap (no pickup/drop on lift)
	{
		Rig r;
		r.t.displayW = 1000; r.t.displayH = 600;
		r.t.handle(Finger::down, 1, 600, 300, 0);
		r.t.handle(Finger::motion, 1, 700, 300, 50); // swipe/dragging
		r.drain();
		r.t.handle(Finger::down, 2, 800, 300, 80);
		r.drain();
		r.t.handle(Finger::up, 2, 800, 300, 120);
		auto ev = r.drain();
		check(!anyButton(ev, buttonright), "swipe + second finger: no right press on lift");
		r.t.handle(Finger::up, 1, 700, 300, 150);
		check(r.t.mode == TouchTranslator::Mode::idle, "idle after swipe+second finger lifts");
	}
	// android72: quick one-finger-stationary pinch zooms, never
	// right-clicks/drops
	{
		Rig r;
		r.t.displayW = 1000; r.t.displayH = 600;
		r.t.handle(Finger::down, 1, 400, 300, 0);
		r.t.handle(Finger::down, 2, 600, 300, 10);
		r.drain();
		r.t.handle(Finger::motion, 2, 620, 300, 20); // +10% spread, one finger still
		r.drain();
		r.t.handle(Finger::up, 2, 620, 300, 30); // lift inside proof window
		auto ev = r.drain();
		bool pinched = false;
		for (auto& e : ev) if (e.type == eventpinch && e.pinch > 1.05f) pinched = true;
		check(pinched && !anyButton(ev, buttonright), "quick small pinch zooms, no right press");
		r.t.handle(Finger::up, 1, 400, 300, 40);
	}
	// android72: tap on creature while carrying selects only
	{
		Rig r;
		r.t.handCarrying = [] { return true; };
		r.t.onWorldTap = [](float x, float, bool) { return x > 400; };
		r.t.handle(Finger::down, 1, 500, 100, 0);
		r.drain();
		r.t.handle(Finger::up, 1, 500, 100, 100);
		check(!anyButton(r.drain(), buttonright), "tap creature while carrying: no drop");
		r.t.handle(Finger::down, 1, 200, 100, 300);
		r.drain();
		r.t.handle(Finger::up, 1, 200, 100, 400);
		check(anyButton(r.drain(), buttonright), "tap elsewhere while carrying still drops");
	}
	// android72: third finger keeps gesture inert until all lift
	{
		Rig r;
		r.t.displayW = 1000; r.t.displayH = 600;
		r.t.handle(Finger::down, 1, 400, 300, 0);
		r.t.handle(Finger::down, 2, 600, 300, 10);
		r.t.handle(Finger::down, 3, 500, 400, 20);
		r.drain();
		r.t.handle(Finger::up, 1, 400, 300, 300);
		r.t.handle(Finger::up, 2, 600, 300, 320);
		check(r.t.mode != TouchTranslator::Mode::idle, "third finger down: not idle");
		r.t.handle(Finger::down, 4, 200, 200, 340);
		r.t.handle(Finger::up, 4, 200, 200, 380);
		check(!anyButton(r.drain(), buttonleft), "fourth finger cannot tap under third");
		r.t.handle(Finger::up, 3, 500, 400, 400);
		check(r.t.mode == TouchTranslator::Mode::idle, "idle once every finger lifted");
	}
	// android77: tap outside a text box only dismisses the keyboard --
	// the whole touch is inert (no world click/drop, no interface
	// press), a second finger cannot turn it into a gesture, and the
	// next tap works normally. A tap the caller does not consume
	// (inside a text box) routes as before.
	{
		Rig r;
		bool keyboardUp = true;
		r.t.handCarrying = [] { return true; };
		// consume = keyboard up and tap outside the fake text box
		// (x 100..300, y 100..140)
		r.t.consumeTouchDown = [&](float x, float y) {
			return keyboardUp && !(x >= 100 && x < 300 && y >= 100 && y < 140);
		};
		// outside tap while carrying: no drop, no click, no imgui press
		r.t.handle(Finger::down, 1, 500, 300, 0);
		keyboardUp = false; // caller dismissed it
		r.t.handle(Finger::motion, 1, 560, 320, 50);
		r.t.handle(Finger::down, 2, 600, 300, 60); // second finger inert
		r.t.handle(Finger::up, 1, 560, 320, 100);
		r.t.handle(Finger::up, 2, 600, 300, 120);
		auto ev = r.drain();
		check(!anyButton(ev, buttonleft) && !anyButton(ev, buttonright),
			"keyboard-dismiss tap: no click, no drop");
		bool imguiPress = false;
		for (auto& e : r.imgui) if (e == "down" || e == "rdown") imguiPress = true;
		check(!imguiPress, "keyboard-dismiss tap: no interface press");
		check(r.t.mode == TouchTranslator::Mode::idle,
			"keyboard-dismiss tap: idle after lift");
		// next tap (keyboard down) works normally: carrying tap drops
		r.t.handle(Finger::down, 1, 500, 300, 300);
		r.drain();
		r.t.handle(Finger::up, 1, 500, 300, 400);
		check(anyButton(r.drain(), buttonright),
			"tap after dismissal works normally");
		// tap inside the text box is not consumed: interface routing
		keyboardUp = true;
		r.t.overInterface = [](float x, float y) {
			return x >= 100 && x < 300 && y >= 100 && y < 140;
		};
		r.imgui.clear();
		r.t.handle(Finger::down, 1, 200, 120, 600);
		r.t.handle(Finger::up, 1, 200, 120, 700);
		check(r.imgui.size() >= 2 && r.imgui[1] == "down",
			"tap in text box routes to the interface (tap to type)");
	}
	std::printf("%d/%d checks pass\n", checks - failures, checks);
	return failures ? 1 : 0;
}
