# Changelog

## Unreleased

- **Niagara System export**: `Assets/NiagaraSystem/<Name>/_summary.md` (system settings, user parameters, System Spawn/Update stack, one line per emitter with key values) and `emitters/<Emitter>.md` (emitter properties, full module stack with categories and every visible input, event handlers, renderers). Read through the Niagara editor's stack view models. New dependency: Niagara plugin.
- Console command `AgentExport.Export <asset paths>` and headless commandlet `-run=AgentGraphExport.AgentExportCommandlet -Assets=...` (never saves assets).
- Stale output cleanup: deleting or renaming an asset removes its export folder and index line (Asset Registry `OnAssetRemoved` / `OnAssetRenamed`, delayed check, ignored during the initial scan, redirectors do not count as existing).
- `_source.json` ownership marker in every asset folder; `_index.md` can be rebuilt from the folders.
- **Tools > Sync Export (remove orphans)** and console command `AgentExport.Sync`; setting `bSyncOnExport` (default on) runs it after manual exports. Folders without an attributable owner are left alone and logged.

## 1.0.0

- First public release.
- Export of Blueprints, Animation Blueprints (state machines, anim layers), Control Rig / RigVM graphs and other assets (reflection diff) as linked Markdown.
- Auto export on Blueprint compile and on asset save, with path filters (empty means all of `/Game/`).
- Path filter normalization: trim, leading `/All` stripped, leading `/` ensured, `/Content/` mapped to `/Game/`, case-insensitive; skipped assets are logged (`LogAgentAutoExport`, Verbose).
- Optional JSON output.
