#!/usr/bin/env bash
# harness: outputs=2
# HEADLESS-1's marker draws last. Move HEADLESS-2 eight pixels into its former
# area so the stale marker's 192px kernel reaches the edge of the blue square.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"
cat >> "$UMBRIEL_CONFIG" <<'TOML'
[output.HEADLESS-2]
position = [1280, 0]
[output.HEADLESS-1]
position = [0, 0]
[appearance]
border_width = 0
outer_border_width = 0
[appearance.shadow]
enabled = false
[appearance.blur]
enabled = true
optimized = true
passes = 5
radius = 3
noise = 0.0
[animation]
enabled = false
[[window_rule]]
match.title = "^blur-clear$"
blur = true
blur_ignore_alpha = 0.0
default_floating = true
default_floating_size_px = { width = 900, height = 600 }
default_position = { x = 10, y = 10, anchor = "top_left" }
TOML
reload() {
  "$UMBRIEL" msg config-reload >/dev/null
  "$UMBRIEL" settle
}
reload
sed -i 's/position = \[1280, 0\]/position = [1272, 0]/; /HEADLESS-1/a enabled = false' "$UMBRIEL_CONFIG"
reload
log=$UMBRIEL_RUNTIME_DIR/layer.log
mkfifo "$UMBRIEL_RUNTIME_DIR/layer.fifo"
LAYER_CONTROL=1 "$UMBRIEL_LAYER_CLIENT" HEADLESS-2 0 < "$UMBRIEL_RUNTIME_DIR/layer.fifo" > "$log" 2>&1 &
exec {layer_fd}> "$UMBRIEL_RUNTIME_DIR/layer.fifo"
await_lines "$log" ready 1
echo 'child-color blue FF0000FF' >&"$layer_fd"
await_lines "$log" 'done blue callbacks 1' 1
FILL_COLOR=0x00000000 "$UMBRIEL_UNMAP_CLIENT" blur-clear 900 600 > "$UMBRIEL_RUNTIME_DIR/window.log" 2>&1 &
await_lines "$UMBRIEL_RUNTIME_DIR/window.log" mapped 1
"$UMBRIEL" settle
cached=$UMBRIEL_RUNTIME_DIR/cached.png
live=$UMBRIEL_RUNTIME_DIR/live.png
grim -o HEADLESS-2 "$cached"
sed -i 's/optimized = true/optimized = false/' "$UMBRIEL_CONFIG"
reload
grim -o HEADLESS-2 "$live"
read -r largest differing < <("$UMBRIEL_PIXEL_PROBE" "$cached" diff "$live")
if ((largest > 1)); then
  echo "disabled output changed cached blur by up to $largest in $differing pixels"
  exit 1
fi
