# Migration plan — seed artifacts into Ghidora

Order of operations for absorbing existing work. Each step is a commit
boundary; nothing migrates without its license check (PROVENANCE.md).

## Step 1 — the menu seed (clean, do first)

Source: `evox-esp-work/aura/src/bootmenu.c`, `bootmenu.h` (uncommitted,
also in `evox-safekeeping/m0-snapshots/aura-bootmenu-uncommitted-20261206.tar.gz`)
License: SPDX MIT — clean.
Plus the integration diffs in the aura tree (Makefile, src/main.c —
snapshotted as aura-tracked-mods-20261206.patch).

## Step 2 — the chain composition tooling

Source: `evox-esp-work` compose/fill tooling (compose commands, the
`fill_stage1_config.py` mechanism, extraction utilities) — currently
living loose in the workspace. This becomes Ghidora's chain-build tooling.
License: project-authored, no constraint.

## Step 3 — the runtime base decision

The seed integrates against the m1n1 lineage runtime (fb.h, stdio etc).
Decide the mechanical shape of absorption: vendor the needed lineage
subset from the **aura fork** (never upstream m1n1) with per-file SPDX
preserved, or restructure early. Default: vendor minimal, restructure
only after v0 boots. Do not let restructuring precede first pixels.

## Step 4 — the update/transaction tooling

The ESP dd-roundtrip writer from the install machinery
(`/var/tmp/evox-install` lineage in evox-esp-work/install-run evidence)
becomes the core of the transactional updater. Project-authored.

## Explicitly NOT migrating

- u-boot (dead weight in direct path — do not carry into Ghidora)
- anything from upstream OpenBootProject (reference only)
- the asahi-installer-ref tree (read-only reference, remains external)
- Apple proprietary enrollment artifacts (never repo material)
