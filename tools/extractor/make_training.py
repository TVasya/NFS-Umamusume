"""Training data per Uma from the game's master.mdb (Phase 4, docs/PLAN.md step 3; re/uma/TRAINING.md).

Usage: python make_training.py [chara_id ...]   (no ids: every Uma with built outfits in assets\\chara_<id>_*)
Writes assets\\training\\<chara_id>.ini:
  [Uma]       card (her first card, card_data), rarity (its default_rarity)
  [Start]     speed stamina power guts wit: starting stats (card_rarity_data at that rarity)
  [Growth]    the same five, percent bonus on gains (card_data talent_*)
  [Cap]       the same five, max stat (card_rarity_data max_*)
  [Speed] [Stamina] [Power] [Guts] [Wit]: one key per facility level, LvN=speed stamina power guts wit sp energy
              (URA Finale, success). Lv1 and Lv5 from single_mode_training_effect; Lv2-4 are OURS: linear between
              them, rounded (the game does not store them).
  [Facility]  trainings per level up = 4 (TRAINING.md 2)
"""
import sqlite3
import sys
from pathlib import Path

import uma_meta as U

ROOT = Path(__file__).resolve().parents[2]
MASTER = U.GAME / "master" / "master.mdb"
import paths  # noqa: E402
OUT = paths.ASSETS / "training"
STATS = ("speed", "stamina", "power", "guts", "wit")
TARGET = {1: 0, 2: 1, 3: 2, 4: 3, 5: 4, 30: 5, 10: 6}  # target_type -> column (stats, skill pts, energy)
FACILITY = {"Speed": 101, "Stamina": 105, "Power": 102, "Guts": 103, "Wit": 106}  # Lv1 command ids
SCENARIO = 1  # URA Finale


def effect(m, command):
    row = [0] * 7
    for t, v in m.execute("select target_type, effect_value from single_mode_training_effect where command_id=? "
                          "and scenario_id=? and result_state=2", (command, SCENARIO)):
        if t in TARGET:
            row[TARGET[t]] += v
    return row


def lv5_command(m, lv1):
    # the Lv5 effect is stored under its own command (601..605, base_command_id = the Lv1 id)
    r = m.execute("select command_id from single_mode_training where base_command_id=? and command_level=5 "
                  "and command_id >= 600", (lv1,)).fetchone()
    return r[0] if r else None


def make(m, chara):
    card = m.execute("select id, default_rarity, talent_speed, talent_stamina, talent_pow, talent_guts, talent_wiz "
                     "from card_data where chara_id=? order by id limit 1", (chara,)).fetchone()
    note = ""
    if card:
        cid, rarity, *growth = card
        r = m.execute("select speed, stamina, pow, guts, wiz, max_speed, max_stamina, max_pow, max_guts, max_wiz "
                      "from card_rarity_data where card_id=? and rarity=?", (cid, rarity)).fetchone()
        if not r:
            return f"{chara}: no rarity {rarity} row for card {cid}"
    else:  # NPC Umas (Happy Meek etc.) have no card: OURS = mean start of every card at its default rarity, no growth
        cid, rarity, growth = 0, 0, [0] * 5
        r = m.execute("select avg(r.speed), avg(r.stamina), avg(r.pow), avg(r.guts), avg(r.wiz), 1200, 1200, 1200, "
                      "1200, 1200 from card_data c join card_rarity_data r on r.card_id = c.id and "
                      "r.rarity = c.default_rarity").fetchone()
        r = [round(x) for x in r]
        note = " (no card: mean start, ours)"
    lines = ["; made by tools/extractor/make_training.py from master.mdb", "[Uma]", f"card={cid}",
             f"rarity={rarity}", "", "[Start]"]
    lines += [f"{s}={v}" for s, v in zip(STATS, r[:5])] + ["", "[Growth]"]
    lines += [f"{s}={v}" for s, v in zip(STATS, growth)] + ["", "[Cap]"]
    lines += [f"{s}={v}" for s, v in zip(STATS, r[5:])] + ["", "[Facility]", "trainings_per_level=4"]
    for name, lv1 in FACILITY.items():
        a = effect(m, lv1)
        c5 = lv5_command(m, lv1)
        b = effect(m, c5) if c5 else a
        lines += ["", f"[{name}]", "; speed stamina power guts wit sp energy; Lv2-4 interpolated (ours)"]
        for lv in range(1, 6):
            k = (lv - 1) / 4
            lines.append(f"Lv{lv}=" + " ".join(str(round(x + (y - x) * k)) for x, y in zip(a, b)))
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / f"{chara}.ini").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return f"{chara}: card {cid} rarity {rarity} start {list(r[:5])} growth {growth}{note}"


def main():
    ids = [int(a) for a in sys.argv[1:]]
    if not ids:
        ids = sorted({int(d.name.split("_")[1]) for d in paths.ASSETS.glob("chara_*_*")
                      if d.name.split("_")[1].isdigit() and (d / "pack").is_dir()})
        ids = [i for i in ids if i < 9000]
    m = sqlite3.connect(f"file:{MASTER}?mode=ro", uri=True)
    for c in ids:
        print(make(m, c))


if __name__ == "__main__":
    main()
