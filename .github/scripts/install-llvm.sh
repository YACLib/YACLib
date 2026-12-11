#!/usr/bin/env bash
set -euo pipefail

version=$1
codename=$(. /etc/os-release && echo "$VERSION_CODENAME")
sudo curl --proto '=https' --tlsv1.2 -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key -o /etc/apt/trusted.gpg.d/apt.llvm.org.asc
echo "deb https://apt.llvm.org/$codename/ llvm-toolchain-$codename-$version main" |
	sudo tee "/etc/apt/sources.list.d/llvm-$version.list" >/dev/null
sudo apt-get update -q
sudo apt-get install -yq --no-install-recommends "clang-$version" "llvm-$version" "lld-$version" \
	"libc++-$version-dev" "libc++abi-$version-dev" "libclang-rt-$version-dev"
