# Display — SH8601 AMOLED

The T-Encoder-Pro's screen is a 1.2" round **SH8601** AMOLED (panel
DXQ120MYB2416A, 390×390, RGB565) driven over a **QSPI** bus. This document covers
how the `display` component brings it up, the non-obvious gotchas discovered
during bring-up, and a troubleshooting checklist.

- Code: [`components/display/`](../components/display/) (`display.c`, `display.h`)
- Driver: Espressif [`esp_lcd_sh8601`](https://components.espressif.com/components/espressif/esp_lcd_sh8601)
  managed component (v2.0.x) — **not** the 5.4-era LilyGO `cpp_bus_driver`.

## Public API

```c
esp_err_t              display_init(void);              // full bring-up; call once
esp_lcd_panel_handle_t display_panel(void);             // for esp_lcd_panel_draw_bitmap()
esp_err_t              display_set_brightness(uint8_t);  // 0 = off, 255 = max
void                   display_draw_test_pattern(void);  // RGBW colour bars
```

`DISPLAY_H_RES` / `DISPLAY_V_RES` (both 390) are exported from `display.h`.

## Bring-up sequence

`display_init()` performs these steps, in order:

1. **Power + reset (manual, GPIO).** Drive `VCI_EN` (GPIO3) high, wait ~120 ms for
   the rail to settle, then pulse `RST` high→low(100 ms)→high. The driver is told
   `reset_gpio_num = -1` so it does **not** also reset the panel.
2. **QSPI bus** on `SPI2_HOST` at 40 MHz (`SH8601_PANEL_BUS_QSPI_CONFIG`).
3. **Panel IO** (`SH8601_PANEL_IO_QSPI_CONFIG`, `quad_mode = true`,
   `lcd_cmd_bits = 32`).
4. **Panel driver** (`esp_lcd_new_panel_sh8601`) with our panel-specific init list
   and `flags.use_qspi_interface = 1`.
5. `esp_lcd_panel_init()` → `esp_lcd_panel_disp_on_off(true)` → set brightness.

### Init command list

The driver sends MADCTL (`0x36`) and COLMOD (`0x3A`) itself from
`rgb_ele_order` / `bits_per_pixel`, then runs our list, then
`disp_on_off()` sends Display On (`0x29`). Our `s_init_cmds`:

| Cmd | Param | Meaning |
|---|---|---|
| `0x11` | — (+120 ms) | **Sleep Out** |
| `0x13` | — | Normal display mode on |
| `0x53` | `0x28` | Write CTRL display: brightness ctrl + dimming |
| `0x63` | `0xFF` | Write HBM brightness |
| `0x51` | `0xFF` | Write display brightness (max) |
| `0x58` | `0x00` | Colour enhancement off |
| `0x29` | — (+10 ms) | Display On |

These values come from the LilyGO reference panel init.

## Gotchas (learned the hard way)

These three cost real debugging time. All produce a **black screen with a
completely clean log** — every call returns `ESP_OK` because QSPI has no readback,
so "success" tells you nothing about whether the panel understood anything.

### 1. Brightness commands must carry the QSPI write opcode

This was the one that kept the screen dark. On this panel every parameter command
goes on the wire as `{0x02, 0x00, cmd, 0x00}` + data. The `esp_lcd_sh8601` driver
frames its own commands this way internally, but **`esp_lcd_panel_io_tx_param()`
does not** — so any command you send directly must frame it yourself:

```c
// {0x02, 0x00, cmd, 0x00}  (lcd_cmd_bits == 32)
#define SH8601_PARAM_CMD(cmd) ((0x02 << 24) | (((cmd) & 0xFF) << 8))

esp_lcd_panel_io_tx_param(s_io, SH8601_PARAM_CMD(0x51), &level, 1);  // correct
esp_lcd_panel_io_tx_param(s_io, 0x51, &level, 1);                    // WRONG → 00 00 00 51
```

A raw `0x51` goes out as `00 00 00 51`, which the panel silently drops. The symptom:
init sets brightness `0x51 = 0x00` (correctly framed, via the driver), your "set
brightness to 255" afterward is ignored, and the panel sits at brightness 0 —
fully initialised and drawing pixels, but emitting no light. **A black AMOLED with
clean logs is brightness far more often than it is pixels or power.**

### 2. The driver never sends Sleep Out (`0x11`)

`esp_lcd_sh8601`'s built-in default init list does **not** include `0x11`, and
neither `panel_reset()` nor `panel_init()` issues it. An SH8601 boots in sleep
mode, so without `0x11` it ignores Display On and stays dark. You must supply a
panel-specific init list that starts with Sleep Out (we do).

### 3. Power/reset timing

`VCI_EN` (GPIO3) must be high **before** reset, with time for the rail to settle.
The panel also wants a wide (~100 ms) low reset pulse; `esp_lcd`'s built-in reset
only holds RST low for ~10 ms. We drive `VCI_EN`/`RST` manually with the LilyGO
reference timing and pass `reset_gpio_num = -1` so the driver doesn't override it.

## Pixel format / byte order

The panel expects **big-endian RGB565**. The test pattern stores colours with
`__builtin_bswap16()`; LVGL achieves the same with `lv_draw_sw_rgb565_swap()` in
its flush callback. If colours look swapped (red↔blue tints) but the image is
otherwise correct, this is the knob to flip — distinct from a black screen, which
is never byte order (white `0xFFFF` is byte-order-invariant).

## Troubleshooting checklist

Screen black, logs clean? Work down this list — roughly most→least likely:

1. **Brightness framing** (gotcha #1) — is `display_set_brightness()` using
   `SH8601_PARAM_CMD()`? Is `0x51` non-zero in the init list?
2. **Sleep Out** (gotcha #2) — is `0x11` first in the init list?
3. **VCI_EN** — is GPIO3 actually driven high? (`gpio_get_level(SCREEN_EN)` == 1)
4. **Reset timing** (gotcha #3) — manual reset present, driver `reset_gpio_num = -1`?
5. **Signal integrity** — drop `pclk_hz` to 10 MHz; if it lights up, it's wiring/speed.

Colours wrong (not black): see *Pixel format* above.

## Reference log (working)

```
I (1188) display: Initialise QSPI bus
I (1188) display: Install panel IO
I (1188) display: Install SH8601 panel driver
I (1188) sh8601: LCD panel create success, version: 2.0.1
I (1318) display: SH8601 390x390 ready
I (1338) display: test pattern drawn
```

## LVGL

LVGL 9.3 (managed component `lvgl/lvgl`) is bound to the panel by the
[`lvgl_port`](../components/lvgl_port/) component — hand-rolled rather than using
`esp_lvgl_port`, to keep the display path transparent and match the `display`
component's style.

```c
esp_err_t lvgl_port_init(esp_lcd_panel_handle_t panel, esp_lcd_panel_io_handle_t io);
bool      lvgl_port_lock(uint32_t timeout_ms);  // 0 = wait forever
void      lvgl_port_unlock(void);
```

Call `lvgl_port_init(display_panel(), display_io())` once, after `display_init()`.
It then:

1. `lv_init()`, and drives the LVGL tick from `esp_timer_get_time()` via
   `lv_tick_set_cb` (no separate periodic timer needed).
2. Creates a 390×390 display with **two partial-render draw buffers** of 39 lines
   each (~30 KB), allocated `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL`.
3. Registers a **flush callback** that byte-swaps to big-endian RGB565
   (`lv_draw_sw_rgb565_swap()` — see *Pixel format* above) then DMAs the area with
   `esp_lcd_panel_draw_bitmap()`. The panel IO's `on_color_trans_done` event calls
   `lv_display_flush_ready()`, so the flush is asynchronous.
4. Spawns the LVGL task running `lv_timer_handler()` under a recursive mutex.

### Gotcha: the SH8601 rejects odd-aligned windows

The panel only accepts **even** column/row window bounds. LVGL can invalidate
arbitrary (odd) areas, so `lvgl_port` registers an `LV_EVENT_INVALIDATE_AREA`
rounder that grows each area to even `x1`/`y1` and odd `x2`/`y2` (width and height
always even). Without it, partial flushes land shifted or torn.

### Thread safety

LVGL is **not** thread-safe. Any LVGL call from a task other than the LVGL task
(e.g. building UI from `app_main`) must be wrapped in
`lvgl_port_lock()` / `lvgl_port_unlock()`. The "Hello, LVGL!" label in
`app_main.cpp` (`show_hello_world()`) is the reference example.
