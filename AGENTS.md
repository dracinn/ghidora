# AGENTS — ghidora build & deploy

## Build
```sh
PATH=/opt/homebrew/opt/llvm/bin:/opt/homebrew/opt/lld/bin:~/.cargo/bin:/opt/homebrew/opt/rustup/bin:$PATH \
  gmake -j8 USE_CLANG=1
# artifact: build/ghidora.bin
```

## CRITICAL gotchas
- **Canonical menu sources are `src/bootmenu.c`/`src/bootmenu.h`** — the build copies them
  into `runtime/src/`. Edits to runtime copies do NOT survive a rebuild. bmui/spikbd/fb live
  in runtime/src natively.
- boot.bin **embeds ghidora.bin** — after every build you must recompose, not copy:
  use `evox-build-infra/tools/esp/assemble_esp.py` (canonical) or `tools/ghidora_compose.py`
  directly with the Android spec (never the default fox initramfs spec).
- Framebuffer is **30-bit packed** (channels at bit offsets 2/12/22). Never hand-pack
  pixels; use the fb conversion helpers exported in fb.h.
- Font glyphs are ASCII-only — no Unicode arrows/box chars in UI strings.

## Test/verify
- No host test harness. Verification = boot test on j313 with the event tail visible
  (boot view shows last console lines) and Logs view (F2).
- Backups of boot.bin before each deploy are mandatory (assemble_esp does it).

## Input driver notes
- Hardware facts: `docs/J313-SPI-HID.md`; ADT checksum manifest in evox-build-infra/adt/.
- spikbd polls in FIFO mode; no DMA/irq. Trackpad = bcm5974 type-4-like frames,
  multi-packet reassembly, per-finger relative deltas.
