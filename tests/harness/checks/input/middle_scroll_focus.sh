#!/usr/bin/env bash
# A quick middle click follows click-to-focus, even when a scroll would
# otherwise take the button. Reloading the config must release a held scroll.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"
cat >> "$UMBRIEL_CONFIG" <<'CONFIG'
[input.cursor]
middle_click_scroll_mode = "hold"
[input.focus]
follows_mouse = "off"
[layout]
mode = "scrolling"
[layout.scrolling]
center_underfull_strip = false
default_extent_fraction = 0.4
[animation]
enabled = false
CONFIG
"$UMBRIEL" msg config-reload > /dev/null
log=$UMBRIEL_RUNTIME_DIR/first.log
LOG_POINTER_INPUT=1 "$UMBRIEL_SEAT_LOG_CLIENT" first > "$log" 2>&1 &
await_window first
"$UMBRIEL_SEAT_LOG_CLIENT" second > "$UMBRIEL_RUNTIME_DIR/second.log" 2>&1 &
await_window second
"$UMBRIEL" settle
focused() {
  "$UMBRIEL" windows --json | jq -r '.[] | select(.focused) | .title'
}
[[ $(focused) == second ]]
read -r x y < <(window_by_title first | jq -r '"\(.x + .w / 2 | round) \(.y + .h / 2 | round)"')
pointer_hold 1280 720 move "$x" "$y" pause 100 click 274 -- \
  press 274 relative 0 100 mark active hold relative 20 0 release 274 click 272
await_lines "$log" 'pointer-button code=274 state=released' 1
[[ $(focused) == first ]] || { echo "middle click left focus on $(focused)"; exit 1; }
pointer_step active
await_lines "$log" 'pointer-axis axis=0' 1
sed -i '/^\[input.cursor\]$/a middle_click_scroll = false' "$UMBRIEL_CONFIG"
"$UMBRIEL" msg config-reload > /dev/null
# Another mouse can click normally while the original release is pending.
"$UMBRIEL_POINTER_CLIENT" 1280 720 click 274
await_lines "$log" 'pointer-button code=274 state=released' 2
pointer_release
await_lines "$log" 'press-position' 3
[[ $(events "$log" 'pointer-button code=274') == 4 ]]
awk '/^press-position/ { split($2, x, "="); if (++n == 1) first = x[2] }
     END { if (x[2] != first + 20) { print "pointer still anchored after disabling scrolling"; exit 1 } }' "$log"
