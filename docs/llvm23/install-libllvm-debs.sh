#!/bin/bash
# Install libllvm 23.1.7 debs into the Termux package-builder container
# prefix, mirroring termux_step_get_dependencies exactly:
#   ar p deb data.tar.xz | tar xJ --no-overwrite-dir \
#     --transform='s#^.$#data#' -C /
# plus version stamps in $TERMUX_TOPDIR/.built-packages.
# (dpkg -i needs root; dpkg-deb -x to / fails utime on / as builder.)
set -e
BP=/home/builder/.termux-build/.built-packages
mkdir -p "$BP"
for d in $(find output -name "*.deb" | sort); do
  member=$(ar t "$d" | grep '^data\.tar\.')
  case "$member" in
    *xz)  ar p "$d" "$member" | tar xJ --no-overwrite-dir --transform='s#^.$#data#' -C / ;;
    *zst) ar p "$d" "$member" | tar -I 'zstd --long=30' -x --no-overwrite-dir --transform='s#^.$#data#' -C / ;;
    *)    ar p "$d" "$member" | tar -x --no-overwrite-dir --transform='s#^.$#data#' -C / ;;
  esac
  pkg=$(dpkg-deb -f "$d" Package)
  ver=$(dpkg-deb -f "$d" Version)
  echo "$ver" > "$BP/$pkg"
  echo "installed $pkg $ver"
done
clang --version | head -2
