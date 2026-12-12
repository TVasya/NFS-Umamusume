"""Ground speed of a locomotion clip from its planted foot: forward-axis speed of the lower ankle while it is
within 3 cm of its lowest point (median over the cycle). Also cycle length and foot lift.
python clip_speed.py <chara.json> <clip.json> [...]"""
import json, math, statistics, sys

def qmul(a, b):
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return (aw*bx + ax*bw + ay*bz - az*by, aw*by - ax*bz + ay*bw + az*bx, aw*bz + ax*by - ay*bx + az*bw,
            aw*bw - ax*bx - ay*by - az*bz)

def qrot(q, v):
    x, y, z, w = q
    t = (2*(y*v[2] - z*v[1]), 2*(z*v[0] - x*v[2]), 2*(x*v[1] - y*v[0]))
    return (v[0] + w*t[0] + y*t[2] - z*t[1], v[1] + w*t[1] + z*t[0] - x*t[2], v[2] + w*t[2] + x*t[1] - y*t[0])

def world(ch, clip, bone, f):
    chain, n = [], bone
    while n in ch: chain.append(n); n = ch[n]["parent"]
    pos, rot = (0, 0, 0), (0, 0, 0, 1)
    for n in reversed(chain):
        t = clip["tracks"].get(n, {})
        lp = t["pos"][f] if "pos" in t else ch[n]["pos"]
        lr = t["rot"][f] if "rot" in t else ch[n]["rot"]
        p = qrot(rot, lp); pos = (pos[0] + p[0], pos[1] + p[1], pos[2] + p[2]); rot = qmul(rot, lr)
    return pos

def measure(ch, clip):
    nf, r = clip["frames"], clip["rate"]
    v = []
    for foot in ("Ankle_L", "Ankle_R"):
        P = [world(ch, clip, foot, f) for f in range(nf)]
        lo = min(p[1] for p in P)
        v += [(P[i][2] - P[i + 1][2]) * r for i in range(nf - 1) if P[i][1] < lo + 0.03 and P[i + 1][1] < lo + 0.03]
        lift = max(p[1] for p in P) - lo
    return (statistics.median(v) if v else float("nan")), nf / r, lift, len(v)

if __name__ == "__main__":
    ch = json.load(open(sys.argv[1]))["transforms"]
    for p in sys.argv[2:]:
        c = json.load(open(p))
        s, L, lift, n = measure(ch, c)
        print(f"{p:45s} {s:5.2f} m/s  cycle {L:4.2f} s  foot lift {lift:4.2f} m  ({n} stance samples)")
