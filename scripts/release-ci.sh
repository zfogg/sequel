#!/usr/bin/env bash
set -euo pipefail
while (($#)); do
  case "$1" in
    --os) os=$2; shift 2 ;;
    --arch) arch=$2; shift 2 ;;
    --output) output=$2; shift 2 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
  esac
done
: "${os:?}" "${arch:?}" "${output:?}" "${RELEASE_TAG:?}"
pkg_arch=$arch
[[ "$arch" == x86_64 ]] && pkg_arch=x64
case "$os-$arch" in
  linux-x86_64) target=x86_64-unknown-linux-gnu ;;
  linux-arm64) target=aarch64-unknown-linux-gnu ;;
  macos-x86_64) target=x86_64-apple-darwin ;;
  macos-arm64) target=aarch64-apple-darwin ;;
  windows-x86_64) target=x86_64-pc-windows-msvc ;;
  windows-arm64) target=aarch64-pc-windows-msvc ;;
  *) echo "Unsupported target $os-$arch" >&2; exit 2 ;;
esac
if [[ "$os" == macos ]]; then
  brew update
  if brew list --versions llvm >/dev/null; then brew reinstall llvm; else brew install llvm; fi
  export SEQUEL_CC="$(brew --prefix llvm)/bin/clang" SEQUEL_CXX="$(brew --prefix llvm)/bin/clang++"
  export MACOSX_DEPLOYMENT_TARGET=14.0
elif [[ "$os" == linux ]]; then
  export SEQUEL_CC=gcc SEQUEL_CXX=g++
else
  export SEQUEL_CC=cl.exe SEQUEL_CXX=cl.exe
fi
rustup target add "$target"
python -m pip install --user --break-system-packages -r tests/requirements-format.txt
python scripts/release_native.py --tag "$RELEASE_TAG" --os "$os" --arch "$pkg_arch" --target "$target"
mkdir -p "$output"
cp dist/release/*.zip "$output/"
