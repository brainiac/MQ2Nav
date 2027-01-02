# MeshGenerator automation

Use `meshgen.py` to control a running MeshGenerator window. You can explore the scene from PowerShell, then use the same commands in a Python script to reproduce a problem or check a change.

MeshGenerator starts a Windows named pipe server when launched with `--automation`. The Python controller sends commands over that pipe and waits for replies. A **session** connects the controller to one editor. Its **run directory** holds connection information, logs and screenshots. Use one controller at a time.

## Take a first screenshot

Run the examples from `tools/automation` on Windows. [uv](https://docs.astral.sh/uv/) manages the Python environment and dependencies. The controller requires Python 3.15 or newer.

Set `MESHGEN_EXE` to the editor executable. Choose a zone by its short name. The controller reads the EverQuest installation path from MeshGenerator's settings and the resources path from MacroQuest's settings. Loading a zone requires both its EverQuest assets and `MQ2Nav\<zone>_doors.json` under the resources directory. The MQ2Nav plugin writes these object definitions when it loads doors in the zone.

```powershell
$env:MESHGEN_EXE = 'C:\path\to\MeshGenerator.exe'
$zone = Read-Host 'Zone short name'
uv run meshgen.py smoke $zone
```

`smoke` launches the editor, waits for the zone to load, saves `zone.png` in the printed run directory and closes the editor. Keep the window unminimized during captures.

If the configured paths are missing or you want to use another installation, set `MESHGEN_EQ` to the EverQuest directory and `MESHGEN_RESOURCES` to the directory **containing** `MQ2Nav`. Use absolute paths. Set them before starting or attaching to a session.

## Work with a session

Use `start` instead of `smoke` to keep the editor open. Save the printed run directory and pass it to each command with `--session`. A new PowerShell command reconnects to the same editor, so the camera, selection and panel state persist.

```powershell
$run = uv run meshgen.py start $zone
if ($LASTEXITCODE -ne 0) { throw 'MeshGenerator startup failed' }

try {
    uv run meshgen.py --session $run app.status
    uv run meshgen.py --session $run scene.list
    uv run meshgen.py --session $run render.capture
} finally {
    uv run meshgen.py --session $run app.quit
}
```

`app.status` reports the current zone and whether it's ready. `scene.list` returns dynamic objects and their IDs. `render.capture` returns a `capture` filename relative to `$run\session`. `app.quit` closes a launched editor.

Commands take a name and, when needed, one JSON object. For example, run this inside the `try` block to set the window size before capturing. Use PowerShell 7.3 or newer for JSON arguments.

```powershell
uv run meshgen.py --session $run app.resize '{"width":1280,"height":720}'
```

You can also start without a zone. Send `zone.load` with a `zone` parameter when you're ready. The controller waits for loading to finish. After switching zones, use `scene.list` again. Object IDs are local to a zone, and commands targeting a single object reject ambiguous IDs.

## Write a Python script

`Session.start()` launches the editor. `session.call()` takes the same command names as the CLI, with keyword arguments in place of JSON. It returns a dictionary and raises an exception if the command fails.

Save this as `example.py` beside `meshgen.py` and run `uv run example.py $zone`. The script sets the capture size, checks the result and prints the screenshot path.

```python
import sys
from meshgen import Session

session = Session.start(sys.argv[1])
try:
    session.call('app.resize', width=1280, height=720)
    image, reply = session.capture('scene')
    assert image.size == (1280, 720), image.size
    print(session.run / 'scene.png')
finally:
    session.close()
```

`session.capture()` calls `render.capture`, opens the result as a Pillow RGB image and saves a named copy in the run directory. It returns the image and the editor's reply. Use `finally` so a failed assertion still closes the session and checks for changes to protected files.

### Control what changes between captures

- Set the window size with `app.resize` before comparing pixels. `camera.get` reports the position, viewing angles and projection. Use `camera.set` with `x`, `y`, `z`, `yaw` and `pitch` to reproduce a view. Angles are in degrees.
- World time stays frozen between commands. To advance animation without moving the camera, call `session.call('clock.advance', milliseconds=1000)`. The current time scale applies.
- To frame a dynamic object, pass its `objectId` to `camera.focus`. Use `scene.select` or `scene.setVisible` to change its state and `scene.inspect` to read it back. Pass `objectId` to `session.capture()` to see `submitted` and `outlined` in the reply for that frame.

## Automate the UI

Use scene commands when you care about the scene state. Use UI commands when you need to exercise the controls that change it. For example, `scene.select` bypasses the panel, while `ui.click` interacts with a row.

Automation starts with the panels hidden. `ui.layout` shows only the panels you request. It doesn't reset their filters. To try this example, put it inside the Python `try` block above with a zone loaded:

```python
session.call('ui.layout', panels=['Scene Objects'])
session.call('ui.reset', panel='Scene Objects')
session.call('ui.wait', control='filter', visible=True)
panel = session.call('ui.capture', panel='Scene Objects')
print(panel['path'])
```

Use `ui.inspect` to discover controls and `ui.find` to look up one control. For a `row` or `visibility` control, include `objectId`. A control can exist outside the visible part of a list. Use `ui.scrollTo` to bring it into view, then `ui.click` to activate it. `ui.wait` polls until exactly one control matches the supplied fields. Wait for the expected state rather than sleeping for a fixed time.

`visible` means the control is on screen. `checked` on a row means the object is selected. On the eye control, `checked` means the object is visible in the scene.

By default, captures omit the UI without changing the layout or camera projection. Automation renders the scene behind the panels. Use `session.capture('editor', includeUI=True)` for the whole window or `ui.capture` for a panel or visible control. The latter saves both the full screenshot and a crop, and returns the crop's `path`.

## Attach to an existing editor

Start MeshGenerator with `--automation`, either directly or under a debugger. Attaching connects to the running editor without loading a zone or changing its layout. You don't need `MESHGEN_EXE` for this.

```powershell
$run = uv run meshgen.py attach
if ($LASTEXITCODE -ne 0) { throw 'Attach failed' }
uv run meshgen.py --session $run app.status
```

If several automation editors are running, pass a process ID or run directory to `attach`. Use the run directory itself, not its `session` subdirectory. In Python, replace `Session.start(...)` with `Session.attach()` or `Session.attach(target)`. Call `session.call('zone.load', zone=...)` with the short name if you need to load a zone.

Closing an attached session leaves the editor running with its current scene and layout. Close the editor separately when you're done.

### Take manual control

With the automation window focused, press **Ctrl+Shift+F8** to take control or hand it back. World time stays frozen. Commands continue by default. To pause them during manual control, enable **Pause automation on manual control** in the normal editor's general settings before starting automation. The title bar shows the current state. The controller suspends its command deadlines while paused or while a debugger is attached.

Taking control marks the scene as potentially modified. A subsequent `zone.load` asks before discarding changes. Noninteractive loads refuse by default. Only pass `discard=True` in Python or `"discard":true` in JSON if you intend to discard those changes.

## Run tests

Run `uv run python -m tests.<module_name>` from `tools/automation`, using the filename in [tests/](tests/) without `.py`. Each module's docstring describes what it checks. Run `uv run mypy .` to check the Python types.

## Troubleshooting

Look in the printed run directory. By default, runs live under `%LOCALAPPDATA%\MeshGen\automation\runs`. Set `MESHGEN_RUNS` to use another location.

| Symptom | Where to look |
| --- | --- |
| The editor fails to start or load a zone | Check `console.log` for Python launches and `session\MeshGenerator.log` for editor errors. For missing inputs, check the paths in the controller error. |
| A command fails or returns unexpected state | `commands.jsonl` records requests and replies. Check the zone and generation if another controller has reloaded the scene. Reattach to refresh the session. |
| Closing the session reports changed files | Compare `before` and `after` in `isolation.json` to identify changes to settings, logs or resources. |

For CLI usage, run `uv run meshgen.py --help`. For the full set of editor commands, see the dispatch table in [Automation.cpp](../../meshgen/Automation.cpp). The [Python controller](meshgen.py) implements `ui.wait` and `ui.capture` locally.
