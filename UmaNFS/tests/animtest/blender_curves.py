# Writes blender_curves.inc (animtest): curves with random keys, evaluated by Blender itself.
# blender -b --factory-startup --python tests/animtest/blender_curves.py -- tests/animtest/blender_curves.inc
import bpy, random, sys
random.seed(41)
FPS, SAMPLES = 60, 41
o = bpy.data.objects.new('o', None); bpy.context.scene.collection.objects.link(o)
out = ['// made by blender_curves.py with Blender %s: do not edit' % bpy.app.version_string,
       'constexpr int kBlenderSamples = %d;' % SAMPLES,
       'struct BlenderCurve { int n; float t[9], v[9], y[%d]; };' % SAMPLES, 'static const BlenderCurve kBlenderCurves[] = {']
for c in range(24):
    n = 3 + c % 7
    f, t = 0, []
    for i in range(n): t.append(f); f += random.choice([1, 2, 3, 6, 15, 40, 120])
    v = [random.uniform(-5, 5)]
    for i in range(n - 1): v.append(v[-1] + random.choice([0, 0.01, 1, 1, 3, -1, 2]) * random.uniform(0.2, 1.5))
    if max(v) - min(v) < 1e-3: v[-1] += 1
    o['p'] = 0.0
    for a, b in zip(t, v): o['p'] = b; o.keyframe_insert('["p"]', frame=a)
    act = o.animation_data.action
    fc = (act.fcurves if hasattr(act, 'fcurves') else act.layers[0].strips[0].channelbags[0].fcurves)[0]
    for k in fc.keyframe_points: k.interpolation = 'BEZIER'; k.handle_left_type = k.handle_right_type = 'AUTO_CLAMPED'
    fc.auto_smoothing = 'CONT_ACCEL'; fc.update()
    y = [fc.evaluate(t[-1] * i / (SAMPLES - 1)) for i in range(SAMPLES)]
    fl = lambda a: '{' + ', '.join('%.8gf' % x if ('.' in '%.8g' % x or 'e' in '%.8g' % x) else '%.8g.0f' % x for x in a) + '}'
    out.append('    {%d, %s, %s, %s},' % (n, fl([x / FPS for x in t]), fl(v), fl(y)))
    o.animation_data_clear()
open(sys.argv[sys.argv.index('--') + 1], 'w', newline='\n').write('\n'.join(out + ['};', '']))
