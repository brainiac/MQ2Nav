"""Check Plane of Knowledge collision geometry and the rendering of object 95.

Load the installed zone archives with the bundled object definitions. Compare
collision contributions, selection outlines and visibility changes against
one shared baseline. By default, replay first through scene commands and then
through the Scene Objects panel. Use --mode scene or --mode ui to isolate one.

Inspect proof.png, diff-*.png and metrics.json in the run's scene/ or ui/
directory. If the expected rendering changes intentionally, use --mode scene
--pin --fixture PATH with a new path, then replay both paths with --fixture
PATH and review the images before replacing the shared baseline.
"""

import argparse
import base64
import zlib
from collections import Counter
import json
from pathlib import Path
import sys

from typing import NotRequired, TypedDict

from meshgen import SceneObject, Session, digest
from PIL import Image, ImageChops

# Keep the expected object types independent of the editor's classification logic.
STATIONARY = {50, 51, 52, 54, 55, 56, 57, 58, 153, 154, 155}

# Resolve the shared baseline relative to this test, not the working directory.
FIXTURES = Path(__file__).resolve().parent / 'fixtures'
DEFAULT = FIXTURES / 'poknowledge-95.json'


class ObjectRecord(TypedDict):
    ID: int
    Name: str
    Type: int


class Limits(TypedDict):
    floor: int
    drift: int
    object: list[int]
    outline: list[int]
    selected: list[int]
    hidden: list[int]


class Camera(TypedDict):
    position: list[float]
    yaw: float
    pitch: float
    fov: float
    near: float
    far: float


class Fixture(TypedDict):
    environment: dict[str, object]
    limits: Limits
    camera: Camera
    geometry: dict[str, object]
    masks: dict[str, str]


class Counts(TypedDict):
    inside: int
    outside: int
    misplaced: NotRequired[int]


class Inconclusive(Exception):
    pass


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def collision(records: list[ObjectRecord], objects: list[SceneObject]) -> dict[str, int]:
    # Compare the zone's object file with the loaded scene. Counters catch duplicate
    # entries without depending on the order in which the editor lists them.
    expected = Counter((r['ID'], r['Name'], r['Type']) for r in records)
    actual = Counter((r['objectId'], r['name'], r['type']) for r in objects)
    require(expected == actual, f'Inventory mismatch: missing {expected-actual}, extra {actual-expected}')

    # Only stationary objects with collision geometry should enter the collision mesh.
    # A probe counts triangles an excluded object would have contributed.
    controls = excluded = triangles = 0
    for obj in objects:
        allowed = obj['type'] in STATIONARY
        require(obj['admitted'] == (allowed and obj['collision']), f'Wrong admission: {obj}')
        require(obj['triangles'] == 0 or obj['admitted'], f'Unexpected contribution: {obj}')

        controls += obj['triangles'] > 0
        excluded += not allowed and obj['probe'] > 0
        triangles += obj['triangles']

    # Without examples of both outcomes, the test can't verify the exclusion rule.
    if not controls or not excluded:
        raise Inconclusive(
            'Need a stationary object that contributes collision and an excluded object with collision geometry'
        )

    return dict(records=len(records), positive=controls, excluded=excluded, triangles=triangles)


def compare(images: dict[str, Image.Image], limits: Limits, run: Path | None = None,
            references: dict[str, str] | None = None) -> dict[str, Counts]:
    # Compare RGB channel deltas, ignoring the backbuffer's unused alpha channel.
    threshold = [255 if value > limits['floor'] else 0 for value in range(256)]
    metrics: dict[str, Counts] = {}

    for name in ('noise', 'selected', 'cleared', 'hidden', 'restored'):
        # Compare the hidden object with the deselected frame so removing the
        # selection outline doesn't count as part of hiding the object.
        reference = 'cleared' if name == 'hidden' else 'visible'
        diff = ImageChops.difference(images[name], images[reference])
        if run:
            diff.save(run / f'diff-{name}.png')

        # Mark a pixel white if any color channel changed by more than the noise floor.
        r, g, b = diff.split()
        mask = ImageChops.lighter(ImageChops.lighter(r, g), b).point(threshold)

        # The selection outline extends beyond the object. Count changes outside
        # the expected area separately to catch movement in the background.
        region = limits['outline'] if name == 'selected' else limits['object']
        left, top, right, bottom = region
        inside = mask.crop((left, top, right, bottom)).histogram()[255]
        outside = mask.histogram()[255] - inside
        metrics[name] = Counts(inside=inside, outside=outside)

        # Pixel counts alone won't catch an effect drawn in the wrong place.
        # Pinning saves the changed pixels as a compressed mask for later comparisons.
        if name in ('hidden', 'selected') and references is not None:
            if name not in references:
                references[name] = base64.b64encode(zlib.compress(mask.tobytes())).decode('ascii')
            else:
                expected = Image.frombytes('L', mask.size, zlib.decompress(base64.b64decode(references[name])))
                metrics[name]['misplaced'] = ImageChops.difference(mask, expected).histogram()[255]

    # Save the measurements before checking limits so failed runs can be diagnosed.
    if run:
        (run / 'metrics.json').write_text(json.dumps(metrics, indent=2))

    for name, counts in metrics.items():
        require(counts.get('misplaced', 0) <= limits['drift'], f'{name}: effect moved {counts}')
        require(counts['outside'] <= limits['drift'], f'{name}: background changed {counts}')

        # Only selecting and hiding should produce a visible change.
        if name in ('selected', 'hidden'):
            low, high = limits['selected'] if name == 'selected' else limits['hidden']
            require(low <= counts['inside'] <= high, f'{name}: wrong effect {counts}')
        else:
            require(counts['inside'] <= limits['drift'], f'{name}: did not match baseline {counts}')

    return metrics


def reject_bad_data(records: list[ObjectRecord], objects: list[SceneObject],
                    images: dict[str, Image.Image], limits: Limits) -> None:
    # Substitute the wrong screenshot for each action to verify that the
    # comparison would fail if the editor ignored the command.
    for name, substitute in [('selected', 'visible'), ('hidden', 'visible'), ('restored', 'hidden')]:
        try:
            compare({**images, name: images[substitute]}, limits)
        except AssertionError:
            continue

        raise AssertionError(f'Checker accepted invalid {name}')

    # Simulate a single triangle leaking into the mesh from an excluded object.
    corrupted = [o.copy() for o in objects]
    next(o for o in corrupted if o['probe'])['triangles'] = 1

    try:
        collision(records, corrupted)
    except AssertionError:
        return

    raise AssertionError('Checker accepted an excluded triangle')


def inspect_object(session: Session, object_id: int) -> SceneObject:
    objects = session.call('scene.inspect', objectId=object_id).get('objects')
    if not objects or len(objects) != 1:
        raise RuntimeError(f'Expected exactly one object with ID {object_id}')

    return objects[0]


def prepare_browser(session: Session, objects: list[SceneObject], target: dict[str, int]) -> None:
    call = session.call

    # An attached editor may have a different layout or filters left over from a previous run.
    # Leave enough room for the filter and object names in the 960-pixel window.
    call('ui.layout', panels=['Scene Objects'], ratios={'LeftPane': 0.4})
    call('ui.reset', panel='Scene Objects')

    windows = call('ui.windows')
    require(windows.get('viewport') == [0, 0, 960, 540], 'Docking changed the scene viewport')
    names = {w['name'] for w in windows.get('windows', [])}
    require('Scene Objects' in names, 'Browser missing')
    require(not names.intersection({'Properties', 'Console Log', 'Tools', 'View'}), 'Unexpected test panels')

    # Hiding dynamic objects should remove the object's controls, not just disable them.
    call('ui.click', control='dynamic')
    require(call('ui.inspect', **target).get('items') == [], 'Dynamic filter did not hide target')

    call('ui.click', control='dynamic')
    call('ui.wait', control='row', **target)

    # Several objects share this name. Compare IDs so a missing row can't go unnoticed.
    call('ui.input', control='filter', text='POKDOOR500')

    found = [i.get('objectId', -1) for i in call('ui.inspect').get('items', []) if i['control'] == 'row']
    expected = [o['objectId'] for o in objects if 'POKDOOR500' in o['name'].upper()]
    require(sorted(found) == sorted(expected), 'Text filter returned wrong rows')

    # A matching row can still be outside the visible part of the list.
    call('ui.scrollTo', control='row', **target)
    call('ui.wait', control='row', visible=True, **target)
    call('ui.hover', control='row', **target)


def browser_action(session: Session, name: str, target: dict[str, int]) -> None:
    if name == 'selected':
        session.call('ui.click', control='row', **target)
    elif name == 'cleared':
        # Selecting object 94 should clear object 95's outline even though both rows have the same label.
        session.call('ui.click', control='row', objectId=94)
        require(inspect_object(session, 94)['selected'], 'Click did not select the same-name neighbor')
    elif name in ('hidden', 'restored'):
        session.call('ui.click', control='visibility', **target)

    # Wait for the row and eye control to reflect the expected state before capturing the frame.
    session.call('ui.wait', control='row', checked=name == 'selected', **target)
    session.call('ui.wait', control='visibility', checked=name != 'hidden', **target)


def scenario(session: Session, path: Path, pin: bool, mode: str) -> dict[str, object]:
    # Both paths share an editor but save their screenshots and diagnostics separately.
    run = session.run / mode
    run.mkdir(exist_ok=True)

    # Reload even when the zone is already open so selection and visibility start clean.
    session.call('zone.load', zone='poknowledge')
    zone = session.meta['zone']

    # Read the actual zone inputs separately from the saved test baseline.
    data = Path(session.meta['nav_resources']) / f'{zone}_doors.json'
    records: list[ObjectRecord] = json.loads(data.read_bytes())

    # Only the zone archives come from the local installation. Changes to them can
    # invalidate both the screenshots and the expected collision triangle counts.
    assets = [p for p in Path(session.meta['eq']).glob(zone + '*') if p.suffix.lower() in ('.eqg', '.s3d')]
    hashes = {p.name: digest(p) for p in assets}

    # Check collision for the entire zone before changing any object's visibility.
    report = session.call('collision.stats')
    (run / 'collision.json').write_text(json.dumps(report, indent=2))
    if 'objects' not in report or 'triangles' not in report:
        raise RuntimeError('Incomplete collision.stats reply')

    objects = report['objects']

    # The visual checks use one object with an unobstructed view.
    target = dict(objectId=95)
    obj = inspect_object(session, target['objectId'])
    environment = dict(zone=zone, object=dict(objectId=obj['objectId'], name=obj['name'], type=obj['type']),
                       hashes=hashes, renderer=report['renderer'], size=[960, 540])

    # Pinning frames the object once. Replays restore the saved camera instead of
    # refocusing, which could hide a change to the object's position or bounds.
    fixture: Fixture | None = None
    if pin:
        session.call('camera.set', x=0, y=0, z=0, yaw=20, pitch=-8)
        session.call('camera.focus', **target)

        # These pixel bounds and counts were measured at 960x540 with object 95 in view.
        limits = Limits(floor=12, drift=20, object=[345, 97, 615, 440], outline=[345, 92, 620, 440],
                        selected=[1000, 2600], hidden=[50000, 68000])

    else:
        fixture = json.loads(path.read_text())
        if fixture is None:
            raise ValueError('Empty fixture')

        # Older baselines also pinned the GPU model and the client-generated object file.
        fixture['environment'].pop('device', None)
        old_hashes = fixture['environment'].get('hashes')
        if isinstance(old_hashes, dict):
            old_hashes.pop(data.name, None)

        if environment != fixture['environment']:
            raise Inconclusive('Fixture inputs or renderer changed; do not repin automatically')

        limits = fixture['limits']
        pose = fixture['camera']
        x, y, z = pose['position']
        session.call('camera.set', x=x, y=y, z=z, yaw=pose['yaw'], pitch=pose['pitch'])

    # Read back the actual projection as well as the position and viewing angles.
    camera = session.call('camera.get')
    if ('position' not in camera or 'yaw' not in camera or 'pitch' not in camera
            or 'fov' not in camera or 'near' not in camera or 'far' not in camera):
        raise RuntimeError('Incomplete camera.get reply')

    actual = Camera(position=camera['position'], yaw=camera['yaw'], pitch=camera['pitch'],
                    fov=camera['fov'], near=camera['near'], far=camera['far'])
    if fixture is not None:
        require(actual == fixture['camera'], 'Camera or projection mismatch')

    # A matching total can hide changes to individual objects, so compare both.
    summary = collision(records, objects)
    geometry = dict(
        total=report['triangles'],
        contributions=sorted([o['objectId'], o['triangles'], o['probe']] for o in objects),
    )

    if fixture is not None:
        require(geometry == fixture['geometry'], 'Per-object or total collision geometry changed')
        require(set(fixture['masks']) == {'selected', 'hidden'}, 'Missing pinned mask')

    # Both paths compare the same scene pixels, regardless of how the object was selected.
    references = {} if fixture is None else fixture['masks']
    images: dict[str, Image.Image] = {}

    if mode == 'ui':
        prepare_browser(session, objects, target)

    # The first two frames use the same scene to measure rendering noise.
    # Deselect the target before hiding it so the visibility check excludes its outline.
    for name in ('visible', 'noise', 'selected', 'cleared', 'hidden', 'restored'):
        if mode == 'ui':
            browser_action(session, name, target)
        elif name == 'selected':
            session.call('scene.select', **target)
        elif name == 'cleared':
            session.call('scene.clearSelection')
        elif name in ('hidden', 'restored'):
            session.call('scene.setVisible', **target, visible=name == 'restored')

        # Check what the renderer actually drew against what the scene reports.
        state = inspect_object(session, target['objectId'])
        images[name], frame = session.capture(f'{mode}/{name}', **target)
        require(images[name].size == (960, 540), f'{name}: wrong capture size {images[name].size}')

        if mode == 'ui':
            require(frame['showUI'], f'{name}: scene capture disabled the UI')
            require(session.call('ui.windows').get('viewport') == [0, 0, 960, 540], 'Scene viewport changed')

            # The next capture must draw the panel again without rebuilding the layout.
            if name == 'selected':
                editor, _ = session.capture('ui/selected-with-panels', includeUI=True)

                # Opening the properties pane can push the selected row below the list.
                search = session.call('ui.wait', control='filter', visible=True)
                left, top, right, bottom = search['rect']
                diff = ImageChops.difference(editor, images[name]).crop((left, top, right, bottom))
                require(diff.getbbox() is not None, 'Editor capture omitted the search box')

        if 'submitted' not in frame or 'outlined' not in frame:
            raise RuntimeError('Missing object diagnostics in render.capture reply')

        require(state['visible'] == frame['submitted'] == (name != 'hidden'), f'{name}: visibility {state} {frame}')
        require(state['selected'] == frame['outlined'] == (name == 'selected'), f'{name}: outline {state} {frame}')

    # Save a side-by-side view for review even if a pixel comparison fails.
    width, height = images['visible'].size
    proof = Image.new('RGB', (width, height))
    for i, name in enumerate(('visible', 'selected', 'hidden', 'restored')):
        proof.paste(images[name].resize((width // 2, height // 2)), (width // 2 * (i % 2), height // 2 * (i // 2)))
    proof.save(run / 'proof.png')

    metrics = compare(images, limits, run, references)

    # This copy belongs to the run. Replaying a test never replaces the baseline.
    candidate = dict(environment=environment, limits=limits, camera=actual, geometry=geometry, masks=references)
    (run / 'fixture.json').write_text(json.dumps(candidate, indent=2))

    reject_bad_data(records, objects, images, limits)
    require(hashes == {p.name: digest(p) for p in assets}, 'Zone assets changed during execution')

    return dict(collision=summary, metrics=metrics, negativeControls=4)


def main() -> int:
    parser = argparse.ArgumentParser()

    editor = parser.add_mutually_exclusive_group()
    editor.add_argument('--exe', type=Path, help='editor executable (default: MESHGEN_EXE)')
    editor.add_argument('--attach', nargs='?', const='', metavar='PID_OR_DIR', help='use a running editor')

    parser.add_argument('--fixture', type=Path, default=DEFAULT, help='override the shared scene baseline')
    parser.add_argument('--mode', choices=['scene', 'ui'], help='run one path instead of both')
    parser.add_argument('--pin', action='store_true', help='save a new baseline at an unused --fixture path')
    args = parser.parse_args()

    # Generate the shared baseline without UI interactions, then verify it through both paths.
    if args.pin and args.mode != 'scene':
        parser.error('Pin the shared baseline with --mode scene')

    if args.pin == args.fixture.exists():
        parser.error('Pin requires a new file; replay requires an existing fixture')

    # Use the same object definitions even if the client regenerates its local copy.
    if args.attach is not None:
        session = Session.attach(args.attach or None, resources=FIXTURES)
    else:
        session = Session.start(exe=args.exe, resources=FIXTURES)

    # An attached editor may have changed hands before this test started.
    initial = session.interventions
    result: dict[str, object] = {}

    try:
        try:
            # Both paths use the same window and scene projection.
            session.call('app.resize', width=960, height=540)
            require(session.call('app.status').get('windowSize') == [960, 540], 'Wrong test window size')

            # Leave the active mode in result.json if a check fails midway through a run.
            for mode in [args.mode] if args.mode else ['scene', 'ui']:
                result['mode'] = mode
                result[mode] = scenario(session, args.fixture, args.pin, mode)

            # Refresh the intervention count before disconnecting from the editor.
            session.call('app.status')
            del result['mode']
        finally:
            session.close()

        # Only publish a new baseline after the test and shutdown isolation checks
        # pass. Exclusive creation also prevents overwriting a concurrent pin.
        if args.pin:
            args.fixture.parent.mkdir(parents=True, exist_ok=True)
            with args.fixture.open('x') as f:
                f.write((session.run / 'scene/fixture.json').read_text())

        result['status'] = 'pass'
        code = 0

    except KeyboardInterrupt:
        result.update(status='interrupted')
        code = 130

    except Exception as error:
        code = 1 if isinstance(error, AssertionError) else 2 if isinstance(error, Inconclusive) else 3
        result.update(status=['pass', 'failed', 'inconclusive', 'infrastructure'][code], error=repr(error))

    result.update(
        manual=session.manual,
        paused=session.paused,
        interventions=session.interventions,
        interventionsDuringTest=session.interventions - initial,
    )

    (session.run / 'result.json').write_text(json.dumps(result, indent=2))
    print(json.dumps(result))
    return code


if __name__ == '__main__':
    sys.exit(main())
