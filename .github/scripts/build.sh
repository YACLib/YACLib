#!/usr/bin/env bash
set -euo pipefail

standards=${STANDARDS:-26}
build_type=${BUILD_TYPE:-RelWithDebInfo}
generator=${GENERATOR-Ninja}
read -ra extra <<<"${CMAKE_ARGS:-}"

if [[ -n "${CXX:-}" ]]; then
	"$CXX" --version
fi

for standard in $standards; do
	flags=${FLAGS:-}
	if ((standard >= 20)); then
		flags="CORO${flags:+;$flags}"
	fi
	dir="${BUILD_DIR:-build}/$standard"
	args=(
		-S . -B "$dir"
		-DCMAKE_BUILD_TYPE="$build_type"
		-DYACLIB_CXX_STANDARD="$standard"
		-DYACLIB_TEST=SINGLE
		-DYACLIB_FLAGS="$flags"
		-DYACLIB_FAULT="${FAULT:-OFF}"
		-DYACLIB_LOG="${LOG-DEBUG}"
		-DYACLIB_DEFINITIONS="YACLIB_CI_SLOWDOWN=${SLOWDOWN:-1}"
	)
	if [[ -n "$generator" ]]; then
		args+=(-G "$generator")
	fi
	if [[ -n "${CXX:-}" ]]; then
		cc=${CXX/clang++/clang}
		args+=(-DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_C_COMPILER="${cc/g++/gcc}")
	fi
	if [[ "${STDLIB:-}" == libc++ ]]; then
		args+=(-DCMAKE_CXX_FLAGS=-stdlib=libc++ -DCMAKE_CXX_STANDARD_LIBRARIES=-lc++abi)
	fi
	cmake "${args[@]}" ${extra[@]+"${extra[@]}"}
	cmake --build "$dir" --config "$build_type" --parallel
	ctest --test-dir "$dir" -C "$build_type" --output-on-failure --timeout 3000
done
