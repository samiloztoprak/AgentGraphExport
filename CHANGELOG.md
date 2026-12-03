# Changelog

## 1.0.0

- First public release.
- Export of Blueprints, Animation Blueprints (state machines, anim layers), Control Rig / RigVM graphs and other assets (reflection diff) as linked Markdown.
- Auto export on Blueprint compile and on asset save, with path filters (empty means all of `/Game/`).
- Path filter normalization: trim, leading `/All` stripped, leading `/` ensured, `/Content/` mapped to `/Game/`, case-insensitive; skipped assets are logged (`LogAgentAutoExport`, Verbose).
- Optional JSON output.
