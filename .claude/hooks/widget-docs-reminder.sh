#!/usr/bin/env bash
# PostToolUse hook: after an Edit/Write to widget code, remind Claude to run the
# widget-docs skill so docs/architecture/skin-widgets.md stays in step.
set -euo pipefail

# The files whose changes can alter what a skin author sees. The widget-docs skill
# points here, so this is the one list.
WATCHED=(
	libs/skin_engine/include/skin_types.h
	libs/skin_engine/include/skin_engine.h
	libs/skin_engine/src/skin_parser.c
	libs/skin_engine/src/skin_builder.c
	libs/skin_engine/src/skin_color.c
	libs/render_engine/render_engine.c
	libs/render_engine/include/render_engine.h
	libs/render_engine/render_led_strip.c
	libs/render_engine/include/render_led_strip.h
	libs/render_engine/render_formatters.c
	libs/protocol/telemetry_protocol.h
)

file=$(jq -r '.tool_input.file_path // empty')
[ -n "$file" ] || exit 0
rel=${file#"${CLAUDE_PROJECT_DIR:-$PWD}"/}

for w in "${WATCHED[@]}"; do
	if [ "$rel" = "$w" ]; then
		jq -n --arg f "$rel" '{hookSpecificOutput: {hookEventName: "PostToolUse",
			additionalContext: ("Widget code changed: " + $f + ". When this change is finished, run the widget-docs skill to update docs/architecture/skin-widgets.md (once per change, not per edit).")}}'
		exit 0
	fi
done
exit 0
