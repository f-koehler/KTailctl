#!/bin/bash
set -euf -o pipefail

BUILD_DIR="build"

while [[ $# -gt 0 ]]; do
	case "$1" in
	-p)
		BUILD_DIR="$2"
		shift 2
		;;
	*)
		break
		;;
	esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

candidates=()
if [[ -n "${LLVM_VERSION:-}" ]]; then
	candidates+=("run-clang-tidy-${LLVM_VERSION}")
fi
mapfile -t versioned < <(compgen -c run-clang-tidy- | grep -E '^run-clang-tidy-[0-9]+$' | sort -u -t- -k4 -rn || true)
candidates+=("${versioned[@]}" run-clang-tidy)

for cmd in "${candidates[@]}"; do
	if command -v "${cmd}" >/dev/null 2>&1; then
		exec "${cmd}" -p "${BUILD_DIR}" "$@" "^${SOURCE_DIR}/src/"
	fi
done

echo "Error: no run-clang-tidy binary found" >&2
exit 1
