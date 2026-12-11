#!/bin/bash
# SPDX-License-Identifier: MIT
# Boot a Lyra ISO headless, optionally type keys, take a screenshot.
#   tools/shot.sh [out.ppm] [boot_wait_seconds] [key key ...]
#   VARIANT=minimal tools/shot.sh ...
set -e
cd "$(dirname "$0")/.."
VARIANT=${VARIANT:-$(make -s --no-print-directory print-VARIANT)}
ISO=${ISO:-lyra-$VARIANT.iso}
MON=/tmp/lyra-mon.sock
SHOT=${1:-/tmp/lyra.ppm}
BOOT_WAIT=${2:-7}
shift 2 2>/dev/null || true
KEYS=("$@")
rm -f "$MON"
qemu-system-x86_64 -cdrom "$ISO" -m 512 -display none -vga std \
  -serial file:/tmp/lyra-$VARIANT-serial.log \
  -monitor unix:$MON,server,nowait \
  -netdev user,id=n0 -device e1000,netdev=n0 &
QPID=$!
sleep "$BOOT_WAIT"

python3 - "$MON" "$SHOT" "${KEYS[@]}" <<'PY'
import os, socket, sys, time
mon, shot = sys.argv[1], sys.argv[2]
keys = sys.argv[3:]
move = os.environ.get("MOUSE_MOVE", "")
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.connect(mon)
time.sleep(0.2)


def cmd(c, wait=0.25):
    s.sendall(c.encode() + b"\n")
    time.sleep(wait)


for k in keys:
    cmd("sendkey " + k, 0.2)
if keys:
    time.sleep(float(os.environ.get("KEYS_WAIT", "0.9")))
if move:
    cmd("mouse_move " + move, 0.5)
cmd("screendump " + shot, 0.9)
PY

sleep 0.3
kill $QPID 2>/dev/null || true
wait $QPID 2>/dev/null || true
python3 - "$SHOT" <<'PY'
import sys
from PIL import Image
p = sys.argv[1]
Image.open(p).save(p.rsplit('.', 1)[0] + '.png')
PY
