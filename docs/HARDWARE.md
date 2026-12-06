# Hardware

![Wiring: 5 V supply to VBUS and GND, KY-040 encoder to 3V3, GND, IO4, IO5, IO6, ToneX One on the USB-C port](wiring.svg)

## Board: Waveshare ESP32-S3-LCD-1.47B

Identified over USB on 2026-12-05 (esptool): ESP32-S3 (QFN56) rev 0.2,
8 MB octal PSRAM (embedded), 16 MB quad flash (W25Q128), native USB on
the USB-C port. Back up the factory image before the first flash
(`esptool.py read_flash 0 0x1000000 factory.bin`).

On-board parts (from Waveshare's schematic):

| Part | Pins |
| --- | --- |
| ST7789 1.47" 172×320 IPS, SPI | MOSI 45, SCLK 40, CS 42, DC 41, RST 39, backlight 46 (high = on, PWM) |
| WS2812B RGB LED | 38 |
| BOOT button | 0 (active low) |
| QMI8658 IMU (unused) | SDA 48, SCL 47 |
| microSD (unused) | 14–18, 21 |
| Battery ADC (unused) | 1 |
| USB-C | GPIO19 D−, GPIO20 D+ (native USB) |

## Header

```
 left row                      right row
 VBUS  ── 5 V in / out          TXD  (GPIO43, UART0 log out)
 GND                            RXD  (GPIO44)
 3V3   ── encoder +             BAT
 IO0   (BOOT, don't use)        GND
 IO2                            IO11
 IO3   (strapping, avoid)       IO10
 IO4   ── encoder SW            IO9
 IO5   ── encoder DT            IO8
 IO6   ── encoder CLK           IO7
```

## Power

The header's VBUS pin is tied straight to the USB-C connector's VBUS
through a 0 Ω resistor (R30). The board itself is fed from VBUS through a
Schottky diode (D1) into VSYS and its 3.3 V regulator. So 5 V on the
header VBUS pin:

- powers the ESP32 board, **and**
- appears on the USB-C VBUS pin, powering the ToneX One plugged into it.

Use a 5 V supply that can deliver the pedal's current plus ~200 mA
(1 A or more is comfortable). The ToneX One must be the only thing on the
USB-C port.

> **Never connect a computer to the USB-C port while 5 V is applied to the
> header.** The two supplies would be tied together and back-feed each
> other (and the computer). For flashing, remove the header supply first.

The USB-C port's CC pins have 5.1 kΩ pull-downs (device role). A ToneX
One accepts power on VBUS regardless; only USB hubs/cables that insist on
CC negotiation could be a problem — use a plain USB-C to USB-C (or the
pedal's own) cable directly.

## Rotary encoder

A KY-040 module:

| KY-040 | Board |
| --- | --- |
| + | 3V3 |
| GND | GND |
| CLK | IO6 |
| DT | IO5 |
| SW | IO4 |

The module's own 10 kΩ pull-ups are enough; the firmware also enables
the internal pull-ups. Decoding is the same full-step state table as the
C6 project, so one detent = one step. If it turns the wrong way, swap CLK
and DT or set *Reverse knob* in Settings.
