<p align="center"><img src="docs/banner.jpg" alt="AgentGraphExport" width="100%"></p>

<p align="center">
  <img src="https://img.shields.io/badge/Unreal%20Engine-5.7-0E1128?logo=unrealengine&logoColor=white" alt="Unreal Engine 5.7">
  <img src="https://img.shields.io/badge/Platform-Win64-C88D4C" alt="Win64">
  <img src="https://img.shields.io/badge/License-MIT-252628" alt="MIT">
</p>

**English** · [Türkçe](README.tr.md)

# Agent Graph Export

> **Built and compiled for Unreal Engine 5.7 (Win64).** Other engine versions are untested.

An Unreal Engine editor plugin that exports your assets as a **linked, token-efficient Markdown knowledge base** for AI coding agents such as Claude Code, Codex and Cursor.

It covers Blueprints, Animation Blueprints (including state machines and anim layers), Control Rig / RigVM graphs, and, through a reflection diff, any other asset: Gameplay Cameras rigs, Data Assets and so on.

## Install with an AI agent

Tell your coding agent (Claude Code, Codex, Cursor and others):

> Read https://raw.githubusercontent.com/samiloztoprak/AgentGraphExport/main/AGENT_SETUP.md and follow it to install AgentGraphExport in this Unreal project.

The agent clones the plugin, enables it in your `.uproject`, builds the editor, and adds a short note to your project instructions (`CLAUDE.md`, `AGENTS.md` or a Cursor rule). It asks before anything risky. Manual steps are in [Installation](#installation) below.

[AGENT_GUIDE.md](AGENT_GUIDE.md) explains to an agent how to read the exported files (syntax, what absence means, pitfalls). Both files are written for agents and are in English.

## Why

AI coding agents read files from disk. Blueprint graphs are not files, so you end up taking screenshots or pasting text by hand. This plugin writes the graphs to disk as small Markdown files and keeps them up to date. The agent then navigates three levels:

1. `_index.md` lists every exported asset.
2. `_summary.md` gives one asset's overview.
3. Only the graph file it actually needs.

Nothing is copy-pasted, and the agent reads only what the task requires.

## Features

- **Auto export** on Blueprint compile and on asset save, with path filters.
- **Readable exec flow and data expressions** instead of raw node dumps.
- **State machines**: transitions, blend logic and Mermaid diagrams.
- **Non-pin anim node settings** as `{Settings: ...}`.
- **Full arrays and structs**, no truncation.
- **Class-default diffs**: only values that differ from the parent class.
- **Control Rig / RigVM** graphs.
- **Niagara Systems**: the emitter stack as text. Modules in execution order, inputs in editor order grouped by `[Category]`, every visible input as a constant, linked parameter, nested dynamic input, curve with keys, data interface or custom HLSL; renderers and user parameters. Read through the Niagara editor's own stack view models.
- **Any other asset** through a reflection diff against defaults.
- **Gameplay Cameras in full**: property bags (camera parameters) and instanced structs are written one property per line, never as one cut-off string; overridden and inherited parameters are marked; camera parameters print as a value with their variable or interface parameter name; a camera component lists its effective parameters with the layer each value comes from; enter and exit transitions are listed (or `none`). Read through reflection, no dependency on the GameplayCameras plugin.
- **Animation timing**: montage and sequence notifies with explicit `Time` and, for states, `Duration` / `EndTime`, sorted by time; blend in/out, auto blend out, slot names and root motion settings are always listed.
- **Gameplay Cameras in full**: property bags (camera parameters) and instanced structs are written one property per line, never as one cut-off string; overridden and inherited parameters are marked; camera parameters print as a value with their variable or interface parameter name; a camera component lists its effective parameters with the layer each value comes from; enter and exit transitions are listed (or `none`). Read through reflection, no dependency on the GameplayCameras plugin.
- **Animation timing**: montage and sequence notifies with explicit `Time` and, for states, `Duration` / `EndTime`, sorted by time; blend in/out, auto blend out, slot names and root motion settings are always listed.
- Optional **JSON** next to the Markdown.

## Output layout

```
AgentExport/
  _index.md                      all assets, with links
  Assets/
    <Class>/
      <Name>/
        _summary.md              overview, class defaults, links to graphs
        graphs/                  one file per graph (event graph, functions, ...)
        statemachines/           state machines with Mermaid diagrams
        data/                    other data, e.g. rigvm_unresolved_links.md
        emitters/                Niagara Systems: one file per emitter (properties, module stack, renderers)
```

The default location is `<Project>/AgentExport`. You can change it in the settings.

### Sample (hand-written, illustrative)

`AgentExport/_index.md`

```markdown
# Agent export index
Open an entry's _summary.md first; it links to every graph and state machine.
## AnimBlueprint
- [ABP_Hero](Assets/AnimBlueprint/ABP_Hero/_summary.md) · AnimBlueprint · /Game/Characters/ABP_Hero · 2026-12-03 14:05 · vars 2, graphs 1, nodes 9
## Blueprint
- [BP_Door](Assets/Blueprint/BP_Door/_summary.md) · Blueprint · /Game/Props/BP_Door · 2026-12-03 14:02 · vars 3, graphs 1, nodes 6
```

`Assets/Blueprint/BP_Door/graphs/EventGraph.md` (node ids are local to the file)

```markdown
# EventGraph: EventGraph
- n1 Event Interact | | then->n2
- n2 Branch | Condition=bLocked | then->n3 else->n4
- n3 Play Sound 2D | Sound=LockedSound |
- n4 Timeline Open | | Update->n5
- n5 Set Relative Rotation | Target=DoorMesh, NewRotation=Lerp(ClosedRot, OpenRot, n4.Alpha) |
```

`Assets/AnimBlueprint/ABP_Hero/statemachines/Locomotion.md`

````markdown
# StateMachine: Locomotion (entry: Idle)
- State Idle: plays [Idle_Anim] pose = Idle_Anim
- State Walk: plays [Walk_Anim] pose = Walk_Anim
- Idle -> Walk when (Speed > 5) (priority 1; standard blend 0.20s Cubic)
- Walk -> Idle when (Speed <= 5) (priority 1; standard blend 0.20s Cubic)
## Diagram
```mermaid
stateDiagram-v2
    state "Idle" as s0
    state "Walk" as s1
    [*] --> s0
    s0 --> s1: (Speed > 5)
    s1 --> s0: (Speed <= 5)
```
````

The samples are shortened and hand-written. Real output has more detail. See [AGENT_GUIDE.md](AGENT_GUIDE.md) for the exact syntax.

## Installation

1. Clone this repository into your project's `Plugins` folder:
   ```
   cd <YourProject>/Plugins
   git clone https://github.com/samiloztoprak/AgentGraphExport.git
   ```
2. Regenerate the project files and build the editor. The plugin is a C++ editor module, so a C++ project is required.
3. Enable **Agent Graph Export** in the Plugins window if it is not enabled already, then restart the editor.

Tested with **Unreal Engine 5.7** on Windows. Other versions and platforms are untested. The plugin depends on the engine's `RigVM` plugin.

## Usage

- **Content Browser**: right-click an asset and choose **Export for AI Agents**.
- **Editor toolbar**: use the **Export for AI Agents** button in the Blueprint and Animation Blueprint editors.
- **Auto export**: runs on its own when a Blueprint compiles or an asset is saved (see settings).
- **Stale output cleanup**: deleting or renaming an asset removes its export folder and index line about 2 seconds later (Asset Registry events, only when auto export is on and the asset passes the path filter). A renamed asset is re-exported under its new name on its next save or compile. Fixing up redirectors never deletes output.
- **Console**: `AgentExport.Export /Game/FX/NS_A /Game/FX/NS_B` exports the given assets (package paths, object paths or Content Browser "Copy Reference" text).
- **Headless**: `UnrealEditor-Cmd.exe <Project>.uproject -run=AgentGraphExport.AgentExportCommandlet -Assets=/Game/FX/NS_A,/Game/FX/NS_B`. The module prefix is required. It never saves assets. Two shell traps: PowerShell splits `-run=AgentGraphExport.AgentExportCommandlet` at the dot, so quote the whole argument (`"-run=AgentGraphExport.AgentExportCommandlet"`); Git Bash rewrites `/Game/...` into a Windows path, so set `MSYS_NO_PATHCONV=1` first. Git Bash example: `MSYS_NO_PATHCONV=1 UnrealEditor-Cmd.exe "C:\Dev\Proj\Proj.uproject" "-run=AgentGraphExport.AgentExportCommandlet" "-Assets=/Game/A,/Game/B" -unattended -nopause -stdout`.
- **Sync**: **Tools > Sync Export (remove orphans)** or the console command `AgentExport.Sync` checks every export folder against the Asset Registry (no asset loading), deletes orphans and rebuilds `_index.md`. Each folder has a `_source.json` ownership marker; old folders without one are resolved from the `Path:` line of `_summary.md`, and folders that cannot be attributed are never deleted (they are listed in the log as warnings).

## Settings

**Edit > Editor Preferences > Plugins > Agent Graph Export**. These are per-user settings.

| Setting | Default | Meaning |
|---|---|---|
| Output Directory | empty | Export root. Empty means `<Project>/AgentExport`. |
| Write Json | off | Also write `asset.json` next to the Markdown. It duplicates the Markdown and costs tokens if read. |
| Auto Export On Compile | on | Export Blueprints (including Anim and Control Rig) every time they compile. |
| Auto Export On Save | on | Export every other asset type whenever it is saved. |
| Auto Export Path Filters | empty | Only packages starting with one of these prefixes are auto-exported. Empty means all of `/Game/`. |
| Show Notification | on | Show a short toast after an automatic export. |
| Sync On Export | on | After a manual export, run the orphan pass (delete export folders of deleted assets, rebuild `_index.md`). |

Filter entries are trimmed. A leading `/All` is ignored, a leading `/` is added if missing, and a `/Content/` prefix is treated as `/Game/`. Matching is case-insensitive. Example: `/Game/Characters/`. Skipped assets are logged at Verbose level in `LogAgentAutoExport`.

## Tips for agents

Tell your agent where the exports live, in whatever instruction file it reads:

- Claude Code: `CLAUDE.md`
- Codex: `AGENTS.md`
- Cursor: a rule in `.cursor/rules/`

```
Unreal asset exports live in AgentExport/. Open AgentExport/_index.md first, then the asset's _summary.md, then only the graph files you need.
```

You may also want to add `AgentExport/` to your `.gitignore` if you do not want the exports under version control.

## Known limitations

- Auto export on compile binds only to Blueprints that were opened in the editor during the current session.
- For RigVM, the exec order of Sequence aggregate pins may not resolve. Unresolved links are listed in `data/rigvm_unresolved_links.md`.
- Niagara: requires the Niagara plugin (enabled by default in UE). The stack is read through editor-internal view models, which may change between engine versions. Emitters in Summary View and stateless (lightweight) emitters have no readable stack and are marked `unresolved`. Curve tangents are not written. Event handlers, simulation stages and scratch pad modules are implemented but not covered by tests yet. Inputs that cannot be resolved are written as `unresolved (reason)`, never dropped.
- Cascade particle systems use the generic reflection export.
- Gameplay Cameras: the effective parameter table covers blendable parameters and the layers verified in the engine source (component override, rig node value). Data parameters, values written by gameplay at runtime and Blueprint camera nodes are marked `unresolved` or not covered.
- Gameplay Cameras: the effective parameter table covers blendable parameters and the layers verified in the engine source (component override, rig node value). Data parameters, values written by gameplay at runtime and Blueprint camera nodes are marked `unresolved` or not covered.
- Tested only on Windows with UE 5.7.
- The exports are read-only documentation. Nothing is imported back into Unreal.

## AI assistance

The code was written with AI assistance (Claude) under the author's direction.

## License

[MIT](LICENSE). Copyright (c) 2026 Şamil Öztoprak.
