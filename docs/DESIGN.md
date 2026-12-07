# Ghidora v0 design

Scope decided by D8/D9: Ghidora is the unified boot runtime + orchestrator.
This document fixes v0's shape. It describes intent, not existing code.

## What v0 must do

Boot the development machine (j313) to a working menu that can load the
installed EvoX Android payload, with input working, and survive iteration
without bricking the boot path. Everything else is later.

## Boot object layout (inherited, proven)

The enrolled object is m1n1-lineage stage1, enrolled via
`kmutil configure-boot` with `--entry-point 2048 --lowest-virtual-address 0`.
stage1 locates the ESP by PARTUUID (compiled-in, patched by tooling) and
hands to the composed chain in `boot.bin`:

```
boot.bin composition (as installed and verified on the machine):
  m1n1 runtime + appended payloads: menu/bootmenu logic, u-boot (embedded
  but dead weight in the direct path — dropped in a future composition),
  then kernel+dtb+initramfs loaded from ESP files per boot variables.
```

ESP layout (as installed):

```
EFI/            m1n1.bin (stage1), boot.bin (chain)
evox/           Image (kernel), j313.dtb, initramfs-fox.img (OrangeFox)
boot variables: boot=<esp-uuid>;evox/Image;evox/j313.dtb;evox/initramfs-fox.img
                chosen.bootargs=console=tty0 debug earlycon clk_ignore_unused pd_ignore_unused
```

v0 absorbs this layout unchanged — it is verified-working machinery, and
first-boot validation happens against it. Redesign is post-v0.

## Runtime components Ghidora owns

1. **Menu rendering** — exists as seed (bootmenu.c/h, MIT): tile-based UI
   scaled for the j313 panel, geometry constants per-device.
2. **Input** — THE known gap. m1n1 lineage has no HID stack for this
   machine: no keyboard, no trackpad. v0's defining engineering problem.
   macOS parity is the bar; hardware facts come from observation, not
   guesses. ADB/serial-side input is a possible bootstrap crutch to
   evaluate.
3. **Kernel loading** — direct kernel+dtb+initramfs path already exists
   in the lineage (`boot=` variable semantics). Absorb, don't rewrite.
4. **Display/framebuffer** — lineage provides fb primitives the seed
   already uses.

## Orchestration components Ghidora owns (the D1 mandate)

1. **Boot manifest** — versioned entries (android / android-recovery /
   android-smoke taxonomy), hashes, rollback generation counter.
2. **Transactional ESP updates** — never file-by-file overwrites:
   compose, verify, write, digest-verify, atomically flip. The dd-roundtrip
   pattern is proven on this hardware (mtools unusable on 4K-native raw).
3. **Rollback generations** — boot objects retained per generation;
   failed boot detection reverts. v0 scope: manual rollback at minimum.
4. **Central boot logs** — boot-time events logged to a Ghidora-owned
   store on the ESP; OS-side tooling reads them. NOT recoveryOS —
   independent per D4.
5. **Registry consumption** — Ghidora reads the shared environment
   registry that ASMP writes (interface v1 to be defined in
   apple-silicon-multios/interfaces).

## Explicitly out of v0 scope

- Windows anything (awaits the alpha; 23.1GB reserve unallocated)
- Hypervisor/EL2 mediation of any kind
- Multi-device support beyond j313 (but per-device constants in tables,
  not scattered — the seed already does this)
- Upstreaming anything anywhere

## Safety mechanics inherited from the machine work

- abort-on-deviation verification at every write step
- whole-partition digest verification after ESP writes
- macOS snapshot diffing before/after any disk operation
- no persistent writes outside the designed paths
