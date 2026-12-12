# Umamusume Career training: mechanics for the NFS Performance shop mod

Scope: Career mode, URA Finale scenario (scenario_id 1 in the DB). Tags: [verified 2+] = confirmed by 2+ independent sources (DB counts as one source); [single] = one source; [unknown] = not found.
Research limits: gametora.com training/guide pages returned 404/403 for the fetcher, wikiwiki.jp was not reachable, altema/prydwen returned 403. No GitHub simulator source was readable (only web calculators surfaced: everycalculators.com, umaracesimulator-blog.pages.dev; they are approximations). umamusu.wiki Career Mode / Mechanics pages carry little training data.
DB = `K:\Steam\steamapps\common\UmamusumePrettyDerby\UmamusumePrettyDerby_Data\Persistent\master\master.mdb`, opened read-only.

Source short names:
- UG = https://uma.guide/guides/career-mechanics
- UGB = https://uma.guide/guides/beginners-tutorial
- GT = https://gametora.com/umamusume/ura-finals
- UW1 = https://umamusu.wiki/Game:Career_Mode
- UW2 = https://umamusu.wiki/Game:Mechanics
- DB = master.mdb table named

## 1. Training types and gains (URA, facility level 1)

DB `single_mode_training_effect` (cols id, command_id, sub_id, result_state, target_type, effect_value, scenario_id). target_type: 1 Speed, 2 Stamina, 3 Power, 4 Guts, 5 Wit, 10 Energy, 30 Skill pts (mapping inferred from values; matches GT). result_state 2 = success. command_id 101 Speed, 105 Stamina, 102 Power, 103 Guts, 106 Wit (inferred from values/GT).

| Training | Lv1 gains (success) | Energy | Lv5 gains (DB cmd 601-605) | Lv5 energy | Source |
|---|---|---|---|---|---|
| Speed (101/601) | +11 Spd, +6 Pow, +4 SP | -21 | +15 Spd, +8 Pow, +4 SP | -27 | DB, GT (Lv1), UG (range 11-15) [verified 2+] |
| Stamina (105/602) | +10 Sta, +6 Guts, +4 SP | -19 | +14 Sta, +8 Guts, +4 SP | -25 | DB, GT, UG [verified 2+] |
| Power (102/603) | +6 Sta, +9 Pow, +4 SP | -20 | +8 Sta, +13 Pow, +4 SP | -26 | DB, GT, UG [verified 2+] |
| Guts (103/604) | +5 Spd, +5 Pow, +8 Guts, +4 SP | -22 | +6 Spd, +5 Pow, +13 Guts, +4 SP | -28 | DB, GT, UG [verified 2+] |
| Wit (106/605) | +2 Spd, +10 Wit, +5 SP | +5 (gain) | +4 Spd, +14 Wit, +5 SP | +5 | DB, GT, UG [verified 2+] |

- Lv2-4 values: [unknown]. DB `single_mode_training` has rows per level (command_level 1..5, ids 1-25) but `single_mode_training_effect` stores only the Lv1 effect (cmd 101..106) and the Lv5 effect (cmd 601..605, base_command_id 101..106); intermediate levels are not stored there (perhaps interpolated client/server side). Do not invent.
- Other scenarios use smaller Lv1 values (e.g. scenario 2-4 Speed 8/4/-19) [DB only].
- Training bonus ids 3001+/4001+ in the effect table are other scenarios; ignore.
- Wit training gives energy +5 instead of costing it (also DB: Wit has a `result_state 1` row = +5 energy on failure) [DB, GT].
- Full gain formula: StatGain = floor((Base + StatBonus) x friendship x mood x training-effect x (1 + 0.05 x number of cards on the facility) x growth-rate) (UG; single source, forum calculators echo the same factors) [single, partly corroborated].

## 2. Facility level, failure, mood, friendship

| Topic | Fact | Source |
|---|---|---|
| Facility level up | Each facility starts Lv1, +1 level after 4 trainings of that type, max Lv5 | GT, UGB, web search summaries [verified 2+] |
| Summer camp | All facilities become Lv5 | UG [single] |
| Failure rule | Chance rises as energy falls below ~50%; failure = lose stats in that training, possibly a bad condition (needs infirmary) | UGB, UW1 summary [verified 2+]. Exact curve [unknown] |
| Failure base per facility | DB `single_mode_training.failure_rate`: Speed 520 (Lv1) rising +4 per level to 536 (Lv5); Stamina 507..523; Power 516..532; Guts 532..548; Wit 320..324. Plausibly energy threshold x10 (i.e. Speed fails from ~52% energy, Wit from ~32%); interpretation inferred, not documented | DB [single, interpretation inferred] |
| Practical guidance | Rest around 15-25% displayed failure; do not fear 1% | game8/dtgre search summaries [single-ish] |
| Mood levels | Awful, Bad, Normal, Good, Great (5 levels) | UGB, UW1 [verified 2+] |
| Mood effect on training | +/-10% per level vs Normal (hence ~0.8 to 1.2) | UGB [single] |
| Mood effect on races | 0.96 / 0.98 / 1.00 / 1.02 / 1.04 | UW2, DB `race_motivation_rate` (9600..10400) [verified 2+] |
| Friendship (Rainbow etc.) | Multiplicative bonus on the training, +1/100 per bonus point; +5% per additional card on the facility; max 5 cards per facility (DB `max_chara_num`=2 is a different field for trainings; `single_mode_training` rows for cutscenes list 5) | UG [single]; DB `single_mode_training.max_chara_num`=2 for gym types, unclear meaning |

## 3. Growth rates, caps, ranks

| Topic | Fact | Source |
|---|---|---|
| Growth rate (per-stat % bonus) | DB `card_data.talent_speed/stamina/pow/guts/wiz`. Special Week (chara_id 1001): card 100101 = Spd 0, Sta 20, Pow 0, Guts 0, Wit 10; card 100102 = 0/10/10/10/0; card 100103 = 10/10/0/0/10. Range across all cards: 0-20 Speed.. up to 30 for Power; stored value is percent | DB [single]; UG describes "Uma growth: 1/100 per level" [verified 2+ as concept] |
| Initial stats by rarity | DB `card_rarity_data` card 100101: 3-star Spd/Sta/Pow/Guts/Wit 83/88/98/90/91; 4-star 92/98/109/100/101; 5-star 102/108/120/110/110 | DB [single] |
| Max stat on card data | `max_speed..max_wiz` = 1200 for card 100101 (all rarities) | DB [single] |
| Stat caps | Base cap 1200; URA Finale stats cap at 1400 per GT, general mention 1200; hard clamp 1..2000 in race calc; stats over 1200 are halved when converted in races | GT (1400), UW2 (1-2000, >1200 halved), DB (1200) [conflicting: 1200 DB base vs 1400 GT; treat 1200 as base, ~1400 as scenario/update raised] |
| Scenario stat fields | DB `single_mode_scenario` max_speed..max_wiz for scenario 1 = 200 each (meaning [unknown]; likely a scenario bonus/initial value, scenario 4: 0/700/0/0/300) | DB [single, unclear] |
| Rank thresholds | DB `single_mode_rank` (98 rows) is by RATING SCORE, not by raw stat total. Row id -> min_value: 1:0, 2:300, 3:600, 4:900, 5:1300, 6:1800, 7:2300, 8:2900, 9:3500, 10:4900, 11:6500, 12:8200, 13:10000, 14:12100, 15:14500, 16:15900, 17:17500, 18:19200, 19:19600, 20:20000, 30:24300, 40:29400, 50:35000, 60:41300, 70:48300, 80:55900, 90:64200, 98:71400. Letter labels (G,G+,F,F+,E,E+,D,D+,C,C+,B,B+,A,A+,S,S+,SS,SS+, then U-tiers) are the standard in-game labels; id-to-letter mapping is my inference from the well-known A=10000, S=14500, SS=17500 breakpoints, not stored in this table | DB [single]; labels from general game knowledge [unverified here] |
| Aptitude ranks in rating | race_proper_*_rate tables (DB) give multipliers per aptitude id 1..8 (G..S) | see section 4 |

## 4. Skill points, skills, aptitudes

| Topic | Fact | Source |
|---|---|---|
| Skill points per training | +4 SP (Speed/Stamina/Power/Guts), +5 SP (Wit); Lv5 same | DB, GT [verified 2+] |
| Skill list per character | DB `available_skill_set` (available_skill_set_id, skill_id, need_rank): set 100101 (Special Week): skills 200512 (rank 0), 201352 (0), 200732 (0), 200162 (2), 201351 (3), 200612 (4), 200511 (5) | DB [single] |
| Skill cost | `single_mode_skill_need_point`: 597 rows, need_skill_point 0..360 (columns status_type, status_value, solvable_type); meaning of rows [unknown beyond range] | DB [single] |
| Aptitudes | Letters G..A, S; innate max A; S only via the two mid-career inspiration events | UW1 [single] |
| Aptitude penalty/bonus | DB distance rate id 1..8: speed 1000/2000/4000/6000/8000/9000/10000/10500 (x1/10000, G..A.. = 0.1..1.05... actual: id1 .1/.4, id2 .2/.5, id3 .4/.6, id4 .6/1.0, id5 .8/1.0, id6 .9/1.0, id7 1.0/1.0, id8 1.05/1.0 for speed/power); running style 0.1,0.2,0.4,0.6,0.75,0.85,1.0,1.1; ground 0.1,0.3,0.5,0.7,0.8,0.9,1.0,1.05 | DB `race_proper_distance_rate`, `_runningstyle_rate`, `_ground_rate` [single]; UGB says "values below A penalized, above A rewarded" |
| Card aptitude example | card 100101 (Special Week): distance short 2 (F? scale G=1), mile 5, middle 7, long 7; style nige 1, senko 7, sashi 7, oikomi 5? Raw columns `proper_distance_*`, `proper_running_style_*`, `proper_ground_*` are numeric ids 1..8; exact letter mapping assumed 1=G .. 7=A, 8=S | DB `card_rarity_data` [single, mapping assumed] |
| How to raise | Support card hints and events, mid-career inspiration; not a training type | UW1, general [single] |

Note: the example row above for card 100101 reads proper_distance_short=2, mile=5, middle=7, long=7, nige=1, senko=7(?), sashi=7... the raw row printed was `2,5,7,7,1,7,7,5,7,1`: short 2, mile 5, middle 7, long 7, nige 1, senko 7, sashi 7, oikomi 5, turf 7, dirt 1. Style/ground labels beyond this are assumed.

## 5. Rest, outings, races

| Source of stats / energy | Numbers | Source |
|---|---|---|
| Rest | Random +30, +50 or +70 energy | UW1, UGB [verified 2+] |
| Summer camp rest/recreation | +40 energy and +1 mood | UG [single] |
| Recreation (outing) | +1 or +2 mood depending on activity; small energy gain; DB `single_mode_outing` rows 301 (energy +10, ...), 304, 390 command groups; DB effects: 301 = +10 energy, 302 = (mood 20 only), 303 = +30/+20/+10 energy in 3 stages, 304 = +40 energy and a condition effect (101) | UGB (mood), DB `single_mode_training_effect` cmd 301-304 [partly verified 2] |
| New Year events | Classic: +10 one stat, +20 energy, +20 SP; Senior: +30 energy, +5 all stats, +35 SP | UG [single] |
| Race stat rewards | [unknown as exact numbers]. Fan milestones and win points: DB `single_mode_free_win_point`, `single_mode_free_coin_race` (free-win coins by grade/order, e.g. 100/60/30/20/10) belong to the Free-shop scenario | DB [single] |
| Fans | Chara grade thresholds (DB `single_mode_chara_grade`): need_fan_count 0, 0, 0, 5000, 20000, 50000, 100000, 160000, 240000, 320000 across 10 grades; GT milestones 50k/100k/240k with SP rewards | DB, GT [verified 2+] |
| Turn structure | ~72 turns, three years, 2 turns/month, plus 6-turn finale | UW1 [single] |

## 6. Mapping to a cash-based NFS Performance shop

Keep:
- Five stats = five training buckets (Speed, Stamina, Power, Guts, Wit); a main gain plus 1-2 secondary gains per training (fits NFS: top speed, acceleration, handling, nitrous, etc. as mapped stats).
- Facility level 1-5 improves gain: use "each facility levels up after N purchases" (N=4) as a loyalty/discount mechanic or as gains per purchase.
- Per-stat growth rate (talent %) as car/driver tags (Special Week example: Sta +20%, Wit +10%) to differentiate vehicles.
- Cap per stat (1200 base) as the "max upgrade" for each performance part.
- Energy as a soft limiter: cost of -19..-28 per training, rest/recovery.

Simplify:
- Replace energy and failure rate with a cash price and, optionally, a visible "install risk" flat %; failure was energy-driven (below ~50%), which in NFS could be a "wear" meter. Failure rate curve is [unknown]; pick own numbers.
- Drop support cards, friendship, mood: use a single multiplier (e.g. shop discount) in place of the ~1.0 +/-10% mood and +5%/card factors.
- Skill points -> optional; use 4 SP per training only if the mod has a skill/perk shop.
- Aptitudes (distance/surface/style) can map to car-vs-track-type (drag, circuit, drift) with the DB multiplier ladder 0.1..1.05 as a tunable penalty; keep as a later phase.
- Ranks: map `single_mode_rank` thresholds to an overall "performance rating" band label for the car (G..S), reusing the real breakpoints (10000 = A, 14500 = S, 17500 = SS) if the total rating is computed the same way.

Unknowns to resolve next: Lv2-4 gain table, exact failure-rate curve (e.g. via GameTora training page in a real browser: `/chrome`), race stat rewards, how rank rating is computed from stats and skills, the real letter labels for the DB rank ids.
