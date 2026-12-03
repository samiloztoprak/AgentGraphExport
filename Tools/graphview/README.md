# graphview

Turns the Markdown graph exports of AgentGraphExport into one self-contained HTML file that draws the
graph like the Unreal editor (nodes with headers, pins, bezier wires coloured by pin type). The same tool
renders a *lesson*: a graph written in the export grammar plus a `# Lesson` section with steps.

Python 3, standard library only. The viewer loads `dagre` 0.8.5 from cdnjs for layout and falls back to a
simple column layout if it cannot be loaded. No other network requests.

## Usage

    py -3 graphview.py <input.md> [-o out.html] [--title T]
    py -3 graphview.py <directory> [-o outdir]      # one HTML per graph md + index.html
    py -3 graphview.py --selftest

- File mode writes `<name>.html` next to the input unless `-o` is given.
- Directory mode picks every `*/graphs/*.md` (or all non-underscore `.md` files if there is no `graphs`
  folder), mirrors the folder structure under `outdir` (default `<dir>/_graphview`), writes `index.html`
  and prints `nodes / links / raw` per file. `raw` is the number of lines that could not be parsed.
- If a `_summary.md` sits next to `graphs/`, its `## Variables` and `## Components` are used to recognise
  variables (they become small getter nodes) and to type their pins.

## What is parsed (derived from the emitter)

Blueprint graphs (`AgentGraphExporter.cpp:307`): `- nK Title | Pin=expr Other Pin=expr | pin->nA,nB`.
Rig graphs (`AgentRigVMExporter.cpp:690`): `- nK: Title(Name=expr, ...) | pin-> nA`, `Set X = expr`,
`[graph: X]`, `- tK = expr` temporaries (`:640`), `## Section` and `(continues from another branch)`
(`:366-367`). AnimGraph (`AgentGraphExporter.cpp:405-412`): `Output pose = ...`, `## Cached poses`,
`- 'Name' = ...`, `{Settings: ...}` (AgentGraphExpression.cpp:335), `StateMachine[X]` (`:235`),
`LinkedAnimLayer[X](...)` (`:239`). Expressions (AgentGraphExpression.cpp:282-308, Rig `:298-327`): infix
`(A + B)`, `NOT x`, `Target.Func(...)`, `nK.Pin`, `Select(i, Opt:v)`, ` | ` multi source,
struct literals `(X=..,Y=..)`, `(Type=Bone,Name="x")`.

Every inline pure call becomes its own node, literals become the pin's value box, variables become getter
nodes, `tK` becomes a reusable node, struct arguments with linked parts are flattened into pins such as
`Primary.Axis`. Pin types are inferred from literal shape, variable types, a small table of known nodes
and propagation along links; unknown stays grey (wildcard). Unparseable lines become a red "raw" node.

## Lesson grammar

Put these after the graph in the same `.md` (see `examples/CR_Silo_WeaponAim.lesson.md`):

    # Variables                      (optional, same lines as the summary: - Name: Type = default)
    - Alpha: double = 0

    # Lesson
    ## Step: <title>
    why: <one paragraph>
    nodes: t1, n2/Rotate Vector      # nodes introduced in this step
    set: Get Transform › Space = Global Space    # repeatable
    note: <text>                     # optional
    table: variables                 # optional, shows the Variables table

`nodes:` selectors, separated by commas (plain ids may also be separated by spaces):

- `n2`, `t1`: just that node.
- `t3/*`: that node plus every node built inline in its expression.
- `n2/Title` or `n2/Title[k]`: the k-th (default 1st, pre-order) inline node of `n2` titled `Title`, with its
  own inline subtree. Pure nodes have no id in the export, so they are addressed this way.

A step shows the nodes not introduced earlier; earlier nodes that connect to them are drawn ghosted. The
wire checklist is generated from all links touching the new nodes. Checkbox state and node positions are
kept in localStorage. A step without `nodes:` is text only. The full graph is always shown below.

## Limitations

- Layout is automatic (dagre), not the editor's positions. Pin order follows the export.
- Types are inferred; some pins stay grey. Positional pin names for unknown nodes are A, B, C (or Value).
- Pure nodes with several outputs are addressed by the suffix the exporter prints (`.Pin`).
- State machine files (`statemachines/`) are not drawn.
- Older `ClaudeRef` files are best effort: only lines matching the current grammar are drawn.
- Blueprint input splitting (`Name=value Other Name=value`) is heuristic for variable names with spaces
  when no summary is available.
