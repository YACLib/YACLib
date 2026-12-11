#!/usr/bin/env bash
set -euo pipefail

cmake_version=4.5.1
cmake_sha256=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d

export DEBIAN_FRONTEND=noninteractive
apt-get update -q
read -ra packages <<<"$PACKAGES"
apt-get install -yq --no-install-recommends ca-certificates curl ninja-build "${packages[@]}"

archive="cmake-$cmake_version-linux-x86_64.tar.gz"
curl --proto '=https' --tlsv1.2 -fsSL -o "/tmp/$archive" \
	"https://github.com/Kitware/CMake/releases/download/v$cmake_version/$archive"
echo "$cmake_sha256  /tmp/$archive" | sha256sum -c -
tar xzf "/tmp/$archive" -C /opt
export PATH="/opt/${archive%.tar.gz}/bin:$PATH"

exec "$(dirname "$0")/build.sh"
