#!/bin/sh
# Synchronize signals with the standalone interpreter through its stdout.
set -eu
lua=$1
dir=$(mktemp -d)
pid=
cleanup() {
  if [ -n "$pid" ]; then kill -KILL "$pid" 2>/dev/null || :; fi
  rm -f "$dir/out" "$dir/script"
  rmdir "$dir"
}
trap cleanup EXIT
mkfifo "$dir/out"

start() {
  cat > "$dir/script"
  "$lua" "$dir/script" > "$dir/out" &
  pid=$!
  exec 3< "$dir/out"
}
expect() { read -r line <&3 && [ "$line" = "$1" ]; }

start <<'EOF'
local ok, err = pcall(function () print(12); while true do end end)
assert(not ok and string.find(err, 'interrupted!', 1, true))
print(42)
EOF
expect 12
kill -INT "$pid"
expect 42
wait "$pid"
pid=

# The second interrupt must terminate a long-running C operation.
start <<'EOF'
print(15); string.find(string.rep('a', 100000), '.*b')
EOF
expect 15
sleep 1
kill -INT "$pid"
sleep 1
kill -INT "$pid"
status=0
wait "$pid" || status=$?
pid=
[ "$status" -eq 130 ]
