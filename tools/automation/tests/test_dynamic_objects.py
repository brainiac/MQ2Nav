"""Verify collision geometry in the Plane of Knowledge and selection and visibility for door 95."""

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

# Keep the expected door types independent of the editor's classification logic.
STATIONARY = {50, 51, 52, 54, 55, 56, 57, 58, 153, 154, 155}

# Resolve the shared baseline relative to this test, not the working directory.
DEFAULT = Path(__file__).parent / 'fixtures' / 'poknowledge-95.json'


class DoorRecord(TypedDict):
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


def collision(records: list[DoorRecord], objects: list[SceneObject]) -> dict[str, int]:
    # Compare the zone's door file with the loaded scene. Counters catch duplicate
    # entries without depending on the order in which the editor lists them.
    expected = Counter((r['ID'], r['Name'], r['Type']) for r in records)
    actual = Counter((r['doorId'], r['name'], r['type']) for r in objects)
    require(expected == actual, f'Inventory mismatch: missing {expected-actual}, extra {actual-expected}')

    # Only stationary doors with collision geometry should enter the collision mesh.
    # A probe counts triangles an excluded door would have contributed.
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
        raise Inconclusive('Need both a contributing stationary and otherwise collidable excluded door')

    return dict(records=len(records), positive=controls, excluded=excluded, triangles=triangles)


def compare(images: dict[str, Image.Image], limits: Limits, run: Path | None = None,
            references: dict[str, str] | None = None) -> dict[str, Counts]:
    # Compare RGB channel deltas, ignoring the backbuffer's unused alpha channel.
    threshold = [255 if value > limits['floor'] else 0 for value in range(256)]
    metrics: dict[str, Counts] = {}

    for name in ('noise', 'selected', 'cleared', 'hidden', 'restored'):
        # Compare the hidden door with the deselected frame so removing the
        # selection outline doesn't count as part of hiding the door.
        reference = 'cleared' if name == 'hidden' else 'visible'
        diff = ImageChops.difference(images[name], images[reference])
        if run:
            diff.save(run / f'diff-{name}.png')

        # Mark a pixel white if any color channel changed by more than the noise floor.
        r, g, b = diff.split()
        mask = ImageChops.lighter(ImageChops.lighter(r, g), b).point(threshold)

        # The selection outline extends beyond the door. Count changes outside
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


def reject_bad_data(records: list[DoorRecord], objects: list[SceneObject],
                    images: dict[str, Image.Image], limits: Limits) -> None:
    # Substitute the wrong screenshot for each action to verify that the
    # comparison would fail if the editor ignored the command.
    for name, substitute in [('selected', 'visible'), ('hidden', 'visible'), ('restored', 'hidden')]:
        try:
            compare({**images, name: images[substitute]}, limits)
        except AssertionError:
            continue

        raise AssertionError(f'Checker accepted invalid {name}')

    # Simulate a single triangle leaking into the mesh from an excluded door.
    corrupted = [o.copy() for o in objects]
    next(o for o in corrupted if o['probe'])['triangles'] = 1

    try:
        collision(records, corrupted)
    except AssertionError:
        return

    raise AssertionError('Checker accepted an excluded triangle')


def inspect_door(session: Session, door_id: int) -> SceneObject:
    objects = session.call('scene.inspect', doorId=door_id).get('objects')
    if not objects or len(objects) != 1:
        raise RuntimeError(f'Expected exactly one object for door {door_id}')

    return objects[0]


def scenario(session: Session, path: Path, pin: bool) -> dict[str, object]:
    run = session.run
    zone = session.meta['zone']

    # Read the actual zone inputs separately from the saved test baseline.
    # A change to the assets can invalidate both the screenshots and triangle counts.
    data = Path(session.meta['doors']) / f'{zone}_doors.json'
    records: list[DoorRecord] = json.loads(data.read_bytes())
    assets = [p for p in Path(session.meta['eq']).glob(zone + '*') if p.suffix.lower() in ('.eqg', '.s3d')]
    hashes = {p.name: digest(p) for p in [data, *assets]}

    # Check collision for the entire zone before changing any object's visibility.
    report = session.call('collision.stats')
    (run / 'collision.json').write_text(json.dumps(report, indent=2))
    if 'objects' not in report or 'triangles' not in report:
        raise RuntimeError('Incomplete collision.stats reply')

    objects = report['objects']

    # The visual checks use one door with an unobstructed view.
    target = dict(doorId=95)
    door = inspect_door(session, target['doorId'])
    environment = dict(zone=zone, door=dict(doorId=door['doorId'], name=door['name'], type=door['type']),
                       hashes=hashes, renderer=report['renderer'], size=[960, 540])

    # Pinning frames the door once. Replays restore the saved camera instead of
    # refocusing, which could hide a change to the door's position or bounds.
    fixture: Fixture | None = None
    if pin:
        session.call('camera.set', x=0, y=0, z=0, yaw=20, pitch=-8)
        session.call('camera.focus', **target)

        # These pixel bounds and counts were measured at 960x540 with door 95 in view.
        limits = Limits(floor=12, drift=20, object=[345, 97, 615, 440], outline=[345, 92, 620, 440],
                        selected=[1000, 2600], hidden=[50000, 68000])
    else:
        fixture = json.loads(path.read_text())
        if fixture is None:
            raise ValueError('Empty fixture')

        # Older local fixtures recorded the GPU model. Only the rendering API needs to match.
        fixture['environment'].pop('device', None)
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

    # A matching total can hide changes to individual doors, so compare both.
    summary = collision(records, objects)
    geometry = dict(total=report['triangles'], contributions=sorted([o['doorId'], o['triangles'], o['probe']] for o in objects))
    if fixture is not None:
        require(geometry == fixture['geometry'], 'Per-door or total collision geometry changed')
        require(set(fixture['masks']) == {'selected', 'hidden'}, 'Missing pinned mask')

    # The first two frames use the same scene to measure rendering noise.
    # Clear selection before hiding the door, then restore it to the initial state.
    references = {} if fixture is None else fixture['masks']
    images: dict[str, Image.Image] = {}
    for name in ('visible', 'noise', 'selected', 'cleared', 'hidden', 'restored'):
        if name == 'selected':
            session.call('scene.select', **target)
        elif name == 'cleared':
            session.call('scene.clearSelection')
        elif name in ('hidden', 'restored'):
            session.call('scene.setVisible', **target, visible=name == 'restored')

        # Check what the renderer actually drew against what the scene reports.
        state = inspect_door(session, target['doorId'])
        images[name], frame = session.capture(name, **target)
        if 'submitted' not in frame or 'outlined' not in frame:
            raise RuntimeError('Missing door diagnostics in render.capture reply')

        require(state['visible'] == frame['submitted'] == (name != 'hidden'), f'{name}: visibility {state} {frame}')
        require(state['selected'] == frame['outlined'] == (name == 'selected'), f'{name}: outline {state} {frame}')

    # Save a side-by-side view for review even if a pixel comparison fails.
    proof = Image.new('RGB', (960, 540))
    for i, name in enumerate(('visible', 'selected', 'hidden', 'restored')):
        proof.paste(images[name].resize((480, 270)), (480 * (i % 2), 270 * (i // 2)))
    proof.save(run / 'proof.png')

    metrics = compare(images, limits, run, references)

    # This copy belongs to the run. Replaying a test never replaces the baseline.
    candidate = dict(environment=environment, limits=limits, camera=actual, geometry=geometry, masks=references)
    (run / 'fixture.json').write_text(json.dumps(candidate, indent=2))

    reject_bad_data(records, objects, images, limits)
    require(hashes == {p.name: digest(p) for p in [data, *assets]}, 'Input changed during execution')

    return dict(collision=summary, metrics=metrics, negativeControls=4)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('--exe', type=Path, help='editor executable (default: MESHGEN_EXE)')
    parser.add_argument('--fixture', type=Path, default=DEFAULT, help='baseline path (default: %(default)s)')
    parser.add_argument('--pin', action='store_true', help='save a new baseline at an unused --fixture path')
    args = parser.parse_args()

    if args.pin == args.fixture.exists():
        parser.error('Pin requires a new file; replay requires an existing fixture')

    session = Session.start('poknowledge', exe=args.exe)
    result: dict[str, object] = {}
    try:
        try:
            result = scenario(session, args.fixture, args.pin)
        finally:
            session.close()

        # Only publish a new baseline after the test and shutdown isolation checks
        # pass. Exclusive creation also prevents overwriting a concurrent pin.
        if args.pin:
            args.fixture.parent.mkdir(parents=True, exist_ok=True)
            with args.fixture.open('x') as f:
                f.write((session.run / 'fixture.json').read_text())

        result['status'] = 'pass'
        code = 0
    except Exception as error:
        code = 1 if isinstance(error, AssertionError) else 2 if isinstance(error, Inconclusive) else 3
        result.update(status=['pass', 'failed', 'inconclusive', 'infrastructure'][code], error=repr(error))

    (session.run / 'result.json').write_text(json.dumps(result, indent=2))
    print(json.dumps(result))
    return code


if __name__ == '__main__':
    sys.exit(main())
