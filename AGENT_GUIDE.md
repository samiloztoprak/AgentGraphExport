# How to read AgentGraphExport output

This file is written for AI coding agents. It describes the files AgentGraphExport writes and how to interpret them. It is derived from the plugin's source code. Everything here describes what the exporter does, not what Unreal does at runtime.

## 1. Navigation rule

Read in this order and stop as soon as you have what you need:

1. `AgentExport/_index.md`: one line per exported asset, grouped by class.
2. The asset's `_summary.md`: header, variables, class defaults, components, contents, references.
3. Only the graph file you need, linked from the summary: `graphs/<Name>.md`, `statemachines/<Name>.md` or `data/<Name>.md`.

Rules:

- Never bulk-read the folder. Do not read every file in `Assets/`.
- Every file starts with a breadcrumb line `[summary](...) · [index](...)`. Use it to go up.
- `AgentExport/README.md` (written by the plugin) repeats these rules.
- The default root is `<Project>/AgentExport`. The user can move it in Editor Preferences > Plugins > Agent Graph Export (Output Directory).
- An index line looks like this. The timestamp is local editor time of the last export of that asset:

  ```
  - [BP_Door](Assets/Blueprint/BP_Door/_summary.md) · Blueprint · /Game/Props/BP_Door · 2026-12-03 14:05 · vars 3, graphs 2, nodes 14
  ```

  Fields in order: name and link, class, package path, `YYYY-MM-DD HH:MM`, stats. Stats are `vars N, graphs N, nodes N` for Blueprints and `properties N, objects N` for other assets.
- Compare the index timestamp with what the user tells you. If the user says they changed an asset and the export is older, the export is stale. Ask the user to compile the Blueprint or save the asset (both trigger the auto export), or to right-click the asset and choose "Export for AI Agents". Then re-read the files.
- Each asset folder has `_source.json` (object path, class, export time, stats). It is machine-readable bookkeeping for the plugin; you do not need to read it. Deleted assets are removed from the export automatically; if you still see an entry for an asset that the user says is gone, ask them to run Tools > Sync Export (remove orphans) or the console command `AgentExport.Sync`.
- If two assets of one class share a name, the folder name is the package path instead of the short name. Always follow the links, do not construct paths.

## 2. Summary files

Header line: `Path: <package> · Class: <class> · Parent: <parent class>`. Blueprints add ` · COMPILE ERRORS` when the Blueprint's status is error. Treat the exported graphs of such an asset with suspicion: they may be incomplete or broken.

Sections, each only present when it has content:

| Section | Meaning |
|---|---|
| `## Variables` | Variables added by this Blueprint, as `- Name: Type = default` (the default comes from the generated class default object). |
| `## Class defaults (changed from parent)` | Only properties whose value differs from the parent class default object. |
| `## Components` | Blueprint components: SCS components, inherited component overrides and edited native components, each with only the properties that differ from the component class default (or the parent's component). Header form: `- Name (Class, source) parent=<p> socket=<s>`. Source is `scs`, `inherited override` or `native override`. |
| `## Contents` | Links to the graph, state machine and data files, grouped as `### Graphs`, `### State machines`, `### Data`, `### Diagnostics`, each link with a short note such as `EventGraph, 12 nodes`. |
| `## References` | Other `/Game/` packages this asset depends on (asset registry package dependencies). Linked when that asset is also exported, plain path otherwise. |

Important: **absence means default.** A property that is not listed equals the parent class, component class or struct default. Do not assume a property is unset or zero just because it is missing.

Value rendering:

- `- Name = value` for scalars. `- Name: (N)` followed by `[0]`, `[1]`, ... for arrays and sets. `- Name:` followed by indented fields for structs and maps.
- A struct whose fields all equal their defaults prints as `(defaults)`.
- Zero, `False` and empty values are written as such (`bLoop = False`, `SegmentIndex = 0`). An empty value is never left blank.
- A property bag (`FInstancedPropertyBag`, for example camera rig parameters) and an `FInstancedStruct` print one line per contained property, with its name and value. See section 6.
- Small flat structs (vectors, colors, gameplay tags) print as one line in Unreal's text format.
- Arrays and structs are printed in full, up to limits: 500 elements per container (`... N more elements not listed (total T)`), 4000 characters per string (`... [truncated, total N chars]`), 200 changed properties per object (`_truncated`), and a maximum nesting depth. A limit marker means data is missing from the export.
- Newlines inside strings are written as `\n`.

## 3. Blueprint graph files (`graphs/*.md`)

First line: `# <Kind>: <GraphName>`. Kind is `EventGraph`, `Function`, `Macro`, `Interface` or `Collapsed`.

Each line is one statement, meaning a node that has exec pins:

```
- n3 Branch | Condition=(Health <= 0) | then->n4 else->n7
- n4 Set bDead | bDead=true | then->n5
- n5 PlaySound2D | Sound=DeathSound | then->n9,n11
```

Syntax:

- `nK` is a statement id. **Ids are local to one file, and are numbered in the editor's node order, not in execution order.** Follow the arrows to get the execution order.
- `| Name=expression ...` after the title lists the data inputs. Name is the pin's display name.
- `| pin->n4,n9` lists exec outputs. The text before `->` is the exec output pin's internal name (for example `then`, `else`, `Completed`, `Loop Body`). Several targets are comma separated. An exec pin with no link is omitted, so a missing arrow means the flow ends there. Reroute (knot) nodes are skipped transparently.
- A statement with no data inputs prints `| |`. A statement with no exec output ends with `|`.
- `- comment: ...` lines at the end are comment boxes and node comments.

Data expressions:

- **Pure nodes are inlined** into the expression that uses them. They have no id.
- A reference to another statement's output is `nK`, or `nK.PinName` if that node has several data outputs.
- Function calls print as `FunctionName(arg1, arg2)` with the internal function name, for example `GetActorLocation()`. If the call has a target object linked, it is prefixed: `Target.Function(...)`. A function with several data outputs gets `.OutputPin` appended.
- Math and logic operators print infix in parentheses: `(A + B)`, `(A <= B)`, `(A AND B)`. Mapped operators: `AND OR XOR NAND NOR < <= > >= == != + - * / %`. `NOT x` for boolean not.
- Variable reads print as the variable name, or `Target.Var` when a target object is linked.
- Select nodes print as `Select(index, Option:value, ...)`.
- Several sources linked to one input are joined with ` | `.
- Split struct pins print as `Parent.Component`, for example `Location.X`.
- An unlinked input prints its literal default. Empty numeric defaults are made explicit as `0`, empty booleans as `false`, empty names and objects as `None`. A generic default is `default`.
- `...` means the expression exceeded the depth limit (24) and `...` at the end of a long expression means it was cut at 4096 characters.

## 4. Animation Blueprints

AnimGraph files (`graphs/AnimGraph.md` and other anim graphs, including anim layers). The examples in this guide are illustrative; exact titles come from the asset:

```
# AnimGraph: AnimGraph
Output pose = Slot 'DefaultSlot'(Source=StateMachine[Locomotion])
## Cached poses
- 'Locomotion' = StateMachine[Locomotion]
```

- Anim nodes are not statements. The whole graph is one nested expression read from the output.
- `Output pose = <expr>` is what feeds the final pose. A node prints as `Title(Pin=expr, ...)`, with pose inputs as arguments. Animation player nodes carry the played asset in the title.
- `StateMachine[Name]` references a state machine; its file is under `statemachines/`.
- `LinkedAnimLayer[LayerName](args)` is a linked anim layer call.
- A slot node prints like any other anim node. Its slot name appears in the node title or in `{Settings: ...}`.
- `Use cached pose '<Name>'` style nodes refer to an entry in `## Cached poses`, written as `- '<Name>' = <source expression>`. Read the cached pose definition once, not every use.
- `{Settings: A=1, B=Foo}` is appended to an anim node. It lists the node's editable properties that are **not shown as pins** and differ from the node struct default. Pose links, properties that already have a pin, and the played animation asset are left out. No `{Settings}` means all such properties are default.
- Transition rule getters print like `Time Remaining(AnimName)` where the argument is the animation asset or state.

State machine files (`statemachines/<Machine>.md`):

````
# StateMachine: Locomotion (entry: Idle)
- State Idle: plays [Idle_Anim] pose = Idle_Anim
- State Walk: plays [Walk_Anim] pose = Walk_Anim
- Idle -> Walk when (Speed > 5) (priority 1; standard blend 0.20s Cubic)
## Diagram
```mermaid
stateDiagram-v2
    ...
```
````

- `entry` is the state the machine starts in.
- `State X: plays [assets] pose = <expr>`: the animation assets found in the state, and the expression feeding the state's output pose. Conduits are exported as states too.
- `A -> B when <condition> (priority N; <blend logic>)`: a transition. Lower priority numbers are evaluated first. The condition is the expression feeding the transition's "can enter" result. `auto: time remaining` means the automatic rule based on the sequence player in the source state. `[shared rules: Name]` is appended when the condition is shared with other transitions.
- Blend logic text: `standard blend <seconds>s <mode>` optionally with `curve <asset>`, or `inertialization`, or `custom blend graph '<name>'`. Extra parts: `blend profile <name>`, `bidirectional`, `DISABLED` (the transition is disabled, so it never fires), `min reentry <seconds>s`.
- The Mermaid diagram uses ids `s0, s1, ...` for states and labels edges with the condition (shortened to 70 characters, special characters replaced). Use the list above for exact conditions.

## 5. Control Rig / RigVM graphs

RigVM Blueprints (Control Rig and similar) keep their logic in RigVM models, not in K2 graphs. Files are in `graphs/`, one per model: the main rig graph, each function, each collapsed graph. First line: `# RigGraph|Function|Collapsed: <name>`.

```
# RigGraph: RigGraph
## Forwards Solve
- n1: Forwards Solve() | -> n2
- n2: Set Target = (X=0, Y=0, Z=100) | -> n3
- n3: Call SolveLeg(Bone=foot_l) [graph: SolveLeg] |
```

- `## <Title>` starts a group of statements reachable from one root. Roots are events (`Forwards Solve`, `Begin Execute` ...) first, then `(no incoming exec)` entry points, then `(continues from another branch)` statements that were only reachable through a cycle or an unusual link.
- `- nK: Title(Name=expr, ...) | pin-> nA,nB`: a statement. Ids are local to the file and **are numbered in execution order** (depth first from each root). An exec arrow without a pin name, `-> n2`, is the main execute output. A named arrow like `A-> n5` is another exec output (for example the branches of a Sequence or loop bodies).
- A variable setter prints as `Set Name = expr`, a getter as `Get Name`.
- `Call <Function>(...) [graph: <name>]` calls a function. `<name>` is the title of the graph file that holds the body. `[graph: external <host>]` means the function lives in another asset.
- Collapsed nodes print their title and `[graph: <path>]` pointing at the collapsed graph's own file. Aggregate nodes such as Sequence are not expanded: their exec outputs `A`, `B`, ... are listed on the node.
- Pure nodes are inlined as `Title(arg, ...)`: positional for one or two inputs, named (`Name=value`) for more. Number defaults are tidied (`0.500000` becomes `0.5`).
- `- t1 = <expression>` lines before a statement are temporaries. Long pure sub-expressions that are used more than once are hoisted into `t1`, `t2`, ... and referenced by name afterwards.
- Variable-bound pins print the bound variable path. Linked struct sub pins print `(X=..., Y=..., Z=...)`.
- Split outputs print as `Expr.SubPath`.
- `data/rigvm_unresolved_links.md` lists exec outputs that have links the exporter could not follow, as `<graph> nK.<pin> unresolved link <pin path>`. Known case: Sequence aggregate pins. If an exec output you care about appears there, the execution order after it is **unknown**. Do not guess. Ask the user to open the graph in the editor, or reason only from the data you have.

## 6. Other assets (Data Assets, camera rigs, animations, and so on)

Assets that are not Blueprints are exported by reflection. `## Properties` is either inside `_summary.md` or, when it is longer than 120 lines, in `data/properties.md`.

- Only properties that differ from the class default object are listed. Absence means default. Transient and deprecated properties are skipped.
- Objects owned by the asset (sub objects such as camera nodes or rig parameters) are expanded in place: `- Name: ClassName (#7)`, or `- Name: ClassName (#7, ObjectName)` when the object name differs from the class name (two `OffsetCameraNode` objects are `OffsetCameraNode_0` and `_1`), followed by their changed properties. The same object met again prints `- Name: ref #7`. Objects outside the asset print as a path string. A null reference differing from the default prints `None`.
- Arrays print as `- Name: (N)` plus `[i]` entries, maps as a list of `key` / `value` entries.
- Property names are the Unreal property names (for example `VariableID` on an interface parameter or a binding). The exporter does not interpret them, except for the cases below. Read them as written, and check the engine or plugin source for what they mean.
- **Listed even at their default** (so "default" and "not shown" cannot be confused): a short per-class list in `AgentExportPolicy.cpp`. Animation Montage: `BlendIn`, `BlendOut` (always with `BlendTime` and `BlendOption`), `BlendOutTriggerTime`, `bEnableAutoBlendOut`, and every slot track's `SlotName`. Anim Sequence: `SequenceLength`, `bLoop`, `bEnableRootMotion`, `RootMotionRootLock`, `bForceRootLock`. Gameplay Cameras: `CameraDirector`, `EnterTransitions`, `ExitTransitions` of camera assets and rigs, `RootNode`, a transition's `Conditions` and `Blend`, a blend node's `BlendTime` / `BlendType`. An empty collection prints `none`: `EnterTransitions = none` means the asset has no enter transition.
- Editor graph data of the asset is skipped. Limits: nesting depth 12, 500 expanded objects, 500 elements per container. Hitting a limit prints `<Name not expanded: limit>` or `_truncated`.
### Property bags and overrides

A property bag value (Gameplay Cameras `Parameters`, `DefaultParameters`) prints one line per bag property: `- CR_Default_FieldOfView = 72 [override]`. The property name is the bag property name. Nothing is cut except single strings above 4000 characters.

- Bag types that carry a list of overridden property ids (`FInstancedOverridablePropertyBag`: camera asset and camera rig references) get a first line `_overrides = 27 of 50 overridden, the rest is inherited` and every property is marked `[override]` (the id is in the overridden list; this value is used) or `[inherited, not applied]` (not overridden; the stored value is only an old copy and is **not used**: the default of the referenced rig or prefab wins, see `EffectiveParameters`). The raw id list is not printed. Bags without such a list (`DefaultParameters`) have no marker.
- An `FInstancedStruct` prints its fields (`_struct` names the struct type) or `(none)` when empty.

### Gameplay Cameras

- **Camera parameters** (`FFloatCameraParameter` and the other `...CameraParameter` structs) print as the value: `FieldOfView = 72`. When a variable drives the parameter the link follows: `BoomOffset = (X=-120,Y=50,Z=65) (param "BoomOffset")` for a rig interface parameter, `(variable "Name")` for a camera variable asset, `(variable id N)` when the id cannot be resolved. A camera variable reference (no value of its own, e.g. `EnableCollision`) prints only the link: `param "EnableCollision"`. In a rig's own export the id is resolved through the rig's interface parameters and variable table.
- **Effective parameters:** a Blueprint component of class `GameplayCameraComponent` has an `EffectiveParameters` list in the summary: `Name = value [source]`. The rule, verified in the engine source: a parameter that is overridden in the component's `CameraReference.Parameters` takes the component's value (`[component override]`); every other parameter reads the value of the rig node that exposes it (`[rig default: <Rig> / <NodeObjectName>.<Property>]`; a node that forwards the parameter to a camera shake prefab says `(prefab parameter of CameraShakeReference)`). The camera asset's `DefaultParameters` bag is a build time snapshot of those node values and is not applied on this path. `unresolved (...)` means the value could not be read; it is never guessed. Values that gameplay code writes at runtime (camera variables, Blueprint camera nodes, a camera director that sets parameters) are not visible in the export.
- **Transitions:** `EnterTransitions` and `ExitTransitions` list the transitions (`Conditions`, `Blend` with its class, such as a simple or smooth blend, and `BlendTime`). `none` means the asset or rig has none.

### Animation notifies

Montage and sequence `Notifies` are written sorted by time, one entry each:

```
- Notifies: (2)
  - [0]:
    - Time = 0.0001
    - Duration = 2.030733
    - EndTime = 2.030833
    - Name = MotionWarping
    - NotifyState: AnimNotifyState_MotionWarping (#2, AnimNotifyState_MotionWarping_0)
    - Track = 0
  - [1]:
    - Time = 1.148179
    - Name = SiloGameplayEvent
    - Notify: AnimNotify_SiloGameplayEvent (#4, AnimNotify_SiloGameplayEvent_0)
    - Track = 1
```

`Time` is when the notify fires, in seconds on the asset's own timeline (link time plus trigger offset). `Duration` and `EndTime` exist only for notify states. `TriggerChance` appears only when it is not 1. The raw link fields (`LinkValue`, `SegmentLength`, `EndLink`, ...) are not printed.

- With the "Write Json" setting on, `asset.json` sits next to the Markdown. It carries the same data as JSON. Prefer the Markdown, the JSON costs more tokens.

## 7. Pitfalls

- The export is a **snapshot**. It is written when the asset is compiled or saved, or when the user exports it. It can be stale. Check the index timestamp.
- Auto export on compile only binds to Blueprints that the user opened in the editor during the current editor session. Auto export on save applies to every other asset type, and to everything when the user exports by hand. Blueprints that were never opened and only saved are not re-exported by the save hook.
- Auto export honours "Auto Export Path Filters". Assets outside the filter are not exported. If an asset is missing, ask the user whether a filter excludes it. Skips are logged in `LogAgentAutoExport` at Verbose level.
- The export shows **structure, not runtime values**. It does not show what a variable holds while the game runs, which branch is taken, or the result of any function.
- Names in the export (function names, pin names, class names) come from the asset. Before writing C++ against an engine API you saw in an export, verify the signature in the engine source or headers.
- Editing files in `AgentExport/` changes nothing in Unreal. They are overwritten on the next export. Make changes in C++ or ask the user to change the asset.
- Compile errors in a Blueprint are flagged in the summary header only. The graph itself is still exported.

## Project instructions snippet

Paste this block into the agent's project instruction file (`CLAUDE.md`, `AGENTS.md`, or `.cursor/rules/agentgraphexport.mdc`). `AGENT_SETUP.md` does this for you.

```markdown
<!-- AgentGraphExport:begin -->
## Unreal asset exports (AgentGraphExport)
- Blueprint, Anim Blueprint, Control Rig and other asset exports live in `AgentExport/` (Markdown, generated by the AgentGraphExport plugin).
- Read `AgentExport/_index.md` first, then the asset's `_summary.md`, then only the graph files you need. Never bulk-read the folder.
- Properties not listed in an export equal their defaults.
- Exports are snapshots. Check the timestamp in `_index.md`. If the user says an asset changed, ask them to compile or save it (auto export) or right-click it and choose "Export for AI Agents", then re-read.
- Do not edit files in `AgentExport/` by hand. They are generated and overwritten.
- Exports show structure, not runtime values. Verify engine API names in engine source before writing C++.
- Full reference for reading the exports: https://github.com/samiloztoprak/AgentGraphExport/blob/main/AGENT_GUIDE.md
<!-- AgentGraphExport:end -->
```
