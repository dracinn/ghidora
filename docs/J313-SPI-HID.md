# j313 (MacBookAir10,1 / T8103) Apple SPI HID Keyboard — Hardware Facts

All values below are **directly observed** from the machine's compiled DTB
(`evox-esp-work/payload/esp/evox/j313.dtb`). Nothing is guessed or recalled.

## Observed DTB nodes

### Parent SPI controller: `/soc/spi@23510c000` (`spi3`)

| Property | Observed value | Notes |
|---|---|---|
| `reg` | `0x23510c000`, size `0x4000` (16 KiB) | T8103 SPI3 MMIO window |
| `interrupts` | `0x0 0x269 0x4` | AIC IRQ `0x269`, level-high |
| `compatible` | `apple,t8103-spi`, `apple,spi` | Standard Apple Silicon SPI controller |

### Child device: `/soc/spi@23510c000/hid-transport@0`

| Property | Observed value | Decoded |
|---|---|---|
| `compatible` | `apple,spi-hid-transport` | Topcase keyboard + trackpad transport |
| `reg` | `0x0` | CS 0 |
| `spi-max-frequency` | `0x7a1200` | **8,000,000 Hz (8 MHz)** |
| `spi-cs-setup-delay-ns` | `0xfde8` | **65,000 ns (65 µs)** |
| `spi-cs-hold-delay-ns` | `0xfde8` | **65,000 ns (65 µs)** |
| `spi-cs-inactive-delay-ns` | `0x3d090` | **250,000 ns (250 µs)** |
| `spien-gpios` | `<phandle 0x41, pin 0xc3, flags 0x0>` | AP GPIO pin **195**, active-high |
| `interrupts-extended` | `<phandle 0x50, pin 0xd, flags 0x8>` | NUB/SMC GPIO pin **13**, level-low |

## Integration point in Ghidora

`src/bootmenu.h` already defines the weak hook:

```c
bootmenu_key_t bootmenu_hid_poll_key(void);
```

When a j313 SPI HID driver is implemented, it overrides `bootmenu_hid_poll_key()`
and returns `BM_KEY_LEFT` / `BM_KEY_RIGHT` / `BM_KEY_ENTER` / `BM_KEY_1..5`
without modifying any menu rendering or timeout logic.

## Unknowns — MUST be verified before writing driver code

1. `apple,t8103-spi` MMIO register map & FIFO/clock-gate sequence (verify against
   Linux `drivers/spi/spi-apple.c` and T8103 PMGR clock enable path).
2. Apple SPI HID framing (packet header, CRC16, device-ready handshake, HID
   boot-keyboard usage report parsing — verify against Linux
   `drivers/hid/spi-hid/spi-hid-apple-core.c`).
3. Whether iBoot leaves SPI3 powered and pin-muxed at handoff to Ghidora, or
   whether Ghidora must enable the PMGR power domain first (empirical hardware
   check on j313).
