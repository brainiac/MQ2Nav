"""Check Guild Hall lighting and water animation using the configured zone resources.

Compare before.png and after.png across a one-second clock step. The pool
should animate while the main hall stays still and within its expected
brightness range. Check the blue level in pool.png for overlit water.
"""

from PIL import ImageChops, ImageStat
from meshgen import Session


if __name__ == '__main__':
    session = Session.start('guildhall')
    try:
        # Both crop rectangles use pixel coordinates from this camera at 960x540.
        session.call('app.resize', width=960, height=540)
        session.call('camera.set', x=267.69, y=277.53, z=195.27, yaw=-45, pitch=45)
        before, _ = session.capture('before')

        # Automation freezes world time between commands. Step it without moving the camera.
        session.call('clock.advance', milliseconds=1000)
        after, _ = session.capture('after')
        assert before.size == after.size == (960, 540)

        # The main hall averages about 27 on a 0–255 scale with vertex tints enabled.
        # Allow lighting variation but catch a black or washed-out scene.
        hall = (320, 130, 500, 300)
        luminance = ImageStat.Stat(before.crop(hall).convert('L')).mean[0]
        assert 15 < luminance < 55, f'Unexpected hall brightness: {luminance}'

        # Ignore differences below three gray levels in the pool. Require more than
        # 50 changed pixels so a few noisy pixels cannot pass as animated water.
        diff = ImageChops.difference(before, after).convert('L')
        pool = diff.crop((215, 175, 270, 210))
        assert sum(pool.histogram()[3:]) > 50, 'Pool did not animate'

        # Camera movement would change the pool too, so check a stationary area.
        assert not diff.crop(hall).getbbox(), 'Main hall moved'

        # The pool has baked lighting and no environment texture. Adding sky light
        # unconditionally used to clip the blue channel across much of the surface.
        session.call('camera.set', x=-117.76, y=14, z=77, yaw=0, pitch=54)
        closeup, _ = session.capture('pool')
        water = closeup.crop((320, 230, 640, 450))
        blue = ImageStat.Stat(water).mean[2]
        assert 100 < blue < 220, f'Unexpected pool blue level: {blue}'

    finally:
        session.close()
