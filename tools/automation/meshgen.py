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

from typing import TYPE_CHECKING, NotRequired, TypedDict

if sys.version_info < (3, 15):
    raise SystemExit('MeshGen automation requires Python 3.15 or newer')

ROOT = Path(os.environ['LOCALAPPDATA']) / 'MeshGen' / 'automation'

if TYPE_CHECKING:
    from PIL import Image


def build(plugin: Path, timeout: int) -> Path:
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

    # Query the project with the same configuration we'll build. The workspace's
    # MSBuild settings determine where the executable goes.
    args = [matches[0], '/nologo', '/p:Configuration=Release', '/p:Platform=x64']
    exe = Path(subprocess.check_output([*args, plugin / 'meshgen/MeshGenerator.vcxproj',
                                        '-getProperty:TargetPath'], text=True).strip())
    if not exe.is_absolute() or exe.name != 'MeshGenerator.exe':
        raise SystemExit(f'Unexpected target: {exe}')

    # This build replaces the normal editor. Check for a running instance and
    # briefly request exclusive access to catch other processes holding the file open.
    if exe.exists():
        subprocess.run(['powershell.exe', '-NoProfile', '-Command',
                        'if (Get-Process MeshGenerator -ErrorAction SilentlyContinue) { throw "Editor running" }; '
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
    zone: str
    generation: int
    doors: str
    eq: str
    before: Snapshot
    pid: int
    created: int


class SceneObject(TypedDict):
    doorId: int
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


class Reply(TypedDict):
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


def inputs(exe: Path | None) -> tuple[Path, Path, Path, list[Path]]:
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
    resources = Path(os.environ.get('MESHGEN_RESOURCES') or mq / setting(mqini, 'MacroQuest', 'ResourcePath', 'Resources'))

    for path in [eq, resources, resources / 'MQ2Nav']:
        if not path.is_absolute() or not path.is_dir():
            raise RuntimeError(f'Missing input: {path}')

    # The editor and MacroQuest can live in different directories. Check both
    # locations for accidental writes when the session ends.
    protected = [ini, mqini, mq / 'config/MeshGenerator_UI.ini', mq / 'logs/MeshGenerator.log',
                 exe.parent / 'config/MeshGenerator_UI.ini', exe.parent / 'logs/MeshGenerator.log']
    return exe, eq, resources, protected


def snapshot(protected: list[Path], directory: Path) -> Snapshot:
    # Hash the protected files, including the active zone's door fixture. For the
    # rest of the resource directory, compare names, sizes and modification times.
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


class Session:
    # Only the launcher owns the child process. Later CLI commands reconnect
    # using session.json and must not terminate a process by PID alone.
    process: subprocess.Popen[bytes] | None = None
    last_capture: int = 0

    def __init__(self, run: Path) -> None:
        self.run: Path = run
        self.meta: SessionInfo = json.loads((run / 'session.json').read_text())
        self.pid: int = self.meta['pid']

    @classmethod
    def start(cls, zone: str, *, exe: Path | None = None) -> Session:
        if not re.fullmatch('[A-Za-z0-9_]+', zone):
            raise ValueError('Invalid zone')
        exe, eq, resources, protected = inputs(exe)
        doors = resources / 'MQ2Nav'
        fixture = doors / f'{zone}_doors.json'
        if not fixture.is_file():
            raise FileNotFoundError(fixture)
        protected.append(fixture)

        # The launcher owns the run directory. Leave its session subdirectory
        # for the editor to create so it can reject a reused output directory.
        run = Path(os.getenv('MESHGEN_RUNS', ROOT / 'runs')).absolute() / f'run-{time.time_ns()}'
        run.mkdir(parents=True)
        print(run, flush=True)
        before = snapshot(protected, doors)

        with (run / 'console.log').open('wb') as log:
            child = subprocess.Popen([exe, '--automation', zone, run / 'session', eq, resources], cwd=exe.parent,
                                     stdout=log, stderr=subprocess.STDOUT)

        # PROCESS_QUERY_LIMITED_INFORMATION is enough to read the creation time.
        handle = win.HANDLE(kernel.OpenProcess(0x1000, False, child.pid))
        try:
            meta = SessionInfo(zone=zone, generation=1, doors=str(doors), eq=str(eq), before=before,
                               pid=child.pid, created=creation(handle))
        except BaseException:
            child.kill()
            child.wait()
            raise
        finally:
            if handle:
                kernel.CloseHandle(handle)

        (run / 'session.json').write_text(json.dumps(meta))
        session = cls(run)
        session.process = child

        try:
            session.wait(session.call('app.status', timeout=float(os.getenv('MESHGEN_START_TIMEOUT', 120))))
            return session
        except BaseException as exc:
            (run / 'result.json').write_text(json.dumps(dict(status='infrastructure', error=repr(exc))))
            session.close()
            raise

    def wait(self, status: Reply | None = None) -> Reply:
        # The pipe can answer app.status before the zone finishes loading.
        # Each poll shares the original deadline rather than restarting the timeout.
        deadline = time.monotonic() + float(os.getenv('MESHGEN_LOAD_TIMEOUT', 300))

        while status is None or not status['ready']:
            time.sleep(.1)
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError('Zone loading')
            status = self.call('app.status', timeout=min(remaining, float(os.getenv('MESHGEN_COMMAND_TIMEOUT', 30))))

        return status

    def call(self, command: str, timeout: float | None = None, **params: str | float | bool) -> Reply:
        # Object IDs are local to a zone. The generation lets the editor reject
        # commands aimed at the previous scene, even after a reload of the same zone.
        if command not in ('app.status', 'app.quit'):
            params.setdefault('generation', self.meta['generation'])

        request = dict(version=1, id=time.time_ns(), command=command, **params)
        deadline = time.monotonic() + (timeout or float(os.getenv('MESHGEN_COMMAND_TIMEOUT', 30)))
        response: Reply | None = None

        try:
            while time.monotonic() < deadline:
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
                while time.monotonic() < deadline:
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

            if (
                response['pid'],
                response['version'],
                response['id'],
                response['zone']
            ) != (
                self.pid,
                1,
                request['id'],
                self.meta['zone']
            ):
                raise RuntimeError('Unexpected reply')

            if 'error' in response:
                raise RuntimeError(response['error'])

            # The editor writes the reply header before switching zones, so it
            # reports the old generation. Save the new one for subsequent CLI calls.
            if command == 'zone.load':
                zone = params['zone']
                if not isinstance(zone, str):
                    raise ValueError('Invalid zone')
                self.meta['zone'] = zone
                self.meta['generation'] = response['generation'] + 1
                (self.run / 'session.json').write_text(json.dumps(self.meta))
                return self.wait()
            return response
        finally:
            with (self.run / 'commands.jsonl').open('a') as log:
                print(json.dumps(dict(
                    request=request,
                    response=response,
                    finished=time.time_ns()
                )), file=log)

    def capture(self, name: str, *, timeout: float | None = None, **params: str | float | bool) -> tuple[Image.Image, Reply]:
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

        if rgb.size != (960, 540) or rgb.getcolors(64) is not None:
            raise RuntimeError('Unexpected dimensions or blank image')

        rgb.save(self.run / f'{name}.png')
        return rgb, reply

    def close(self) -> None:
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
                if detached:
                    if kernel.WaitForSingleObject(detached, int(grace * 1000)) != 0:
                        raise TimeoutError('Detached process did not quit')

                if self.process:
                    try:
                        self.process.wait(grace)
                    except subprocess.TimeoutExpired:
                        self.process.kill()
                        self.process.wait(grace)
                        raise

                    if self.process.returncode:
                        raise RuntimeError(f'Editor exit code {self.process.returncode}')
            finally:
                if detached:
                    kernel.CloseHandle(detached)

                # Check isolation even if shutdown failed. Save both snapshots
                # so the caller can identify exactly which files changed.
                before = self.meta['before']
                after = snapshot(list(map(Path, before['settings'])), Path(self.meta['doors']))
                (self.run / 'isolation.json').write_text(json.dumps(dict(before=before, after=after)))

                if before != after:
                    raise RuntimeError('Protected files changed; inspect isolation.json')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', help='build, start, smoke, or an editor command')
    parser.add_argument('argument', nargs='?', help='plugin path for build, zone for start/smoke, or JSON parameters')
    parser.add_argument('--timeout', type=int, default=1200, help='build timeout in seconds')
    parser.add_argument('--exe', type=Path, help='editor executable for start/smoke (default: MESHGEN_EXE)')
    parser.add_argument('--session', type=Path)
    opts = parser.parse_args()

    if opts.command == 'build':
        plugin = Path(opts.argument) if opts.argument else Path(__file__).parents[2]
        print(build(plugin, opts.timeout))
    elif opts.command in ('start', 'smoke'):
        if not opts.argument:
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
