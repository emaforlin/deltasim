---
name: widget-docs
description: Bring docs/architecture/skin-widgets.md (and the widget rows of the other docs) back in step with the widget code after a change. Use whenever a skin widget is added, removed or changed - its skin.json keys, defaults, validation, rendering, colors, limits or binding keys - in skin_types.h, skin_parser.c, skin_builder.c, skin_color.c, render_engine.c/.h, render_led_strip.c/.h, render_formatters.c or telemetry_protocol.h. Also runs when the widget-docs hook reminds you after such an edit, or when the user says "actualiza la doc de widgets", "update the widget docs", "/widget-docs".
---

# Widget docs

`docs/architecture/skin-widgets.md` is the reference for everything a widget accepts in
`skin.json` and how the dash shows it. This skill updates it, and the few other places
that repeat widget facts, so they describe the code as it is **now**.

The files that count as widget code are listed once, in `WATCHED` in
`.claude/hooks/widget-docs-reminder.sh`. The hook calls this skill after an edit to any
of them.

## When to run

- After the code change is finished, not after every edit: one run per change. If the
  hook reminds you mid-change, finish the code first.
- Do not run it for a change that cannot alter what a skin author sees: a pure refactor,
  a log message, a comment, a debug-only path. Say in one line that the docs need nothing.

## Steps

1. **Find what changed.** `git diff HEAD -- <watched files>` (staged and unstaged), or
   the files named in the arguments or edited in this session. On a branch with commits,
   also `git diff main...HEAD -- <watched files>`.

2. **Map each change to the docs.** Read the changed code itself, not only the diff
   lines, and the doc section it feeds:

   | Code change | Doc to update |
   |---|---|
   | A key added, removed, renamed, or its default changed (`parse_widget()`, `parse_led_strip*()`) | the widget's key table and its JSON example in `skin-widgets.md` |
   | A new rejection (`SKIN_PARSE_ERR_*`) or a removed one | the widget's validation text; the last paragraph of the `led_strip` Validation section says which widgets validate |
   | How the widget draws (`build_*_widget()`, `render_cb_*()`, `render_led_strip.c`) | the widget's behaviour bullets |
   | Color parsing or which colors honour alpha (`skin_color.c`, `parse_color_field()`, `lv_*_opa` calls) | the Colors section |
   | A limit (`SKIN_MAX_*`, `RENDER_MAX_*`, `LED_STRIP_*`) | every place that states the number, plus "Limits across the skin" |
   | `binding_table[]` or a `fmt_*` formatter | the Bindings table in `skin-widgets.md` and the binding table in `docs/architecture/data-flow.html` |
   | A `TELEM_FLAG_*` bit | the `electronics.flags` table |
   | A new widget type (`skin_widget_type_t`) | a new `## \`<type>\`` section in `skin-widgets.md`, the type list in its intro and in the `type` row, the reference table at the end of `docs/guides/adding-a-widget-type.md`, the `skin-widgets.md` line in `docs/README.md` |
   | A widget type removed | the same places, removed |
   | A function or file moved or renamed | the Code table at the end of `skin-widgets.md` |

3. **Edit the docs.** Follow the rules below. Keep each widget's section shaped like the
   others: a one-line description, a JSON example, a key table (Key / Default / Meaning),
   then bullets for behaviour that does not fit the table.

4. **Check the examples.** Every JSON example must be valid for the parser as it is now:
   known keys only, `#RRGGBBAA` colors, values inside the limits. When an example uses a
   key whose validation changed, re-read that validation.

5. **Report** in the reply: each doc section changed, and the code line that justifies it
   as a `file:line` link. List separately anything in the code that looks like a bug you
   noticed while reading (for example a default that contradicts its comment); do not fix
   code in this skill, and do not write the bug into the docs as if it were intended:
   describe what the code does and flag it to the user.

## Rules for the text

- **Today only.** `docs/` describes how the system works now (`docs/README.md`). No plans,
  no "will", no TODOs. History goes in the Compatibility bullets only when an old skin
  still behaves differently because of it.
- **Every claim comes from code you read in this run.** A default is the literal in the
  parser, a limit is the constant's value, a behaviour is what the callback does. Name
  the constant next to the number (`20 (LED_STRIP_MAX_LEDS)`), so the next run can grep it.
- **Write for skin authors first.** They know JSON and colors, not LVGL. Say what they see
  on the panel; put function names only in the Code table and where a reader needs the
  log message or error code.
- English, short sentences, tables for keys. Match the existing tone of the page.
- Touch nothing outside the widget facts: if a paragraph is right, leave its wording alone.
