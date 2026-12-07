# Changelog

## Unreleased

- **Gameplay Cameras and animation readability** (generic reflection export; Blueprint component dumps use the same value writer):
  - Property bags (`FInstancedPropertyBag`) and `FInstancedStruct` print one line per contained property instead of one cut-off export string. Truncation is left only for single huge strings.
  - Bags with an overridden-ids list (`FInstancedOverridablePropertyBag`: camera asset and rig references) mark every property `[override]` or `[inherited]`; the raw GUID list is replaced by a count line.
  - Camera parameter structs print as the value (`72`); a driving variable or rig interface parameter is named (`(param "BoomOffset")`).
  - A `GameplayCameraComponent` entry gets `EffectiveParameters`: value and source layer (`component override` or `rig default`) per parameter, read through reflection, no dependency on the GameplayCameras plugin.
  - Properties listed even at their default (`AgentExportPolicy.cpp`): montage blend in/out, auto blend out, slot names; sequence length, loop, root motion flags; camera director, enter and exit transitions, transition conditions and blend, blend times. Empty collections print `none`.
  - Montage and sequence `Notifies` have explicit `Time`, `Duration` and `EndTime`, sorted by time, without the raw link fields.
  - Fixed: zero, `False` and empty values were exported as an empty string (`bHiddenInGame = `); they now read `False`, `0`.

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
