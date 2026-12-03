#!/usr/bin/env bash
# One-shot C6 upgrade flow:
#   1) download the C6 firmware
#   2) build app (with the same version baked in as the check target)
#   3) build LittleFS
#   4) upload LittleFS first
#   5) flash app
# Stops on first failure.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

usage() {
    echo "Usage: $0 <target> [--version MAJOR.MINOR.PATCH] [--source esphome|arduino]"
    echo "       $0 --auto    [same options]"
    echo "Targets: crowpanel-p4-50 | crowpanel-p4-70-90-101"
    echo "Without --version the latest esphome/esp-hosted-firmware release is used."
}

VERSION=""
SOURCE=""
ARGS=("$@")

# Pull --version/--source out of the argument list, keep everything else for pio.
POSITIONAL=()
while [ ${#ARGS[@]} -gt 0 ]; do
    case "${ARGS[0]}" in
        --version)
            VERSION="${ARGS[1]:-}"
            ARGS=("${ARGS[@]:2}")
            ;;
        --version=*)
            VERSION="${ARGS[0]#*=}"
            ARGS=("${ARGS[@]:1}")
            ;;
        --source)
            SOURCE="${ARGS[1]:-}"
            ARGS=("${ARGS[@]:2}")
            ;;
        --source=*)
            SOURCE="${ARGS[0]#*=}"
            ARGS=("${ARGS[@]:1}")
            ;;
        *)
            POSITIONAL+=("${ARGS[0]}")
            ARGS=("${ARGS[@]:1}")
            ;;
    esac
done
ARGS=("${POSITIONAL[@]+"${POSITIONAL[@]}"}")

resolve_target() {
    local arg="${1:-}"

    if [[ "$arg" == "--auto" || -z "$arg" ]]; then
        if detected="$($SCRIPT_DIR/detect_target.sh)"; then
            echo "$detected"
            return 0
        fi
        echo "ERROR: automatic detection failed. Pass target explicitly." >&2
        usage >&2
        return 1
    fi

    case "$arg" in
        crowpanel-p4-50|crowpanel-p4-70-90-101)
            echo "$arg"
            ;;
        *)
            echo "ERROR: invalid target '$arg'" >&2
            usage >&2
            return 1
            ;;
    esac
}

TARGET_ARG="${ARGS[0]:-}"
if [ -n "$TARGET_ARG" ]; then
    ARGS=("${ARGS[@]:1}")
fi
TARGET="$(resolve_target "$TARGET_ARG")"

echo "Using target: $TARGET"

DOWNLOAD_ARGS=()
BUILD_ARGS=()
if [ -n "$VERSION" ]; then
    echo "Using co-processor version: $VERSION"
    DOWNLOAD_ARGS+=("$VERSION")
    BUILD_ARGS+=(--version "$VERSION")
fi
if [ -n "$SOURCE" ]; then
    echo "Using firmware source: $SOURCE"
    DOWNLOAD_ARGS+=(--source "$SOURCE")
fi

"$SCRIPT_DIR/download_c6_fw.sh" ${DOWNLOAD_ARGS[@]+"${DOWNLOAD_ARGS[@]}"}
"$SCRIPT_DIR/build.sh" "$TARGET" ${BUILD_ARGS[@]+"${BUILD_ARGS[@]}"} ${ARGS[@]+"${ARGS[@]}"}
"$SCRIPT_DIR/buildfs.sh" "$TARGET"
"$SCRIPT_DIR/upload_fs.sh" "$TARGET"
"$SCRIPT_DIR/flash.sh" "$TARGET"

echo "C6 upgrade flow completed for target $TARGET"
