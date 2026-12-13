# Sexynos-WOA — Galaxy Note8 (greatlte)

Windows 11 ARM64 on Samsung Galaxy Note8 (SM-N950F, Exynos 8895).
Port of [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA) by
[idklolhello](https://github.com/idklolhello).

**English** | [Русский](README.ru.md)

## Disclaimer

Use at your own risk. I am not responsible for broken phones, broken SD cards,
lost data, or — as a meme — exploded batteries. If it catches fire, that's on
you.

## What works

- UEFI + UFS boot, boot menu
- Display + touch, S Pen
- Hardware buttons, battery/charger
- Wi-Fi (BCM4361)
- Mali-G71 (unstable)

USB host, audio, Bluetooth: not working.

## Install

See [Docs/INSTALL.md](Docs/INSTALL.md) and [Install/README.md](Install/README.md).

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes
```

## License

MIT. See [LICENSE](LICENSE).
