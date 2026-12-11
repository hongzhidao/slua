#!/bin/sh
set -eu
dir=$(mktemp -d)
trap 'rm -f "$dir/fixture" "$dir/script" "$dir/output"; rmdir "$dir"' EXIT
./runner "$1" "$2" "$dir"
