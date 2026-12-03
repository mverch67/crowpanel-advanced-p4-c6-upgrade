#!/usr/bin/env bash
# Build the app firmware.
#
# The co-processor version the app checks against is not hard-coded in src/main.cpp:
# pass it with --version (or the C6_TARGET_FW environment variable) and it is handed
# to the compiler as -DC6_TARGET_FW=<MAJOR.MINOR.PATCH>.

set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

usage() {
	echo "Usage: $0 <target> [--version MAJOR.MINOR.PATCH] [platformio args...]"
	echo "Targets: crowpanel-p4-50 | crowpanel-p4-70-90-101"
}

if [ $# -lt 1 ]; then
	usage
	exit 1
fi

TARGET="$1"
shift

case "$TARGET" in
	crowpanel-p4-50|crowpanel-p4-70-90-101) ;;
	*)
		echo "ERROR: invalid target '$TARGET'"
		usage
		exit 1
		;;
esac

VERSION="${C6_TARGET_FW:-}"
ARGS=()
while [ $# -gt 0 ]; do
	case "$1" in
		--version)
			VERSION="${2:-}"
			shift 2
			;;
		--version=*)
			VERSION="${1#*=}"
			shift
			;;
		*)
			ARGS+=("$1")
			shift
			;;
	esac
done

if [ -n "$VERSION" ]; then
	VERSION="${VERSION#v}"
	if ! [[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
		echo "ERROR: --version must be MAJOR.MINOR.PATCH, got '$VERSION'" >&2
		exit 1
	fi
	export PLATFORMIO_BUILD_FLAGS="${PLATFORMIO_BUILD_FLAGS:-} -DC6_TARGET_FW=${VERSION}"
	echo "Building for co-processor version $VERSION"
fi

cd "$PROJECT_DIR"
exec platformio run -e "$TARGET" "${ARGS[@]}"
