# Exynos 8895 driver status

**English** · [Русский](driver_status.ru.md)

Verified features on Galaxy S8 (`dreamlte`) with Windows 11 Pro ARM64 22621.1265. A successful device start and stability under load are separate results.

| Device | ACPI ID | Version | Driver class | Verified behavior |
| --- | --- | --- | --- | --- |
| Internal UFS | `EXYN8895` | `0.1.0.0` | SCSIAdapter | Boots and runs Windows on the reference expanded GPT. |
| USB controller | `PNP0D10` | Windows inbox | USB | xHCI USB Host. |
| Samsung Y761 touchscreen | `EXYN8896` | `10.0.22621.1194` | HIDClass | Up to 10 touches. |
| BCM4361 Wi-Fi | `EXYN8897` | `0.1.0.0` | Net | 2.4/5 GHz scanning and WPA2 connections. |
| Mali-G71 MP20 and display | `EXYN8898` | `1.0.0.4` | Display | **Unstable.** WDDM and Mesa Panfrost output to the 1440 × 2960 panel and render D3D11. Black screens and BSODs remain possible. Turn off Transparency effects. Stable 60 FPS is unverified. |
| Hardware buttons | `EXYN889A` | `1.0.0.1` | HIDClass | Volume, Power and Bixby. |
| Battery and RGB LED | `EXYN88B0` | `1.0.0.10` | Battery | MAX77865 fuel gauge, charge state and RGB LED display-off handling. |

Windows reports S0 Low Power Idle (Modern Standby). Sleep drain and resume reliability are unverified. Bluetooth and onboard audio are excluded from the install.

## Build and signing

Local packages use test signing. The Wi-Fi catalog is verified with `test-cert.pem`, the others with `cs-cert.pem`. Windows needs the package's matching public certificate and the test-signing boot option. For the working layout and the UEFI flags, see [installation](Docs/INSTALL.md) and [build](Docs/BUILD.md).
