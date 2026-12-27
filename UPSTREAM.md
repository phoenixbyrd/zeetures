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
