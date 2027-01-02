"""Build MeshGenerator or run an existing executable in an isolated session."""
import argparse
import ctypes
import hashlib
import json
import os
import msvcrt
import re
import ctypes.wintypes as win
from pathlib import Path
import subprocess
import sys
import time

from typing import TYPE_CHECKING, Literal, NotRequired, TypedDict, overload

if sys.version_info < (3, 15):
    raise SystemExit('MeshGen automation requires Python 3.15 or newer')

PROTOCOL_VERSION = 1
ROOT = Path(os.environ['LOCALAPPDATA']) / 'MeshGen' / 'automation'

if TYPE_CHECKING:
    from PIL import Image


def build(plugin: Path, timeout: int, debug: bool = False) -> Path:
    # Preserve the path under MacroQuest/plugins so MSBuild finds the parent settings.
    plugin = plugin.absolute()
    if not plugin.samefile(Path(__file__).parents[2]) or plugin.parent.name.lower() != 'plugins':
        raise SystemExit('Pass the path to this checkout under MacroQuest/plugins')

    # Ask the Visual Studio installer for MSBuild so this works outside a developer shell.
    vswhere = Path(os.environ['ProgramFiles(x86)']) / 'Microsoft Visual Studio/Installer/vswhere.exe'
    matches = subprocess.check_output([vswhere, '-latest', '-requires', 'Microsoft.Component.MSBuild',
                                       '-find', r'MSBuild\Current\Bin\MSBuild.exe'], text=True).splitlines()
    if not matches:
        raise SystemExit('MSBuild not found. Install the Visual Studio build tools.')

    config = 'Debug' if debug else 'Release'
    args = [matches[0], '/nologo', f'/p:Configuration={config}', '/p:Platform=x64']

    # Ask MSBuild for the output path using the same settings we'll build with.
    exe = Path(subprocess.check_output([*args, plugin / 'meshgen/MeshGenerator.vcxproj',
                                        '-getProperty:TargetPath'], text=True).strip())
    if not exe.is_absolute() or exe.name != 'MeshGenerator.exe':
        raise SystemExit(f'Unexpected target: {exe}')

    # Check only the editor we're about to replace. Opening the file exclusively
    # also catches locks held by other processes.
    if exe.exists():
        subprocess.run(['powershell.exe', '-NoProfile', '-Command',
                        'if (Get-Process MeshGenerator -ErrorAction SilentlyContinue | '
                        'Where-Object Path -eq $env:MG_TARGET) { throw "Editor running" }; '
                        '[IO.File]::Open($env:MG_TARGET,"Open","Read","None").Dispose(); if (!$?) {exit 1}'],
                       env=dict(os.environ, MG_TARGET=str(exe)), check=True)

    # Build the solution target so MSBuild also builds the editor's dependencies.
    # Keep stdout available for callers that capture the executable path.
    subprocess.run([*args, plugin / 'MQ2Nav.sln', r'/t:MQ2Nav_Projects\MQ2Nav_MeshGenerator', '/m:3'],
                   stdout=sys.stderr, timeout=timeout, check=True)

    if not exe.is_file():
        raise FileNotFoundError(exe)

    return exe


def digest(path: Path) -> str:
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


class Snapshot(TypedDict):
    settings: dict[str, str | None]
    fixtures: dict[str, list[int]]


class SessionInfo(TypedDict):
    attached: bool
    zone: str
    generation: int
    nav_resources: str
    configured_resources: bool
    eq: str
    before: Snapshot
    pid: int
    created: int


class SceneObject(TypedDict):
    objectId: int
    name: str
    type: int
    visible: bool
    selected: bool
    collision: bool
    admitted: bool
    triangles: int
    probe: int
    position: list[float]
    renderable: bool
    submitted: bool
    outlined: bool


class Widget(TypedDict):
    control: str
    objectId: NotRequired[int]
    enabled: bool
    visible: bool
    checked: bool
    rect: list[int]


class Window(TypedDict):
    name: str
    rect: list[int]


class UICapture(TypedDict):
    path: str
    rect: list[int]
    frame: int


class Reply(TypedDict):
    loadFailed: bool
    manual: bool
    paused: bool
    interventions: int
    showUI: bool
    modified: bool
    windowSize: NotRequired[list[int]]
    windows: NotRequired[list[Window]]
    viewport: NotRequired[list[int]]
    items: NotRequired[list[Widget]]
    item: NotRequired[Widget]
    version: int
    frame: int
    pid: int
    id: int
    zone: str
    ready: bool
    renderer: str
    device: int
    generation: int
    error: NotRequired[str]
    capture: NotRequired[str]
    captureFrame: NotRequired[int]
    includeUI: NotRequired[bool]
    submitted: NotRequired[bool]
    outlined: NotRequired[bool]
    triangles: NotRequired[int]
    objects: NotRequired[list[SceneObject]]
    position: NotRequired[list[float]]
    yaw: NotRequired[float]
    pitch: NotRequired[float]
    fov: NotRequired[float]
    near: NotRequired[float]
    far: NotRequired[float]
    center: NotRequired[list[float]]
    radius: NotRequired[float]


def setting(path: Path, section: str, key: str, default: str = '') -> str:
    buf = ctypes.create_unicode_buffer(32768)
    ctypes.windll.kernel32.GetPrivateProfileStringW(section, key, default, buf, len(buf), str(path))
    return buf.value


def inputs(exe: Path | None, resources: Path | None = None) -> tuple[Path, Path, Path, list[Path]]:
    if exe is None:
        if not os.getenv('MESHGEN_EXE'):
            raise ValueError('Pass --exe or set MESHGEN_EXE to the MeshGenerator executable')
        exe = Path(os.environ['MESHGEN_EXE'])
    exe = exe.absolute()
    if not exe.is_file() or exe.suffix.lower() != '.exe':
        raise ValueError(f'Invalid MeshGenerator executable: {exe}')

    # Use the interactive editor's settings only to locate inputs. Environment
    # overrides let a test use different assets without changing either INI file.
    ini = exe.parent / 'config/MeshGenerator.ini'
    eq = Path(os.environ.get('MESHGEN_EQ') or setting(ini, 'General', 'EverQuestPath'))
    mq = Path(setting(ini, 'General', 'MacroQuestPath', str(exe.parent)))
    mqini = mq / 'config/MacroQuest.ini'

    # Tests can supply their own resources even when MESHGEN_RESOURCES is set.
    if resources is None:
        resources = Path(
            os.environ.get('MESHGEN_RESOURCES') or mq / setting(mqini, 'MacroQuest', 'ResourcePath', 'Resources')
        )

    for path in [eq, resources, resources / 'MQ2Nav']:
        if not path.is_absolute() or not path.is_dir():
            raise RuntimeError(f'Missing input: {path}')

    # The editor and MacroQuest can live in different directories. Check both
    # locations for accidental writes when the session ends.
    protected = [ini, mqini, mq / 'config/MeshGenerator_UI.ini', mq / 'logs/MeshGenerator.log',
                 exe.parent / 'config/MeshGenerator_UI.ini', exe.parent / 'logs/MeshGenerator.log']
    return exe, eq, resources, protected


def snapshot(protected: list[Path], directory: Path) -> Snapshot:
    # Hash protected files and track directory changes by name, size and modification time.
    return Snapshot(settings={str(p): digest(p) if p.exists() else None for p in protected},
                    fixtures={p.name: [p.stat().st_size, p.stat().st_mtime_ns] for p in directory.iterdir()})


# ctypes defaults to a 32-bit integer return value, which can truncate Windows handles.
kernel = ctypes.WinDLL('kernel32', use_last_error=True)
kernel.OpenProcess.restype = win.HANDLE
kernel.CreateFileW.restype = win.HANDLE


def creation(handle: win.HANDLE) -> int:
    # Windows can reuse a PID after the editor exits. The first of the four
    # FILETIME values identifies when this particular process started.
    times = [ctypes.c_ulonglong() for _ in range(4)]
    if not kernel.GetProcessTimes(handle, *(ctypes.byref(t) for t in times)):
        raise ctypes.WinError(ctypes.get_last_error())
    return times[0].value


def runs() -> Path:
    return Path(os.getenv('MESHGEN_RUNS') or ROOT / 'runs').absolute()


def live_editor(run: Path) -> tuple[int, int, Path] | None:
    # Run directories outlive their editors. Check that the process is still running
    # and that Windows hasn't reassigned its PID since the editor wrote editor.json.
    try:
        info: dict[str, object] = json.loads((run / 'editor.json').read_bytes())
        pid, created, exe = info['pid'], info['created'], info['exe']
        if (
            type(pid) is not int or not 0 < pid <= 0xffffffff
            or type(created) is not int
            or not isinstance(exe, str) or not Path(exe).is_absolute()
        ):
            return None

        # Request query and synchronize rights. WAIT_TIMEOUT (258) means the process hasn't exited.
        handle = win.HANDLE(kernel.OpenProcess(0x101000, False, pid))
        if handle:
            try:
                if creation(handle) == created and kernel.WaitForSingleObject(handle, 0) == 258:
                    return pid, created, Path(exe)
            finally:
                kernel.CloseHandle(handle)
    except (KeyError, OSError, TypeError, ValueError):
        # One unreadable run directory shouldn't prevent discovery of other editors.
        return None

    return None


type CommandParam = str | float | bool | list[str] | dict[str, str] | dict[str, float]


class Session:
    # Only the launcher owns the child process. Later CLI commands reconnect
    # using session.json and must not terminate a process by PID alone.
    process: subprocess.Popen[bytes] | None = None
    last_capture: int = 0

    def __init__(self, run: Path, meta: SessionInfo | None = None) -> None:
        self.run = run
        self.meta: SessionInfo = meta if meta is not None else json.loads((run / 'session.json').read_text())
        self.pid = self.meta['pid']

        self._tick = time.monotonic()
        self._elapsed = 0.0

        # Remember whether anyone took control, even if Python has control again at the end.
        self.interventions = 0
        self.manual = False
        self.paused = False

        # A new connection learns the current zone and generation from its first status reply.
        self._connecting = meta is not None

    def clock(self) -> float:
        # A paused command can occupy the pipe, so we can't ask app.status whether to
        # suspend timeouts. Check the debugger and the editor's pause marker instead.
        handle = win.HANDLE(kernel.OpenProcess(0x101000, False, self.pid))
        debug = win.BOOL()
        suspended = False

        if handle:
            try:
                if creation(handle) != self.meta['created']:
                    raise RuntimeError('Stale session')

                if kernel.WaitForSingleObject(handle, 0) == 258:
                    kernel.CheckRemoteDebuggerPresent(handle, ctypes.byref(debug))
                    suspended = bool(debug.value) or (self.run / 'paused').exists()
            finally:
                kernel.CloseHandle(handle)

        # Advance the sample time even while paused so the next poll doesn't count the pause.
        now = time.monotonic()
        if not suspended:
            self._elapsed += now - self._tick

        self._tick = now
        return self._elapsed

    @classmethod
    def attach(cls, target: int | str | Path | None = None, *, resources: Path | None = None) -> Session:
        # A numeric CLI argument is a PID. An explicit directory bypasses the search.
        pid = int(target) if isinstance(target, int) or (isinstance(target, str) and target.isdecimal()) else None
        folders = (
            [Path(target).absolute()]
            if isinstance(target, (str, Path)) and pid is None
            else runs().glob('run-*')
        )

        # Never guess which editor to control when several sessions are running.
        matches = [
            (run, editor)
            for run in folders
            if (editor := live_editor(run)) and (pid is None or editor[0] == pid)
        ]
        if len(matches) != 1:
            candidates = ', '.join(f'{entry[0]}: {folder}' for folder, entry in matches)
            raise RuntimeError(
                f'Expected one live editor, found {len(matches)}. Specify PID or directory. {candidates}'
            )

        # Resolve the inputs relative to the running editor, not MESHGEN_EXE.
        run, (pid, created, exe) = matches[0]
        configured = resources is None
        _, eq, resources, protected = inputs(exe, resources)
        nav = resources / 'MQ2Nav'

        session = cls(run, SessionInfo(
            attached=True, zone='', generation=0, configured_resources=configured,
            nav_resources=str(nav), eq=str(eq), before=snapshot(protected, nav),
            pid=pid, created=created,
        ))

        session.connect()
        print(run, flush=True)
        return session

    def connect(self) -> None:
        # An editor launched from Visual Studio may already have a zone open.
        status = self.call('app.status', timeout=float(os.getenv('MESHGEN_START_TIMEOUT', 120)))

        self.meta['zone'] = status['zone']
        self.meta['generation'] = status['generation']
        self._connecting = False
        self.save()

    def save(self) -> None:
        (self.run / 'session.json').write_text(json.dumps(self.meta))

    @classmethod
    def start(cls, zone: str | None = None, *, exe: Path | None = None, resources: Path | None = None) -> Session:
        configured = resources is None
        exe, eq, resources, protected = inputs(exe, resources)
        nav_resources = resources / 'MQ2Nav'

        # The launcher owns the run directory. Leave its session subdirectory
        # for the editor to create so it can reject a reused output directory.
        run = runs() / f'run-{time.time_ns()}'
        run.mkdir(parents=True)
        print(run, flush=True)

        # Take the snapshot before startup so the isolation check covers initialization too.
        before = snapshot(protected, nav_resources)
        with (run / 'console.log').open('wb') as log:
            child = subprocess.Popen(
                [exe, '--automation', run / 'session'],
                cwd=exe.parent, stdout=log, stderr=subprocess.STDOUT,
            )

        # PROCESS_QUERY_LIMITED_INFORMATION is enough to read the creation time.
        handle = win.HANDLE(kernel.OpenProcess(0x1000, False, child.pid))
        try:
            meta = SessionInfo(
                zone='', attached=False, generation=0, configured_resources=configured,
                nav_resources=str(nav_resources), eq=str(eq), before=before,
                pid=child.pid, created=creation(handle),
            )
        except BaseException:
            child.kill()
            child.wait()
            raise
        finally:
            if handle:
                kernel.CloseHandle(handle)

        session = cls(run, meta)
        session.process = child

        try:
            # Both launch paths start idle. Load a zone only after the pipe is ready.
            session.connect()

            if zone is not None:
                session.call('zone.load', zone=zone)

            return session
        except BaseException as exc:
            (run / 'result.json').write_text(json.dumps(dict(status='infrastructure', error=repr(exc))))
            session.close()
            raise

    def wait(self, status: Reply | None = None) -> Reply:
        # The pipe can answer app.status before the zone finishes loading.
        # Each poll shares the original deadline rather than restarting the timeout.
        zone = self.meta['zone']
        deadline = self.clock() + float(os.getenv('MESHGEN_LOAD_TIMEOUT', 300))

        while True:
            if status is not None:
                if status['loadFailed']:
                    raise RuntimeError(f'Zone load failed: {zone}')

                # Generation zero is an idle editor, not a zone still loading.
                if status['ready'] or status['generation'] == 0:
                    return status

            time.sleep(.1)
            remaining = deadline - self.clock()
            if remaining <= 0:
                raise TimeoutError('Zone loading')

            status = self.call('app.status', timeout=min(remaining, float(os.getenv('MESHGEN_COMMAND_TIMEOUT', 30))))

    # Python handles ui.wait and ui.capture locally. The overloads let callers use
    # the widget or screenshot fields directly without checking the result type.
    @overload
    def call(
        self, command: Literal['ui.wait'], timeout: float | None = None, **params: CommandParam
    ) -> Widget: ...

    @overload
    def call(
        self, command: Literal['ui.capture'], timeout: float | None = None, **params: CommandParam
    ) -> UICapture: ...

    @overload
    def call(
        self,
        command: Literal[
            'app.status', 'app.quit', 'zone.load', 'scene.list', 'scene.inspect',
            'scene.select', 'scene.clearSelection', 'scene.setVisible', 'collision.stats',
            'camera.get', 'camera.set', 'camera.focus', 'render.capture', 'render.stats',
            'ui.windows', 'ui.inspect', 'ui.find', 'ui.scrollTo', 'ui.input', 'ui.click',
            'ui.layout', 'ui.open', 'ui.close', 'ui.reset', 'ui.hover', 'ui.smoke',
            'ui.setVisible', 'app.resize', 'clock.advance',
        ],
        timeout: float | None = None,
        **params: CommandParam,
    ) -> Reply: ...

    @overload
    def call(
        self, command: str, timeout: float | None = None, **params: CommandParam
    ) -> Reply | Widget | UICapture: ...

    def call(self, command: str, timeout: float | None = None, **params: CommandParam) -> Reply | Widget | UICapture:
        if command == 'ui.wait':
            # Each poll shares one deadline so a slow reply can't restart the timeout.
            deadline = self.clock() + (timeout or float(os.getenv('MESHGEN_COMMAND_TIMEOUT', 30)))

            while (remaining := deadline - self.clock()) > 0:
                result = self.call('ui.inspect', timeout=remaining, **params)

                # Several rows can share a label. Wait until exactly one control
                # matches every requested field, including visibility or checked state.
                matches = [item for item in result.get('items', [])
                           if all(item.get(k) == v for k, v in params.items())]
                if len(matches) == 1:
                    return matches[0]

                time.sleep(.05)

            raise TimeoutError(f'No unique UI match: {params}')

        if command == 'ui.capture':
            return self.capture_ui(**params)

        if command == 'app.quit' and self.meta['attached']:
            raise RuntimeError('Cannot quit an attached editor')

        if command == 'zone.load':
            zone = params.get('zone')
            if not isinstance(zone, str) or not re.fullmatch('[A-Za-z0-9_]+', zone):
                raise ValueError('Invalid zone')

            nav = Path(self.meta['nav_resources'])
            fixture = nav / f'{zone}_doors.json'
            if not fixture.is_file():
                raise FileNotFoundError(fixture)

            # Manual control may have left unsaved edits. Never discard them just
            # because a test wants to reload the same zone.
            status = self.call('app.status')
            if status['modified'] and params.get('discard') is not True:
                question = 'Manual control may have changed the scene. Discard changes? [y/N] '
                if not sys.stdin.isatty() or input(question).strip().lower() not in ('y', 'yes'):
                    raise RuntimeError('Refusing to replace a potentially modified scene')
                params['discard'] = True

            if 'discard' in params and not isinstance(params['discard'], bool):
                raise ValueError('discard must be a boolean')

            params.update(eq=self.meta['eq'], resources=str(nav.parent))

            # Only hash client-generated files, not the bundled test inputs.
            settings = self.meta['before']['settings']
            if self.meta['configured_resources'] and str(fixture) not in settings:
                settings[str(fixture)] = digest(fixture)
                self.save()

        # Object IDs are local to a zone. The generation lets the editor reject
        # commands aimed at the previous scene, even after a reload of the same zone.
        if command not in ('app.status', 'app.quit'):
            params.setdefault('generation', self.meta['generation'])

        request = dict(version=PROTOCOL_VERSION, id=time.time_ns(), command=command, **params)
        deadline = self.clock() + (timeout or float(os.getenv('MESHGEN_COMMAND_TIMEOUT', 30)))
        response: Reply | None = None

        try:
            while self.clock() < deadline:
                if self.process and self.process.poll() is not None:
                    raise RuntimeError(f'Editor exited: {self.process.returncode}')

                # Open a fresh duplex pipe for each command. Use CreateFileW directly:
                # CRT open maps ERROR_PIPE_BUSY to EINVAL and loses the retry signal.
                raw = kernel.CreateFileW(rf'\\.\pipe\MeshGen-{self.pid}', 0xc0000000, 0, None, 3, 0, None)
                if raw != win.HANDLE(-1).value:
                    # The file descriptor takes ownership of the handle. Closing
                    # the Python stream also closes the Windows end of the pipe.
                    fd = msvcrt.open_osfhandle(raw, os.O_RDWR | os.O_BINARY)
                    pipe = os.fdopen(fd, 'r+b', buffering=0)
                    break

                error = ctypes.get_last_error()
                # Retry only while the editor is starting (ERROR_FILE_NOT_FOUND)
                # or finishing the previous connection (ERROR_PIPE_BUSY).
                if error not in (2, 231):
                    raise ctypes.WinError(error)

                time.sleep(.01)
            else:
                raise TimeoutError('Pipe connection')

            with pipe:
                # Verify who owns the connected pipe before sending any command.
                # A matching pipe name alone doesn't rule out a recycled PID.
                handle = win.HANDLE(msvcrt.get_osfhandle(pipe.fileno()))
                pid = win.DWORD()

                if not kernel.GetNamedPipeServerProcessId(handle, ctypes.byref(pid)) or pid.value != self.pid:
                    raise RuntimeError('Unexpected pipe owner')

                proc = win.HANDLE(kernel.OpenProcess(0x1000, False, self.pid))

                try:
                    if creation(proc) != self.meta['created']:
                        raise RuntimeError('Stale session')
                finally:
                    kernel.CloseHandle(proc)

                # The editor accepts one newline-terminated JSON request of at most
                # 4096 bytes. Replies can be larger and arrive in several reads.
                data = (json.dumps(request) + '\n').encode()
                if len(data) > 4096 or pipe.write(data) != len(data):
                    raise ValueError('Invalid request size')

                # Peek before reading so a slow editor can't block us past the deadline.
                buf = bytearray()
                while self.clock() < deadline:
                    size = win.DWORD()

                    if not kernel.PeekNamedPipe(handle, None, 0, None, ctypes.byref(size), None):
                        raise ctypes.WinError(ctypes.get_last_error())

                    if size.value:
                        buf.extend(pipe.read(size.value))
                        if buf.endswith(b'\n'):
                            break
                    else:
                        time.sleep(.005)
                else:
                    raise TimeoutError(command)

            reply: Reply = json.loads(buf)
            response = reply

            if (response['pid'], response['version'], response['id']) != (self.pid, PROTOCOL_VERSION, request['id']):
                raise RuntimeError('Unexpected reply')

            if 'error' in response:
                raise RuntimeError(response['error'])

            self.interventions = response['interventions']
            self.manual |= response['manual']
            self.paused |= response['paused']

            # The first reply establishes the scene identity. Later replies must match it.
            if not self._connecting:
                if response['generation'] != self.meta['generation']:
                    raise RuntimeError('Unexpected generation. Reattach to refresh the session.')

                if response['zone'] != self.meta['zone']:
                    if command != 'app.status' or not response['loadFailed']:
                        raise RuntimeError('Unexpected zone')

                    # A failed load may leave the editor idle in the new generation.
                    self.meta['zone'] = response['zone']
                    self.save()

            # The editor writes the reply header before switching zones, so it
            # reports the old generation. Save the new one for subsequent CLI calls.
            if command == 'zone.load':
                zone = params['zone']
                if not isinstance(zone, str):
                    raise ValueError('Invalid zone')

                self.meta['zone'] = zone
                self.meta['generation'] = response['generation'] + 1
                self.save()
                return self.wait()

            return response
        finally:
            with (self.run / 'commands.jsonl').open('a') as log:
                print(json.dumps(dict(
                    request=request,
                    response=response,
                    finished=time.time_ns()
                )), file=log)

    def capture(
        self, name: str, *, timeout: float | None = None, **params: str | float | bool
    ) -> tuple[Image.Image, Reply]:
        from PIL import Image

        reply = self.call('render.capture', timeout=timeout, **params)
        if 'capture' not in reply or 'captureFrame' not in reply:
            raise RuntimeError('render.capture did not return a filename and frame number')

        # A capture can take several frames. Check both the request ID and frame
        # number so a previous screenshot can't satisfy the current request.
        if reply['capture'] != f"{reply['id']}.png" or not self.last_capture < reply['captureFrame'] <= reply['frame']:
            raise RuntimeError('Stale or mismatched capture')

        self.last_capture = reply['captureFrame']
        path = self.run / 'session' / reply['capture']

        with Image.open(path) as image:
            rgb = image.convert('RGB')

        if rgb.getcolors(64) is not None:
            raise RuntimeError('Blank image')

        rgb.save(self.run / f'{name}.png')
        return rgb, reply

    def capture_ui(self, **item: CommandParam) -> UICapture:
        panel = item.pop('panel', None)
        windows = self.call('ui.windows')

        # A specific control takes precedence over a panel. With neither, keep the full window.
        if item:
            widget = self.call('ui.find', timeout=None, **item).get('item')
            if not widget or not widget['visible']:
                raise ValueError('Widget not visible; use ui.scrollTo first')
            rect = widget['rect']

        # The scene viewport has its own bounds and isn't a named ImGui window.
        elif panel == 'viewport' and 'viewport' in windows:
            rect = windows['viewport']
        elif panel:
            rect, = [w['rect'] for w in windows.get('windows', []) if w['name'] == panel]
        else:
            rect = []

        # Keep the full screenshot alongside the crop so a misplaced control can be traced.
        name = f'ui-{time.time_ns()}'
        image, reply = self.capture(name, includeUI=True)

        path = self.run / f'{name}-crop.png'

        # An attached editor can be resized, so use the captured dimensions for a full-window crop.
        if not rect:
            rect = [0, 0, *image.size]

        left, top, right, bottom = rect
        image.crop((left, top, right, bottom)).save(path)

        if 'captureFrame' not in reply:
            raise RuntimeError('Missing capture frame')

        return UICapture(path=str(path), rect=rect, frame=reply['captureFrame'])

    def close(self) -> None:
        # Leave an attached editor open for inspection, even after a failed test.
        try:
            if not self.meta['attached']:
                self._shutdown()
        finally:
            # Check for writes to the user's files even if shutdown failed.
            before = self.meta['before']
            after = snapshot(list(map(Path, before['settings'])), Path(self.meta['nav_resources']))
            (self.run / 'isolation.json').write_text(json.dumps(dict(before=before, after=after)))

            if before != after:
                raise RuntimeError('Protected files changed; inspect isolation.json')

    def _shutdown(self) -> None:
        grace = float(os.getenv('MESHGEN_EXIT_TIMEOUT', 10))
        detached = None

        if not self.process:
            # A separate CLI invocation needs query and synchronize rights to
            # verify the original process and wait for it to exit after app.quit.
            detached = win.HANDLE(kernel.OpenProcess(0x101000, False, self.pid))
            if not detached or creation(detached) != self.meta['created']:
                if detached:
                    kernel.CloseHandle(detached)
                raise RuntimeError('No matching editor process')

        try:
            if not self.process or self.process.poll() is None:
                self.call('app.quit', timeout=grace)
        finally:
            try:
                deadline = self.clock() + grace
                while self.clock() < deadline:
                    if detached and kernel.WaitForSingleObject(detached, 0) == 0:
                        break

                    if self.process and self.process.poll() is not None:
                        if self.process.returncode:
                            raise RuntimeError(f'Editor exit code {self.process.returncode}')
                        break

                    time.sleep(.05)
                else:
                    # Only the process that launched the editor may force it to exit.
                    if self.process:
                        self.process.kill()
                        self.process.wait(grace)
                    raise TimeoutError('Editor did not quit')
            finally:
                if detached:
                    kernel.CloseHandle(detached)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', help='build, start, attach, smoke, or an editor command')
    parser.add_argument('argument', nargs='?', help='plugin path, zone, attach PID/directory, or JSON parameters')
    parser.add_argument('--timeout', type=int, default=1200, help='build timeout in seconds')
    parser.add_argument('--exe', type=Path, help='editor executable for start/smoke (default: MESHGEN_EXE)')
    parser.add_argument('--debug', action='store_true', help='build Debug instead of Release')
    parser.add_argument('--session', type=Path)
    opts = parser.parse_args()

    if opts.command == 'build':
        plugin = Path(opts.argument) if opts.argument else Path(__file__).parents[2]
        print(build(plugin, opts.timeout, opts.debug))

    elif opts.command == 'attach':
        Session.attach(opts.argument)

    elif opts.command in ('start', 'smoke'):
        if opts.command == 'smoke' and not opts.argument:
            parser.error('zone required')

        session = Session.start(opts.argument, exe=opts.exe)

        if opts.command == 'smoke':
            try:
                session.capture('zone')
            finally:
                session.close()

    elif opts.session:
        session = Session(opts.session)

        if opts.command == 'app.quit':
            session.close()
        else:
            print(json.dumps(session.call(opts.command, **json.loads(opts.argument or '{}')), indent=2))

    else:
        parser.error('--session RUN required')
