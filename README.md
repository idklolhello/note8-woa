# Sexynos-WOA — Galaxy Note8 (greatlte)

Windows 11 ARM64 on the Samsung Galaxy Note8 (SM-N950F, Exynos 8895).
This tree is a **greatlte port** of [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA)
(the original project targets the Galaxy S8 / `dreamlte`), maintained by
[idklolhello](https://github.com/idklolhello).

**English** | [Русский](README.ru.md)

> Status: working private tree. The Note8 boots Windows 11 ARM64 from its own UFS.
> Touch, S Pen, buttons, battery, Wi-Fi and Mali-G71 are driven by the in-tree
> drivers. See [Docs/GREATLTE.md](Docs/GREATLTE.md) for the exact state.

## What is here

| Path | Contents |
| --- | --- |
| `Exynos8895Pkg/` | EDK II platform package: PEI/DXE, UFS, display, ACPI (DSDT), boot menu |
| `Drivers/` | Windows ARM64 drivers: UFS, touch, S Pen, buttons, battery, Wi-Fi, Mali WDDM |
| `Tools/` | Build helpers, image tools, ACPI generator, driver build scripts |
| `Docs/` | Build and install guides, framebuffer and USB notes, greatlte port log |
| `Install/` | PC-side helper scripts (backup, flash UEFI, stage drivers) |
| `reference/` | Device trees extracted from the phone's own `BOOT` image |

## Tested configuration

| Component | Value |
| --- | --- |
| Device | Galaxy Note8 SM-N950F (`greatlte`), Exynos 8895 |
| Bootloader | `N950FXXUGDZEA`, unlocked |
| Recovery | TWRP 3.2.3 (`omni_greatlte`) |
| Windows | Windows 11 Pro ARM64 22H2, build 22621 |
| Storage | Internal UFS LUN 0, 4096-byte logical sectors, 15,616,000 sectors |
| Firmware | Sexynos-WOA EDK II UEFI in `BOOT` |

## Hardware status (greatlte)

| Feature | Status | Notes |
| --- | --- | --- |
| UEFI, UFS boot, boot menu | Working | Windows / UEFI settings / TWRP |
| Display + touch | Working | 1440x2960, up to 10 touches |
| S Pen (Wacom W9018) | Working | Polled HID digitizer, pressure and tilt |
| Hardware buttons | Working | Volume up/down, Power, Bixby |
| Battery + charger | Working | Fuel gauge, charge state |
| Wi-Fi (BCM4361) | Working | 2.4/5 GHz, WPA2 |
| Mali-G71 / D3D11 | Working, unstable | Desktop composition can still trip the GPU |
| USB host (OTG) | **Not working** | S2MM005 role switch has no Windows driver |
| Audio, Bluetooth | **Not working** | No devices in DSDT yet |

## Building

The build is native Windows (MSYS2 + ARM GNU toolchain + EDK II) or WSL.
See [Docs/BUILD.md](Docs/BUILD.md) and [Docs/BUILD.ru.md](Docs/BUILD.ru.md).

Quick check of the source tree:

```sh
EDK2_DIR=/c/edk2 PACKAGES_PATH_OVERRIDE="@workspace" ./build.sh -D PLATFORM_GREATLTE=1
```

`PLATFORM_GREATLTE=1` selects the Note8 board. The default `0` keeps `dreamlte`.

## Installing

Start with [Docs/INSTALL.ru.md](Docs/INSTALL.ru.md) (or the English
[Docs/INSTALL.md](Docs/INSTALL.md)), then read
[Docs/GREATLTE.md](Docs/GREATLTE.md) for the Note8-specific differences:
the GPT layout, the FAT `WIN_DATA` partition that carries WinPE, and the
offline WinPE passes used to stage drivers.

A one-command installer is in [Install/README.md](Install/README.md):

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes
```

It backs up the phone, rebuilds the GPT (optional, erases Android), builds a
WinPE with the UFS driver from your ISO, writes the media to `WIN_DATA`,
flashes the UEFI image to `BOOT`, and reboots into an unattended install.

`Install/` also contains smaller helpers. They only touch the phone after an
explicit `-Yes` / confirmation, and they always verify the device codename
and the partition node first.

`prebuilt/` holds the UEFI image, the WinPE BCD store and the driver packages
signed with the project's test certificate, so the installer works without
building EDK2 or the WDK toolchain. Only public build outputs are there; the
private signing key is not.

## Not in the repository

Deliberately excluded, because they are either copyrighted or sensitive:

- Windows images (`install.esd`, `install.wim`, `boot.wim`) and WinPE media;
- the Mali UMD libraries taken from Samsung firmware;
- the Windows SDK/WDK NuGet tree;
- the driver test-signing **private key** (`*.pfx`, `*.p12`);
- Samsung/Broadcom firmware blobs taken from the phone
  (`/vendor/firmware`, S Pen firmware);
- full flash backups.

`reference/greatlte.dt` and `reference/dreamlte.dt` are compiled device trees
extracted from the phone's own firmware; they are kept because every register
value in this port comes from them.

## Credits

Based on [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA) by Lumid.
Device trees and hardware facts come from Samsung's released kernel sources and
the phone's own firmware. Windows and the Windows SDK/WDK are Microsoft property.

## License

MIT for the greatlte port work — see [LICENSE](LICENSE). Files that come from
EDK2 keep their `BSD-2-Clause-Patent` headers; third-party firmware and Windows
media are not distributed. Details in [NOTICE](NOTICE).

If you build on this port, keep the copyright notice: the installed Windows
shows `idklolhello` as the OEM (`Settings → System → About`), and that is the
intended attribution.
