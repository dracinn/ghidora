# STATE — aligned with apple-silicon-multios master plan
Updated: 2026-12-08

## Role
The bare-metal boot chain (m1n1 heritage): boot menu, input, framebuffer, payload loading, boot.bin composition. OS-agnostic by design — no Android specifics in the chain itself.

## Current state
- OpenBoot-style boot menu live: tiles/detail panel/countdown/Logs view/System view, correct 30-bit framebuffer colors
- spikbd: SPI3 HID driver, keyboard nav + trackpad pointer decode written
- `function-spi_en` GPIO enable fix committed — UNTESTED on hardware

## Deployed / live
ESP `EFI/boot.bin` at d69bcd6 embeds ghidora d69bcd6; recomposed on every ghidora change.

## Pending
- Boot-test the GPIO fix: arrows/enter/1-5/Tab/F1-F3/Esc, trackpad cursor+click
- If input still dead: consume `function-enable_cs`, `reset-sequence`, check pmgr/pinmux
- Trackpad scroll in Logs view; Y-axis sign/TP_DIV may need tuning
- Settings pane deferred: needs persistence design (ESP config file)

## Cross-repo rules
- Interface contracts live in `apple-silicon-multios/interfaces/` — implement, don't redefine.
- Build orchestration lives in `evox-build-infra` — don't fork pipeline logic into this repo.
- Nothing is released unless pinned in `evox-m1-manifest/pins/`.
