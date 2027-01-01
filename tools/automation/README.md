# MeshGen automation

Use `meshgen.py` to open a zone in MeshGenerator, inspect scene objects, move the camera and save screenshots. You can run individual commands from PowerShell or write a test in Python.

Launch the editor from Python or [attach to a debugging session](#attach-to-a-debugging-session). Each automation run has its own settings, logs and captures. The script sends commands over a Windows named pipe. Without `--automation`, the editor doesn't start the pipe server or the test engine.

The same session accepts scene and UI commands. `scene.select` selects an object directly. To test whether clicking its row or toggling the eye icon works, [run the Scene Objects panel test](#test-the-scene-objects-panel).

## Take your first screenshot

Run the examples in PowerShell from `tools/automation`. You'll need [uv](https://docs.astral.sh/uv/), Python 3.15 or newer, and a build of MeshGenerator that supports `--automation`. `uv run` sets up the project's Python environment and installs its dependencies.

If you already have a build, set `MESHGEN_EXE` to its full path. Otherwise, [build MeshGenerator](#build-meshgenerator) first.

```powershell
$env:MESHGEN_EXE = 'C:\path\to\MeshGenerator.exe'
uv run meshgen.py smoke poknowledge
```

`smoke` opens the Plane of Knowledge, waits for the zone to load, saves `zone.png` in the directory printed to the console and closes the editor. Run it in a Windows session where the editor can open a window. **Keep the window unminimized.** MeshGenerator rejects screenshot requests while minimized.

The Python controller reads your usual editor and MacroQuest settings and supplies the EverQuest and resource paths on each `zone.load`. If the paths are missing or you want to test another installation, set these variables before running `smoke`:

```powershell
$env:MESHGEN_EQ = 'C:\path\to\EverQuest'
$env:MESHGEN_RESOURCES = 'C:\path\to\MacroQuest\Resources'
```

For `start`, `smoke` and `attach`, the controller looks for `MQ2Nav\<zone>_doors.json` under the resources directory. If you don't have `poknowledge_doors.json`, use the copy included with the tests:

```powershell
$env:MESHGEN_RESOURCES = (Resolve-Path .\tests\fixtures).Path
uv run meshgen.py smoke poknowledge
```

This directory covers only Plane of Knowledge. Set `MESHGEN_RESOURCES` back to your MacroQuest resources directory before opening other zones.

## Build MeshGenerator

Skip this step if you build in Visual Studio. The automation scripts can run an existing executable without Git or MSBuild. Pass `--exe <path>` to `smoke`, `start` or `tests.test_dynamic_objects` to override `MESHGEN_EXE` for one run.

To build from PowerShell, install the usual MacroQuest build prerequisites and close any running instances of MeshGenerator. This command replaces the normal Release x64 executable. Add `--debug` to build Debug instead.

```powershell
$env:MESHGEN_EXE = uv run meshgen.py build
if ($LASTEXITCODE -ne 0) { throw 'MeshGenerator build failed' }
```

The command builds the MeshGenerator target and its dependencies in `MQ2Nav.sln`. Build progress goes to stderr, so the assignment above captures only the executable path.

MSBuild looks for settings in the directories above the solution. If your checkout is outside the MacroQuest workspace, pass the path to the same checkout under `MacroQuest\plugins`. Use the folder containing `MQ2Nav.sln`, even if it links to another directory.

```powershell
$plugin = 'C:\path\to\MacroQuest\plugins\MQ2Nav'
$env:MESHGEN_EXE = uv run meshgen.py build $plugin
if ($LASTEXITCODE -ne 0) { throw 'MeshGenerator build failed' }
```

Debug and Release both produce `MeshGenerator.exe` in their respective output directories. Both link private copies of [Dear ImGui 1.93.1 docking](../../dependencies/imgui/LICENSE.txt) and [Dear ImGui Test Engine 1.93.1](../../dependencies/imgui_test_engine/LICENSE.txt). The MQ2Nav plugin still uses MacroQuest's ImGui DLL. Review the Test Engine license before use and include its license and the [font notices](../../meshgen/imgui/fonts/NOTICE.txt) when distributing the editor.

## Attach to a debugging session

In Visual Studio, set MeshGenerator's command arguments to `--automation` and press F5. The editor opens a blank window and waits for commands. Attaching doesn't load a zone or show the UI. `zone.load` displays the scene, and `ui.layout` opens the panels you request. Visual Studio's Output window shows the run directory. From `tools/automation`, attach to the only live automation editor and load a zone:

```powershell
$run = uv run meshgen.py attach
if ($LASTEXITCODE -ne 0) { throw 'Attach failed' }
uv run meshgen.py --session $run zone.load '{"zone":"poknowledge"}'
```

Use PowerShell 7.3 or newer for JSON arguments. If several editors are running, use `uv run meshgen.py attach 1234` with the editor PID or `uv run meshgen.py attach $run` with the run directory, not its `session` subdirectory. Python's `Session.attach()` accepts the same optional PID or directory. Attach discovers the executable, so you don't need `MESHGEN_EXE`. Use one controller at a time. Closing an attached session leaves the editor running. Close it yourself when done.

### Take manual control

Focus the automation window and press **Ctrl+Shift+F8** to take control. Press it again to hand control back. You can move the camera while world time stays frozen. Check the window title to see whether automation is running or paused.

By default, commands continue during manual control. To pause before the next command, open the normal editor's **Settings > General** and check **Pause automation on manual control (Ctrl+Shift+F8)** before starting automation. The checkbox is disabled in automation sessions. An in-flight operation can finish. The Python controller stops counting time toward its deadlines while automation is paused or a debugger is attached, even between breakpoints.

Taking control marks the scene as potentially modified, even if you made no edits. Before replacing it with `zone.load`, Python asks whether to discard changes. The default is no. Noninteractive loads refuse to proceed without explicit approval. Only pass `discard=True` in Python or `"discard":true` in JSON after confirming the changes can be lost.

## Inspect an object from PowerShell

Unlike `smoke`, `start` leaves the editor open. It prints the run directory, which subsequent commands use to find the same editor. Use one controller at a time.

This example selects object 95, moves the camera to frame it and saves a screenshot. The JSON arguments use PowerShell 7.3 or newer. For older shells, use the [Python example](#write-a-python-test).

```powershell
$run = uv run meshgen.py start poknowledge
if ($LASTEXITCODE -ne 0) { throw 'MeshGenerator startup failed' }

try {
    uv run meshgen.py --session $run scene.inspect '{"objectId":95}'
    uv run meshgen.py --session $run camera.set '{"x":0,"y":0,"z":0,"yaw":20,"pitch":-8}'
    uv run meshgen.py --session $run camera.focus '{"objectId":95}'
    uv run meshgen.py --session $run scene.select '{"objectId":95}'
    uv run meshgen.py --session $run render.capture '{"objectId":95}'
} finally {
    uv run meshgen.py --session $run app.quit
}
```

The `capture` field in the reply names the PNG under `$run\session`. Object IDs are specific to a zone. Use `scene.list` to find them. Commands that target an object reject ambiguous IDs.

### Capture the scene with or without the UI

`render.capture` saves the scene by default. Pass `includeUI` to capture the editor as it appears on screen, including any visible panels. Neither option changes the layout or opens hidden panels.

```python
scene, _ = session.capture('scene')
editor, _ = session.capture('editor', includeUI=True)
```

For a scene-only screenshot, MeshGenerator skips drawing the editor windows for one frame. You may see a brief flicker. The controls keep their state and the camera projection stays the same. Use `ui.capture` to crop a screenshot to a particular panel or control.

### Other commands

Run these with `uv run meshgen.py --session $run` while the session is open. Commands that take parameters expect one JSON object.

| Command | Example argument | What it does |
| --- | --- | --- |
| `app.status` | | Reports the current zone, renderer and loading state. |
| `zone.load` | `{"zone":"guildhall"}` | Opens another zone and waits for it to load. |
| `scene.list` | | Lists dynamic objects in the current zone. |
| `scene.clearSelection` | | Clears the current selection. |
| `scene.setVisible` | `{"objectId":95,"visible":false}` | Hides the object. Use `true` to show it again. |
| `camera.get` | | Reports the camera position and projection. Positions use editor world coordinates and angles are in degrees. `camera.focus` preserves the viewing direction. |
| `render.capture` | `{"includeUI":true}` | Saves the scene and visible UI. Omit the argument for the scene alone. |
| `render.stats` | `{"objectId":95}` | Reports whether the editor submitted the object for drawing and drew its selection outline. |
| `collision.stats` | | Reports collision triangle counts for the zone and individual objects. |

## Write a Python test

Save this example beside `meshgen.py` and run it with `uv run example.py`. It uses the same `MESHGEN_EXE` setting as the command line.

```python
from meshgen import Session

session = Session.start('poknowledge')
try:
    session.call('camera.focus', objectId=95)
    session.call('scene.select', objectId=95)
    image, reply = session.capture('selected', objectId=95)
    print(session.run / 'selected.png')
finally:
    session.close()
```

Always close the session in `finally`. If the editor stops responding, the Python process that launched it can terminate its own child. A separate `app.quit` invocation checks the process ID and creation time and only requests a graceful shutdown.

To check the scripts' type annotations, run `uv run mypy .`.

## Run the dynamic object regression test

Run tests as modules from `tools/automation` so Python can import `meshgen.py`.

```powershell
uv run python -m tests.test_dynamic_objects
```

The test compares object 95 in `poknowledge` with a saved baseline, also called a fixture. It checks that selecting and hiding the object changes the expected pixels, and that clearing the selection and restoring visibility return the view to its original state. It also checks which objects contribute collision triangles, independently of their visibility.

Unlike `start` and `smoke`, the regression test always reads [Zones.ini](tests/fixtures/Zones.ini) and [poknowledge_doors.json](tests/fixtures/MQ2Nav/poknowledge_doors.json) from the repository. You don't need to generate object definitions or set `MESHGEN_RESOURCES`. You still need the Plane of Knowledge zone files from EverQuest.

By default the test runs `scene` then `ui` in the same editor, reloading the zone for each path. `scene` sends commands directly. `ui` drives the [Scene Objects panel](#test-the-scene-objects-panel). To isolate a failure, run one path:

```powershell
uv run python -m tests.test_dynamic_objects --mode scene
uv run python -m tests.test_dynamic_objects --mode ui
```

Use `--attach` instead of `--exe` to test the only live automation editor, or specify a PID or run directory. For example, `uv run python -m tests.test_dynamic_objects --attach 1234 --mode ui` leaves the editor open for inspection. The test selects the bundled resources even on attach and ignores `MESHGEN_RESOURCES`.

Automation always renders the scene behind the panels, so docking a panel doesn't change the camera projection. In the interactive editor, the scene fits the central viewport by default. Enable **Settings > Graphics > Render scene behind panels** to use the full window there too.

The test sets the window to 960 × 540 once before either path runs. Don't resize it mid-test. The UI path keeps Scene Objects open and saves `ui\selected-with-panels.png` alongside the scene-only `ui\selected.png`. Both paths compare the full scene against [poknowledge-95.json](tests/fixtures/poknowledge-95.json). `--fixture` overrides that shared baseline without changing the object definitions. The zone files and rendering API must match the baseline, but the GPU model can differ.

Open `scene\proof.png` or `ui\proof.png` under the printed run directory to review each path separately. The top row shows the object before and after selection. The bottom row shows it hidden and restored. Each path's `fixture.json` records its measurements, not the shared baseline.

### Review a new baseline

If the assets or renderer changed intentionally, first use the PowerShell walkthrough to confirm the camera has an unobstructed view of object 95. Pin only with `--mode scene`. Pass an unused `--fixture` path outside the repository. The script creates it only after the test and isolation checks pass. Replay requires an existing file.

```powershell
$candidate = Join-Path $env:TEMP 'poknowledge-95-candidate.json'
uv run python -m tests.test_dynamic_objects --mode scene --pin --fixture $candidate
```

Inspect `scene\proof.png`, then replay both paths against the candidate in three fresh sessions with `uv run python -m tests.test_dynamic_objects --fixture $candidate`. Replace the shared fixture only after reviewing the differences. Don't regenerate it just to clear a failure.

## Test the Scene Objects panel

Use `--mode ui` to test panel interactions alone. The test types into the filter, scrolls to object 95 and clicks its row. It then selects object 94 to check that the panel distinguishes two objects with the same name. Finally, it clicks the eye icon to hide and restore object 95.

### Set up the panels a test needs

`ui.layout` shows only the requested panels. It uses their default docking positions unless you override them. It doesn't clear filters or change the window size. For example, to put Scene Objects on the right and give it more space:

```python
session.call('ui.layout', panels=['Scene Objects'],
             docks={'Scene Objects': 'RightPane'}, ratios={'RightPane': 0.4})
session.call('ui.reset', panel='Scene Objects')
```

Available docks are `LeftPane`, `LeftBottomPane`, `RightPane` and `BottomPane`. A ratio is the fraction of the space available when that dock splits. Omit `docks` and `ratios` to keep the default positions and sizes.

The dynamic object test requests Scene Objects alone and explicitly resets its filters. When attached, it leaves that layout open for inspection. Your normal editor layout is unaffected.

### Try individual controls from PowerShell

This example uses the same resources as [the first screenshot](#take-your-first-screenshot).

To see which row the panel selected, use PowerShell 7.3 or newer to filter the list, select object 95 and capture the panel:

```powershell
$run = uv run meshgen.py start poknowledge
if ($LASTEXITCODE -ne 0) { throw 'UI startup failed' }

try {
    uv run meshgen.py --session $run ui.layout '{"panels":["Scene Objects"],"ratios":{"LeftPane":0.4}}'
    uv run meshgen.py --session $run ui.reset '{"panel":"Scene Objects"}'
    uv run meshgen.py --session $run ui.input '{"control":"filter","text":"POKDOOR500"}'
    uv run meshgen.py --session $run ui.scrollTo '{"control":"row","objectId":95}'
    uv run meshgen.py --session $run ui.click '{"control":"row","objectId":95}'
    uv run meshgen.py --session $run ui.wait '{"control":"row","objectId":95,"checked":true}'
    uv run meshgen.py --session $run ui.capture '{"panel":"Scene Objects"}'
} finally {
    uv run meshgen.py --session $run app.quit
}
```

Open the PNG named by `path` in the `ui.capture` reply. The run directory also contains the full editor screenshot.

### UI command reference

Use these commands with `uv run meshgen.py --session $run` while the editor is running. `row` and `visibility` require an `objectId`. The `dynamic` toggle and `filter` text box apply to the whole panel.

| Command | Example argument | What it does |
| --- | --- | --- |
| `ui.layout` | `{"panels":["Scene Objects"]}` | Shows the UI with only the listed panels open. |
| `ui.open` | `{"panel":"Console Log"}` | Opens a panel in the visible UI without replacing the layout. |
| `ui.close` | `{"panel":"Console Log"}` | Closes one panel. |
| `ui.reset` | `{"panel":"Scene Objects"}` | Clears the search and restores the category filters, distance filter and properties pane height. Currently supported by Scene Objects only. |
| `ui.setVisible` | `{"visible":true}` | Shows or hides the panels without resizing the window. You don't need to hide them to capture the scene. |
| `ui.windows` | | Lists open panels and the bounds of the scene viewport. |
| `ui.inspect` | `{"objectId":95}` | Lists controls for one object. Omit the argument to list all controls, including rows scrolled out of view. |
| `ui.find` | `{"control":"visibility","objectId":95}` | Returns one control and its current state. |
| `ui.input` | `{"control":"filter","text":"POKDOOR500"}` | Sets the filter text. |
| `ui.scrollTo` | `{"control":"row","objectId":95}` | Scrolls the row into view. |
| `ui.hover` | `{"control":"row","objectId":95}` | Moves the pointer over the row. |
| `ui.click` | `{"control":"dynamic"}` | Clicks a control. This example toggles the dynamic object list. |
| `ui.wait` | `{"control":"row","objectId":95,"checked":true}` | Waits until exactly one control matches all supplied fields. |
| `ui.capture` | `{"panel":"viewport"}` | Saves the editor including its UI and crops it to the specified bounds. `viewport` covers the full window in automation. Specify a panel name or visible control for a smaller crop. |

`visible` tells you whether the **control** is on screen. To check whether the **object** is visible in the scene, read `checked` on its `visibility` control. On a `row`, `checked` means the object is selected.

## Troubleshooting

Runs are saved under `%LOCALAPPDATA%\MeshGen\automation\runs` unless you set `MESHGEN_RUNS`. This changes where runs are saved, not where the test looks for its fixture. Delete old runs manually when you no longer need them.

| File in the run directory | What to check |
| --- | --- |
| `console.log` for Python launches and `session\MeshGenerator.log` | Editor startup, asset loading and rendering errors. |
| `commands.jsonl` | The last command sent and the editor's reply. |
| `isolation.json` | Whether the run changed protected settings, logs or resource files. |
| `result.json` | The regression test outcome and any reported error. |
| `proof.png`, `diff-*.png` and `metrics.json` under `scene\` or `ui\` | Where the images changed and how many pixels differed. |

The regression test returns `0` on success, `1` for a failed assertion, `2` for an inconclusive result and `3` for an infrastructure error after startup. Startup failures also return a nonzero exit code.

### Timeouts

All timeouts are in seconds.

| Setting | Default | Applies to |
| --- | ---: | --- |
| `MESHGEN_START_TIMEOUT` | 120 | First response from the editor |
| `MESHGEN_LOAD_TIMEOUT` | 300 | Zone loading |
| `MESHGEN_COMMAND_TIMEOUT` | 30 | An individual command |
| `MESHGEN_EXIT_TIMEOUT` | 10 | Editor shutdown |
| `build --timeout <seconds>` | 1200 | MSBuild |
