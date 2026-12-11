#!/bin/bash
#
# Build Exynos8895Pkg. Run inside WSL:
#   wsl -d Ubuntu -- bash /mnt/c/Users/Lumid/Desktop/UEFI-8895/build.sh
#
# edk2 lives on the WSL filesystem (fast); this package stays on the Windows
# side and is pulled in through PACKAGES_PATH.
#
set -e

EDK2_DIR="${EDK2_DIR:-$HOME/uefi-8895/edk2}"
PKG_DIR="${PKG_DIR:-$(cd "$(dirname "$0")" && pwd)}"
TARGET="${TARGET:-DEBUG}"
BUILD_JOBS="${BUILD_JOBS:-$(getconf _NPROCESSORS_ONLN)}"

# Reject an ASL change that was not regenerated into the embedded DSDT.
python3 "$PKG_DIR/Tools/build_acpi.py" --check-source

if [ ! -d "$EDK2_DIR" ]; then
  echo "edk2 not found at $EDK2_DIR" >&2
  exit 1
fi

export WORKSPACE="$EDK2_DIR"
if [ "${PACKAGES_PATH_OVERRIDE:-x}" = "@workspace" ]; then
  # Let edk2 default PACKAGES_PATH to WORKSPACE. A drive-letter path cannot
  # survive the os.pathsep split when Python runs as an MSYS program.
  unset PACKAGES_PATH
else
  export PACKAGES_PATH="${PACKAGES_PATH_OVERRIDE:-$EDK2_DIR:$PKG_DIR}"
fi
export GCC_AARCH64_PREFIX="${GCC_AARCH64_PREFIX:-aarch64-linux-gnu-}"

cd "$WORKSPACE"

# The first 32 KB of the firmware image is the self-relocating entry stub, not
# a hand-written DATA block: sboot loads the payload at a different address on
# every boot, so the image moves itself to where it was linked before anything
# else runs. Assemble it here, because the flash description includes the
# result as a plain binary.
echo "=== assembling the relocation stub ==="
# Assemble, then link. The link step is not optional: "adr x20, _start"
# against a global symbol leaves a relocation for the linker to apply, and
# objcopy on an unlinked object emits the instruction with its placeholder
# offset of zero. That made adr return the address of itself rather than the
# start of the image - which is why the load address always ended in 0x54, the
# offset of that very instruction, and why the copy landed 84 bytes askew.
RELOCATE_FLAGS=()
EMBED_WINDOWS_BOOT=1
for BUILD_ARG in "$@"; do
  case "${BUILD_ARG#-D}" in
    BOOT_DIAGNOSTICS=1) RELOCATE_FLAGS=(-DEXYNOS_BOOT_DIAGNOSTICS=1) ;;
    EMBED_WINDOWS_BOOT=0) EMBED_WINDOWS_BOOT=0 ;;
    EMBED_WINDOWS_BOOT=1) EMBED_WINDOWS_BOOT=1 ;;
  esac
done
"${GCC_AARCH64_PREFIX}gcc" "${RELOCATE_FLAGS[@]}" -c -o "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.o" \
    "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.S"
"${GCC_AARCH64_PREFIX}ld" -n -T "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.lds" \
    -o "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.elf" \
    "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.o"
"${GCC_AARCH64_PREFIX}objcopy" -O binary \
    "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.elf" \
    "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.bin"
python3 - "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.bin" 0x8000 <<'PY'
import sys
path, size = sys.argv[1], int(sys.argv[2], 0)
data = open(path, "rb").read()
if len(data) > size:
    raise SystemExit(f"relocation stub is {len(data)} bytes, over the {size:#x} reserved")
open(path, "wb").write(data + b"\x00" * (size - len(data)))
print(f"  stub: {len(data)} bytes of code, padded to {size:#x}")
PY

WINBOOT_IMG="$PKG_DIR/Exynos8895Pkg/WinBoot/WinBootGpt.sparse"
if [ "$EMBED_WINDOWS_BOOT" = 1 ] && [ ! -f "$WINBOOT_IMG" ]; then
  echo "Missing $WINBOOT_IMG. Generate it with Tools/mkwinbootgpt.py." >&2
  exit 1
fi

# BaseTools are C programs; build them once.
if [ ! -x "$WORKSPACE/BaseTools/Source/C/bin/GenFv" ]; then
  echo "=== building BaseTools ==="
  make -C BaseTools -j"$BUILD_JOBS"
fi

# shellcheck disable=SC1091
source ./edksetup.sh BaseTools >/dev/null

# edk2 renamed the GCC5 toolchain tag to plain GCC; support whichever this
# tree defines.
if grep -q '^DEFINE GCC5_AARCH64_PREFIX' Conf/tools_def.txt 2>/dev/null || \
   grep -q 'GCC5_AARCH64' BaseTools/Conf/tools_def.template; then
  TOOLCHAIN=GCC5
  export GCC5_AARCH64_PREFIX="$GCC_AARCH64_PREFIX"
else
  TOOLCHAIN=GCC
fi

echo "=== building Exynos8895Pkg (target=$TARGET toolchain=$TOOLCHAIN) ==="
build \
  -a AARCH64 \
  -t "$TOOLCHAIN" \
  -p Exynos8895Pkg/Exynos8895Pkg.dsc \
  -b "$TARGET" \
  -n "$BUILD_JOBS" \
  "$@"

FD="$WORKSPACE/Build/Exynos8895Pkg/${TARGET}_${TOOLCHAIN}/FV/EXYNOS8895_UEFI.fd"
if [ -f "$FD" ]; then
  echo
  echo "=== built: $FD ($(wc -c < "$FD" | tr -d ' ') bytes) ==="

  # The stub moves a fixed number of bytes to the linked address, so an image
  # that has outgrown COPY_SIZE arrives truncated - and fails deep inside LZMA
  # decompression, with nothing pointing back at the cause. It has happened
  # once already. Measure instead of remembering.
  python3 - "$FD" "$PKG_DIR/Exynos8895Pkg/Relocate/Relocate.S" <<'PY'
import re
import sys

fd_path, stub_path = sys.argv[1], sys.argv[2]

source = open(stub_path).read()
copy_size = int(re.search(r"#define\s+COPY_SIZE\s+(\S+)", source).group(1), 0)

data = open(fd_path, "rb").read()
# Free space in a firmware volume is erased flash, i.e. 0xFF; the tail of the
# file carries nothing that has to survive the move.
used = len(data.rstrip(b"\xff"))

print(f"  image occupies {used:#x} of the {copy_size:#x} the stub relocates")
if used > copy_size:
    raise SystemExit(
        f"image is {used:#x} bytes but the stub only moves {copy_size:#x} - "
        "raise COPY_SIZE in Exynos8895Pkg/Relocate/Relocate.S"
    )
PY
fi
