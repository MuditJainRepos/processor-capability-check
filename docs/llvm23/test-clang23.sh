#!/bin/bash
# Post-build test for locally built LLVM 23.1.7 Termux debs (aarch64).
# Usage:
#   bash test-clang23.sh <gha-run-id>
# Downloads the libllvm23-debs artifact from the run, extracts debs to a
# staging root (no system modification), and tests the extracted clang-23:
#   - ldd / version / resource dir
#   - compile+run a C and a C++ hello program (incl. triple wrapper)
#   - compile a sanitize=address program (compiler-rt check)
# Set INSTALL=1 to dpkg-install the debs after extracted tests pass
# (requires CONFIRM_INSTALL=1). Rollback: apt install -y \
#   libllvm=21.1.8-3 clang=21.1.8-3 llvm=21.1.8-3 lld=21.1.8-3 \
#   libcompiler-rt=21.1.8-3
set -eu
RUN_ID="${1:?usage: test-clang23.sh <gha-run-id>}"
REPO=MuditJainRepos/processor-capability-check
D=/data/data/com.termux/files/usr/tmp/opencode/llvm23
ROOT=$D/root23
mkdir -p "$D/debs-$RUN_ID" "$ROOT"
echo "=== download artifact from run $RUN_ID ==="
if ! find "$D/debs-$RUN_ID" -name '*.deb' 2>/dev/null | grep -q .; then
  gh run download "$RUN_ID" --repo "$REPO" \
    --name "libllvm23-debs-*" --dir "$D/debs-$RUN_ID" 2>/dev/null \
    || gh run download "$RUN_ID" --repo "$REPO" --dir "$D/debs-$RUN_ID"
fi
find "$D/debs-$RUN_ID" -name '*.deb' -exec ls -lh {} +
echo "=== extract ==="
find "$D/debs-$RUN_ID" -name '*.deb' -exec dpkg-deb -x {} "$ROOT" \;
P=$ROOT/data/data/com.termux/files/usr
CLANG=$(ls "$P"/bin/clang-23 2>/dev/null || ls "$P"/bin/clang | head -1)
echo "CLANG=$CLANG"
export LD_LIBRARY_PATH="$P/lib:$PREFIX/lib"
echo "=== DT_NEEDED (libLLVM soname) ==="
"$P/bin/llvm-readelf" -d "$CLANG" 2>/dev/null | grep NEEDED || true
echo "=== version ==="
"$CLANG" --version
"$CLANG" -print-resource-dir
W=$D/work23; mkdir -p "$W"
CLANGCXX="$(dirname "$CLANG")/clang++"
# Extracted root has no Bionic sysroot headers (they live in the real
# $PREFIX via ndk-sysroot/libc++ packages); point the extracted driver
# at the real prefix for this test. Installed debs need no such flag.
SYSROOT_FLAG="--sysroot=$PREFIX -I$PREFIX/include/aarch64-linux-android -I$PREFIX/include -I$PREFIX/include/c++/v1"
echo "=== compile C hello (direct + triple wrapper) ==="
printf '#include <stdio.h>\nint main(void){printf("hello clang23 %%d\\n", 40+2);return 0;}\n' > $W/hello23.c
"$CLANG" $SYSROOT_FLAG -O2 -o $W/hello23 $W/hello23.c
$W/hello23
"$P/bin/aarch64-linux-android-clang" $SYSROOT_FLAG -O2 -o $W/hello23w $W/hello23.c
$W/hello23w
echo "=== compile C++ hello ==="
printf '#include <iostream>\n#include <vector>\nint main(){std::vector<int> v{1,2,3}; std::cout<<"cpp23 "<<v.size()<<"\\n";}\n' > $W/hello23.cpp
"$CLANGCXX" $SYSROOT_FLAG -O2 -std=c++23 -o $W/hello23cpp $W/hello23.cpp
$W/hello23cpp
echo "=== compile ASAN hello (compiler-rt) ==="
"$CLANG" $SYSROOT_FLAG -fsanitize=address -g -o $W/hello23asan $W/hello23.c
$W/hello23asan
echo "=== EXTRACTED TESTS PASSED ==="
if [ "${INSTALL:-0}" = "1" ]; then
  [ "${CONFIRM_INSTALL:-0}" = "1" ] || { echo "INSTALL=1 requires CONFIRM_INSTALL=1"; exit 1; }
  echo "=== dpkg install (rollback: apt install libllvm=21.1.8-3 clang=21.1.8-3 llvm=21.1.8-3 lld=21.1.8-3 libcompiler-rt=21.1.8-3) ==="
  dpkg -i $(find "$D/debs-$RUN_ID" -name '*.deb' | sort)
  hash -r; clang --version; echo 'int main(){return 42;}' > $W/t.c && clang -O2 -o $W/t $W/t.c && $W/t; echo "installed clang rc=$?"
else
  echo "Set INSTALL=1 CONFIRM_INSTALL=1 to dpkg-install these debs."
fi
