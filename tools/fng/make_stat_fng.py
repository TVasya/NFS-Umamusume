"""Uma stat bars for the UG2 car select screens (session 10, Vasya's plan): an Uma car shows 5 bars SPEED / STAMINA /
POWER / GUTS / WIT with a rank letter where the stock screen shows ACCELERATION / TOP SPEED / HANDLING.

Edits a decompiled package (FEngCli JSON): the stock bar objects of BOTTOM_GROUP move into a new group STOCK_STATS
(names unchanged, the game still finds them), and a new group UMA_STATS (invisible until UmaNFS shows it) gets per
stat i = 0..4:  UMA_BACKING_i, UMA_CUR_i, UMA_HANDLE_i, UMA_END_i (cSlider parts, cloned from the ACCEL ones),
UMA_LABEL_i (text), UMA_RANK_i (text, set at runtime). UmaNFS toggles the two groups per car.

usage: python tools/fng/make_stat_fng.py in.json out.json
       (in.json from: python <Ug2Online>/tools/fng_extract.py <game>/FRONTEND/FrontB.lzc <dir>;
                      <Ug2Online>/_build/fengcli/FEngCli.exe decompile -i <dir>/UI_QRCarSelect.fng -o in.json)
Layout numbers below are the first try (one row in the stock band); tune from screenshots."""
import copy, json, sys

NAMES = ["SPEED", "STAMINA", "POWER", "GUTS", "WIT"]
STOCK = ["ACCEL", "TOP_SPEED", "HANDLING"]
PITCH, BAR_W = 115.0, 140.0     # stock: 200 apart, 256 wide; 5 bars span the stock row (Vasya 2026-11-13)
FIRST_X = 36.0 - 2 * PITCH       # centred on the stock TOP_SPEED bar (x = 36)


def fe_hash(s):
    h = 0xFFFFFFFF
    for c in s.upper():
        h = (h * 33 + ord(c)) & 0xFFFFFFFF
    return h


def main(src, dst):
    j = json.load(open(src, encoding="utf-8"))
    objs = j["Objects"]
    by_name = {}
    for o in objs:
        by_name.setdefault(o.get("Name", ""), []).append(o)
    bottom = by_name["BOTTOM_GROUP"][0]
    bid = bottom["$id"]
    kids = [o for o in objs if (o.get("Parent") or {}).get("$ref") == bid]
    stock = [o for o in kids if any(o.get("Name", "").startswith(p + "_") for p in STOCK)]
    labels = [o for o in kids if o.get("$type", "").startswith("FEngLib.Objects.Text") and
              o.get("Value") in ("ACCELERATION", "TOP SPEED", "HANDLING")]
    assert len(stock) == 12 and len(labels) == 3, (len(stock), len(labels))

    ids = iter(range(900000, 10**7))
    guid = [max(o.get("Guid", 0) for o in objs) + 1]

    def fresh(o):  # deep copy with new $ids (FEngCli JSON keeps Newtonsoft references)
        o = copy.deepcopy(o)

        def walk(v):
            if isinstance(v, dict):
                if "$id" in v:
                    v["$id"] = str(next(ids))
                for x in v.values():
                    walk(x)
            elif isinstance(v, list):
                for x in v:
                    walk(x)
        walk(o)
        return o

    def named(o, name, parent):
        o["Name"] = name
        o["NameHash"] = fe_hash(name)
        o["Guid"] = guid[0]; guid[0] += 1
        o["Parent"] = {"$ref": parent["$id"]}
        return o

    tmpl_group = next(o for o in kids if o.get("$type", "").startswith("FEngLib.Objects.Group"))

    def group(name):
        g = named(fresh(tmpl_group), name, bottom)
        g["Data"]["Position"].update(X=0.0, Y=0.0, Z=0.0)
        g["Data"]["Color"]["Alpha"] = 255
        return g

    g_stock, g_uma = group("STOCK_STATS"), group("UMA_STATS")
    for o in stock + labels:
        o["Parent"] = {"$ref": g_stock["$id"]}
    # FEng does not hide a group's children with the group: UmaNFS hides each object by name, so the 3 stock labels
    # (all named TRACK_NAME) get unique names
    for k, o in enumerate(labels):
        o["Name"] = f"STOCK_LABEL_{k}"
        o["NameHash"] = fe_hash(o["Name"])

    proto = {p: next(o for o in stock if o["Name"] == "ACCEL_" + p) for p in ("BACKING", "CUR", "HANDLE", "END_CAP")}
    bx = proto["BACKING"]["Data"]["Position"]["X"]
    scale = BAR_W / proto["BACKING"]["Data"]["Size"]["X"]
    lab = labels[0]
    lx = lab["Data"]["Position"]["X"]
    new = [g_stock, g_uma]
    for i, n in enumerate(NAMES):
        x0 = FIRST_X + i * PITCH
        for part, short in (("BACKING", "BACKING"), ("CUR", "CUR"), ("HANDLE", "HANDLE"), ("END_CAP", "END")):
            o = named(fresh(proto[part]), f"UMA_{short}_{i}", g_uma)
            p = o["Data"]["Position"]
            p["X"] = x0 + (p["X"] - bx) * scale
            if part == "BACKING":
                o["Data"]["Size"]["X"] = BAR_W
            new.append(o)
        # label: stock offset from its bar, scaled; rank on the label line, right-aligned to the track end (Vasya's mockup 2026-11-13)
        t = named(fresh(lab), f"UMA_LABEL_{i}", g_uma)
        t["Value"] = t["Label"] = n
        t["Hash"] = fe_hash(n)
        t["Data"]["Position"]["X"] = x0 + (lx - bx) * scale  # left edge at the track start, like stock
        new.append(t)
        r = named(fresh(lab), f"UMA_RANK_{i}", g_uma)
        r["Value"] = r["Label"] = "G"
        r["Hash"] = fe_hash("G")
        # the backing's visible track is (256 - 2*46)/256 of its width (transparent ends); x0 is its centre
        r["Formatting"] = "JustifyHorizontalRight"  # text format 1: right edge at X (0, "Center" in FEngLib, is left)
        r["Data"]["Position"]["X"] = x0 + BAR_W * (128 - 46) / 256 - 6  # 6 in from the track end (Vasya)
        new.append(r)

    at = objs.index(bottom) + 1
    objs[at:at] = new
    json.dump(j, open(dst, "w", encoding="utf-8"), indent=1)
    print(f"{src}: 12 bar parts + 3 labels -> STOCK_STATS, {len(new) - 2} objects in UMA_STATS")


# --- training screen (UI_ChoosePerformanceCategory): the same bars stacked vertically (Vasya 2026-11-12: row on car
# select, stack on training), cloned from the car select output, plus per bar UMA_PREV_i (a lighter fill behind the
# current one: the highlighted training's gain) and its invisible handle UMA_PHANDLE_i. A dark box UMA_PANEL behind.
STACK_X, STACK_Y, ROW = -232.0, -40.0, 34.0   # first bar's centre (FE units, screen centre 0,0), row pitch
ROW_GROUP = (-36.0, 173.0, 72.0)
# --corner (Vasya 2026-11-13, final): bottom-right of the training screen, one line per stat: label | long bar | rank
# bottom-left corner (Vasya 2026-11-13): the box's outer left edge (label_x - 18) on the top menu box's (-297: its
# 562-wide box at x 0 plus a 16-wide side strip at -289)
CORNER = dict(label_x=-279.0, bar_x=-111.0, bar_w=281.0, rank_x=11.0, y0=98.0, pitch=17.0)  # bar_w: track 180  # --row: car select's BOTTOM_GROUP position, the same bars in the same place
PREV_RGB = (235, 125, 40)   # the package screen's orange gain (Vasya 2026-11-13)


def stack(qr_out, src, dst, row=False, corner=False):
    q = json.load(open(qr_out, encoding="utf-8"))
    j = json.load(open(src, encoding="utf-8"))
    objs = j["Objects"]
    ids = iter(range(950000, 10**7))
    guid = [max(o.get("Guid", 0) for o in objs) + 1]
    # resource requests by name: reuse the package's own, add the car select ones it lacks
    qres = {r["$id"]: r for r in q["ResourceRequests"]}
    jres = {r["Name"]: r for r in j["ResourceRequests"]}

    def res_ref(ref):
        r = qres[ref["$ref"]]
        if r["Name"] not in jres:
            n = dict(r, **{"$id": str(next(ids))})
            j["ResourceRequests"].append(n)
            jres[r["Name"]] = n
        return {"$ref": jres[r["Name"]]["$id"]}

    def fresh(o):
        o = copy.deepcopy(o)

        def walk(v):
            if isinstance(v, dict):
                if "$id" in v:
                    v["$id"] = str(next(ids))
                for x in v.values():
                    walk(x)
            elif isinstance(v, list):
                for x in v:
                    walk(x)
        walk(o)
        if "ResourceRequest" in o:
            o["ResourceRequest"] = res_ref(o["ResourceRequest"])
        o["Guid"] = guid[0]; guid[0] += 1
        return o

    def rename(o, name):
        o["Name"] = name
        o["NameHash"] = fe_hash(name)
        return o

    qby = {o.get("Name"): o for o in q["Objects"]}
    g = fresh(qby["UMA_STATS"])
    g.pop("Parent", None)
    # Z as car select's BOTTOM_GROUP (72): the cloned parts have negative Z and the screen culls anything in front of 0
    g["Data"]["Position"].update(X=STACK_X, Y=STACK_Y, Z=72.0)
    if corner:
        g["Data"]["Position"].update(X=0.0, Y=0.0, Z=72.0)
        g["Name"] = "UMA_STATS"  # (kept) UmaNFS tells the layout by UMA_CORNER
    if row:  # Vasya 2026-11-13: the car select row on the training screen too (consistent; its bottom band is empty)
        g["Data"]["Position"].update(X=ROW_GROUP[0], Y=ROW_GROUP[1], Z=ROW_GROUP[2])
    new = [g]
    gref = {"$ref": g["$id"]}
    # backdrop: the screen's own rounded box (SMALLER MENU BACKING: centre box, 2 side strips, 4 corners) as
    # UMA_PANEL_0..6 (UmaNFS hides them one by one). Cloned with this package's own resource refs (a first clone went
    # through the car select resource map: wrong image, never showed; a white quad showed solid black).
    if corner:
        c = CORNER
        cx, cy = (c["label_x"] + c["rank_x"]) / 2, c["y0"] + 2 * c["pitch"] - 3
        w, h = c["rank_x"] - c["label_x"] + 4, 5 * c["pitch"] + 16
    elif row:
        cx, cy, w, h = FIRST_X + 2 * PITCH, -6.0, 4 * PITCH + BAR_W, 50.0
    else:
        cx, cy, w, h = 0.0, 2 * ROW - 6, BAR_W + 30, 5 * ROW + 20
    sm = next(o for o in objs if o.get("Name") == "SMALLER MENU BACKING")
    pieces = [o for o in objs if (o.get("Parent") or {}).get("$ref") == sm["$id"]]
    for k, o in enumerate(pieces):
        o = copy.deepcopy(o)
        for v in [o, o["Data"]] + [x for x in o["Data"].values() if isinstance(x, dict)] + o.get("Scripts", []):
            if "$id" in v:
                v["$id"] = str(next(ids))
        o["Guid"] = guid[0]; guid[0] += 1
        o["Parent"] = gref
        rename(o, f"UMA_PANEL_{k}")
        d = o["Data"]
        px, py = d["Position"]["X"], d["Position"]["Y"] + 5  # the stock box is centred at y -5
        sx = (1 if px > 0 else -1) * (w / 2 + 8)
        if d["Size"]["X"] > 100:      # centre box
            d["Position"].update(X=cx, Y=cy); d["Size"].update(X=w, Y=h)
        elif d["Size"]["Y"] > 20:     # side strip
            d["Position"].update(X=cx + sx, Y=cy); d["Size"]["Y"] = h - 32
        else:                         # corner
            d["Position"].update(X=cx + sx, Y=cy + (1 if py > 0 else -1) * (h / 2 - 8))
        d["Position"]["Z"] = 28.0     # just behind the bars' backings (27.6; the group adds 72)
        # tint: as car select's bottom band (dark, see-through; Vasya 2026-11-13). The stock grey 192 / alpha 200 drew
        # light grey here, about 2/3 of the tint, so 64 aims at the band's ~40
        d["Color"].update(Red=0, Green=0, Blue=0, Alpha=150)  # 64/170 still looked brighter (Vasya)
        new.append(o)
    if corner:
        mark = rename(fresh(qby["UMA_LABEL_0"]), "UMA_CORNER")  # an empty text: tells UmaNFS this layout
        mark["Parent"] = gref
        mark["Value"] = mark["Label"] = ""
        mark["Data"]["Color"]["Alpha"] = 0
        new.append(mark)
    for i in range(5):
        x0 = FIRST_X + i * PITCH
        parts = [qby[f"UMA_{p}_{i}"] for p in ("BACKING", "CUR", "HANDLE", "END", "LABEL", "RANK")]
        extra = [rename(copy.deepcopy(qby[f"UMA_CUR_{i}"]), f"UMA_PREV_{i}"),
                 rename(copy.deepcopy(qby[f"UMA_HANDLE_{i}"]), f"UMA_PHANDLE_{i}")]
        extra[0]["Data"]["Position"]["Z"] = (qby[f"UMA_CUR_{i}"]["Data"]["Position"]["Z"] +
                                             qby[f"UMA_BACKING_{i}"]["Data"]["Position"]["Z"]) / 2
        extra[0]["Data"]["Color"].update(Red=PREV_RGB[0], Green=PREV_RGB[1], Blue=PREV_RGB[2])
        extra[1]["Data"]["Color"]["Alpha"] = 0
        for o in parts + extra:
            o = fresh(o)
            o["Parent"] = gref
            p = o["Data"]["Position"]
            if corner:
                c, n = CORNER, o["Name"].rsplit("_", 1)[0]
                by = c["y0"] + i * c["pitch"]
                if n == "UMA_BACKING":
                    p.update(X=c["bar_x"], Y=by); o["Data"]["Size"]["X"] = c["bar_w"]
                elif n == "UMA_LABEL":
                    p.update(X=c["label_x"], Y=by - 11)
                elif n == "UMA_RANK":
                    p.update(X=c["rank_x"], Y=by - 11)
                elif n == "UMA_END":
                    p.update(X=c["bar_x"], Y=400.0)  # as on car select: off screen
                else:  # cur / handle / preview: placed by the slider, start on the bar
                    p.update(X=c["bar_x"], Y=by)
            elif not row:
                p["X"] -= x0
                p["Y"] += i * ROW
            new.append(o)
    objs[0:0] = new
    json.dump(j, open(dst, "w", encoding="utf-8"), indent=1)
    print(f"{src}: {len(new)} objects in UMA_STATS (stack)")


if __name__ == "__main__":
    if sys.argv[1] in ("--stack", "--row", "--corner"):  # --corner|--row|--stack <car select out.json> <in> <out>
        stack(*sys.argv[2:5], row=sys.argv[1] == "--row", corner=sys.argv[1] == "--corner")
    else:
        main(*sys.argv[1:3])
