#!/usr/bin/env bash
#
# ui_simulation.sh - drive the preenfm3 front panel.
#
# Usage: scripts/ui_simulation.sh <1-12|19>
#        scripts/ui_simulation.sh encoder <1-6> <ticks>
#
# Sends "ui button" / "ui encoder" over the USB console (needs pyserial).
# Only one program can hold the console port.
#
#   1  Switch 1          7  Menu
#   2  Switch 2          8  Previous instrument
#   3  Switch 3          9  Next instrument
#   4  Switch 4         10  Mixer
#   5  Switch 5         11  Edit
#   6  Switch 6         12  Sequencer
#                       19  Back
#
# Environment:
#   PORT=/dev/ttyACMx   console port (default: auto-detect)
#
set -euo pipefail

usage() {
    cat <<EOF
Usage: $0 <1-12|19>
       $0 encoder <1-6> <ticks>

Press a front-panel button or turn an encoder over the USB console.

   1  Switch 1          7  Menu
   2  Switch 2          8  Previous instrument
   3  Switch 3          9  Next instrument
   4  Switch 4         10  Mixer
   5  Switch 5         11  Edit
   6  Switch 6         12  Sequencer
                       19  Back

Environment:
  PORT=/dev/ttyACMx   console port (default: auto-detect)
EOF
}

if [ "$#" -eq 1 ]; then
    COMMAND="ui button $1"
elif [ "$#" -eq 3 ] && [ "$1" = "encoder" ]; then
    COMMAND="ui encoder $2 $3"
else
    usage
    exit 0
fi

PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$(dirname "$0")" python3 - "$COMMAND" <<'EOF'
import os
import sys
import time

from usb_bench import BAUD, find_port, read_line, serial

command = sys.argv[1]
path = os.environ.get("PORT") or find_port()
if path is None:
    sys.exit("error: preenfm3 console not found (set PORT=/dev/ttyACMx)")

with serial.Serial(path, BAUD, timeout=0.1) as port:
    port.reset_input_buffer()
    port.write((command + "\n").encode())
    deadline = time.time() + 3.0
    while True:
        line = read_line(port, deadline)
        if line is None:
            sys.exit("error: no answer from the console")
        if line == "OK":
            break
        if line.startswith("ERR"):
            sys.exit(line)

print("%s: OK (%s)" % (command, path))
EOF
