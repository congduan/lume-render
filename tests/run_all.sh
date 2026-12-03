#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
EXTRA_CFLAGS="${CFLAGS:-}"

cmake -S "$ROOT" -B "$BUILD_DIR" \
  -DLUME_RENDER_BUILD_TESTS=ON \
  -DLUME_RENDER_BUILD_EXAMPLES=ON \
  ${EXTRA_CFLAGS:+-DCMAKE_C_FLAGS="$EXTRA_CFLAGS"}

cmake --build "$BUILD_DIR" -j"$(nproc 2>/dev/null || echo 4)"
ctest --test-dir "$BUILD_DIR" --output-on-failure

PPM_OUT="$BUILD_DIR/hello_verify.ppm"
"$BUILD_DIR/hello_ppm" "$PPM_OUT"
python3 - "$PPM_OUT" <<'PY'
import sys
from pathlib import Path

p = Path(sys.argv[1])
data = p.read_bytes()
nl1 = data.index(b"\n")
nl2 = data.index(b"\n", nl1 + 1)
nl3 = data.index(b"\n", nl2 + 1)
magic = data[:nl1].decode("ascii")
w, h = map(int, data[nl1 + 1:nl2].decode("ascii").split())
maxv = int(data[nl2 + 1:nl3].decode("ascii"))
body = data[nl3 + 1:]
assert magic == "P6", f"bad magic: {magic}"
assert (w, h) == (480, 480), f"bad dims: {(w, h)}"
assert maxv == 255, f"bad maxv: {maxv}"
assert len(body) == w * h * 3, f"bad body len: {len(body)}"
# Ensure multiple distinct colors (non-blank UI output)
colors = {(body[i], body[i + 1], body[i + 2]) for i in range(0, len(body), 3 * 17)}
assert len(colors) >= 16, f"expected rich UI colors, got {len(colors)}"
print(f"PASS hello_ppm verified: {p} ({w}x{h} P6, {len(data)} bytes, {len(colors)} sampled colors)")
PY
