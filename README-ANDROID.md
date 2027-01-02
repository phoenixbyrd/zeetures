# Creatures 2 for Android

A separate app installing alongside the Zeetures Exodus build:
the Zeetures engine (DotairZee/zeetures, creature-mind fork of
openc2e) running **Creatures 2 as it was intended** — homeostat
creature mind, in-window kits, world saving/autosave, zoom +/-
buttons 25–100% — built for Android with the touch scheme and engine fixes
from the Exodus port (touch translator, long-hold grab, double tap,
CAOS null semantics, script-error logging, floated-UI anchoring,
moniker/born registration, CFG quoting/repair, silent save-on-quit).

- Package `com.james.creatures2`, label **Creatures 2**, portrait
  Albian-themed Play screen, game fullscreen landscape.
- Own keystore `android/creatures2.keystore` (load-bearing: updates
  must sign with it). APK `~/workspace/your_files/creatures2/creatures2.apk`.
- Data in `/sdcard/Creatures2/` (separate from `/sdcard/Zeetures`):
  game in `Creatures2/` (Eden.sfc, Images), worlds in
  `Creatures2/My Worlds`, log `Download/zeetures.log`.
- Import: GOG Albian Years Windows .exe (Inno Setup, own pure-Java
  extractor) or Linux .sh (MojoSetup), unpacked never run; C1+C2
  installers extract the C2 part; Exodus installers are refused
  plainly (they belong in the Zeetures app). Manual folder copy works.
- Touch: swipe moves the Hand cursor, joystick pad above the
  kit bar pans (back c2-android49), tap left,
  double tap double-click, long hold grab/carry (lift drops),
  two-finger tap right (pick up/drop), zoom +/- overlay. Kit bar
  bottom-left opposite the action bar, one icon per kit. Hand always
  drawn; File > Exit in the menu (c2-android6: menu popups are
  height-clamped to the screen with compact rows so Exit is
  reachable on a phone render; the c2-android5 Exit button was
  removed at James's correction; keyboard icon removed --
  Android raises its keyboard by itself for text fields) or
  Back saves and
  exits to the Play screen (game runs in its own process). Top
  menu collapses behind a Menu tab (c2-android2). Double tap is
  delivered to ImGui as a double click on the click frame
  (c2-android3: detection worked, ImGui's trickled event queue
  lost it; touch now feeds io directly). c2-android4: delivery
  is constrained to the same window, near the tap, within
  700ms -- a world double tap no longer leaks into a later
  interface click. World double tap (no original C2 world
  double-click exists): creature = select + camera follow,
  object/egg = activate. Native crash handler logs signal +
  fault address to Download/zeetures.log.
- Breed-pack download / update checks disabled (no system curl).
- No game data in the APK. Nothing published; Drive not mirrored.

Build: `./build.sh` (CMake/NDK native + aapt2/javac/d8/zipalign/
apksigner, release, arm64-v8a, minSdk 28 targetSdk 34).

Forked 2026-12-26 from `~/workspace/zeetures-android-port/` at
android21; the Exodus project is untouched.

## c2-android7: Android-centric audit
- File > Exit fixed for real: menu popup carries NoNavFocus and
  touch routing tested the composite NoInputs flag, so Exit taps
  routed to the world. Routing now tests NoMouseInputs alone and
  every popup (menu/combo/dialog) routes to ImGui, topmost first;
  tooltips never swallow taps.
- Back button Android semantics: closes popup/menu, then keyboard,
  then topmost kit; only then saves and exits.
- Long-press inside a kit/menu = right click (context actions);
  scroll drags never fire it. Two-finger tap = right click in world.
- Touch-sized shell: finger-sized menu rows (~22pt, File menu still
  fits 384pt height), larger frame padding/scrollbars/grabs,
  TouchExtraPadding hit boxes, rounded corners, resize from any
  edge/corner, every floating window clamped on-screen.
- Play screen respects system insets; footer documents gestures;
  quiet text actions are 48dp targets. Log share intent already
  present; storage /sdcard/Creatures2 + Download/zeetures.log.

## c2-android8: vertical world scrollbar + Breeder's Kit bars
- Breeder's Kit bars verified implemented: fill = chemical/255,
  green >70%, amber >40%, else red (needs inverted). A 0 row is
  an empty track because the chemical is 0 (baby hormones not
  yet produced), not a missing feature; chemicals read live
  from the creature's biochemistry.
- Vertical world scrollbar didn't work like the horizontal:
  16pt wide at the screen edge (~3mm), its window forced 32pt
  wide half off-screen by ImGui's minimum window size, arrows
  frame-height sized and clipped, bottom arrow under the
  horizontal bar's window, and holding the thumb still fired
  the long-press right click cancelling the drag. Now 28pt
  finger-sized bars both ways, windows exactly bar-thick and
  fully on-screen, BAR-square arrow buttons, no long-press on
  scroll bars, interactions logged to Download/zeetures.log.

## c2-android9: no scroll bars, menu overlay
- World scroll bars removed entirely (James): no vertical/horizontal
  bars, no dead edge touch zones, viewport offsets gone; camera pan
  is two-finger drag / Places / follow. Scroll-bar code guarded out
  of the Android binary; Preferences/MainMenu toggles hidden.
- Menu button moved to a top-right overlay that stays out in both
  states: "^ Menu" while open (tap hides), "v Menu" while closed
  (tap opens). Collapsed world is full height. Old top-left tab and
  in-bar Hide button gone.

## c2-android10: camera stops at world ends
- Horizontal camera no longer loops: Albia is a wraparound
  metaroom and checkBounds wrapped the view past either side.
  On Android it clamps to [roomX, roomX+width-viewWidth] at any
  zoom (sdlbackend/CameraClamp.h), covering two-finger pan,
  Places, follow, keys and CAOS (all funnel through moveTo).
  Simulation wrap untouched: creatures crossing the seam keep
  working, the camera stops at the edge and they leave the view.
  Clamped view draws no wrapped duplicate beyond the ends.
  Vertical top/bottom clamp unchanged.

## c2-android11: menu overlay stays in front
- Quitting with the menu open and relaunching left the "^ Menu"
  overlay behind the toolbar (saved ImGui focus/display order):
  dim under the toolbar, taps on it routed to MainMenuBar
  (James's log 2026-12-27). Overlay now forced to display front
  every frame and rendered fully opaque; startup log line records
  collapsed state, rect and alpha.

## c2-android12: joystick pad + Prev/Next creature
- Translucent joystick pad bottom-left (James: "Instead of two
  finger pan, let's add translucent left joystick pad to pan and
  travel the map"): analog deflection with deadzone, travel about
  one view per second at full tilt (same feel every zoom, capped),
  release recentres/stops, camera clamp at Albia's ends respected,
  deliberate pan breaks follow. Hidden while a kit/popup covers
  its corner; pad touch never moves the Hand or clicks the world;
  holding it still is not a long-press right click.
- Two-finger drag no longer pans (pinch zoom and two-finger tap
  right-click unchanged).
- "< name >" bar bottom-right: Prev/Next cycle living creatures
  (all genera, wrap, dead/exported skipped), select + go to +
  follow; name shows given name/genus and position (2/3), tapping
  it re-centres on the selected creature. Selections logged.
  Toolbar Next and Creatures menu selection unchanged.

## c2-android13: zoom +/- overlay, no pinch
- Hardwired power/exit icon button right of the Menu button
  (drawn power symbol; tap saves + exits to Play screen, same
  path as File > Exit, which remains in the menu), with "+"
  then "-" translucent finger-sized overlay buttons stacked
  under the power button (James: "Under menu add a + and
  then a - button for zoomin and get rid of pinch to zoom, zoom
  increments of 25% to 100% only"): levels exactly 25/50/75/100%,
  dimmed at the limits, always out/front like the menu overlay.
  Toolbar Zoom combo and View > Zoom In limited to the same
  range on Android; setZoom clamps 25-100% (saved higher zooms
  clamp on load); anchoring is view centre / followed creature,
  camera end-clamp holds.
- Pinch removed entirely: translator emits no pinch event, engine
  pinch handler and interface UiPinch gated off on Android.
  Two-finger tap right-click unchanged.

## c2-android14: full-width banner, no title bar
- Play/setup screen: James's Creatures 2 banner art (419x196)
  fills the entire top edge-to-edge, aspect preserved, directly
  under the status bar; cream hero card removed, tagline small
  below the banner, "Creatures 2" app/title bar removed
  (NoActionBar theme on SetupActivity). Status/nav insets still
  respected; status card, Play, Install, log, footer below.

## c2-android16: fullscreen kits, creature list

Kit windows (all C2 kits, Hatchery, Agent Injector, Breed Builder,
Preferences, Help, World Picker) open fullscreen top-level: title
bar and a finger-sized X at the very top, overlays/joystick/nav hide
while a kit is open so nothing covers the X, content scrolls both
ways (touch drag). Back or X closes the topmost kit. Long-hold the
creature name in the selector for a scrollable fullscreen list of
living creatures (name, genus, life stage); tap to select, go to
and follow.

## c2-android15: smaller square overlay buttons, hamburger menu
- Power and zoom +/- buttons smaller and square (44x44, was
  64x44 rectangles), right-aligned stack: power top, + under it,
  - under +. Menu button is now a hamburger (three drawn lines
  with a small up/down state chevron, amber while menu open),
  same 44x44 square left of the power button. All always
  front/opaque; routing rects updated; hamburger taps logged.
- Creature nav follow (James, same build): tapping the name in
  the selector goes to the creature and follows it continuously
  (centre-follow; Prev/Next too); tapping anywhere in the world
  unfollows (camera stays put, click still happens; double-tap
  a creature re-follows; joystick pan already unfollowed).
  Follow/unfollow logged.

## c2-android17: no minimize button, usable kit scrolling

Kit title bars have X only (minimize-to-chip removed on Android).
Kit scrollbars are finger-sized (28pt, was 16); holding the thumb
no longer becomes a long-press right click. Dragging kit content
scrolls it 1:1 (vertical drags; horizontal drags keep sliders and
the Hatchery egg strip unless nothing interactive is under the
finger); scrollbar thumb drag and track tap still work natively.
Scroll interactions log to Download/zeetures.log.
Play screen (same build): dark teal/purple theme matching the
banner, concise footer (tap to expand touch help). When the game
is installed there is no install prompt in the main UI; reinstall,
fresh start and the diagnostic log live in a quiet
"Repair / reinstall" overflow. Saved worlds are listed as cards
(name, creature/egg count, saved date) from <data>/Worlds --
Continue loads the newest, tapping a card loads that world
(--world=<name>), New world opens the in-game chooser.

## c2-android18: fullscreen kit routing, simpler Play screen

Fullscreen C2 kits ("Breeder's Kit###kit_breeders", Breed Builder)
were classified unnamed because their titles contain "##", so the
whole-display refusal routed their touches (scrollbar included) to
the world. Routing now reads the visible title before the ###id
suffix; 28pt scrollbars and content drag-scroll unchanged.
Play screen: nothing between banner and Play/Continue when
installed (world cards and repair overflow below the button);
instructions at the bottom in a translucent black box, one per line.
Horizontal loop scrolling restored (James, same build): Albia
wraparound camera loops the seam again; c2-android10 clamp reverted.

## c2-android19: popups above fullscreen kits

Fullscreen kits claimed display-front every frame, burying any
combo/menu/modal popup opened inside them (Mind Kit creature
selector dim behind the kit, unselectable). Kit and overlay
front-claims now skip while any popup is open; the popup keeps
the front until closed (Back closes it first), then the kit
reclaims it. Host ImGui sim reproduced the burial unguarded and
passes guarded.

## c2-android20: Creatures 2 only in the UI

James: "Only creatures 2 stuff." All user-facing text/branding is
Creatures 2: install screen and installer errors no longer mention
the other game/app (refusal reworded "That installer isn't
Creatures 2..."), native kit/toolbar/about strings say Creatures 2
(94 display literals), "Zeetures weather" is "Live weather", Help >
Creatures 2 on GitHub points at phoenixbyrd/creatures2-android.
Internal names stay invisible: file formats (.zeetures breed files,
preferences header), zeetures-art assets, log lines, comments.
About retains factual upstream credits (openC2e developers, fork
author) under the Creatures 2 name.

## c2-android21: Brain Viewer in the Tools menu

James asked how to see brain/neuron stuff; Brain Viewer existed
only in the engine's own Tools menu, which C2 mode doesn't show.
It is now in the C2 Tools dropdown after Mind Kit, opening the
existing Brain Viewer fullscreen kit for the selected creature.
Creature Grapher remains engine-menu only (not added).

## c2-android22: Brain Viewer pinch/pan + original tabs, hidden features
- Brain Viewer fits whole brain on open, pinch zoom around pinch centre +
  midpoint pan, one-finger drag pans, Fit/+/- buttons, tap neuron info.
  Original tabs: Activity (firing neurons, class 0 red / class 1 blue
  dendrites), Layout (lobes/grid), Decisions (decision lobe centred).
  Display options Class 0/Class 1/Grid checkboxes; Fire Neurons + Strength
  slider fires tapped neuron at that % (C2 brain).
- Hidden-feature audit: Creature Grapher added to Tools (responsive plot/
  lists); View gains Show Map, Fast Speed, Autokill; Creatures gains
  Create a Random Egg / Create a Debug Norn (engine Debug menu items C2
  mode hid). Breed Builder already reachable via Breeder's Kit.
- Kit pinch in translator (second finger on interface); world pinch
  still does nothing (zoom +/- overlay).

## c2-android23: power button asks before save & exit
An accidental corner tap on the power overlay saved and exited;
James chose confirm. Power tap now opens a modal "Save and exit?"
dialog (finger-sized Save & exit / Cancel; Back cancels, game
untouched). File > Exit unchanged -- confirm is power-overlay only.
Eye icon right of the bottom creature selector toggles Creature's
Eye View (what the selected creature is looking at); window clamped
on-screen, follows selection changes, tap eye or X closes.

## c2-android24: Eye View small box above joystick
James: "Make eye view show like this when clicking eye button,
small box above joystick". Eye View is now a compact fixed box
(176pt wide) anchored just above the bottom-left joystick,
clear of the creature selector and top-right overlays; title
(creature name) + picture + caption, X closes, eye button
toggles, follows selection changes. No drag/resize on Android.

## c2-android26: day no longer appears to reset
Status bar showed day-of-season (1-4, seasons are four days), so
Day 4 -> Day 1 each season looked like the day reset on
leave/return. It now shows the total day count from the saved
calendar (year/season/day), which WorldSave already persists;
calendar save/load is logged. Existing worlds migrate as-is.

## c2-android27: drop what the Hand is carrying
James could not drop an object in hand; his log shows repeated
left clicks on the carried agent. A world tap or still long hold
while carrying now sends the right press that drops (script 5)
instead of a left click, and a grab lift before the queued pickup
script ran drops deferred when carrying appears (empty grabs
expire silently). Long-hold grab/lift-drop and two-finger tap
right click unchanged.

## c2-android28: status day agrees with the tree scroll
The tree scroll shows CAOS DATE, the season day starting at 0
(0-3), while the status bar (c2-android26) shows the total day,
so "Day 8" beside a tree reading "3" looked contradictory. The
status bar now shows both with the season name, e.g.
"Day 8 (Summer day 3) Year 000"; the total day stays monotonic.

Also in c2-android28: upstream Zeetures v0.103.0 merged in
(population limit holds grendels/ettins, fertility by species kept
on reload, swimmers unstuck at the flooded volcano, underwater
look/"look what", Frog Norns hop by default, breed pictures saved
as PNGs).

## c2-android30: Zeetures.apk + daily update prompt with changelog
James: "the release apk should say Zeetures not creatures2, also
create an update system that triggers on the next open after 1am
the next following day or any day after the last play and gives
you the option to update the app to latest version" + "With
changelog". Release/delivered APK is now Zeetures.apk (package,
data, worlds, signing key unchanged; installs over c2-android29).
On the first open after 1:00 AM local on the day following the
last-play baseline (or any later day), the Play screen checks the
fork's latest GitHub release (phoenixbyrd/zeetures releases only);
if its c2-androidNN build is newer, a prompt shows the release
notes as the changelog with Update / Later. Update downloads
Zeetures.apk and opens the Android installer (unknown-apps
permission asked gracefully, install resumes on return). Later
dismisses for that open and asks again next qualifying open;
offline/check failure is silent and retries next open; no prompt
same day or before 1 AM next day. Daily upstream releases carry
changelog notes and the Zeetures.apk asset name.
Play screen (same build, James): big instructions block removed;
same guide in a translucent-black rounded popup behind a small
offwhite line-drawn ?-in-a-circle button. Play and
Repair/reinstall moved to the bottom; repair text in a thin red
outline box with corner radius matching the Play button.

## c2-android31: Play screen layout
Banner moved closer to the middle, a little higher than exact
middle. Play button smaller and centred with about 5px of border
around the words on all sides; Repair/reinstall the same compact
sizing centred under it (thin red outline, corners matching Play),
with the ? button on the same line as Repair, all the way right.
Tickle and Spank buttons on the right, centred vertically
between the zoom "-" button and the eye button with about 5px
between them; only active while a creature is selected and being
followed, pressing runs the original hand tickle (script 1) /
spank (script 0) path.

## c2-android32: manual update check
Compact "Check for update" button centred under Repair/reinstall
on the Play screen, matching the other buttons' style. Tapping it
checks the fork's latest GitHub release immediately, regardless of
the daily trigger: newer shows the changelog prompt with
Update / Later, current says you're up to date, and offline gets a
plain couldn't-check message.
Play-screen sizing corrected in the same build: banner moved up
into the upper area, and Play / Repair / Check for update are
properly sized finger-friendly centred buttons.
Guide popup has a thin line outline around the whole popup
element and around its Close button.

## c2-android33: Play screen layout

Banner dropped to about halfway between its c2-android32 upper
position and screen centre. Play button bigger (280x64dp) with a
theme-matched play icon beside the words. Repair/reinstall and
the update button are smaller on one centred line under Play;
update is a refresh icon only, no words, and the ? button is a
tad smaller on that same line.
Tickle/Spank are the same 36x36 square size as the
hamburger/power/zoom buttons on the right, drawn hand icons
with no words, still centred between "-" and the eye with a
5px gap and active only while selected and following.
Diagnostic log is Download/zeetures.log (fallback
/sdcard/Creatures2/zeetures.log) -- this is Zeetures, using
the Creatures 2 assets.

## c2-android34: Play screen tweak

Play icon on the right side of the Play words. Repair/reinstall
and the refresh update button are smaller and centred as a group
under Play; the ? help button is smaller and all the way right
on the same line.
In follow mode the Hand stays centred on the followed creature
at every zoom (25-100%), scaling along with the zoom instead of
drawing unscaled on top. The banner stays; the line under it
(its solid background band) is removed.

## c2-android35: no tap tooltips, themed world chooser

Button tooltips no longer appear on Android: touch has no hover,
so a tap left the tooltip lingering over the controls. Buttons
work exactly as before.
The Choose a World window sits over a Zeetures backdrop -- the
Play screen's teal-to-purple gradient with the Zeetures banner
art behind the window, which stays dark and readable over it.

## c2-android36: tickle/spank on hand hover

The Tickle and Spank buttons also work when the Hand is hovering
over a creature, not only while a creature is selected and being
followed. Hovering a living creature enables the buttons and makes
that creature the target; selected-and-following works as before.

## c2-android37: upstream version on Play screen, banner line fixed

The Play screen shows the upstream Zeetures version from the
official repo (e.g. "Zeetures v0.105.0"), centred at the very
bottom, derived from the versionName's upstream part so daily
upstream syncs update it automatically.
The thin line under the banner is gone: it was the loading
progress bar's track, shown while a world loaded / an update
checked and never hidden again on return to the Play screen.
refresh() now hides it; it still shows during actual loading,
update checks, and downloads. The banner itself is unchanged.

## c2-android48: left pan / right cursor, kit bar, no joystick

James: "left side screen pan and right side control cursor, so
we remove joystick pad and at bottom on left side opposite
action bar, make a similar bar extending to the right that
opens the kits, so each kit gets its own icon on the bar".
The side is decided where the touch starts (left half pans
grab-the-world style, right half moves the Hand like a virtual
mouse) and kept for the whole touch. Tap, long hold and
two-finger tap click/grab at the Hand on either side; a grab
drag still carries. The kit bar mirrors the action bar at the
bottom left: collapsed one toolbox toggle, tap extends right
with one toolbar applet icon per kit (Hatchery, Owner's,
Health, Graveyard, Breeder's, Science, Mind, Observation,
Agent Injector, Chronicles, Ecology, Breed Builder,
Achievements, and Cryolab once unlocked), lit amber while its
kit is open; tap again retracts. Eye View now anchors above
the kit bar.

## c2-android49: joystick back, menu button gone, settings gear

James: "Invert controls, up is up, down is down, left is left
and right is right. I think we can also remove the menu button
with the down arrow next to the quit button, only needed it to
access the kits... Top left add a setting icon that opens
preferences", then "Actually add joystick back in preferred
it". The joystick pad is back above the kit bar (bottom left,
clear of both bars; Eye View anchors above the joystick
again) and pans in the direction pushed -- up is up, down is
down, left is left, right is right. Left-side pan is gone; a
swipe on either side moves the Hand like a virtual mouse. The
hamburger menu button next to the power/quit button is
removed and the top toolbar/menu bar stays collapsed on
Android; kits live on the kit bar. A settings gear top-left
opens Preferences (drawn from the overlay now that the menu
bar no longer draws). Menu-only items with no other route:
File New/Open/Save/Save As/Base World/World Picker, creature
export/import, Sound toggles; View speech/thought bubbles,
Show Map, Fast Speed, Autokill; Camera halo and favourite
places; Tools Brain Viewer and Creature Grapher (not on the
kit bar); Creatures random egg / debug norn; Help topics,
tip, crash/sound reports, About; toolbar bands (play/pause,
speed, places, say, hand invisible/teach/push).
Play/install screen: no top text box (banner, buttons,
version/links only); the install button reads plain
"Install from GOG installer" (James: "Just needs a button
saying install from gog installer", no "( ... )" stuff,
"No top box with text"). Transient progress/error status
still shows while installing or checking updates.

## c2-android50: install screen buttons removed

The "Look in Download folder for installers" and
"Re-check /sdcard/Creatures2" buttons under Install are gone;
the Install button stays exactly where it was, and Diagnostic
log / refresh / repo links below are unchanged.

## c2-android51: Eye View moved/larger/movable, tap creature selects

James: "Move view window over more so we can make it larger,
being able to move window itself and resize is also ok".
Eye View's default is moved right, clear of the settings gear
and joystick and below the creature selector, and larger
(292pt wide, was 176pt). Drag its title bar to move it, drag
an edge/corner to resize (the picture keeps its 4:3 shape);
the chosen position/size is remembered and clamped on-screen
above the status bar. X closes, the action-bar eye toggles,
and it follows the selected creature as before.
Tapping a creature directly now selects it regardless of
where the Hand is (single tap selects only, double tap
selects and follows); tapping anywhere else still clicks at
the Hand.
The Play button alone moves up, centred between the banner
and the version line; Repair/refresh stay where they were,
same sizes/styles, links/version unchanged.

## c2-android52: Play under the banner, Install matches

James marked the area under the banner: "Move button to
around this area, and on install screen banner and install
button should live in same area too". Play moves up to just
under the banner (centre near 45% of the screen at phone
size, was ~63%); Repair/refresh, links and version keep
their exact places (the spacer split below the banner is
rebalanced, total weight unchanged). On the install screen
the Install button now lives in the Play button's container,
so banner and Install sit in the same area as banner and
Play; the empty space held for the removed Download-scan /
Re-check buttons is gone, and Diagnostic log / refresh /
links stay anchored at the bottom.

## c2-android53: Eye View opens at default, bars exclusive

James: Eye View "can be moved anywhere, just opens where
asked" -- every open now starts at the default position
(right of the gear/joystick, below the selector; only the
chosen size is remembered), and it can then be dragged
anywhere on the usable screen; the clamp only keeps the
whole window on the display above the status bar. The
action bar and kit bar are mutually exclusive: opening one
closes the other if it is open.

## c2-android55: Eye View resize triangle only

James: "Only that small blue triangle bottom right should
be used to resize". Eye View's Begin() now runs with
ImGui's resize-from-edges off (restored immediately after,
so other windows keep drag-any-edge resizing): exactly one
resize grip, the bottom-right triangle -- no edges, no
lower-left corner. Title-bar move anywhere, default open
position, remembered size, and the 4:3 picture shape are
unchanged.
Bottom centering (same build): the Repair button itself
is now centred on the screen -- an invisible spacer the
width of refresh + its gap balances the group, so refresh
no longer pulls Repair left of centre -- and the two repo
links sit in equal-width boxes with text pinned outward,
symmetric around the centred version. Nothing moved
vertically; banner and Play untouched.

## c2-android56: tap a creature selects and follows it

James: "Touching creatures does not select them properly",
then "tap creature where it is -> selected AND followed
(single tap)". Root cause: the finger-tap hit test used the
creature's 50px physics box, so tapping the head, arms or
legs drawn outside that box missed and the tap clicked at
the Hand (unfollowing) instead. The tap now tests the drawn
creature (opaque pixels, as the Hand's own click does), with
a finger-sized near-miss tolerance at any zoom, wrap-aware.
Single tap selects and follows; double tap same. Hit/miss,
world coordinates and zoom log to Download/zeetures.log.

## c2-android58: Repair button label

The Repair / reinstall button no longer carries the "..."
marker. Repair + refresh stay centred as one group on their
line, exactly as in c2-android57; nothing else changed.

## c2-android59: no update button on the install screen

The refresh/update button is removed from the install screen
only; the Play screen keeps its refresh beside Repair. The
removed row's height is held as empty space, so banner,
Install, Diagnostic log and the version/links line keep
their places. Nothing else changed.

## c2-android60: every scrollable area scrolls independently

James (Agent Injector): "Each scrollable area should fully
scroll independently of other elements... I can't scroll the
left side all the way unless I also scroll the right
downward", then "That goes for every scrollable area".

Root causes: (1) the Injector's panes were fixed 470pt tall
on a ~384pt display, so the left list's bottom was clipped
by the kit and only moving the parent (by dragging the right
pane) revealed it; (2) a touch-scroll drag followed whatever
window was hovered each frame, so crossing into a neighbouring
pane handed the drag to that pane; (3) the drag stopped at
the first scrollable window even when that window was already
at its limit, so leftover movement never reached the parent.

Fix, all kits: a scroll drag is captured at its start to the
innermost pane/list/table/popup under the finger and owns the
whole drag; that area consumes the movement first and only
the leftover at its top/bottom (or left/right) limit chains
to its ancestors -- never to a sibling pane. Scrollable
popups (combo/menu lists) now touch-drag scroll too, without
moving the kit behind them. Fixed-height scroll panes taller
than the visible kit (Agent Injector panes, Breeder's list/
chosen, Cryolab changes, Science organs/genes, Chronicles
story, Ecology census, Owner's life log, Preferences keys)
fit the visible height on Android, so their whole viewport
and scrollbar are on screen. Brain Viewer canvas, Eye View
move/resize, scrollbar thumbs, sliders/drag controls, the
Hatchery shelf strip and text editing keep their own drags.

## c2-android61: upstream v0.106.0-v0.108.0 merged

Daily upstream check 2026-12-30: 54 upstream commits
(8f9870bd..1276248f) merged into the android branch, no Android
changes dropped. Highlights: inbreeding does harm and compounds,
temperament/mind/grendel/ettin ways are genes with Breed Builder
controls, creatures walk hand in hand, Help > Record a Clip
(a few seconds of play as a GIF), a yo-yo that hangs from the
hand, Breed Builder sprite sheets saved/brought back and starting
from any installed breed, Mind Kit learned list, Relationships
feelings bars (including toward the hand), albino creatures snow
white, and many world fixes (seabed airlock interlock, lifts and
boats carry only what is aboard, bees, gentler surface lightning
with heat shimmer over lava, Old Albia sea/dome/pool). Four merge
conflicts resolved as recorded in UPSTREAM.md. Version
0.108.0-c2-android61, installs over c2-android60 keeping worlds
and data. Phone checks: install over c2-android60 with world
intact, Record a Clip makes a GIF, yo-yo from the hand, hand in
hand walking, Breed Builder sprite sheets, autosave and quit
save/reload unchanged.

## c2-android63: tap-select works across Albia's seam

James: "Was tapping a creature and it wouldn't select it",
zoomed in at 75%. His log: every tap that session landed at
world x 8594-9951 -- past Albia's right edge, in the wrapped
part of the view -- and every one logged "no creature". The
zoom transform was exact (69 screen px = 92 world px at
0.75); the seam was the bug. creatureTapAt looked the
metaroom up with metaRoomAt, which returns null outside the
metaroom's own bounds, so the wrap adjustment never ran and
creatures drawn in the wrapped part of the view could not be
tapped. It now uses wrappingMetaRoomNear (points within one
world width either side), so the tap x wraps onto the
creature. Miss logs now also name how far the nearest
creature was, in world px.

## c2-android66: floating joystick on the left side

James: "Keeping the joystick look as it currently is, have its
initial location where it is, but let it jump wherever peoples
thumb comfortably lands on the left side there".

The pad keeps its exact look and its home location above the
kit bar. A world drag starting on the left half centres the
same pad on the touch-down place and pans push-direction
(up is up, down is down, left is left, right is right);
release returns it home with no click and no carrying drop.
The pad takes the touch only once it becomes a drag, so a
left tap still selects/clicks and a still left long hold
still grabs; a right-side swipe still moves the Hand, and
interface touches (kits, bars, gear, selector, Eye View, the
home pad itself) never float. A second finger during a
floating pan cancels it without a right click.

## c2-android67: upstream v0.109.0-v0.109.3 merged

Daily upstream check 2026-12-31: 24 upstream commits
(1276248f..66333c8f) merged into the android branch, no Android
changes dropped. Highlights: a hundred creature quirks (with
tennis balls within reach), hungry babies seeking milk, a
Popularity tab in the Observation Kit, Preferences rooms layer
and shorter scrolling tabs, creatures heeding the hand again,
Mind Kit showing what they were told and which scent they
follow, and fixes for eggs, fruit and locks (incubator, lifts,
milk dispenser) plus the hidden floor by the treehouse gone.
Two merge conflicts resolved as recorded in UPSTREAM.md.
Version 0.109.3-c2-android67, installs over c2-android66
keeping worlds and data. Phone checks: install over
c2-android66 with world intact, quirks visible in play, babies
seek milk, Popularity tab, Preferences tabs scroll, hand
commands heeded, autosave and quit save/reload unchanged.

## c2-android70: smooth pinch zoom; creature touch selects only

James: "Add pinch to zoom back but make sure it's smooth, also
tapping or touching a creature only selects and follows it, all
actions done with action bar on creatures."

Pinch in the world zooms continuously, 1:1 with finger spread,
anchored at the pinch midpoint, clamped 25-100%; the +/-
buttons still step 25/50/75/100 (from a pinch zoom between
levels, + goes to the next level above, - below). A two-finger
drag does not zoom-flicker: the pinch engages only when both
fingers moved or the changed spread is sustained ~50ms.

Any non-action-bar press on a creature (finger tap/long hold/
two-finger tap on it, tap/long hold/two-finger at a Hand
hovering it, drop presses while carrying a creature) only
selects and follows it. Tickle, spank, touch, grab and drop on
creatures are action-bar actions. Objects, eggs and background
presses are unchanged.

## c2-android71: missing action-bar actions added

James: "Add missing" (the c2-android70 audit list). The action
bar now also carries push/shove, Invisible Hand toggle, Say
(tap repeats the Hand's last line; long-hold opens the speech
history to pick an older line), Halo toggle, explicit
unfollow, and export/import creature -- thirteen 44x44 buttons
in the same row and theme, with the game's own toolbar strip
icons where they exist. Export asks first, then the system
picker chooses where the .zex goes; import picks a .zex/.exp
through the system picker. Android picker content:// URIs are
staged through SDL file I/O into Exported Creatures, so a
failed export copy keeps the staged file and names it.

## c2-android72: upstream v0.110.0-v0.111.0 merged; daily audit

Daily upstream check 2027-01-01: 90 upstream commits
(66333c8f..bf18d1ea) merged, no Android changes dropped.
Highlights: interface in 24 languages (right-to-left Arabic/
Hebrew included), colour-blind colours and marks, Choose a
World copy/protect/delete with a big delete warning, coat
gifts/drawbacks, talking under water, damaged-file hardening.
Fork creature-mind still cannot fast-forward (workflow scope);
android carries the merge.

Audit fixes in this build: right-to-left touch routing (taps
land on the control seen, not its mirror); swipe+second finger
and quick/small pinch no longer become pickup/drop; tap on a
creature while carrying selects only; third/re-grip fingers
stay inert until all lift; Back works while typing, holding
Back does not cascade, Back closes Tip/Update/Clip; protected
worlds ask their password from Continue/world cards too, a
damaged lock.txt fails closed, folder-switch cannot open a
protected world silently, Save As/base copies keep protection;
a stranded save.old is recovered, staged export/import never
overwrites a kept creature file, import is disabled while
carrying; loading music honours saved sound settings and
world sounds no longer unmute against a saved off; art
re-extracts per APK version staged-then-swapped, Play tap no
longer freezes waiting for art; a cancelled update install is
remembered. Deferred, named: world-switch relaunch still exits
to Play, quit-save failure still silent, installer copy not
staged/swapped, Eye View corner overlap, COB cache field
staleness. Zero bugs is not claimed; the phone decides.

Version 0.111.0-c2-android72, installs over c2-android71
keeping worlds and data. Phone checks: install over with
world intact; language picker (try Arabic: taps land where
seen); pinch/swipe boundaries; protected world from Continue
asks password; Back closes Tip; loading music respects
settings; colour-blind marks; Choose a World copy/delete.

## c2-android74: upstream v0.112.0-v0.113.0 merged; daily audit

Daily upstream check 2027-01-02: 59 upstream commits
(bf18d1ea..606b1a53, v0.112.0-v0.113.0) merged, no Android
changes dropped. Highlights: the Bag of Holding (carry, copy,
pack and send objects and eggs; Space view where things stay
where left, with threads to like ones), creatures dance (nine
dances), superstitions, childhood friends and relatives by
relatedness, overall health, signs over creatures each with a
Preferences box, picture effects (autumn leaves, light in the
water, glow, snow settling by slope), Record a Clip up to two
minutes, new texts/Help in 24 languages. Two merge conflicts,
both kept both sides: Engine.cpp (upstream blitFinished finish
pass plus Android hand-drawn-in-world-target) and
.github/workflows/nightly.yml (kept out, token lacks workflow
scope; fork creature-mind still cannot fast-forward and stays
at 1276248f, android carries the merge).

Audit fixes in this build: picture effects are opt-in on
Android, not default-on -- they switch the whole renderer to
SDL's GPU/Vulkan one, unproven on the phone, so the proven
renderer stays default (Preferences > Display > Picture
effects > Turn On When Zeetures Next Starts tries them;
sharper-when-zoomed is hidden, Android zoom caps at 100%);
the effects startup guard clears after 30 ticks anywhere, so
Android killing the process at the world chooser does not mark
them failed; the snow map is rechecked until found, so art
extracting late no longer disables it for the session. The Bag
of Holding is on the kit bar (upstream opened it only from the
desktop menu/toolbar Android collapses); a still long-hold or
scroll-cancel in its Space view no longer takes the thing into
the Hand, and Space drags move things/pan instead of scrolling
the kit. Right-to-left: scrollbar-strip test uses logical x,
and the floating joystick pad draws under the thumb, not its
mirror. Launcher: a protected world asks its password even on
a Recents relaunch with a retained intent; new art extracts
even when the game is relaunched directly after an update
(cross-process lock, interrupted-swap recovery keeps the last
good art); busy state survives recreation and Back stays put
while installing/downloading; a downloaded update prompts
Install/Later on a fresh open instead of auto-launching the
installer, and Later clears it so a newer release can be
offered. Deferred, named: world-switch relaunch still exits
to Play, quit-save failure still silent, installer copy not
staged/swapped, Eye View corner overlap, COB cache staleness,
scroll re-decide latch. Note: rolling back to an older build
after saving drops Bag contents from the save (older builds do
not know the bag lines). Zero bugs is not claimed; the phone
decides.

Version 0.113.0-c2-android74, installs over c2-android73
keeping worlds and data. Phone checks: install over with
world intact; Bag on the kit bar (put in, Space view drag,
long-hold does not take out); dances/superstitions/signs;
picture effects still off by default, opt-in trial only if
wanted (background/return, frame rate); protected world from
Recents asks password; update prompt Later works.
