#!/usr/bin/env bash
set -euo pipefail

CXX="${CXX:-c++}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

"$CXX" -std=c++17 -O2 -Wall -Wextra -I"$ROOT/tests/fake_libusb" -I"$ROOT/src" \
  "$ROOT/tests/test_bridge.cpp" -o "$ROOT/tests/test_bridge"
"$ROOT/tests/test_bridge"

"$CXX" -std=c++17 -O2 -Wall -Wextra -I"$ROOT/src" \
  "$ROOT/tests/test_pulse.cpp" -o "$ROOT/tests/test_pulse"
"$ROOT/tests/test_pulse"
