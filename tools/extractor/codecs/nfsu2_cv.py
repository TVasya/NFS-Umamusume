"""
nfsu2_cv.py — NFS Underground 2 collision (CV) block handling.

The CV block (chunk 0x80034020) sits after the SOLID_LIST and holds a set of
"collision clouds" (body + wheels): for a car with XNAME it's <XNAME>_CV plus
<XNAME>_W01_CV .. _W04_CV. Each cloud is a triple of chunks. FULLY REVERSED
(2026-07-04, verified against all 141 clouds of the 44 vanilla cars):

  0x00039200  name chunk (88 bytes after 0x10-align pad):
      +0 u32 3, +4 u32 3, +8..15 runtime pointer slots (uninit garbage in
      vanilla; write 0), +16 u32 1, +20 count(u32), +24 bin_hash(name),
      +28 name[32], +60 u16 = adjacency-list length in u16s (== sum of all A),
      +62..87 uninit/zero.
  0x00039201  vertex chunk: count x 48-byte records (NO header):
      +0 u32 3, +4 u32 3,
      +8  u16 A = neighbor count (0 for interior points),
      +10 u16 B = offset (in u16s) of this point's neighbor run in the end
                  chunk's index list,
      +12 u32 = point index (0 when A == 0),
      +16 float x,y,z, +28 u32 0,
      +32..47 runtime pointer slots (uninit garbage in vanilla; write 0).
  0x00039202  end chunk: [0x11 pad to 0x10 by ABSOLUTE offset] then the
      adjacency index list: concatenated u16 neighbor runs. The graph is the
      edge graph of the TRIANGULATED convex hull of the points (E == 3V-6 on
      every vanilla cloud; symmetric; hull points only — interior points get
      A=0). Any valid hull triangulation works (used for support-point hill
      climbing); which flat-face diagonals are chosen is irrelevant.

Two workflows: donor-based (edit only xyz, preserve every other byte, rehash
names — the original CollisionX approach) and FROM-SCRATCH generation
(`build_cloud_payloads`) via the pure-python quickhull below.
"""

import struct

from nfsu2_geom import bin_hash, Chunk, is_container

CV_LIST = 0x80034020
CV_NAME = 0x00039200
CV_VERTS = 0x00039201
CV_END = 0x00039202

_NAME_FIELD = 32          # width of the name string field, from +28
_REC_STRIDE = 48
_REC_DATA_OFF = 16        # first record starts here in the vertex chunk


def _name_pad(data: bytes) -> int:
    """Leading 0x11 bytes (0x10-alignment padding inside the name chunk)."""
    p = 0
    while p < len(data) and data[p] == 0x11:
        p += 1
    return p


class CVCloud:
    def __init__(self, name_chunk: Chunk, verts_chunk: Chunk, end_chunk: Chunk):
        self.name_chunk = name_chunk
        self.verts_chunk = verts_chunk
        self.end_chunk = end_chunk

    # --- name ---------------------------------------------------------------
    @property
    def _p(self):
        return _name_pad(self.name_chunk.data)

    @property
    def count(self) -> int:
        return struct.unpack_from("<I", self.name_chunk.data, self._p + 20)[0]

    @property
    def name(self) -> str:
        d, p = self.name_chunk.data, self._p
        return d[p + 28:p + 28 + _NAME_FIELD].split(b"\x00", 1)[0].decode(
            "ascii", "replace")

    def set_name(self, new_name: str):
        d = bytearray(self.name_chunk.data)
        p = self._p
        struct.pack_into("<I", d, p + 24, bin_hash(new_name) & 0xFFFFFFFF)
        nb = new_name.encode("ascii", "replace")[:_NAME_FIELD - 1]
        d[p + 28:p + 28 + _NAME_FIELD] = nb + b"\x00" * (_NAME_FIELD - len(nb))
        self.name_chunk.data = bytes(d)

    def retarget(self, old_xname: str, new_xname: str):
        """Replace the XNAME prefix (e.g. 350Z_W02_CV -> MYCAR_W02_CV)."""
        nm = self.name
        if old_xname and nm.startswith(old_xname):
            self.set_name(new_xname + nm[len(old_xname):])

    # --- positions ----------------------------------------------------------
    @property
    def positions(self):
        d = self.verts_chunk.data
        return [struct.unpack_from("<3f", d, _REC_DATA_OFF + k * _REC_STRIDE)
                for k in range(self.count)]

    def set_positions(self, positions):
        d = bytearray(self.verts_chunk.data)
        n = self.count
        if len(positions) != n:
            raise ValueError(
                f"cloud '{self.name}' has {n} collision points, got {len(positions)}")
        for k, (x, y, z) in enumerate(positions):
            struct.pack_into("<3f", d, _REC_DATA_OFF + k * _REC_STRIDE, x, y, z)
        self.verts_chunk.data = bytes(d)


def parse_cv_clouds(cv_chunk: Chunk):
    """Group a CV list chunk's children (name, verts, end triples) into clouds."""
    kids = [c for c in cv_chunk.children]
    clouds = []
    i = 0
    while i + 2 < len(kids) + 1 and i + 2 <= len(kids):
        # expect name, verts, end in order
        if (kids[i].id == CV_NAME and kids[i + 1].id == CV_VERTS
                and kids[i + 2].id == CV_END):
            clouds.append(CVCloud(kids[i], kids[i + 1], kids[i + 2]))
            i += 3
        else:
            i += 1
    return clouds


def find_cv_chunk(chunks):
    """Return the 0x80034020 CV chunk from a parsed chunk list, or None."""
    for c in chunks:
        if c.id == CV_LIST:
            return c
    return None


def cv_xname(clouds):
    """Guess the donor XNAME from a cloud name '<xname>_CV'."""
    for cl in clouds:
        nm = cl.name
        i = nm.rfind("_CV")
        if i > 0:
            base = nm[:i]
            # strip a trailing _W0n wheel suffix
            j = base.rfind("_W")
            if j > 0 and base[j + 2:].isdigit():
                base = base[:j]
            return base
    return ""


# ---------------------------------------------------------------------------
# From-scratch CV generation: triangulated convex hull -> adjacency -> chunks
# ---------------------------------------------------------------------------
def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _normalize(points, jog):
    """Map points into a unit box and add a deterministic scale-relative
    joggle. Coplanar car-panel points need a joggle LARGER than the float32
    noise in the coordinates; at raw car scale (±2 m) 1e-6 is only a few ULPs
    and the incremental hull goes non-manifold. Normalizing first makes the
    joggle unambiguous and the hull robust. Used only to derive connectivity —
    the STORED positions stay the originals."""
    mn = [min(p[k] for p in points) for k in range(3)]
    mx = [max(p[k] for p in points) for k in range(3)]
    scale = max(mx[k] - mn[k] for k in range(3)) or 1.0
    P = []
    for i, p in enumerate(points):
        h = (i * 2654435761) & 0xFFFFFF
        j = [(((h >> (8 * k)) & 0xFF) / 255.0 - 0.5) * jog for k in range(3)]
        P.append(tuple((p[k] - mn[k]) / scale + j[k] for k in range(3)))
    return P


def quickhull_triangles(points, jog=1e-4, tol=0.0):
    """Triangulated 3D convex hull (incremental algorithm). Returns triangle
    index triples into `points`. Output is a proper closed manifold surface
    (E == 3V-6). O(n^2)-ish — fine for the small clouds CV uses.

    `tol` (in normalized 0..1 units) absorbs points that protrude LESS than tol
    beyond the current hull, so they never become vertices. This is essential
    for collision clouds built from LOD meshes: crude wheel-box vertices barely
    stick out past the body and, if promoted to hull vertices, make near-flat
    corners / sliver faces whose ill-defined normals crash the game's collision
    math. tol=0 is the exact hull."""
    n = len(points)
    if n < 4:
        raise ValueError(f"need at least 4 collision points for a hull, got {n}")
    P = _normalize(points, jog)

    def normal(a, b, c):
        return _cross(_sub(P[b], P[a]), _sub(P[c], P[a]))

    # initial tetrahedron: extreme-x pair, farthest from their line, then plane
    i0 = min(range(n), key=lambda i: P[i][0])
    i1 = max(range(n), key=lambda i: P[i][0])
    d01 = _sub(P[i1], P[i0])
    rest = [i for i in range(n) if i not in (i0, i1)]
    i2 = max(rest, key=lambda i: sum(
        v * v for v in _cross(d01, _sub(P[i], P[i0]))))
    nrm = normal(i0, i1, i2)
    rest = [i for i in rest if i != i2]
    i3 = max(rest, key=lambda i: abs(_dot(nrm, _sub(P[i], P[i0]))))
    if abs(_dot(nrm, _sub(P[i3], P[i0]))) < 1e-9:
        raise ValueError("degenerate (flat) point set — collision points must "
                         "span a 3D volume")

    centroid = tuple(sum(P[i][k] for i in (i0, i1, i2, i3)) / 4.0
                     for k in range(3))

    def oriented(a, b, c):
        """Wind the triangle so its normal points away from the interior."""
        if _dot(normal(a, b, c), _sub(centroid, P[a])) > 0:
            return (a, c, b)
        return (a, b, c)

    faces = [oriented(i0, i1, i2), oriented(i0, i1, i3),
             oriented(i0, i2, i3), oriented(i1, i2, i3)]

    def protrusion(p, f):
        no = normal(*f)
        L = (no[0] ** 2 + no[1] ** 2 + no[2] ** 2) ** 0.5
        return _dot(no, _sub(P[p], P[f[0]])) / L if L > 1e-12 else 0.0

    for p in range(n):
        if p in (i0, i1, i2, i3):
            continue
        # absorb points that barely protrude (within tol of the current hull)
        if tol > 0.0 and max((protrusion(p, f) for f in faces), default=0.0) <= tol:
            continue
        vis = [f for f in faces
               if _dot(normal(*f), _sub(P[p], P[f[0]])) > 0]
        if not vis:
            continue                                  # interior point
        vis_set = set(vis)
        vis_edges = set()
        for a, b, c in vis:
            vis_edges |= {(a, b), (b, c), (c, a)}
        # horizon = directed edges whose reverse belongs to a non-visible face
        horizon = [(a, b) for (a, b) in vis_edges if (b, a) not in vis_edges]
        faces = [f for f in faces if f not in vis_set]
        for a, b in horizon:
            faces.append(oriented(a, b, p))
    return faces


# Max neighbours the game stores per collision point. Vanilla peaks at 15
# across all 141 clouds; treat that as the hard ceiling (a denser hull that
# exceeds it is rejected rather than risking the collision loader).
CV_MAX_DEGREE = 15

# A hull vertex is "well-formed" if its incident faces span at least this much
# normal spread (1 - cos(angle)). Near-flat vertices below this crash the game
# (measured: crash clouds had a vertex at 0.0039, safe clouds >= 0.0097). The
# hull tolerance auto-rises aiming to clear this target.
CV_MIN_VERTEX_SPREAD = 0.01
# Hard reject floor: if even max tolerance can't get every vertex above this,
# the cloud is too flat/degenerate to make safe collision (below the observed
# crash level 0.0039, with margin). 140/141 vanilla clouds clear the target;
# only one pathological widebody regen falls here.
CV_REJECT_VERTEX_SPREAD = 0.006
# Tolerances tried, smallest first (normalized 0..1 units = fraction of size).
_CV_TOLS = (0.0, 0.01, 0.02, 0.03, 0.04, 0.05, 0.07)


def _min_vertex_spread(points, tris):
    """Smallest normal-cone spread over hull vertices — see CV_MIN_VERTEX_SPREAD.
    Returns inf for a hull with no vertices."""
    fn = []
    for a, b, c in tris:
        n = _cross(_sub(points[b], points[a]), _sub(points[c], points[a]))
        L = (n[0] ** 2 + n[1] ** 2 + n[2] ** 2) ** 0.5 or 1.0
        fn.append((n[0] / L, n[1] / L, n[2] / L))
    incident = {}
    for ti, (a, b, c) in enumerate(tris):
        for v in (a, b, c):
            incident.setdefault(v, []).append(fn[ti])
    worst = float("inf")
    for ns in incident.values():
        spread = max((1.0 - _dot(a, b)) for a in ns for b in ns)
        worst = min(worst, spread)
    return worst

# Vanilla collision points never sit closer than ~0.125 to each other (the
# clouds are hand-simplified, NOT raw mesh vertices). Points closer than this
# make near-degenerate sliver hull triangles; the game's collision math then
# divides by a ~0 edge length and blows up (inf/NaN -> bad index -> crash). So
# raw mesh vertices MUST be thinned to at least this spacing before hulling.
CV_MIN_SPACING = 0.12


def merge_close_points(points, min_sep=CV_MIN_SPACING):
    """Greedily drop points closer than `min_sep` to an already-kept point,
    so a dense mesh becomes a sparse, vanilla-like collision cloud. Preserves
    order; always keeps the first point. O(n*kept) — fine for these sizes."""
    kept = []
    ms2 = min_sep * min_sep
    for p in points:
        ok = True
        for q in kept:
            dx, dy, dz = p[0] - q[0], p[1] - q[1], p[2] - q[2]
            if dx * dx + dy * dy + dz * dz < ms2:
                ok = False
                break
        if ok:
            kept.append(p)
    return kept


def _robust_hull(points):
    """Triangulate the hull, auto-raising the absorb tolerance until every
    vertex is well-formed (no near-flat corners / slivers that crash the game).
    Returns (triangles, tol_used)."""
    tris = None
    for tol in _CV_TOLS:
        tris = quickhull_triangles(points, tol=tol)
        if _min_vertex_spread(points, tris) >= CV_MIN_VERTEX_SPREAD:
            return tris, tol
    return tris, _CV_TOLS[-1]      # best effort; caller's guards still apply


def hull_adjacency(points):
    """{point index -> neighbor list} — edge graph of the triangulated hull.
    Points not on the hull are absent (they become A=0 interior records). The
    absorb tolerance auto-rises to avoid near-flat vertices (game crash). Raises
    if the hull is too flat to clean, or comes out non-manifold."""
    tris, _tol = _robust_hull(points)
    if _min_vertex_spread(points, tris) < CV_REJECT_VERTEX_SPREAD:
        raise ValueError(
            "this shape can't make safe collision — it has a nearly-flat "
            "spot (e.g. thin panels or crude wheel boxes sticking out just a "
            "little). Use a rounder, low-poly collision mesh (box/capsule).")
    edge_faces = {}
    adj = {}
    for a, b, c in tris:
        for i, j in ((a, b), (b, c), (c, a)):
            edge_faces[(min(i, j), max(i, j))] = \
                edge_faces.get((min(i, j), max(i, j)), 0) + 1
            adj.setdefault(i, [])
            adj.setdefault(j, [])
            if j not in adj[i]:
                adj[i].append(j)
            if i not in adj[j]:
                adj[j].append(i)
    V, E, F = len(adj), len(edge_faces), len(tris)
    if any(c != 2 for c in edge_faces.values()) or V - E + F != 2:
        raise ValueError(
            "could not build a clean collision hull from these points "
            "(they are too degenerate — likely many coplanar or near-"
            "duplicate vertices). Use a simpler, more rounded collision "
            "mesh (a low-poly box/capsule works best).")
    return adj


def build_cloud_payloads(name: str, positions):
    """Compile one CV cloud FROM SCRATCH: -> (name_body, verts_body, end_body)
    payload bytes WITHOUT the leading 0x10-alignment pads (the assembler adds
    those from the absolute output position). Runtime pointer slots are zeroed
    (vanilla ships uninitialized heap garbage there; the game rewrites them).
    Raises ValueError if any hull point would exceed CV_MAX_DEGREE neighbours
    (denser than any vanilla cloud), or if two points sit too close relative to
    the cloud's size (sliver hull triangles blow up the game's collision math —
    the observed cause of the null-deref crash)."""
    # reject near-coincident points relative to overall size (scale-independent:
    # works for a 4 m car and a 0.3 m prop alike). Vanilla spacing is >=~3% of
    # span; a pair below 1.5% of span makes sliver faces that crash the game
    # (the observed crash was at 0.54%). Auto-merge keeps points >=3% apart, so
    # normal clouds clear this comfortably.
    span = max((max(p[a] for p in positions) - min(p[a] for p in positions)
                for a in range(3)), default=0.0)
    floor2 = (0.015 * span) ** 2
    for i in range(len(positions)):
        for j in range(i + 1, len(positions)):
            dx = positions[i][0] - positions[j][0]
            dy = positions[i][1] - positions[j][1]
            dz = positions[i][2] - positions[j][2]
            if dx * dx + dy * dy + dz * dz < floor2:
                raise ValueError(
                    "two collision points are almost coincident — this makes "
                    "sliver hull faces that crash the game. Increase 'Min point "
                    "spacing' when generating, or move the points apart.")

    adj = hull_adjacency(positions)
    worst = max((len(v) for v in adj.values()), default=0)
    if worst > CV_MAX_DEGREE:
        raise ValueError(
            f"collision hull too dense: a point has {worst} neighbours "
            f"(max {CV_MAX_DEGREE}). Use fewer / more evenly-spread points — "
            f"vanilla clouds use ~40-60 points on a simple convex shape.")
    nlist = []
    verts = bytearray()
    for k, pos in enumerate(positions):
        nb = adj.get(k, ())
        a_cnt, b_off = len(nb), (len(nlist) if nb else 0)
        verts += struct.pack("<IIHHI3fI", 3, 3, a_cnt, b_off,
                             k if nb else 0,
                             pos[0], pos[1], pos[2], 0)
        verts += b"\x00" * 16                       # runtime pointer slots
        nlist.extend(nb)

    nm = name.encode("ascii", "replace")[:_NAME_FIELD - 1]
    name_body = (struct.pack("<II8xI", 3, 3, 1)
                 + struct.pack("<II", len(positions), bin_hash(name))
                 + nm + b"\x00" * (_NAME_FIELD - len(nm))
                 + struct.pack("<H", len(nlist)) + b"\x00" * 26)
    end_body = struct.pack(f"<{len(nlist)}H", *nlist)
    return bytes(name_body), bytes(verts), end_body


def assemble_cv_block(cloud_chunks, base_offset=0):
    """Serialize clouds into one 0x80034020 CV block, inserting 0x11 pads so
    every chunk body lands 0x10-aligned by ABSOLUTE file position.
    `cloud_chunks` = list of (name_body, verts_body, end_body) payloads
    (pad-free, e.g. from build_cloud_payloads). `base_offset` = the absolute
    file offset where this block will be placed (the writer 0x80-aligns CV
    blocks, so the default 0 has the correct phase)."""
    out = bytearray(8)                              # CV_LIST header placeholder
    for name_body, verts_body, end_body in cloud_chunks:
        for cid, body in ((CV_NAME, name_body), (CV_VERTS, verts_body),
                          (CV_END, end_body)):
            body_abs = base_offset + len(out) + 8
            pad = (0x10 - body_abs % 0x10) % 0x10
            out += struct.pack("<II", cid, pad + len(body))
            out += b"\x11" * pad + body
    struct.pack_into("<II", out, 0, CV_LIST, len(out) - 8)
    return bytes(out)
