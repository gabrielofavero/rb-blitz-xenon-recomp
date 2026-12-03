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
