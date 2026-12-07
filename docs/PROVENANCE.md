# Provenance and licensing map

Every line entering Ghidora must trace to a legitimate source. Established
2026-12-06 from direct inspection of the trees.

## Sources and their terms

| Source | License | AI policy | Status for Ghidora |
|---|---|---|---|
| aurora-silicon/aura fork | mixed: Aurora contributions GPL-2.0-only, m1n1-heritage files mostly MIT (per-file SPDX) | AI-sanctioned (org policy) | **sole legitimate m1n1-lineage source** |
| AsahiLinux/m1n1 upstream | GPLv2 + MIT per-file | **AI forbidden upstream** | never copy from upstream directly; anything m1n1-heritage comes via the aura fork |
| bootmenu.c/h seed (uncommitted in aura, snapshotted in evox-safekeeping/m0-snapshots) | SPDX MIT | written AI-assisted in the sanctioned fork | clean seed, migrates freely |
| OpenBootProject/OpenBoot upstream | GPL-2.0-or-later | has its own strict AGENTS.md regime | conceptual reference only; no code copied at this time |
| Apple recovery artifacts (IPSW-extracted, in the enrollment payload) | Apple proprietary, booted not distributed | n/a | never in this repo — enrollment-time material only |

## License consequence for Ghidora

The seed is MIT, but absorbed runtime code will include GPL-2.0-only
Aurora contributions and GPL/MIT-mixed m1n1 heritage. Ghidora's effective
license will therefore be copyleft of some form. Exact choice (GPL-2.0-only
vs GPL-2.0-or-later) is a maintainer decision to make before the first
code import — flagged, not pre-decided.

## Per-file discipline

- Every migrated file keeps its original SPDX identifier and copyright lines.
- New Ghidora-authored files carry their own SPDX line from creation.
- No relicensing of anyone else's code, ever.
