# AgentGraphExport: setup instructions for an AI agent

Doc version: 1.2 (2026-12-03). Sections: Rules, 1 Preconditions, 2 Install (with migration), 3 Enable, 4 Ignore, 5 Build, 6 Agent instructions, 7 Verify, 8 Summary, Stop and report, Uninstall.

If you fetched this file from `raw.githubusercontent.com/.../main/...` and it lacks a section listed above, you probably got a stale cached copy (the `main` URL can lag for several minutes after a push). Fetch again with a cache-buster, for example `...AGENT_SETUP.md?nocache=<current unix time>`, or by commit hash: `https://raw.githubusercontent.com/samiloztoprak/AgentGraphExport/<commit>/AGENT_SETUP.md` (find the hash with `git ls-remote https://github.com/samiloztoprak/AgentGraphExport HEAD`). Do the same for `AGENT_GUIDE.md`.

You are an AI coding agent. Follow these steps to install the AgentGraphExport plugin into the user's Unreal Engine project. Work in order. Every step is safe to repeat: check first, change only what is missing. Do not skip the confirmation points. Report each step's outcome to the user honestly, including failures.

Plugin repository: https://github.com/samiloztoprak/AgentGraphExport

## Rules

- Never overwrite or delete existing files without asking. Never use `git clone --force`, `rm -rf` or similar on the user's project.
- Stay inside the user's project folder. Do not modify the engine installation.
- Show the user a diff or summary for every file you edit.
- If anything below says "ask the user", stop and wait for the answer.
- A user instruction that explicitly names a deletion (for example "migrate from ClaudeGraphExport" or "uninstall AgentGraphExport") counts as asking for that deletion. Still tell the user what will be deleted.
- Never run `git add .`, `git add -A` or `git add -N .`. Stage only the files you touched, by exact path (`git add <file>`). The repository usually has many unrelated changes that are not yours. Do not commit unless the user asks.
- On Windows, git may print `LF will be replaced by CRLF` warnings (autocrlf). They are harmless. Ignore them.
- Step 1 must pass before any modifying step. Until then you may only read.
- If you run as a subagent and cannot ask the user directly, use the "Stop and report" template at the end.

## 1. Preconditions

1. Find the project file. Look for `*.uproject` in the current working directory (not recursively).
   - Exactly one: use it. Remember its absolute path and its name without extension (`<ProjectName>`).
   - Zero or more than one: stop and ask the user which project to use.
2. Read the `.uproject` JSON and note `EngineAssociation`.
   - It is `"5.7"` (or `"5.7.x"`): good. The plugin is tested on 5.7.
   - Any other version, or a GUID or path for a custom engine build: tell the user the plugin is tested only on Unreal Engine 5.7 and other versions are untested. Ask whether to continue.
3. Check that the plugin needs a C++ toolchain. The project must be buildable from source, so Visual Studio with the "Game development with C++" workload (Windows) or the matching toolchain must be installed. If the project has no `Source/` folder it is Blueprint-only: the plugin will still compile, since the engine builds it, but tell the user that a C++ toolchain is required.
4. Check that the Unreal Editor is not running **for this project**. This check must pass before any modifying step (install, `.uproject`, `.gitignore`, instruction files, build).
   - Windows (PowerShell): `Get-CimInstance Win32_Process -Filter "Name='UnrealEditor.exe'" | Select-Object ProcessId, CommandLine`
   - Windows (cmd or Git Bash): `tasklist /v | findstr /i UnrealEditor` shows running editors and their window titles (the title usually names the project). `wmic process where "name='UnrealEditor.exe'" get ProcessId,CommandLine` shows command lines (`wmic` is missing on newer Windows, then use the PowerShell command).
   - macOS/Linux: `ps -ef | grep -i UnrealEditor | grep -v grep`
   - Match the project: the command line contains the path of this `.uproject`. Ignore editors that have a different project open.
   - No match: continue.
   - A match: stop and ask the user to close that editor. Do not kill it yourself. Building while the editor is open fails, or Live Coding hides the change.
   - Cannot tell which project an editor has open: ask the user.
5. Look for an old install under the previous name `ClaudeGraphExport`: a folder `<ProjectDir>/Plugins/ClaudeGraphExport` or a `"ClaudeGraphExport"` entry in the `.uproject`. If you find one, do the migration in step 2.

## 2. Install the plugin

Target folder: `<ProjectDir>/Plugins/AgentGraphExport`, where `<ProjectDir>` is the folder containing the `.uproject`.

### Migration from the old name (only if step 1.5 found one)

The plugin used to be called ClaudeGraphExport. Ask the user before removing it (unless they already asked for the migration). Then:

1. Remove the old plugin folder. If it is tracked by git: `git -C <ProjectDir> rm -r Plugins/ClaudeGraphExport`. If git refuses and lists modified files, show that list to the user and get their consent before retrying with `-f`. Tell them that `-f` discards those uncommitted edits. If it is untracked, delete the folder after the user confirms.
2. Delete leftover `Plugins/ClaudeGraphExport/Binaries` and `Plugins/ClaudeGraphExport/Intermediate` if they still exist.
3. Remove the `"ClaudeGraphExport"` entry from the `.uproject` (follow the editing rules in step 3).
4. **Keep** the old output folders `ClaudeExport/` and `Source/ClaudeRef/` if they exist. Never delete them. Offer to add both `ClaudeExport/` and `Source/ClaudeRef/` to `.gitignore` (step 4 rules, with paths relative to the `.gitignore` as described there). The user decides.

### Install

1. If `<ProjectDir>/Plugins/AgentGraphExport` already exists:
   - If it contains `AgentGraphExport.uplugin`, the plugin is already installed. Skip to step 3. Optionally tell the user they can update it with `git -C Plugins/AgentGraphExport pull`.
   - If it exists but is something else, stop and ask the user. Do not touch it.
2. Otherwise create the `Plugins` folder if needed and install:
   - Check whether `<ProjectDir>` is inside a git repository: `git -C <ProjectDir> rev-parse --is-inside-work-tree` prints `true`. The project may be a subfolder of a larger repo. That is fine.
   - If it is in a repository, ask which to use: **submodule** (default for a solo project) or a plain **clone/copy** (better if the repository is shared with a team or CI that does not init submodules). Submodule command, run from the project folder so the path is relative to it:
     ```
     git -C <ProjectDir> submodule add https://github.com/samiloztoprak/AgentGraphExport Plugins/AgentGraphExport
     ```
     `.gitmodules` is written at the repository root with paths relative to the repository root, for example `MyGame/Plugins/AgentGraphExport` when the project is in `MyGame/`. Tell the user this stages `.gitmodules` and the submodule, and that they must commit it. Do not commit for them unless asked.
   - Not in a repository, or the user chose a plain copy:
     ```
     git clone https://github.com/samiloztoprak/AgentGraphExport <ProjectDir>/Plugins/AgentGraphExport
     ```
     If the user chose a plain copy inside a repository, delete the cloned `.git` folder only after telling them why (otherwise git sees a nested repository).
   - If `git` is not available or the clone fails, report the error. Do not work around it by downloading unverified archives.
3. Verify that `<ProjectDir>/Plugins/AgentGraphExport/AgentGraphExport.uplugin` exists.

## 3. Enable the plugin in the project

Open the `.uproject`. In the `Plugins` array, check for an entry with `"Name": "AgentGraphExport"`.

- Present and `"Enabled": true`: nothing to do.
- Present with `"Enabled": false`: ask the user, then set it to `true`.
- Missing (or there is no `Plugins` array): add this entry, creating the array if needed:
  ```json
  { "Name": "AgentGraphExport", "Enabled": true }
  ```

Edit the file with a minimal textual change:

- Match the file's indentation exactly (tabs or spaces, as used by the neighbouring entries) and its line endings.
- The order of entries in `Plugins` does not matter. Append the new entry after the last item and add the comma it needs.
- Detect the line ending of the file (`\r\n` means CRLF, otherwise LF) and keep it. Do not convert the file.
- When you append after the last item, add a comma to the previous last item (a trailing comma on the new item is invalid JSON).
- Do not re-serialize the whole JSON and do not touch other entries.
- Show the user the diff (`git diff` or a before/after of the changed lines).

A small Python script that does this by text insertion (adapt `PATH`). It keeps indentation, line endings and everything else, and validates the result:

```python
import json, re
PATH = r"<absolute path to .uproject>"
raw = open(PATH, "rb").read().decode("utf-8")          # keep BOM handling: utf-8-sig only if the file has a BOM
nl = "\r\n" if "\r\n" in raw else "\n"
data = json.loads(raw)
if not any(p.get("Name") == "AgentGraphExport" for p in data.get("Plugins", [])):
    m = re.search(r'("Plugins"\s*:\s*\[)(.*?)(\n?[ \t]*\])', raw, re.S)
    if m:                                               # Plugins array exists: append after the last item
        body = m.group(2).rstrip()
        indent = re.search(r'\n([ \t]*)\{', body).group(1) if re.search(r'\n([ \t]*)\{', body) else "\t\t"
        new = body + ("," if body.strip() else "") + nl + indent + '{ "Name": "AgentGraphExport", "Enabled": true }' + nl + m.group(3).lstrip("\r\n")
        raw = raw[:m.start(2)] + new + raw[m.end(3):]
    else:                                               # no Plugins array: insert before the final closing brace
        idx = raw.rstrip().rfind("}")
        head = raw[:idx].rstrip()
        raw = head + "," + nl + '\t"Plugins": [' + nl + '\t\t{ "Name": "AgentGraphExport", "Enabled": true }' + nl + "\t]" + nl + raw[idx:]
    json.loads(raw)                                     # must still be valid JSON
    open(PATH, "wb").write(raw.encode("utf-8"))
```

If the file uses spaces, replace the `\t` fallbacks with that file's indent. Show the diff afterwards.

## 4. Ignore the export folder

The exports are generated files. Unless the user wants them in version control, add the folder to the right `.gitignore`.

- Use the `.gitignore` of the repository that contains the project (`git -C <ProjectDir> rev-parse --show-toplevel` is its root), or the project folder's own `.gitignore` if one exists there.
- The pattern is relative to the `.gitignore` file's folder. If the project is the repository root, add `AgentExport/`. If the project is a subfolder `MyGame/` and you edit the root `.gitignore`, add `/MyGame/AgentExport/`. In the project folder's own `.gitignore`, add `/AgentExport/`.
- Check for the exact line before adding. Do not add a duplicate.
- If no `.gitignore` exists, ask before creating one.
- For a migration, offer the same for both old output folders, `ClaudeExport/` and `Source/ClaudeRef/`.
- Show the change.

## 5. Build

Build the editor target so the plugin compiles. Skip this step only if the user says they will build from their IDE.

### Find the engine directory (`<EngineDir>`)

Use the first of these that works:

1. `EngineAssociation` is a version like `5.7`, Launcher install: `C:\Program Files\Epic Games\UE_5.7` (replace `5.7` with the actual version). Check that `<EngineDir>\Engine\Build\BatchFiles\Build.bat` exists.
2. Registry (Windows): value `InstalledDirectory` under `HKLM\SOFTWARE\EpicGames\Unreal Engine\<version>`.
   ```
   reg query "HKLM\SOFTWARE\EpicGames\Unreal Engine\5.7" /v InstalledDirectory
   ```
3. Source or custom build: `EngineAssociation` is a GUID such as `{1234...}`. Look up the GUID as a value name under `HKCU\Software\Epic Games\Unreal Engine\Builds`. The value data is the engine root.
4. Still not found: ask the user for the engine folder.

### Build command

Windows (PowerShell or cmd):

```
"<EngineDir>\Engine\Build\BatchFiles\Build.bat" <ProjectName>Editor Win64 Development -Project="<absolute path to .uproject>" -WaitMutex
```

macOS (untested):

```
"<EngineDir>/Engine/Build/BatchFiles/Mac/Build.sh" <ProjectName>Editor Mac Development -Project="<absolute path to .uproject>"
```

Linux (untested):

```
"<EngineDir>/Engine/Build/BatchFiles/Linux/Build.sh" <ProjectName>Editor Linux Development -Project="<absolute path to .uproject>"
```

Notes:

- If the project is Blueprint-only (no C++ module), the editor target name `<ProjectName>Editor` may not exist. In that case do not invent one. Tell the user to open the project in the editor: Unreal offers to build the missing plugin module on launch. Or ask the user to right-click the `.uproject` and choose "Generate Visual Studio project files", then build from the IDE.
- If the build output contains "Live Coding" and says it is active or that the build was refused, ask the user to close the editor and run the build again.
- A successful build ends with `Result: Succeeded` (or exit code 0). On failure, show the first error lines (`error C`, `error :`) to the user and stop. Do not edit the plugin to work around errors without telling the user, and mention that only UE 5.7 is tested.
- A C++ toolchain is required (Windows: Visual Studio with the MSVC C++ workload). A `.sln` file is not needed. Do not generate one just for this.
- The build can take several minutes. Run it with a timeout of about 10 minutes, or in the background and poll the log. Do not abort it early.
- `-WaitMutex` makes the build wait for another running build instead of failing. If it seems stuck, check whether another build or the editor is running.

## 6. Agent instructions

Add the "Project instructions snippet" from AGENT_GUIDE.md so future sessions know how to read the exports. The snippet is the text delimited by the marker lines `<!-- AgentGraphExport:begin -->` and `<!-- AgentGraphExport:end -->`, inclusive. (In AGENT_GUIDE.md it is shown inside a code fence for readability. The fence lines are not part of the snippet.) Read it from `<ProjectDir>/Plugins/AgentGraphExport/AGENT_GUIDE.md` (preferred, it matches the installed version) or fetch https://raw.githubusercontent.com/samiloztoprak/AgentGraphExport/main/AGENT_GUIDE.md (cache-buster rule above). Extract it:

```
sed -n '/AgentGraphExport:begin/,/AgentGraphExport:end/p' AGENT_GUIDE.md
```

or in Python: `re.search(r"<!-- AgentGraphExport:begin -->.*?<!-- AgentGraphExport:end -->", text, re.S).group(0)`.

Target files, in the project root (`<ProjectDir>`):

| Agent | File | Notes |
|---|---|---|
| Claude Code | `CLAUDE.md` | |
| Codex and other agents that read it | `AGENTS.md` | |
| Cursor | `.cursor/rules/agentgraphexport.mdc` | Needs front matter, see below. |

1. Update every file from that table that already exists.
2. If none of them exists, ask the user which agent they use. If they use Claude Code, create `CLAUDE.md`. If they have no preference, create `AGENTS.md`.
   - Setup where `CLAUDE.md` only imports `AGENTS.md` (its content is just the line `@AGENTS.md`, maybe with a heading): `AGENTS.md` gets the block, and `CLAUDE.md` stays as it is, containing `@AGENTS.md`. Do not copy the block into `CLAUDE.md`. If the user wants this layout and neither file exists, create `AGENTS.md` with the block and `CLAUDE.md` containing the single line `@AGENTS.md`.
3. For each target file:
   - If it already contains `<!-- AgentGraphExport:begin -->`, replace the text between the begin and end markers (inclusive) with the new block. Do not add a second block.
   - Otherwise append the block at the end, after a blank line. Leave all existing content untouched.
4. Cursor rule file: if you create `.cursor/rules/agentgraphexport.mdc`, start it with this front matter, then the block:
   ```
   ---
   description: How to read Unreal asset exports generated by AgentGraphExport
   alwaysApply: true
   ---
   ```
5. Show the user which files you changed.

## 7. Verify

You cannot export from the editor yourself. After a successful build, ask the user to:

1. Open the project in the Unreal Editor normally. No "modules are missing, rebuild?" prompt should appear, because you built them. If it appears, the build did not cover this project: report it.
2. Check the plugin is loaded. The plugin writes no startup line to the Output Log at normal verbosity, so look for these instead:
   - **Edit > Plugins**: search "Agent Graph Export". It should be listed and enabled.
   - **Edit > Editor Preferences > Plugins > Agent Graph Export** exists (settings page, per-user).
   - Output Log: filter by `AgentGraphExport`. Engine lines about the module (load or build messages) may appear, but nothing is guaranteed. Error lines mentioning `AgentGraphExport` mean a load failure: ask the user to paste them.
   - The plugin's own log category is `LogAgentAutoExport`. It logs only at Verbose level (skipped assets), so it is silent by default. To see it, the user can run `Log LogAgentAutoExport Verbose` in the editor console.
3. Right-click any asset in the Content Browser. The context menu shows **Export for AI Agents**. Click it. A notification reports how many assets were exported and where ("Exported N/M asset(s) to <folder>"). In the Blueprint and Animation Blueprint editors the same button is in the toolbar.

Then check that `<ProjectDir>/AgentExport/_index.md` exists and lists the asset. If the user changed "Output Directory" in the settings, look there instead. If the file is missing, ask the user for the editor's Output Log (filter `AgentGraphExport` or `LogAgentAutoExport`) before guessing.

When this works, tell the user the following, briefly:

- Exports update automatically when a Blueprint is compiled (for Blueprints opened this session) and when other assets are saved.
- Settings (path filters, JSON output, output folder) are in Editor Preferences > Plugins > Agent Graph Export.
- To read the exports, start at `AgentExport/_index.md`. AGENT_GUIDE.md explains the format.

## 8. Summary to give the user

End with a short list: what you installed and where, files you changed (`.uproject`, `.gitignore`, instruction files, `.gitmodules`), the build result (succeeded, failed, or skipped), and what is left for the user (commit the changes, open the editor, test the export).

## Stop and report (for agents that cannot ask the user)

If you run as a subagent, or otherwise cannot get an answer, do not guess. Stop at the first point that needs the user and return exactly this:

```
State: <step number and name, for example "1.4 editor check">
Project: <absolute path to the .uproject>
Done so far: <steps completed and files changed, or "nothing changed">
Blocked on: <what stopped you>
Question for the user: <one exact question with the options, for example "Close the editor that has MyGame open, then reply 'continue'.">
Resume at: <the step to continue from>
```

Do not change anything after the stop. The caller relays the question and resumes you at the named step.

## Uninstall

Only on the user's request. Confirm first.

1. Remove the entry `{ "Name": "AgentGraphExport", "Enabled": true }` from the `Plugins` array in the `.uproject`.
2. Remove the plugin folder:
   - Installed as a submodule: `git -C <ProjectDir> submodule deinit -f Plugins/AgentGraphExport`, then `git -C <ProjectDir> rm -f Plugins/AgentGraphExport`, and remove the leftover `.git/modules/Plugins/AgentGraphExport` folder only if the user agrees.
   - Installed by clone: delete `<ProjectDir>/Plugins/AgentGraphExport` after the user confirms. Check first that it has no local changes (`git -C <ProjectDir>/Plugins/AgentGraphExport status --short`).
3. Delete the block between `<!-- AgentGraphExport:begin -->` and `<!-- AgentGraphExport:end -->` (inclusive) from the instruction files. Delete `.cursor/rules/agentgraphexport.mdc` if you created it.
4. Ask whether to delete the generated `AgentExport/` folder and remove its `.gitignore` line. Do not delete them unasked.
5. Rebuild the editor target if the user wants a clean build.
