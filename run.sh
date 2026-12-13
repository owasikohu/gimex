#!/bin/sh
set -eu
if [ "$#" -gt 1 ]; then
    echo "usage: ./run.sh [FILE.msi | --download]" >&2
    exit 2
fi
case ${1:---download} in
    --download) set -- ;;
    *.[mM][sS][iI])
        [ -f "$1" ] || { echo "MSI がありません: $1" >&2; exit 1; }
        set -- -v "$(realpath -- "$1"):/installer/google.msi:ro" ;;
    *) echo "公式 MSI を指定してください" >&2; exit 2 ;;
esac
cd "$(dirname "$0")"
exec docker compose run --build --rm --service-ports "$@" gimex
