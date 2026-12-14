#!/usr/bin/env python3
"""Copies the objects files (scenes) of a directory and gives every spot light a random cone size, strength and color,
so the learner can learn the spot lights (the light training): usage
    lightscenes.py <source camera_objects directory> <target camera_objects directory>
The cubes, balls, cylinders, cones, cars, people, the place and the direction of every spot light and the ambient light
stay the same. Of every spot light:
- the outer angle (no light outside it) is OUTER_ANGLE degrees from its direction and the inner angle (full light
  inside it) INNER_RATE times the outer angle,
- the strength is STRENGTH (1.0 is the light of the earlier scenes),
- the color is white (WHITE_SHARE of the lights) or a random hue with the saturation SATURATION, the largest of r/g/b
  is the strength.
The random values come from the name of the file, so the same file always gets the same lights. Existing target files
are not written again."""
import colorsys, hashlib, os, random, sys

OUTER_ANGLE = (15.0, 60.0)
INNER_RATE = (0.5, 0.9)
STRENGTH = (0.5, 1.5)
WHITE_SHARE = 0.5
SATURATION = (0.15, 0.6)
KEY = 'SpotLight='


def new_light(values, rng):
    """values of a SpotLight line (x/y/z/directionX/directionY/directionZ/innerAngle/outerAngle/r/g/b) with the new
    cone, strength and color"""
    outer = rng.uniform(*OUTER_ANGLE)
    inner = outer*rng.uniform(*INNER_RATE)
    strength = rng.uniform(*STRENGTH)
    if rng.random() < WHITE_SHARE:
        color = (1.0, 1.0, 1.0)
    else:
        color = colorsys.hsv_to_rgb(rng.random(), rng.uniform(*SATURATION), 1.0)
    return values[:6] + ['%.1f' % inner, '%.1f' % outer] + ['%.3f' % (c*strength) for c in color]


def copy_scene(source, target):
    name = os.path.basename(source)
    rng = random.Random(int.from_bytes(hashlib.sha256(name.encode()).digest()[:8], 'little'))
    lines = []
    lights = 0
    for line in open(source):
        if line.startswith(KEY):
            values = line.strip()[len(KEY):].split('/')
            if len(values) != 11:
                raise ValueError('%s: SpotLight needs 11 values: %s' % (source, line.strip()))
            line = KEY + '/'.join(new_light(values, rng)) + '\n'
            lights += 1
        lines.append(line)
    temporary = target + '.tmp'
    with open(temporary, 'w') as f:
        f.writelines(lines)
    os.replace(temporary, target)
    return lights


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    source, target = sys.argv[1], sys.argv[2]
    if os.path.realpath(source) == os.path.realpath(target):
        print('The target directory must not be the source directory')
        return 1
    os.makedirs(target, exist_ok=True)
    names = sorted(n for n in os.listdir(source) if n.endswith('.dat'))
    written = skipped = lights = 0
    for name in names:
        destination = os.path.join(target, name)
        if os.path.exists(destination):
            skipped += 1
            continue
        lights += copy_scene(os.path.join(source, name), destination)
        written += 1
    print('%d scenes written (%d spot lights), %d existed already' % (written, lights, skipped))
    return 0


if __name__ == '__main__':
    sys.exit(main())
