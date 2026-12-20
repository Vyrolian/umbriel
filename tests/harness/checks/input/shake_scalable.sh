#!/usr/bin/env bash
# harness: xcursor-theme=true
# The base bitmap is three pixels wide at 1x. The scalable image must exceed
# the largest six-pixel bitmap even on the first shake.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"
dir=$UMBRIEL_RUNTIME_DIR/icons/umbriel-harness/cursors_scalable/default
mkdir -p "$dir"
echo '[{"filename":"default.svg","hotspot_x":1,"hotspot_y":1,"nominal_size":24}]' > "$dir/metadata.json"
echo '<svg xmlns="http://www.w3.org/2000/svg" width="3" height="3"><path d="M0 0L3 3H0Z"/></svg>' > "$dir/default.svg"
printf '\n[output."HEADLESS-1"]\nscale = 2\n' >> "$UMBRIEL_CONFIG"
"$UMBRIEL" msg config-reload >/dev/null
"$UMBRIEL" settle
shake=(relative 180 0 relative -180 0 relative 180 0 relative -180 0 relative 180 0 relative -180 0)
pointer_hold 640 360 move 8 8 -- "${shake[@]}" mark first hold "${shake[@]}" mark second hold
await_size() {
  local state
  for _ in $(seq 40); do
    state=$("$UMBRIEL" cursor-state --json)
    if jq -e --argjson size "$1" '.image | .texture_width == $size and .render_width == $size' <<< "$state" >/dev/null; then
      return 0
    fi
    sleep 0.025
  done
  echo "expected $1 pixels, got $state"
  return 1
}
await_size 6
pointer_step first
await_size 18
pointer_step second
await_size 24
pointer_release
