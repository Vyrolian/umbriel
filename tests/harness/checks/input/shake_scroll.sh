#!/usr/bin/env bash
# harness: xcursor-theme=true
# The seat observer receives a tap, then a continuous scroll at the same focus.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"
sed -i '/^\[input.cursor\]$/a middle_click_scroll_mode = "hold"' "$UMBRIEL_CONFIG"
"$UMBRIEL" msg config-reload > /dev/null
log=$UMBRIEL_RUNTIME_DIR/scroll.log
LOG_POINTER_INPUT=1 "$UMBRIEL_SEAT_LOG_CLIENT" scroll > "$log" 2>&1 &
await_window scroll
"$UMBRIEL" settle
pointer_hold 1280 720 move 640 360 pause 100 -- \
  press 274 release 274 press 274 pause 180 release 274 press 274 relative 100 100 mark scrolling hold \
  release 274 move 8 8 mark released hold \
  relative 180 0 relative -180 0 relative 180 0 relative -180 0 relative 180 0 relative -180 0 mark shaken hold \
  relative 180 0 relative -180 0 relative 180 0 relative -180 0 relative 180 0 relative -180 0 mark reshaken hold
width() {
  "$UMBRIEL" cursor-state --json | jq -r '.image.render_width // 0'
}
pointer_step scrolling
for _ in $(seq 100); do
  grep -q 'pointer-axis axis=0' "$log" && grep -q 'pointer-axis axis=1' "$log" && break
  sleep 0.025
done
pointer_step released
normal=$(width)
((normal > 0))
grep -q 'pointer-axis axis=0' "$log"
grep -q 'pointer-axis axis=1' "$log"
[[ $(grep -c 'pointer-button code=274' "$log") == 2 ]]
grep -q 'code=274 state=pressed' "$log"
grep -q 'code=274 state=released' "$log"
pointer_step shaken
for _ in $(seq 30); do
  (($(width) >= 2 * normal)) && break
  sleep 0.025
done
(($(width) >= 2 * normal))
"$UMBRIEL" cursor-state --json | jq -e '.image.texture_width == 6' >/dev/null
for _ in $(seq 120); do
  (($(width) == normal)) && break
  sleep 0.025
done
(($(width) == normal))
pointer_step reshaken
for _ in $(seq 30); do
  (($(width) >= 2 * normal)) && break
  sleep 0.025
done
(($(width) >= 2 * normal))
sed -i '/^\[input.cursor\]$/a shake = false' "$UMBRIEL_CONFIG"
"$UMBRIEL" msg config-reload > /dev/null
(($(width) == normal)) || { echo "cursor still magnified after disabling shake"; exit 1; }
pointer_release

# Removing a mouse with middle held must release the anchor. Keep another
# pointer attached and check its next motion reaches the client.
pointer_hold 1280 720 move 640 360 -- relative 20 0 click 272
"$UMBRIEL_POINTER_CLIENT" 1280 720 press 274 relative 0 100
pointer_release
await_lines "$log" 'press-position' 2
awk '/^press-position/ { split($2, x, "="); if (++n == 1) first = x[2] }
     END { if (x[2] != first + 20) { print "pointer still anchored after disconnect"; exit 1 } }' "$log"
