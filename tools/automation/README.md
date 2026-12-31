# MeshGen automation

Use `meshgen.py` to open a zone in MeshGenerator, inspect scene objects, move the camera and save screenshots. You can run individual commands from PowerShell or write a test in Python.

Each session opens a separate editor window with its own settings, logs and output directory. The script sends commands over a Windows named pipe. Selection and visibility commands use the same editor operations as the Scene Objects panel, but they don't click the controls themselves.

## Take your first screenshot

Run the examples in PowerShell from `tools/automation`. You'll need [uv](https://docs.astral.sh/uv/), Python 3.15 or newer, and a build of MeshGenerator that supports `--automation`. `uv run` sets up the project's Python environment and installs its dependencies.

If you already have a build, set `MESHGEN_EXE` to its full path. Otherwise, [build MeshGenerator](#build-meshgenerator) first.

```powershell
$env:MESHGEN_EXE = 'C:\path\to\MeshGenerator.exe'
uv run meshgen.py smoke poknowledge
```

`smoke` opens the Plane of Knowledge, waits for the zone to load, saves `zone.png` in the directory printed to the console and closes the editor. Run it in a Windows session where the editor can open a window. **Keep the window unminimized.** MeshGenerator rejects screenshot requests while minimized.

MeshGenerator reads your usual settings to find EverQuest and the MacroQuest resources directory. If the paths are missing or you want to test another installation, set these variables before running `smoke`:

```powershell
$env:MESHGEN_EQ = 'C:\path\to\EverQuest'
$env:MESHGEN_RESOURCES = 'C:\path\to\MacroQuest\Resources'
```

The resources directory must contain `MQ2Nav\<zone>_doors.json`. For this example, look for `MQ2Nav\poknowledge_doors.json`.

## Build MeshGenerator

Skip this step if you build in Visual Studio. The automation scripts can run an existing executable without Git or MSBuild. Pass `--exe <path>` to `smoke`, `start` or `tests.test_dynamic_objects` to override `MESHGEN_EXE` for one run.

To build from PowerShell, install the usual MacroQuest build prerequisites and close any running instances of MeshGenerator. This command replaces the normal Release x64 executable.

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

## Inspect a door from PowerShell

Unlike `smoke`, `start` leaves the editor open. It prints the run directory, which subsequent commands use to find the same editor. Use one controller at a time.

This example selects door 95, moves the camera to frame it and saves a screenshot. The JSON arguments use PowerShell 7.3 or newer. For older shells, use the [Python example](#write-a-python-test).

```powershell
$run = uv run meshgen.py start poknowledge
if ($LASTEXITCODE -ne 0) { throw 'MeshGenerator startup failed' }

try {
    uv run meshgen.py --session $run scene.inspect '{"doorId":95}'
    uv run meshgen.py --session $run camera.set '{"x":0,"y":0,"z":0,"yaw":20,"pitch":-8}'
    uv run meshgen.py --session $run camera.focus '{"doorId":95}'
    uv run meshgen.py --session $run scene.select '{"doorId":95}'
    uv run meshgen.py --session $run render.capture '{"doorId":95}'
} finally {
    uv run meshgen.py --session $run app.quit
}
```

The `capture` field in the reply names the PNG under `$run\session`. Door IDs are specific to a zone. Use `scene.list` to find them. Commands that target a door reject ambiguous IDs.

### Other commands

Run these with `uv run meshgen.py --session $run` while the session is open. Commands that take parameters expect one JSON object.

| Command | Example argument | What it does |
| --- | --- | --- |
| `app.status` | | Reports the current zone, renderer and loading state. |
| `zone.load` | `{"zone":"guildhall"}` | Opens another zone and waits for it to load. |
| `scene.list` | | Lists dynamic objects in the current zone. |
| `scene.clearSelection` | | Clears the current selection. |
| `scene.setVisible` | `{"doorId":95,"visible":false}` | Hides the door. Use `true` to show it again. |
| `camera.get` | | Reports the camera position and projection. Positions use editor world coordinates and angles are in degrees. `camera.focus` preserves the viewing direction. |
| `render.stats` | `{"doorId":95}` | Reports whether the editor submitted the object for drawing and drew its selection outline. |
| `collision.stats` | | Reports collision triangle counts for the zone and individual objects. |

## Write a Python test

Save this example beside `meshgen.py` and run it with `uv run example.py`. It uses the same `MESHGEN_EXE` setting as the command line.

```python
from meshgen import Session

session = Session.start('poknowledge')
try:
    session.call('camera.focus', doorId=95)
    session.call('scene.select', doorId=95)
    image, reply = session.capture('selected', doorId=95)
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

The test compares door 95 in `poknowledge` with a saved baseline, also called a fixture. It checks that selecting and hiding the door changes the expected pixels, and that clearing the selection and restoring visibility return the view to its original state. It also checks which objects contribute collision triangles, independently of their visibility.

The test uses [tests/fixtures/poknowledge-95.json](tests/fixtures/poknowledge-95.json) by default. You don't need to create a baseline on a new machine. The zone assets, door definitions and rendering API must match the fixture, but the GPU model can differ.

Open `proof.png` in the printed run directory to review the results. The top row shows the door before and after selection. The bottom row shows it hidden and restored. The `fixture.json` in that directory records the run's measurements, not the shared baseline.

### Review a new baseline

If the assets or renderer changed intentionally, first use the PowerShell walkthrough to confirm the camera has an unobstructed view of door 95. Save a candidate outside the repository with `--pin` and `--fixture`. The script refuses to overwrite an existing file.

```powershell
$candidate = Join-Path $env:TEMP 'poknowledge-95-candidate.json'
uv run python -m tests.test_dynamic_objects --pin --fixture $candidate
```

Inspect `proof.png`, then replay the candidate in three fresh sessions with `uv run python -m tests.test_dynamic_objects --fixture $candidate`. Replace the shared fixture only after reviewing the differences. Don't regenerate it just to clear a failure.

## Troubleshooting

Runs are saved under `%LOCALAPPDATA%\MeshGen\automation\runs` unless you set `MESHGEN_RUNS`. This changes where runs are saved, not where the test looks for its fixture. Delete old runs manually when you no longer need them.

| File in the run directory | What to check |
| --- | --- |
| `console.log` and `session\MeshGenerator.log` | Editor startup, asset loading and rendering errors. |
| `commands.jsonl` | The last command sent and the editor's reply. |
| `isolation.json` | Whether the run changed protected settings, logs or resource files. |
| `result.json` | The regression test outcome and any reported error. |
| `proof.png`, `diff-*.png` and `metrics.json` | Where the images changed and how many pixels differed. |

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
