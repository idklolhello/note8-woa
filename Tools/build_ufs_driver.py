#!/usr/bin/env python3
"""Build ARM64 Windows read-only UFS candidate on macOS with official WDK libs."""
from pathlib import Path
import argparse,subprocess,os,glob,json,hashlib,struct,shutil
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--expanded-layout',action='store_true',help='Use the Windows write ranges for the expanded dreamlte GPT')
parser.add_argument('--boot-install',action='store_true',help='Emit an unsigned INF package for booting Windows from UFS')
parser.add_argument('--recovery-on-bsod',action='store_true',help='Build a separate RAM-WinPE driver that logs 0x7E and returns to TWRP')
args=parser.parse_args()
if args.recovery_on_bsod and args.boot_install:
    parser.error('--recovery-on-bsod is for RAM-WinPE only')
r=Path(__file__).resolve().parents[1];d=r/'Drivers/Exynos8895Ufs';o=r/'out/ufs-driver'
if args.recovery_on_bsod:
    o = o / 'ram-winpe-crash-recovery'
o.mkdir(parents=True,exist_ok=True)
t=r/'out/windows-toolchain';wdk=t/'wdk/c';sdk=t/'microsoft.windows.sdk.cpp/c';arm=t/'microsoft.windows.sdk.cpp.arm64/c';version='10.0.26100.0'
lld=Path(glob.glob(str(Path.home()/'.rustup/toolchains/*/lib/rustlib/aarch64-apple-darwin/bin/gcc-ld/lld-link'))[0]);env=os.environ.copy();env['DYLD_LIBRARY_PATH']=str(lld.parents[5]/'lib')
# rust-lld depends on the toolchain's LLVM dylib outside the rustlib directory.
env['DYLD_LIBRARY_PATH']=str(Path(str(lld).split('/lib/rustlib/')[0])/'lib')
inc=[wdk/'Include'/version/'km',wdk/'Include'/version/'km/crt',sdk/'Include'/version/'shared']
flags=['/usr/bin/clang','-target','aarch64-pc-windows-msvc','-c','-O2','-ffunction-sections','-fdata-sections','-fno-stack-protector','-fms-extensions','-fms-compatibility','-Wno-invalid-token-paste','-Wno-ignored-attributes','-Wno-ignored-pragma-intrinsic','-Wno-nonportable-include-path','-Wno-pragma-pack','-D_ARM64_','-DARM64','-D_WIN32_WINNT=0x0A00','-DNTDDI_VERSION=0xA00000C','-DUFS_PERF_INSTRUMENTATION=0','-DUFS_DMA_WINDOW_ENFORCE=1']
if args.expanded_layout:
    flags.append('-DUFS_EXPANDED_WINDOWS_LAYOUT=1')
if args.recovery_on_bsod:
    flags.append('-DUFS_WINPE_RECOVERY_ON_BSOD=1')
subprocess.run(flags+['-D_KERNEL_MODE=1',*[a for p in inc for a in ['-I',str(p)]],'-I',str(d),str(d/'Exynos8895Ufs.c'),'-o',str(o/'Exynos8895Ufs.obj')],check=True)
libs=wdk/'Lib'/version/'km/ARM64'
# LLD otherwise sets TERMINAL_SERVER_AWARE even for /driver. Native drivers
# with that bit are rejected by WinPE22621 MiObtainSectionForDriver before
# DriverEntry (STATUS_CONFLICTING_ADDRESSES). Keep this explicit and validate
# the actual linked PE, rather than relying on the linker's driver defaults.
driver_libs = ['storport.lib','ntoskrnl.lib','hal.lib','aux_klib.lib']
entry = 'DriverEntry'
if args.recovery_on_bsod:
    entry = 'GsDriverEntry'
    driver_libs.extend(['bufferoverflowfastfailk.lib','libcntpr.lib'])
subprocess.run([str(lld),'/driver','/tsaware:no','/subsystem:native,10.00','/osversion:10.0','/machine:arm64','/entry:'+entry,'/nodefaultlib','/opt:ref','/opt:icf','/out:'+str(o/'Exynos8895Ufs.sys'),str(o/'Exynos8895Ufs.obj'),*[str(libs/n) for n in driver_libs]],env=env,check=True)
pe=(o/'Exynos8895Ufs.sys').read_bytes()
nt=struct.unpack_from('<I',pe,0x3c)[0];opt=nt+24
assert pe[nt:nt+4]==b'PE\0\0'
assert struct.unpack_from('<H',pe,nt+4)[0]==0xaa64
assert struct.unpack_from('<H',pe,opt)[0]==0x20b
assert struct.unpack_from('<H',pe,opt+68)[0]==1  # Native subsystem.
assert not struct.unpack_from('<H',pe,opt+70)[0]&0x8000, 'TSAWARE is invalid for drivers'
assert not struct.unpack_from('<H',pe,nt+22)[0]&1, 'Driver relocations were stripped'
assert all(struct.unpack_from('<II',pe,opt+112+5*8)), 'Missing relocation directory'
subprocess.run(flags+['-ffreestanding',*[a for p in [inc[1],inc[2],sdk/'Include'/version/'um'] for a in ['-I',str(p)]],'-I',str(d),str(d/'UfsDiag.c'),'-o',str(o/'UfsDiag.obj')],check=True)
subprocess.run([str(lld),'/subsystem:console,6.02','/machine:arm64','/entry:mainCRTStartup','/nodefaultlib','/out:'+str(o/'UfsDiag.exe'),str(o/'UfsDiag.obj'),str(arm/'um/arm64/kernel32.Lib')],env=env,check=True)
subprocess.run(flags+['-ffreestanding',*[a for p in [inc[1],inc[2],sdk/'Include'/version/'um'] for a in ['-I',str(p)]],str(d/'UfsTrust.c'),'-o',str(o/'UfsTrust.obj')],check=True)
subprocess.run([str(lld),'/subsystem:console,6.02','/machine:arm64','/entry:mainCRTStartup','/nodefaultlib','/out:'+str(o/'UfsTrust.exe'),str(o/'UfsTrust.obj'),str(arm/'um/arm64/kernel32.Lib'),str(arm/'um/arm64/crypt32.Lib')],env=env,check=True)
manifest={p.name:{'sha256':hashlib.sha256(p.read_bytes()).hexdigest(),'bytes':p.stat().st_size} for p in o.glob('*') if p.suffix in ['.sys','.exe']};(o/'build-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
print('ARM64 driver and matching diagnostic helper built; hardware not validated')

if args.boot_install:
    package = o / 'boot-package'
    package.mkdir(exist_ok=True)
    inf = (d / 'Exynos8895Ufs.inf').read_text()
    inf = inf.replace('StartType=3', 'StartType=%SERVICE_BOOT_START%')
    inf = inf.replace('ServiceBinary=%13%', 'ServiceBinary=%12%')
    inf = inf.replace('DefaultDestDir=13', 'DefaultDestDir=12')
    inf = inf.replace('DriverCopy=13', 'DriverCopy=12')
    inf = inf.replace(' Host Controller (Read-Only)', ' Host Controller')
    inf = inf.replace(' UFS Read-Only Storport Miniport', ' UFS Storport Miniport')
    (package / 'Exynos8895Ufs.inf').write_bytes(inf.replace('\n', '\r\n').encode('ascii'))
    shutil.copyfile(o / 'Exynos8895Ufs.sys', package / 'Exynos8895Ufs.sys')
    print('Boot-start package emitted; sign its SYS and build a matching catalog before deployment')
