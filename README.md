# ssd1306_stats

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20A%20Coffee-support-yellow?logo=buy-me-a-coffee&logoColor=white)](https://buymeacoffee.com/redwolfelectronics)

If this helped you, [buy me a coffee](https://buymeacoffee.com/redwolfelectronics).

Linux kernel module for Raspberry Pi 4 that drives a 128x64 SSD1306 OLED
(I2C) as a live system stats display.

Shows 4 lines, refreshed every 2 seconds:

```
IP: 192.168.1.42
Mem: 512/3907MB
CPU: 12%
Temp: 47.3C
```

If no display is found at boot, the module logs an error and unloads
itself instead of hanging the system.

## Hardware

- Raspberry Pi 4 - Any will work, enable I2C in raspi-config
- SSD1306 128x64 OLED, I2C address `0x3C`, wired to I2C bus 1 (GPIO SDA/SCL)

## Build

Requires kernel headers for the running kernel (`raspberrypi-kernel-headers`
or `linux-headers-$(uname -r)`).

```
make
```

## Usage

```
make load     # insmod
make unload   # rmmod
```

Check `dmesg` for probe/init messages.

## Install as a service

```
make install
```

This copies `ssd1306_stats.service` to `/etc/systemd/system/`, then
enables and starts it so the module loads at boot. The service unit
currently points at `/home/martin/pi_display/ssd1306_stats.ko` — update
`ExecStart`/`ExecStop` in `ssd1306_stats.service` if deploying elsewhere.

## Files

- `ssd1306_stats.c` — driver source
- `Makefile` — build/load/unload/install targets
- `ssd1306_stats.service` — systemd unit for boot-time loading
- `spec.txt` — original design spec
