// Phase 4 Training (docs/PLAN.md): five trainings (Speed, Stamina, Power, Guts, Wit) bought with cash.
// Base data per Uma slot from NFSUmaData\<slot>\training.ini (tools/extractor/make_training.py): start stats, growth %,
// caps, gains per facility level 1..5 (a facility levels up after N trainings of its kind).
// Progress belongs to a CAR, not to the Uma (Vasya 2026-11-12: stock and tuned versions must not share it): each
// trained car carries a training id (the game keeps it in the car's own data, game::Game), progress is stored here by
// id. id 0 = an untrained car (stock). Game-agnostic: no game addresses here.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "Runner.h"

namespace gameplay {

class Training {
public:
    static constexpr int kRows = 5;  // Speed, Stamina, Power, Guts, Wit
    static const char* RowName(int row);
    // Uma's letter for a stat value (G .. SS+, UG at 1200). Common community table, NOT verified against the game
    // (2026-11-12: GameWith "B = 600+" agrees, another guide puts 800 at B+); one place to fix.
    static const char* Rank(float stat);

    // dataDir = ...\NFSUmaData\ ; slots = their folder names (index = slot)
    void Init(const std::string& dataDir, const std::vector<std::string>& slots, int priceBase, int pricePerLevel);

    void SetGainScale(float s) { gainScale_ = s > 0 ? s : 1.0f; }  // x the Uma gains (NFSUma.ini GainScale)
    bool Has(int slot) const;                       // the slot has training data
    UmaStats Stats(int slot, uint32_t id) const;    // start + what car `id` trained, capped
    int Level(int slot, uint32_t id, int row) const;  // facility level 1..5
    int Price(int slot, uint32_t id, int row) const;  // cash for one training
    // stat gains of one training now (growth applied, caps respected): speed stamina power guts wit
    void Gains(int slot, uint32_t id, int row, float out[5]) const;
    // the row's own stat is at its cap: that training is refused (session 36, Vasya: no paying for nothing)
    bool Maxed(int slot, uint32_t id, int row) const;
    void Train(int slot, uint32_t id, int row);
    uint32_t NewId() const;  // a fresh id for a car's first training (nonzero, unused)

    // menu texts (kept alive until the next call for the same kind)
    const char* RowLabel(int slot, uint32_t id, int row);
    const char* ConfirmText(int slot, uint32_t id, int row);
    const char* NoCashText(int slot, uint32_t id, int row);
    const char* MaxedText(int slot, uint32_t id, int row);

    bool Unsaved() const { return unsaved_; }  // trained since the last save

    // Per profile file (the game's save has no room, re/ug2/NOTES.md "Profile save"): one [car_<id>] section per
    // trained car: slot = the Uma's folder name, trained = 5 stat points gained, count = 5 trainings done.
    // Load of a missing file = nothing trained.
    bool Save(const std::string& file);
    // keepUnsaved: cars trained since the last save stay (by id) on top of what the file has
    void Load(const std::string& file, bool keepUnsaved = false);

private:
    struct Slot {
        bool loaded = false;
        float start[5]{}, growth[5]{}, cap[5]{};
        float gain[kRows][5][5]{};  // facility row, level 1..5 (0-based), stat
        int perLevel = 4;
    };
    struct Progress {
        int slot = -1;
        float trained[5]{};  // stat points gained so far
        int count[kRows]{};  // trainings done per facility
    };
    std::vector<Slot> slots_;
    std::vector<std::string> names_;     // slot folder names
    std::map<uint32_t, Progress> cars_;  // by training id
    int priceBase_ = 750, pricePerLevel_ = 250;
    float gainScale_ = 1.0f;
    bool unsaved_ = false;
    std::string label_[kRows], confirm_, noCash_, maxed_;
    void LoadFile(const std::string& file);
    const Slot* Get(int slot) const;
    const Progress* Car(uint32_t id) const;
};

}  // namespace gameplay
