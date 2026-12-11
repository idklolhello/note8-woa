# Install helpers

PC-side scripts for the greatlte (Galaxy Note8) port. They talk to the phone
through `adb` while it is booted into **TWRP**. Every script verifies
`ro.product.device == greatlte` and resolves the block node by name before it
writes anything. Without `-Yes` they only check and print a dry run.

| Script | What it does |
| --- | --- |
| `flash-boot.ps1` | Backs up `BOOT`/`EFS`/`RECOVERY` once, flashes `boot-greatlte.img` to `BOOT`, verifies the write by reading it back. `-Restore -Yes` puts the backup back. |
| `install-drivers.ps1` | Stages a signed driver pack into the offline Windows image through a WinPE pass. |
| `winpe/install-drivers.cmd` | The WinPE side of that pass: `dism /Add-Driver`, Wi-Fi re-enumeration, BCD restore, reboot. |

## Driver pack layout

`install-drivers.ps1 -DriversDir <dir>` expects one folder per driver:

```
drivers/
  touch/    Exynos8895Touch.inf    Exynos8895Touch.sys    *.cat
  pen/      Exynos8895Pen.inf      Exynos8895Pen.sys      *.cat
  buttons/  Exynos8895Buttons.inf  ...
  battery/  Exynos8895Battery.inf  ...
  wifi/     Exynos8895Wifi.inf     ...
  mali/     Exynos8895MaliWddm.inf maliumd_*.dll *.cdf *.cat
```

Driver signing: the packages must be test-signed with a certificate that the
installed Windows already trusts in **Local Machine → Trusted Root** and
**Trusted Publisher**. The image installed by this project has it; a clean
image needs the certificate imported during setup (`SetupComplete.cmd`).

`-WinpeBcd` must point at a BCD store that boots the WinPE RAM disk. It is part
of your WinPE media, not of this repository.

## Why WinPE

USB does not work inside Windows on this port (no S2MM005 role-switch driver),
so there is no `adb`/`pnputil` path into a running system. The FAT `WIN_DATA`
partition doubles as the WinPE medium:

1. the script mounts `WIN_DATA` (`sda21` on the reference device) as `/tmp/w`;
2. pushes the pack to `/tmp/w/drivers` and `install-drivers.cmd` to
   `/tmp/w/install.cmd`;
3. replaces `EFI/Microsoft/Boot/BCD` with the WinPE store;
4. reboots. WinPE runs `W:\install.cmd`, which restores the Windows BCD from
   `bak-pen` first, installs the packages into `Y:`, then reboots to Windows.

`install-drivers.ps1` recommends `ControlSet001` when it touches offline hives
and never uses `diskpart remove letter=`.

## Full clean install

A fully automated "wipe Android and install Windows" flow is the next step and
is not in this tree yet. The manual reference procedure lives in
[../Docs/INSTALL.ru.md](../Docs/INSTALL.ru.md) and
[../Docs/GREATLTE.ru.md](../Docs/GREATLTE.ru.md); it uses the same FAT/WinPE
mechanism.
