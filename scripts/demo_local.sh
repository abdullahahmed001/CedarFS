#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

if command -v cmake >/dev/null 2>&1; then
  cmake -S . -B build
  cmake --build build
else
  make
fi

rm -rf work/demo
mkdir -p work/demo

META_PORT="${META_PORT:-17000}"
NODE_A_PORT="${NODE_A_PORT:-17101}"
NODE_B_PORT="${NODE_B_PORT:-17102}"
NODE_C_PORT="${NODE_C_PORT:-17103}"

./build/cedarfs metadata --port "$META_PORT" --chunk-size 64 --replication 2 > work/demo/metadata.log 2>&1 &
META_PID=$!
./build/cedarfs node --id node-a --port "$NODE_A_PORT" --data-dir work/demo/node-a --metadata-port "$META_PORT" > work/demo/node-a.log 2>&1 &
NODE_A_PID=$!
./build/cedarfs node --id node-b --port "$NODE_B_PORT" --data-dir work/demo/node-b --metadata-port "$META_PORT" > work/demo/node-b.log 2>&1 &
NODE_B_PID=$!
./build/cedarfs node --id node-c --port "$NODE_C_PORT" --data-dir work/demo/node-c --metadata-port "$META_PORT" > work/demo/node-c.log 2>&1 &
NODE_C_PID=$!

cleanup() {
  kill "$META_PID" "$NODE_A_PID" "$NODE_B_PID" "$NODE_C_PID" 2>/dev/null || true
}
trap cleanup EXIT

sleep 2
python3 - <<'PY' > work/demo/input.bin
import sys
sys.stdout.buffer.write((b"CedarFS distributed systems demo\n" * 128))
PY

./build/cedarfs client upload work/demo/input.bin demo.bin 127.0.0.1 "$META_PORT"
./build/cedarfs client stat 127.0.0.1 "$META_PORT"
./build/cedarfs client download demo.bin work/demo/output.bin 127.0.0.1 "$META_PORT"
cmp work/demo/input.bin work/demo/output.bin

echo "simulating node-a failure"
kill "$NODE_A_PID" 2>/dev/null || true
sleep 7
./build/cedarfs client stat 127.0.0.1 "$META_PORT"
./build/cedarfs client download demo.bin work/demo/output-after-failure.bin 127.0.0.1 "$META_PORT"
cmp work/demo/input.bin work/demo/output-after-failure.bin
echo "demo passed"
