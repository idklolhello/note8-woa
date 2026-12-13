![banner](banner.png)

# Sexynos-WOA — Galaxy Note8 (greatlte)

Windows 11 ARM64 on Samsung Galaxy Note8 (SM-N950F, Exynos 8895).
Port of [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA) by
[idklolhello](https://github.com/idklolhello).

**English** | [Русский](README.ru.md)

## Disclaimer

Use at your own risk. Not responsible for broken phones, SD cards, data loss,
or exploded batteries.

## What works

- UEFI + UFS boot, boot menu
- Display + touch, S Pen
- Battery/charger
- Mali-G71 (unstable)

Not working: buttons, Wi-Fi, USB host, audio, Bluetooth.

## Install (Note8 only)

[Install/README.md](Install/README.md) and
[Docs/GREATLTE.md](Docs/GREATLTE.md) (layout + differences).

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes
```

## License

MIT. See [LICENSE](LICENSE).

---

This project is 99.9% made by a neural network. sry
