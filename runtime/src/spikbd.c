/* SPDX-License-Identifier: MIT */
/*
 * spikbd.c — built-in keyboard and trackpad input for the ghidora boot menu.
 *
 * The keyboard/trackpad controller sits on the spi3 bus of Apple SoCs and
 * speaks an Apple-specific HID-over-SPI protocol. Packets are fixed 256-byte
 * frames; a READ packet carries one message, which for the keyboard is a
 * boot-protocol report (modifiers + up to 6 keycodes). The same transport
 * multiplexes trackpad reports, captured here for the pointer work.
 *
 * Polled FIFO mode only: no DMA, no IOMMU involvement, no interrupts.
 * Diagnostics are deliberate — this layer is validated on hardware.
 */

#include "types.h"
#include "utils.h"
#include "adt.h"
#include "adt_gpio.h"
#include "pmgr.h"
#include "string.h"
#include "bootmenu.h"

/* ---- Apple SPI controller registers (offset from mmio base) ---- */
#define SPI_CTRL            0x000
#define SPI_CTRL_RUN            BIT(0)
#define SPI_CTRL_TX_RESET       BIT(2)
#define SPI_CTRL_RX_RESET       BIT(3)
#define SPI_CFG             0x004
#define SPI_CFG_MODE            GENMASK(6, 5)
#define SPI_CFG_MODE_POLLED     0
#define SPI_CFG_WORD_SIZE       GENMASK(16, 15)
#define SPI_CFG_WORD_SIZE_8B    0
#define SPI_CFG_FIFO_THRESH     GENMASK(18, 17)
#define SPI_CFG_FIFO_THRESH_8B  0
#define SPI_STATUS          0x008
#define SPI_PIN             0x00c
#define SPI_PIN_CS              BIT(1)
#define SPI_TXDATA          0x010
#define SPI_RXDATA          0x020
#define SPI_CLKDIV          0x030
#define SPI_RXCNT           0x034
#define SPI_TXCNT           0x04c
#define SPI_FIFOSTAT        0x10c
#define SPI_FIFOSTAT_LEVEL_TX   GENMASK(15, 8)
#define SPI_FIFOSTAT_LEVEL_RX   GENMASK(31, 24)
#define SPI_FIFO_DEPTH          16

/* ---- HID-over-SPI packet framing ---- */
#define PACKET_FLAGS_READ   0x20
#define DEVICE_KEYBOARD     0x01
#define DEVICE_TRACKPAD     0x02
#define MSG_REPORT          0x10
#define KBD_REPORT_ID       0x01
#define TP_REPORT_ID        0x02

struct spi_packet {
    u8 flags;
    u8 device;
    u16 offset;
    u16 remaining;
    u16 len;
    u8 data[246];
    u16 crc;
} PACKED;

struct spi_msg {
    u8 type;
    u8 device;
    u8 unknown;
    u8 msgid;
    u16 rsplen;
    u16 cmdlen;
    u8 data[0];
} PACKED;

struct kbd_report {
    u8 reportid;
    u8 modifiers;
    u8 reserved;
    u8 keycode[6];
    u8 fn;
} PACKED;

/* HID boot-protocol keycodes, only the ones the menu consumes */
#define KC_ENTER    0x28
#define KC_ESC      0x29
#define KC_RIGHT    0x4f
#define KC_LEFT     0x50
#define KC_DOWN     0x51
#define KC_UP       0x52
#define KC_1        0x1e
#define KC_5        0x22
#define KC_TAB      0x2b
#define KC_F1       0x3a
#define KC_F2       0x3b
#define KC_F3       0x3c

static u64 spi_base = 0;
static struct kbd_report kbd_prev;
static u64 spien_reg = 0;
static bool spien_active_high = true;

/* ---- SPI controller primitives ---- */

static void spi_cs(int assert)
{
    write32(spi_base + SPI_PIN, assert ? 0 : SPI_PIN_CS);
}

/* One full-duplex transfer of len bytes, FIFO-polled. */
static int spi_xfer(const u8 *out, u8 *in, u32 len)
{
    u32 txlen = len, rxlen = len;
    u32 guard = len * 64 + 100000;

    write32(spi_base + SPI_CTRL, SPI_CTRL_RX_RESET | SPI_CTRL_TX_RESET);
    write32(spi_base + SPI_TXCNT, txlen);
    write32(spi_base + SPI_RXCNT, rxlen);

    /* prime TX fifo */
    while (txlen > 0) {
        u32 fs = read32(spi_base + SPI_FIFOSTAT);
        u32 space = SPI_FIFO_DEPTH - FIELD_GET(SPI_FIFOSTAT_LEVEL_TX, fs);
        if (!space)
            break;
        write32(spi_base + SPI_TXDATA, out ? *out++ : 0);
        txlen--;
    }

    write32(spi_base + SPI_CTRL, SPI_CTRL_RUN);

    while ((txlen || rxlen) && guard--) {
        u32 fs = read32(spi_base + SPI_FIFOSTAT);
        u32 rxl = FIELD_GET(SPI_FIFOSTAT_LEVEL_RX, fs);
        while (rxlen && rxl--) {
            u32 d = read32(spi_base + SPI_RXDATA);
            if (in)
                *in++ = d & 0xff;
            rxlen--;
        }
        u32 space = SPI_FIFO_DEPTH - FIELD_GET(SPI_FIFOSTAT_LEVEL_TX, fs);
        while (txlen && space--) {
            write32(spi_base + SPI_TXDATA, out ? *out++ : 0);
            txlen--;
        }
    }

    write32(spi_base + SPI_CTRL, 0);
    return (txlen || rxlen) ? -1 : 0;
}

/* ---- GPIO bitbang for the keyboard-controller enable pin ---- */

static void spien_write(int level)
{
    if (!spien_reg)
        return;
    int phys = spien_active_high ? level : !level;
    u32 v = read32(spien_reg);
    v = (v & ~(u32)ADT_GPIO_PIN_DATA) | (phys ? ADT_GPIO_PIN_DATA : 0);
    write32(spien_reg, v);
}

/* ---- init ---- */

static int spikbd_init(void)
{
    printf("spikbd: init\n");

    int spi_node = adt_path_offset(adt, "/arm-io/spi3");
    if (spi_node < 0) {
        printf("spikbd: no /arm-io/spi3 in ADT\n");
        return -1;
    }

    int path[8], n = adt_path_offset_trace(adt, "/arm-io/spi3", path);
    u64 addr = 0, size = 0;
    if (n >= 0 && adt_get_reg(adt, path, "reg", 0, &addr, &size) == 0 && addr) {
        spi_base = addr;
    } else {
        printf("spikbd: spi3 reg unreadable\n");
        return -1;
    }
    printf("spikbd: spi3 at 0x%lx (0x%lx)\n", spi_base, size);

    if (pmgr_adt_power_enable("/arm-io/spi3") < 0)
        printf("spikbd: pmgr power enable failed (continuing — may already be up)\n");

    /* Controller defaults: polled mode, 8-bit words, manual CS idle high.
       Clock divider 8: with the usual 24–50 MHz reference this lands in the
       3–6 MHz range, comfortably under the 8 MHz device maximum. */
    write32(spi_base + SPI_PIN, SPI_PIN_CS);
    write32(spi_base + SPI_CLKDIV, 8);
    write32(spi_base + SPI_CTRL, SPI_CTRL_RX_RESET | SPI_CTRL_TX_RESET);
    write32(spi_base + SPI_CFG,
            FIELD_PREP(SPI_CFG_MODE, SPI_CFG_MODE_POLLED) |
            FIELD_PREP(SPI_CFG_WORD_SIZE, SPI_CFG_WORD_SIZE_8B) |
            FIELD_PREP(SPI_CFG_FIFO_THRESH, SPI_CFG_FIFO_THRESH_8B));

    /* Keyboard-controller enable/reset GPIO. Resolve from the ADT ipd node
       where possible; fall back to the j313 gpio0/pin-195 known answer. */
    struct adt_gpio_pin pin;
    bool have_pin = false;
    /* j313 ADT carries function-spi_en on the hid-transport child; probe the
       plausible node/property combinations in order. */
    const char *nodes[] = {"/arm-io/spi3/hid-transport", "/arm-io/spi3/ipd",
                           "/arm-io/dockchannel-mtp/mtp-transport/keyboard"};
    const char *candidates[] = {"function-spi_en", "function-enable_cs", "function-spien",
                                "function-enable"};
    for (size_t ni = 0; ni < sizeof(nodes) / sizeof(nodes[0]) && !have_pin; ni++) {
        int node = adt_path_offset(adt, nodes[ni]);
        if (node < 0)
            continue;
        for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
            if (adt_gpio_function_pin(adt, node, candidates[i], &pin) == 0) {
                have_pin = true;
                printf("spikbd: enable pin from %s %s\n", nodes[ni], candidates[i]);
                break;
            }
        }
    }
    if (have_pin) {
        spien_reg = pin.reg;
        spien_active_high = pin.active_high;
    } else {
        /* j313 fallback: gpio0 base from ADT, pin 195, active high. */
        int gpio0 = adt_path_offset(adt, "/arm-io/gpio0");
        int gpath[8];
        u64 gb = 0, gs = 0;
        int gn = adt_path_offset_trace(adt, "/arm-io/gpio0", gpath);
        if (gpio0 >= 0 && gn >= 0 && adt_get_reg(adt, gpath, "reg", 0, &gb, &gs) == 0 && gb) {
            spien_reg = gb + 195 * 4;
            spien_active_high = true;
            printf("spikbd: enable pin fallback gpio0/195\n");
        } else {
            printf("spikbd: no enable pin — controller may stay inert\n");
        }
    }

    if (spien_reg) {
        /* mode=out, then the reset pulse the controller wants */
        u32 v = read32(spien_reg);
        v = (v & ~(u32)ADT_GPIO_PIN_MODE) | (ADT_GPIO_PIN_MODE_OUT << 1);
        write32(spien_reg, v);
        spien_write(1);
        udelay(5000);
        spien_write(0);
        udelay(5000);
        spien_write(1);
        printf("spikbd: enable pin driven (reg 0x%lx)\n", spien_reg);
    }

    memset(&kbd_prev, 0, sizeof(kbd_prev));
    return 0;
}

/* ---- trackpad report layout (bcm5974 type-4 family) ----
 *
 * Header is 46 bytes; each finger adds 32 bytes of little-endian fields.
 * The controller hands us per-finger relative deltas, so the pointer does
 * not need absolute-range calibration.
 */
#define TP_HEADER_LEN   46
#define TP_FINGER_LEN   32
#define TP_OFF_NUMFING  30
#define TP_OFF_CLICKED  31
#define TP_FINGER_REL_X 8
#define TP_FINGER_REL_Y 10

/* units-to-pixels divisor for finger deltas, tuned on hardware */
#define TP_DIV 2

/* ---- key decode ---- */

static bootmenu_key_t keycode_to_bm(u8 kc)
{
    if (kc == KC_LEFT)  return BM_KEY_LEFT;
    if (kc == KC_RIGHT) return BM_KEY_RIGHT;
    if (kc == KC_ENTER) return BM_KEY_ENTER;
    if (kc == KC_ESC)   return BM_KEY_ESC;
    if (kc == KC_UP)    return BM_KEY_UP;
    if (kc == KC_DOWN)  return BM_KEY_DOWN;
    if (kc == KC_TAB)   return BM_KEY_TAB;
    if (kc >= KC_F1 && kc <= KC_F3)
        return (bootmenu_key_t)(BM_KEY_F1 + (kc - KC_F1));
    if (kc >= KC_1 && kc <= KC_5)
        return (bootmenu_key_t)(BM_KEY_1 + (kc - KC_1));
    return BM_KEY_NONE;
}

static bool key_in_report(const struct kbd_report *r, u8 kc)
{
    for (int i = 0; i < 6; i++)
        if (r->keycode[i] == kc)
            return true;
    return false;
}

/* ---- shared input state ---- */

static bootmenu_key_t kbd_pending = BM_KEY_NONE;
static s32 tp_acc_dx, tp_acc_dy;
static bool tp_button, tp_pressed, tp_released, tp_seen;
static u32 tp_debug_left = 8;
static u32 tp_report_count;

static void decode_keyboard(const u8 *data, u32 len)
{
    if (len < sizeof(struct kbd_report))
        return;
    const struct kbd_report *rep = (const struct kbd_report *)data;
    if (rep->reportid != KBD_REPORT_ID)
        return;

    static const u8 watch[] = {KC_LEFT, KC_RIGHT, KC_ENTER, KC_ESC, KC_UP, KC_DOWN, KC_TAB,
                               KC_F1, KC_F2, KC_F3,
                               KC_1, KC_1 + 1, KC_1 + 2, KC_1 + 3, KC_5};
    for (size_t i = 0; i < sizeof(watch); i++) {
        if (key_in_report(rep, watch[i]) && !key_in_report(&kbd_prev, watch[i])) {
            kbd_pending = keycode_to_bm(watch[i]);
            break;
        }
    }
    kbd_prev = *rep;
}

static s16 rd_le16s(const u8 *p)
{
    return (s16)((u16)p[0] | ((u16)p[1] << 8));
}

static void decode_trackpad(const u8 *data, u32 len)
{
    if (len < TP_HEADER_LEN)
        return;
    u8 numf = data[TP_OFF_NUMFING];
    u8 clicked = data[TP_OFF_CLICKED];

    tp_report_count++;
    if (!tp_seen) {
        tp_seen = true;
        printf("spikbd: trackpad report seen (len=%lu fingers=%u)\n", (unsigned long)len, numf);
    }
    if (tp_debug_left && numf) {
        tp_debug_left--;
        s16 rx = rd_le16s(data + TP_HEADER_LEN + TP_FINGER_REL_X);
        s16 ry = rd_le16s(data + TP_HEADER_LEN + TP_FINGER_REL_Y);
        printf("spikbd: tp fingers=%u clicked=%u f0rel=%d,%d len=%lu\n", numf, clicked, rx, ry,
               (unsigned long)len);
    }

    /* first finger drives the cursor while it is down */
    if (numf >= 1 && len >= TP_HEADER_LEN + TP_FINGER_LEN) {
        s16 rx = rd_le16s(data + TP_HEADER_LEN + TP_FINGER_REL_X);
        s16 ry = rd_le16s(data + TP_HEADER_LEN + TP_FINGER_REL_Y);
        /* trackpad y runs opposite the screen */
        tp_acc_dx += rx / TP_DIV;
        tp_acc_dy += -ry / TP_DIV;
    }

    bool btn = clicked != 0;
    if (btn && !tp_button)
        tp_pressed = true;
    if (!btn && tp_button)
        tp_released = true;
    tp_button = btn;
}

/* ---- message reassembly: reports may span several 256-byte packets ---- */

static u8 msgbuf[2048];
static u32 msglen;

static void process_message(void)
{
    if (msglen < sizeof(struct spi_msg))
        return;
    struct spi_msg *msg = (struct spi_msg *)msgbuf;
    if (msg->type != MSG_REPORT)
        return;
    u32 paylen = msglen - sizeof(struct spi_msg);

    if (msg->device == DEVICE_KEYBOARD)
        decode_keyboard(msg->data, paylen);
    else if (msg->device == DEVICE_TRACKPAD)
        decode_trackpad(msg->data, paylen);
}

static void spikbd_poll_once(void)
{
    struct spi_packet pkt;
    memset(&pkt, 0, sizeof(pkt));

    spi_cs(1);
    udelay(100); /* cs setup — device sheet asks ~65 us */
    int rc = spi_xfer(NULL, (u8 *)&pkt, sizeof(pkt));
    udelay(100); /* cs hold */
    spi_cs(0);
    udelay(250); /* inactive window between transfers */

    if (rc < 0)
        return;
    if (pkt.flags != PACKET_FLAGS_READ || pkt.len == 0 || pkt.len > sizeof(pkt.data))
        return;

    /* diagnostics: first N packets — device bytes + header fields, settles
       whether trackpad traffic exists at all vs reassembly breakage */
    static int pkt_dbg = 12;
    if (pkt_dbg > 0 && pkt.len) {
        pkt_dbg--;
        printf("spikbd: pkt off=%u rem=%u len=%u d0=%02x d1=%02x\n",
               (unsigned)pkt.offset, (unsigned)pkt.remaining, (unsigned)pkt.len,
               pkt.data[0], pkt.len > 1 ? pkt.data[1] : 0);
    }
    if (pkt.offset == 0)
        msglen = 0;
    if (msglen + pkt.len <= sizeof(msgbuf)) {
        memcpy(msgbuf + msglen, pkt.data, pkt.len);
        msglen += pkt.len;
    }
    if (pkt.remaining == 0)
        process_message();
}

static int spikbd_ensure_init(void)
{
    static int init_state = 0; /* 0 untouched, 1 ok, -1 dead */

    if (init_state == 0) {
        init_state = spikbd_init() == 0 ? 1 : -1;
        if (init_state == 1)
            printf("spikbd: keyboard input live\n");
    }
    return init_state;
}

bootmenu_key_t bootmenu_hid_poll_key(void)
{
    if (spikbd_ensure_init() < 0)
        return BM_KEY_NONE;

    spikbd_poll_once();
    bootmenu_key_t out = kbd_pending;
    kbd_pending = BM_KEY_NONE;
    return out;
}

bool bootmenu_hid_poll_pointer(bootmenu_pointer_t *out)
{
    if (spikbd_ensure_init() < 0)
        return false;

    spikbd_poll_once();
    if (!tp_seen)
        return false;

    out->dx = tp_acc_dx;
    out->dy = tp_acc_dy;
    out->button = tp_button;
    out->pressed = tp_pressed;
    out->released = tp_released;
    tp_acc_dx = 0;
    tp_acc_dy = 0;
    tp_pressed = false;
    tp_released = false;
    return true;
}

/* ---- status for the system view ---- */

void spikbd_status(int *kbd_live, int *tp_live, u32 *tp_reports)
{
    static int init_seen;
    if (kbd_live)
        *kbd_live = spikbd_ensure_init() > 0 ? 1 : (init_seen ? -1 : 0);
    if (spikbd_ensure_init() > 0)
        init_seen = 1;
    if (tp_live)
        *tp_live = tp_seen ? 1 : 0;
    if (tp_reports)
        *tp_reports = tp_report_count;
}
