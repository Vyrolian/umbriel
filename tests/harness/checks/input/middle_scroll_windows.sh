#!/usr/bin/env bash
# The default click latches. Dragging while pressed is temporary.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"
log=$UMBRIEL_RUNTIME_DIR/scroll.log
LOG_POINTER_INPUT=1 "$UMBRIEL_SEAT_LOG_CLIENT" scroll > "$log" 2>&1 &
await_window scroll
"$UMBRIEL" settle
pointer_hold 1280 720 move 640 360 pause 100 click 272 -- \
  click 274 relative 0 100 mark latched hold \
  click 274 click 272 mark stopped hold \
  click 274 relative 100 0 mark horizontal hold \
  tap 1 click 272 mark escaped hold \
  press 274 relative 0 -100 mark dragging hold \
  release 274 click 272
pointer_step latched
await_lines "$log" 'pointer-axis axis=0 value=[1-9]' 3
pointer_step stopped
await_lines "$log" 'press-position' 2
pointer_step horizontal
await_lines "$log" 'pointer-axis axis=1 value=[1-9]' 3
pointer_step escaped
await_lines "$log" 'press-position' 3
pointer_step dragging
await_lines "$log" 'pointer-axis axis=0 value=-' 3
pointer_release
await_lines "$log" 'press-position' 4
[[ $(events "$log" 'pointer-button code=274') == 0 ]]
awk '/^press-position/ { split($2, x, "="); split($3, y, "="); ++n
  if (n == 1) { left=x[2]; top=y[2] }
  if (x[2] != left + (n >= 3 ? 100 : 0) || y[2] != top + (n == 2 || n == 3 ? 100 : 0)) exit 1
}' "$log"
