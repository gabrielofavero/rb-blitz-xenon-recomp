# Translation catalogs

The six UTF-8 TOML files use the title locale IDs `eng`, `fre`, `deu`, `ita`,
`esl`, and `ptb`. Each catalog contains the same keys. Use `ultimate.*` for
Ultimate text and `recomp.*` for the recomp and its installers. Add context as
a comment beside the English key when a term, format argument, or glyph is
ambiguous. Retail tokens, song and artist names, and text from third-party
services already have their own source.

Keep each displayed sentence intact. Use a typed formatting call with numbered
fields where a translation needs to reorder arguments. Preserve the native
guest printf arguments and their order, and keep glyph and font markup.
Write separate singular and plural variants where the UI uses a count.

CMake validates and embeds the six catalogs in the binaries that use them.
The game reads compiled strings before it mounts any assets. The archive
payload generates locale records alongside the retail records. Windows Setup
generates Inno Setup messages from the same catalogs and the bundled inbox
feed is generated from the catalog key list under [messages](../messages).

```powershell
python -B scripts/assets/translation_catalog.py --catalog-dir assets/translations --source-root .
python -B scripts/messages/generate_feed.py --check
```

After editing bundled inbox text, run `python -B scripts/messages/generate_feed.py`
to update the checked-in feed.

## Loading text overrides

[The hidden-tip list](../../src/loading/hidden_tips.inc) removes IDs from the
loading tip pool for retail and Ultimate. To use one of those IDs for new
wording, add its catalog override and remove the ID from the hidden list.
The original strings and translations are retained for reference.

[The loading override table](../../src/loading/loading_text_overrides.inc) maps verified
guest locale tokens to catalog key prefixes. For example, `loading_tip_03`
uses `recomp.loading.tip_03`. Define the same keys in all six catalogs. The
`.default` sentence becomes the guest locale value. Optional `.controller`,
`.keyboard`, `.mouse` and `.touch` sentences take precedence for their input
mode on the song tip label, including while the tip is already visible.
Mark a mapping touch-only to retain the native wording during physical input.
Tip 00 selects `.touch_inverted` when Lane Swipe is Inverted. Tip 03 selects
`.touch_tilt` or `.touch_shake` when the corresponding Motion Deploy setting
is active and an accelerometer is available.

Use semantic fields such as `{input_gameplay_powerup}` in device variants to
display an action's effective binding. If the action is unbound, the label
uses the locale's default sentence. A message can display several actions.
Tip 03's `{touch_overdrive}` field displays the artwork used by the native
lane icon. The field uses the localized icon name when the image font is
unavailable.
Use plain text for the default and keep authored variants within 384 UTF-8
bytes on one line.

Run `python -B scripts/diagnostics/loading_text_inventory.py` from the root
to generate the local archive inventory and its original-and-adapted English
table. See the
[loading text plan](../../docs/plans/in-progress/2026-11-17-custom-loading-texts-plan.md)
for token reachability and shared labels.
