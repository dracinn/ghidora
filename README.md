# Ghidora

The boot runtime and orchestrator for the bare-metal Apple Silicon
multi-OS project. Ghidora is bootable firmware-class code: it owns the
boot menu, input, kernel loading, manifests, transactional updates,
rollback generations and central boot logs. There is exactly one boot
project — this is it (decisions D8/D9 in apple-silicon-multios).

Initial target: MacBookAir10,1 (j313, Apple M1/T8103).

## Status

Bootstrap phase. Design and provenance documented in `docs/`; no code
migrated yet. The chain currently installed on the development machine
(menu-bearing, built from the aurora-silicon/aura fork) is the empirical
baseline Ghidora absorbs and replaces.

## Non-negotiable constraints

- Upstream AsahiLinux/m1n1 forbids AI-assisted work in its tree. No code
  may enter Ghidora through a path that violates that. The
  aurora-silicon/aura fork is the sole legitimate migration source for
  m1n1-heritage code. See `docs/PROVENANCE.md`.
- Boot-critical code is hardware-iterative: every runtime test is a
  physical reboot. Rollback generations and verified update transactions
  are safety machinery, not features.
- Apple's security model is a fixed constraint: boot-policy changes for
  the custom chain happen only from the paired recoveryOS in 1TR mode
  with owner authentication. Ghidora designs around it, never against it.
