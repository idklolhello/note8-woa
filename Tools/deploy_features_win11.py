#!/usr/bin/env python3
"""Deploy Exynos 8895 RGB LED (Battery), Hardware Buttons, Touch split, and Sleep/Panel updates to Win11."""

import argparse
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from windows_hive import (
    _ensure,
    _load_hivex,
    _set_val,
    BOOT,
    BOOT_SIZE,
    HIVEX_OPEN_WRITE,
    REG_SZ,
    replay_dirty_hive,
    sha256,
    WIN_BY_NAME,
)

ROOT = Path(__file__).resolve().parents[1]
INSTALL_LAUNCH_PS1 = r"""$log = "C:\features_launch.log"
function L([string]$m) {
    [System.IO.File]::AppendAllText($log, (Get-Date).ToString("o") + " " + $m + "`r`n", [System.Text.Encoding]::ASCII)
}
[System.IO.File]::WriteAllText($log, "=== features_launch " + (Get-Date).ToString("o") + " whoami=" + (& whoami 2>&1) + " ===`r`n", [System.Text.Encoding]::ASCII)
$launched = $false
for ($i = 1; $i -le 3; $i++) {
    try {
        L "Attempt $i Start-Process -Verb RunAs"
        $p = Start-Process -FilePath "powershell.exe" -Verb RunAs -WindowStyle Hidden -PassThru -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File C:\features-pkg\install_features.ps1'
        L ("Launched PID=" + $p.Id)
        $launched = $true
        break
    } catch {
        L ("Attempt $i failed: " + $_.Exception.Message)
        Start-Sleep -Seconds 2
    }
}
if (-not $launched) {
    L "Fallback Start-Process without RunAs"
    Start-Process -FilePath "powershell.exe" -WindowStyle Hidden -PassThru -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File C:\features-pkg\install_features.ps1' | Out-Null
}
"""

INSTALL_FEATURES_PS1 = r"""$log = "C:\features_install.log"
function Log([string]$msg) {
    $ts = (Get-Date).ToString("o")
    for ($i = 0; $i -lt 5; $i++) {
        try {
            [System.IO.File]::AppendAllText($log, "$ts $msg`r`n", [System.Text.Encoding]::UTF8)
            break
        } catch {
            Start-Sleep -Milliseconds 100
        }
    }
}
[System.IO.File]::WriteAllText($log, "=== features_install start " + (Get-Date).ToString("o") + " ===`r`n", [System.Text.Encoding]::UTF8)
try {
    $wp = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    $isAdmin = $wp.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    Log ("PID=" + $PID + " whoami=" + (& whoami 2>&1) + " IsAdmin=" + $isAdmin)

    $null = & reg.exe delete "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\RunOnce" /v InstallExynosFeatures /f 2>&1

    foreach ($inf in @(
        "C:\features-pkg\battery\Exynos8895Battery.inf",
        "C:\features-pkg\buttons\Exynos8895Buttons.inf",
        "C:\features-pkg\mali\Exynos8895MaliWddm.inf"
    )) {
        if (Test-Path $inf) {
            $res = & pnputil.exe /add-driver $inf /install 2>&1
            Log ("pnputil $inf rc=" + $LASTEXITCODE + ": " + ($res -join " | "))
        } else {
            Log ("Missing INF: $inf")
        }
    }

    # Restart Battery device so the updated Exynos8895Battery (with DisplayOff LED fix) binds immediately
    $rst = & pnputil.exe /restart-device "ACPI\EXYN88B0\0" 2>&1
    Log ("restart BAT0 rc=" + $LASTEXITCODE + ": " + ($rst -join " | "))
    $scan = & pnputil.exe /scan-devices 2>&1
    Log ("scan-devices rc=" + $LASTEXITCODE)
    Start-Sleep -Seconds 3

    # Ensure power button action triggers Sleep (1) on both AC and DC, and inspect powercfg /a
    $p1 = & powercfg.exe -setdcvalueindex SCHEME_CURRENT SUB_BUTTONS PBUTTONACTION 1 2>&1
    $p2 = & powercfg.exe -setacvalueindex SCHEME_CURRENT SUB_BUTTONS PBUTTONACTION 1 2>&1
    $p3 = & powercfg.exe -setactive SCHEME_CURRENT 2>&1
    $pa = & powercfg.exe /a 2>&1
    Log ("powercfg set DC/AC sleep rc=" + $LASTEXITCODE + " :: " + ($pa -join " | "))

    $pnp = Get-PnpDevice | Where-Object { $_.InstanceId -like "ACPI\EXYN*" -or $_.InstanceId -like "USB\ROOT_HUB*" } | Select-Object Status, Problem, Class, FriendlyName, InstanceId | Format-Table -AutoSize | Out-String
    Log ("Devices:`r`n" + $pnp)
} catch {
    Log ("ERROR: " + $_.Exception.ToString())
}
Log ("=== features_install end " + (Get-Date).ToString("o") + " ===")
"""


def patch_software_features(src: Path, dst: Path) -> None:
    lib = _load_hivex()
    shutil.copyfile(src, dst)
    h = lib.hivex_open(str(dst).encode("utf-8"), HIVEX_OPEN_WRITE)
    if not h:
        raise RuntimeError("hivex_open failed (SOFTWARE)")
    try:
        root = lib.hivex_root(h)
        runonce = _ensure(lib, h, root, ["Microsoft", "Windows", "CurrentVersion", "RunOnce"])
        cmd = (
            "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden "
            "-File C:\\features-pkg\\install_features_launch.ps1\x00"
        ).encode("utf-16le")
        _set_val(lib, h, runonce, "InstallExynosFeatures", REG_SZ, cmd)

        if lib.hivex_commit(h, str(dst).encode("utf-8"), 0) != 0:
            raise RuntimeError("hivex_commit failed (SOFTWARE)")
    finally:
        lib.hivex_close(h)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--boot-img", type=Path, default=ROOT / "out/win11-features/boot-win11.img")
    parser.add_argument("--skip-boot", action="store_true")
    args = parser.parse_args()

    touch_sys = ROOT / "out/touch-driver/Exynos8895Touch.sys"
    touch_cat = ROOT / "out/touch-driver/Exynos8895Touch.cat"
    batt_pkg = ROOT / "out/battery/package"
    btns_pkg = ROOT / "out/buttons-driver/package"
    mali_pkg = ROOT / "out/mali-wddm/package"

    required = [
        touch_sys, touch_cat,
        batt_pkg / "Exynos8895Battery.sys", batt_pkg / "Exynos8895Battery.inf", batt_pkg / "Exynos8895Battery.cat",
        btns_pkg / "Exynos8895Buttons.sys", btns_pkg / "Exynos8895Buttons.inf", btns_pkg / "Exynos8895Buttons.cat", btns_pkg / "Exynos8895Buttons-Test.cer",
        mali_pkg / "Exynos8895MaliWddm.sys", mali_pkg / "Exynos8895MaliWddm.inf", mali_pkg / "Exynos8895MaliWddm.cat",
        mali_pkg / "maliumd_fwd.dll", mali_pkg / "maliumd_arm64.dll", mali_pkg / "maliumd_x64.dll", mali_pkg / "maliumd_x86.dll",
    ]
    if not args.skip_boot:
        required.append(args.boot_img)
    for p in required:
        if not p.is_file():
            raise FileNotFoundError(f"Missing artifact: {p}")

    def adb(*cmd, check=True, timeout=180):
        res = subprocess.run(["adb", "-s", args.serial, *cmd], capture_output=True, timeout=timeout)
        if check and res.returncode != 0:
            raise RuntimeError(f"adb {' '.join(cmd)} failed: {res.stderr.decode(errors='replace')} {res.stdout.decode(errors='replace')}")
        return res

    def shell(cmd, check=True, timeout=60):
        wrapped = f"({cmd}); rc=$?; echo ''; echo \"__RC=${{rc}}__\""
        out = adb("shell", wrapped, check=check, timeout=timeout).stdout.decode(errors="replace")
        marker = out.rfind("__RC=")
        if marker < 0:
            if check:
                raise RuntimeError(f"Missing exit code marker for command: {cmd}\n{out}")
            return out.strip()
        end = out.find("__", marker + 5)
        rc = int(out[marker + 5:end])
        clean = out[:marker].rstrip()
        if check and rc != 0:
            raise RuntimeError(f"shell rc={rc} for `{cmd}`:\n{clean}")
        return clean

    assert shell(f"readlink -f {BOOT}") == "/dev/block/sda7"
    win_part = shell(f"readlink -f {WIN_BY_NAME}")
    assert win_part.startswith("/dev/block/sda")
    print("Target WIN:", win_part)

    # 1. Flash BOOT with updated ACPI/FADT/DSDT
    if not args.skip_boot:
        boot_data = args.boot_img.read_bytes()
        orig_boot = adb("exec-out", "cat", BOOT, timeout=60).stdout
        assert len(orig_boot) == BOOT_SIZE
        assert boot_data[:2048] == orig_boot[:2048]
        dt_size = struct.unpack_from("<I", boot_data, 40)[0]
        assert boot_data[-dt_size:] == orig_boot[len(boot_data) - dt_size:len(boot_data)]

        adb("push", str(args.boot_img), "/tmp/boot-win11-features.img", timeout=60)
        assert shell("sha256sum /tmp/boot-win11-features.img").split()[0] == sha256(boot_data)
        expected_boot_hash = sha256(boot_data + orig_boot[len(boot_data):])
        shell(f"dd if=/tmp/boot-win11-features.img of={BOOT} bs=1M && sync", timeout=60)
        assert shell(f"sha256sum {BOOT}").split()[0] == expected_boot_hash
        print("Flashed & verified BOOT:", expected_boot_hash)
    else:
        print("Skipping BOOT flash (--skip-boot)")

    # 2. Mount WIN rw cleanly per AGENTS.md, recovering dirty NTFS if needed and verifying /proc/mounts
    shell(f"umount /tmp/win 2>/dev/null || true; mkdir -p /tmp/win", timeout=30)
    shell(f"fsck.ntfs -d {win_part} && mount.ntfs -o rw {win_part} /tmp/win", timeout=60)
    mounts = shell("grep ' /tmp/win ' /proc/mounts", timeout=15)
    if win_part not in mounts and "fuseblk" not in mounts:
        raise RuntimeError(f"{win_part} not mounted on /tmp/win! /proc/mounts={mounts!r}")
    print("Mounted WIN:", mounts)
    try:
        # 2a. Update Exynos8895Touch.sys and safe Exynos8895MaliWddm.sys offline before RunOnce
        offline_targets = [
            (touch_sys, "/tmp/win/Windows/System32/drivers/Exynos8895Touch.sys"),
            (mali_pkg / "Exynos8895MaliWddm.sys", "/tmp/win/Windows/System32/drivers/Exynos8895MaliWddm.sys"),
        ]
        ds_touch = shell("ls -d /tmp/win/Windows/System32/DriverStore/FileRepository/exynos8895touch.inf_arm64_* 2>/dev/null || true", check=False)
        for d in ds_touch.splitlines():
            d = d.strip()
            if d:
                offline_targets.append((touch_sys, f"{d}/Exynos8895Touch.sys"))
                offline_targets.append((touch_cat, f"{d}/Exynos8895Touch.cat"))
        for lp, rp in offline_targets:
            adb("push", str(lp), rp, timeout=60)
            assert shell(f"sha256sum {rp}").split()[0] == sha256(lp.read_bytes())
        print("Updated offline drivers:", len(offline_targets), "files")

        # 2b. Stage C:\features-pkg\{battery,buttons,mali}
        shell("mkdir -p /tmp/win/features-pkg/battery /tmp/win/features-pkg/buttons /tmp/win/features-pkg/mali")
        with tempfile.TemporaryDirectory(prefix="features-win11-", dir=ROOT / "out/win11-features") as tmp:
            tmp_dir = Path(tmp)
            launch = tmp_dir / "install_features_launch.ps1"
            setup = tmp_dir / "install_features.ps1"
            launch.write_bytes(INSTALL_LAUNCH_PS1.replace("\r\n", "\n").replace("\n", "\r\n").encode("ascii"))
            setup.write_bytes(INSTALL_FEATURES_PS1.replace("\r\n", "\n").replace("\n", "\r\n").encode("ascii"))

            uploads = [
                (launch, "/tmp/win/features-pkg/install_features_launch.ps1"),
                (setup, "/tmp/win/features-pkg/install_features.ps1"),
                (batt_pkg / "Exynos8895Battery.sys", "/tmp/win/features-pkg/battery/Exynos8895Battery.sys"),
                (batt_pkg / "Exynos8895Battery.inf", "/tmp/win/features-pkg/battery/Exynos8895Battery.inf"),
                (batt_pkg / "Exynos8895Battery.cat", "/tmp/win/features-pkg/battery/Exynos8895Battery.cat"),
                (btns_pkg / "Exynos8895Buttons.sys", "/tmp/win/features-pkg/buttons/Exynos8895Buttons.sys"),
                (btns_pkg / "Exynos8895Buttons.inf", "/tmp/win/features-pkg/buttons/Exynos8895Buttons.inf"),
                (btns_pkg / "Exynos8895Buttons.cat", "/tmp/win/features-pkg/buttons/Exynos8895Buttons.cat"),
                (btns_pkg / "Exynos8895Buttons-Test.cer", "/tmp/win/features-pkg/buttons/Exynos8895Buttons-Test.cer"),
                (mali_pkg / "Exynos8895MaliWddm.sys", "/tmp/win/features-pkg/mali/Exynos8895MaliWddm.sys"),
                (mali_pkg / "Exynos8895MaliWddm.inf", "/tmp/win/features-pkg/mali/Exynos8895MaliWddm.inf"),
                (mali_pkg / "Exynos8895MaliWddm.cat", "/tmp/win/features-pkg/mali/Exynos8895MaliWddm.cat"),
                (mali_pkg / "maliumd_fwd.dll", "/tmp/win/features-pkg/mali/maliumd_fwd.dll"),
                (mali_pkg / "maliumd_arm64.dll", "/tmp/win/features-pkg/mali/maliumd_arm64.dll"),
                (mali_pkg / "maliumd_x64.dll", "/tmp/win/features-pkg/mali/maliumd_x64.dll"),
                (mali_pkg / "maliumd_x86.dll", "/tmp/win/features-pkg/mali/maliumd_x86.dll"),
            ]
            for lp, rp in uploads:
                adb("push", str(lp), rp, timeout=180)
                assert shell(f"sha256sum {rp}").split()[0] == sha256(lp.read_bytes())
            print("Staged C:\\features-pkg")

            # 2c. Replay + patch SOFTWARE hive
            remote_cfg = "/tmp/win/Windows/System32/config"
            sw_src = tmp_dir / "SOFTWARE.orig"
            l1 = tmp_dir / "SOFTWARE.LOG1"
            l2 = tmp_dir / "SOFTWARE.LOG2"
            adb("pull", f"{remote_cfg}/SOFTWARE", str(sw_src), timeout=120)
            assert shell(f"sha256sum {remote_cfg}/SOFTWARE").split()[0] == sha256(sw_src.read_bytes())
            adb("pull", f"{remote_cfg}/SOFTWARE.LOG1", str(l1), check=False, timeout=120)
            adb("pull", f"{remote_cfg}/SOFTWARE.LOG2", str(l2), check=False, timeout=120)
            replay_dirty_hive(sw_src, l1, l2)

            sw_dst = tmp_dir / "SOFTWARE.new"
            patch_software_features(sw_src, sw_dst)
            sw_hash = sha256(sw_dst.read_bytes())
            adb("push", str(sw_dst), f"{remote_cfg}/SOFTWARE", timeout=120)
            assert shell(f"sha256sum {remote_cfg}/SOFTWARE").split()[0] == sw_hash
            shell(f"rm -f {remote_cfg}/SOFTWARE.LOG1 {remote_cfg}/SOFTWARE.LOG2")
            print("Updated SOFTWARE hive:", sw_hash)
    finally:
        shell(f"sync && umount /tmp/win && fsck.ntfs -n {win_part}", timeout=60)
    print("Cleanly unmounted & verified", win_part)


if __name__ == "__main__":
    main()
