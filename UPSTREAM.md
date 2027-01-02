# Upstream tracking

This project (Creatures 2 for Android) is based on the Zeetures engine:

- Upstream: https://github.com/DotairZee/zeetures (branch `creature-mind`)
- Upstream base commit incorporated: `b2d5fdddf8f9c4fe2ab914ab9b2904bb5d49ef69` (v0.99.1)
- Android engine changes live in `zeetures-src/` on top of that base.

This repository is not a GitHub fork of Zeetures (it was created as its
own project), so GitHub's fork-sync does not apply. Instead, upstream is
tracked manually: a weekly check compares `DotairZee/zeetures`
`creature-mind` against the base commit above, applies new upstream
changes into `zeetures-src/` where possible while preserving the
Android changes, builds and tests, and updates this file's base commit
when an update is incorporated.

As of 2026-12-27 upstream `creature-mind` is at
`ae6c3dff095e702b59b23c55862580ba186e95e4` (35 commits ahead of the
base, up to v0.102.2); incorporating those is the first weekly run's job.

Update 2026-12-27: upstream ae6c3dff (v0.102.2, 35 commits) merged into
fork android branch and incorporated in c2-android25. App rebranded
Zeetures (icon/banner/label); package/data paths unchanged.
Note: original Creatures 2 exported creatures (.exp) and Zeetures
exports (.zex) are not interchangeable with original C2; no
compatibility fix is being pursued — this is Zeetures.

Update 2026-12-28: upstream 0a8ab66cdf885987d7982c0310c8697e510903b1
(v0.103.0, 8 commits past ae6c3dff) merged into fork android branch
and incorporated in c2-android28 (0.103.0-c2-android28), combined
with the status-bar total/season day display. Fork creature-mind
fast-forwarded to the same commit. One merge conflict
(Openc2eImGui.cpp: Android menu overlay vs upstream
BreedPictures::tick()) resolved by keeping both.

Update 2026-12-29: upstream 8f9870bdd7aba6963101573b89bb21bb6eeb431e
(v0.105.0, 15 commits past 0a8ab66c, covering v0.104.0 and v0.105.0)
merged into fork android branch and incorporated in c2-android29
(0.105.0-c2-android29). Fork creature-mind fast-forwarded to the
same commit. Upstream changes include the Breed Builder tutorial,
front/back sheets and four-letter breed slots, autosave without
stopping the game, and creatures looking about ahead of the tick
on several cores. Two merge conflicts resolved by keeping both:
Engine.cpp (Android/Exodus synchronous save vs upstream background
autosave and FinishSaving on quit/shutdown) and World.cpp
(Android touch/log includes vs upstream LookAhead include).

Update 2026-12-30: upstream 1276248f5c0de47d3ec9967fc1fbac5ba1a1ab69
(v0.108.0, 54 commits past 8f9870bd, covering v0.106.0, v0.107.0 and
v0.108.0) merged into fork android branch and incorporated in
c2-android61 (0.108.0-c2-android61). Fork creature-mind
fast-forwarded to the same commit. Upstream changes include
inbreeding harm and gene-based temperament/mind, creatures walking
hand in hand, Help > Record a Clip (GIF), the yo-yo, Breed Builder
sprite sheets and starting from any installed breed, Mind Kit
learned list, Relationships feelings bars, and many map/object
fixes (airlock interlock, lifts/boats carrying only what is aboard,
bees, lightning, Old Albia). Four merge conflicts: Engine.cpp
(Android hand/overWindow #endif kept, upstream hot-air shimmer
adopted), main.cpp (Android quit log line and upstream
ClipRecorder::beforeQuit() both kept), BreedBuilderExport.cpp and
CrashReport.cpp (upstream side taken: installed-breed sources in
the export readme, and ReportFiles folder/stamp/system text
replacing the local copies; same folder behaviour on Android).

Update 2026-12-31: upstream 66333c8f6e73533a49d87794a17b0d0f987e3476
(v0.109.3, 24 commits past 1276248f, covering v0.109.0-v0.109.3)
merged into fork android branch and incorporated in
c2-android67 (0.109.3-c2-android67). Upstream changes include a
hundred creature quirks, milk-seeking babies, a Popularity tab,
Preferences rooms layer and scrolling tabs, creatures heeding the
hand again with the Mind Kit showing what they were told and which
scent they follow, and fixes for eggs/fruit/locks, the incubator,
lifts and the milk dispenser. Two merge conflicts resolved by
keeping both: C2ToolBar.cpp (Android independently-scrolling keys
table kept over upstream tab-scroll) and CryolabKit.cpp (upstream
genus parameter plus Android FitScrollHeight). Fork creature-mind
could not be fast-forwarded this run: GitHub refused the push and
the merge-upstream API because upstream changed
.github/workflows/nightly.yml and the token lacks workflow scope;
android carries the merge, creature-mind stays at 1276248f until
the token gains workflow scope. The workflow file change itself
was kept out of the android merge for the same reason.

Update 2027-01-01: upstream bf18d1ea2e203bdc08b14c1e6b2100337f84f57c
(v0.111.0, 90 commits past 66333c8f, covering v0.110.0-v0.111.0)
merged into fork android branch and incorporated in
c2-android72 (0.111.0-c2-android72). Upstream changes include
the interface in 24 languages (incl. right-to-left Arabic and
Hebrew), colour-blind colours/marks, Choose a World copy/
protect/delete, coat gifts and drawbacks, talking under water,
and many creature/world fixes. Ten merge conflicts resolved by
keeping both sides (Android independent scrolling, fullscreen
kits and COB parse cache kept; upstream language/WorldActions
adopted). Fork creature-mind still could not be fast-forwarded:
upstream changed .github/workflows/nightly.yml earlier and the
token lacks workflow scope; android carries the merge,
creature-mind stays at 1276248f until the token gains workflow
scope. Daily audit fixes are listed in README-ANDROID.md
(c2-android72).

Update 2027-01-02: upstream 606b1a53ddf7526974bd42cec20fa4c1ccb61d6a
(v0.113.0, 59 commits past bf18d1ea, covering v0.112.0-v0.113.0)
merged into fork android branch and incorporated in
c2-android74 (0.113.0-c2-android74). Upstream changes include
the Bag of Holding, creature dances, superstitions, childhood
friends/relatives, overall health, signs over creatures with
Preferences boxes, GPU picture effects (leaves/water/glow/snow
by slope), Record a Clip up to two minutes, and new texts/Help
in 24 languages. Two merge conflicts resolved by keeping both
sides (Engine.cpp blitFinished plus Android hand handling;
workflow file kept out). Fork creature-mind still could not be
fast-forwarded: upstream changed .github/workflows/nightly.yml
and the token lacks workflow scope; android carries the merge,
creature-mind stays at 1276248f until the token gains workflow
scope. Daily audit fixes are listed in README-ANDROID.md
(c2-android74); picture effects are opt-in on Android.
