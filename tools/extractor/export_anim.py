"""Decode a Uma (Unity, non-legacy generic) AnimationClip to per-bone TRS tracks.
python export_anim.py <clip bundle> <chara.json> <out.json>

Curve order in m_MuscleClip.m_Clip: streamed curves, then dense, then constant. Generic bindings consume them in order:
attribute 1 = position (3), 2 = rotation quaternion (4), 3 = scale (3), 4 = euler (3). Binding.path = CRC32 of the
transform path relative to the animator root, matched against the hierarchy from chara.json.
Streamed curves (event clips: homestand / homewalk) are Hermite segments stored as frames of
{float time, uint32 keyCount, keyCount x {uint32 curveIndex, float coeff[4]}}: value = ((a*t + b)*t + c)*t + d with
t = sample time - frame time (AssetStudio StreamedClip.ReadData); each curve uses its latest key at or before the time."""
import bisect, json, struct, sys, zlib
from pathlib import Path
import UnityPy

SIZE = {1: 3, 2: 4, 3: 3, 4: 3}
NAME = {1: "pos", 2: "rot", 3: "scale", 4: "euler"}


def path_table(transforms):
    def chain(n):
        out = []
        while n in transforms:
            out.append(n); n = transforms[n]["parent"]
        return out[::-1]
    table = {}
    for n in transforms:
        c = chain(n)
        for i in range(len(c)):  # every possible animator root
            p = "/".join(c[i:])
            table.setdefault(zlib.crc32(p.encode()), n)
    return table


def streamed_sampler(words, count):
    """Per-curve sorted key lists from the streamed uint32 stream; returns sample(curve, time)."""
    raw = struct.pack("<%dI" % len(words), *words)
    keys = [[] for _ in range(count)]
    o = 0
    while o + 8 <= len(raw):
        t, n = struct.unpack_from("<fI", raw, o); o += 8
        for _ in range(n):
            i, a, b, c, d = struct.unpack_from("<I4f", raw, o); o += 20
            if i < count: keys[i].append((t, a, b, c, d))
    times = [[k[0] for k in ks] for ks in keys]

    def sample(i, time):
        j = bisect.bisect_right(times[i], time + 1e-6) - 1
        if j < 0: j = 0
        t0, a, b, c, d = keys[i][j]
        x = max(time - t0, 0.0) if t0 > -1e30 else 0.0
        return ((a * x + b) * x + c) * x + d
    return sample


def main(bundle, chara, out):
    transforms = json.loads(Path(chara).read_text())["transforms"]
    names = path_table(transforms)
    env = UnityPy.load(bundle)
    clip = next(o.read() for o in env.objects if o.type.name == "AnimationClip")
    muscle = clip.m_MuscleClip
    data = muscle.m_Clip.data
    ns = data.m_StreamedClip.curveCount
    stream = streamed_sampler(list(data.m_StreamedClip.data), ns) if ns else None
    dense, const = data.m_DenseClip, list(data.m_ConstantClip.data)
    nc, arr = dense.m_CurveCount, list(dense.m_SampleArray)
    rate = dense.m_SampleRate if dense.m_FrameCount else clip.m_SampleRate
    nf = max(dense.m_FrameCount, int(round((muscle.m_StopTime - muscle.m_StartTime) * rate)) + 1)

    def curve(i, f):
        if i < ns: return stream(i, muscle.m_StartTime + f / rate)
        i -= ns
        if i < nc:
            fd = min(max(int(round((muscle.m_StartTime + f / rate - dense.m_BeginTime) * dense.m_SampleRate)), 0),
                     max(dense.m_FrameCount - 1, 0))
            return arr[fd * nc + i]
        return const[i - nc]

    tracks, ci, missing = {}, 0, 0
    for b in clip.m_ClipBindingConstant.genericBindings:
        k = SIZE.get(b.attribute, 1)
        bone = names.get(b.path)
        if bone and b.attribute in NAME:
            tracks.setdefault(bone, {})[NAME[b.attribute]] = [[curve(ci + j, f) for j in range(k)] for f in range(nf)]
        elif not bone:
            missing += 1
        ci += k
    assert ci == ns + nc + len(const), (ci, ns, nc, len(const))
    Path(out).write_text(json.dumps({"name": clip.m_Name, "rate": rate, "frames": nf, "tracks": tracks}))
    print(clip.m_Name, nf, "frames @", rate, "fps,", ns, "streamed,", len(tracks), "bones,", missing, "unmatched bindings")


if __name__ == "__main__":
    main(*sys.argv[1:4])
