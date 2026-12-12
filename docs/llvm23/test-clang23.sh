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
gh run download "$RUN_ID" --repo "$REPO" \
  --name "libllvm23-debs-*" --dir "$D/debs-$RUN_ID" 2>/dev/null \
  || gh run download "$RUN_ID" --repo "$REPO" --dir "$D/debs-$RUN_ID"
ls -lh "$D/debs-$RUN_ID"/*.deb
echo "=== extract ==="
for deb in "$D/debs-$RUN_ID"/*.deb; do dpkg-deb -x "$deb" "$ROOT"; done
P=$ROOT/data/data/com.termux/files/usr
CLANG=$(ls "$P"/bin/clang-23 2>/dev/null || ls "$P"/bin/clang | head -1)
echo "CLANG=$CLANG"
export LD_LIBRARY_PATH="$P/lib:$PREFIX/lib"
echo "=== ldd (libLLVM soname) ==="
ldd "$CLANG" 2>&1 | grep -i llvm || true
echo "=== version ==="
"$CLANG" --version
"$CLANG" -print-resource-dir
echo "=== compile C hello (direct + triple wrapper) ==="
printf '#include <stdio.h>\nint main(void){printf("hello clang23 %%d\\n", 40+2);return 0;}\n' > /tmp/hello23.c
"$CLANG" -O2 -o /tmp/hello23 /tmp/hello23.c && /tmp/hello23
"$P/bin/aarch64-linux-android-clang" -O2 -o /tmp/hello23w /tmp/hello23.c && /tmp/hello23w
echo "=== compile C++ hello ==="
printf '#include <iostream>\n#include <vector>\nint main(){std::vector<int> v{1,2,3}; std::cout<<"cpp23 "<<v.size()<<"\\n";}\n' > /tmp/hello23.cpp
"$CLANG"++ -O2 -std=c++23 -o /tmp/hello23cpp /tmp/hello23.cpp && /tmp/hello23cpp
echo "=== compile ASAN hello (compiler-rt) ==="
"$CLANG" -fsanitize=address -g -o /tmp/hello23asan /tmp/hello23.c && /tmp/hello23asan
echo "=== EXTRACTED TESTS PASSED ==="
if [ "${INSTALL:-0}" = "1" ]; then
  [ "${CONFIRM_INSTALL:-0}" = "1" ] || { echo "INSTALL=1 requires CONFIRM_INSTALL=1"; exit 1; }
  echo "=== dpkg install (rollback: apt install libllvm=21.1.8-3 clang=21.1.8-3 llvm=21.1.8-3 lld=21.1.8-3 libcompiler-rt=21.1.8-3) ==="
  dpkg -i "$D/debs-$RUN_ID"/*.deb
  hash -r; clang --version; echo 'int main(){return 42;}' > /tmp/t.c && clang -O2 -o /tmp/t /tmp/t.c && /tmp/t; echo "installed clang rc=$?"
else
  echo "Set INSTALL=1 CONFIRM_INSTALL=1 to dpkg-install these debs."
fi
