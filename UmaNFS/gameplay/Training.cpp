#include "Training.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gameplay {

namespace {
const char* kStatKeys[5] = {"speed", "stamina", "power", "guts", "wit"};
const char* kStatNames[5] = {"Speed", "Stamina", "Power", "Guts", "Wit"};

std::string Ini(const std::string& f, const char* sec, const char* key) {
    char b[256];
    GetPrivateProfileStringA(sec, key, "", b, sizeof b, f.c_str());
    return b;
}
}  // namespace

const char* Training::RowName(int row) { return row >= 0 && row < kRows ? kStatNames[row] : "?"; }

const char* Training::Rank(float v) {
    static const struct { float from; const char* letter; } kRanks[] = {
        {1200, "UG"}, {1150, "SS+"}, {1100, "SS"}, {1050, "S+"}, {1000, "S"}, {900, "A+"}, {800, "A"}, {700, "B+"},
        {600, "B"},   {500, "C+"},   {400, "C"},   {350, "D+"}, {300, "D"},  {250, "E+"}, {200, "E"}, {150, "F+"},
        {100, "F"},   {50, "G+"}};
    for (const auto& r : kRanks)
        if (v >= r.from) return r.letter;
    return "G";
}

void Training::Init(const std::string& dataDir, const std::vector<std::string>& slots, int priceBase,
                    int pricePerLevel) {
    priceBase_ = priceBase;
    pricePerLevel_ = pricePerLevel;
    slots_.assign(slots.size(), Slot{});
    names_ = slots;
    int n = 0;
    for (size_t i = 0; i < slots.size(); ++i) {
        const std::string f = dataDir + slots[i] + "\\training.ini";
        if (GetFileAttributesA(f.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        Slot& s = slots_[i];
        for (int k = 0; k < 5; ++k) {
            s.start[k] = float(atof(Ini(f, "Start", kStatKeys[k]).c_str()));
            s.growth[k] = float(atof(Ini(f, "Growth", kStatKeys[k]).c_str()));
            const float cap = float(atof(Ini(f, "Cap", kStatKeys[k]).c_str()));
            s.cap[k] = cap > 0 ? cap : 1200.0f;
        }
        const int per = atoi(Ini(f, "Facility", "trainings_per_level").c_str());
        s.perLevel = per > 0 ? per : 4;
        for (int r = 0; r < kRows; ++r)
            for (int lv = 0; lv < 5; ++lv) {  // LvN = speed stamina power guts wit sp energy
                const std::string v = Ini(f, kStatNames[r], ("Lv" + std::to_string(lv + 1)).c_str());
                sscanf_s(v.c_str(), "%f %f %f %f %f", &s.gain[r][lv][0], &s.gain[r][lv][1], &s.gain[r][lv][2],
                         &s.gain[r][lv][3], &s.gain[r][lv][4]);
            }
        s.loaded = true;
        ++n;
    }
    printf("[Uma] training: %d of %d slots have training data, price %d + %d per facility level\n", n,
           int(slots.size()), priceBase_, pricePerLevel_);
}

const Training::Slot* Training::Get(int slot) const {
    return slot >= 0 && slot < int(slots_.size()) && slots_[slot].loaded ? &slots_[slot] : nullptr;
}

// a car's progress; another Uma's id (a car type changed under it) counts as untrained
const Training::Progress* Training::Car(uint32_t id) const {
    auto it = id ? cars_.find(id) : cars_.end();
    return it != cars_.end() ? &it->second : nullptr;
}

bool Training::Has(int slot) const { return Get(slot) != nullptr; }

UmaStats Training::Stats(int slot, uint32_t id) const {
    UmaStats st;
    const Slot* s = Get(slot);
    if (!s) return st;
    const Progress* p = Car(id);
    if (p && p->slot != slot) p = nullptr;
    float v[5];
    for (int k = 0; k < 5; ++k) v[k] = std::min(s->start[k] + (p ? p->trained[k] : 0.0f), s->cap[k]);
    st.speed = v[0]; st.stamina = v[1]; st.power = v[2]; st.guts = v[3]; st.wit = v[4];
    return st;
}

int Training::Level(int slot, uint32_t id, int row) const {
    const Slot* s = Get(slot);
    if (!s || row < 0 || row >= kRows) return 1;
    const Progress* p = Car(id);
    const int done = p && p->slot == slot ? p->count[row] : 0;
    return std::min(1 + done / s->perLevel, 5);
}

int Training::Price(int slot, uint32_t id, int row) const {
    return priceBase_ + pricePerLevel_ * (Level(slot, id, row) - 1);
}

void Training::Gains(int slot, uint32_t id, int row, float out[5]) const {
    for (int k = 0; k < 5; ++k) out[k] = 0;
    const Slot* s = Get(slot);
    if (!s || row < 0 || row >= kRows) return;
    const int lv = Level(slot, id, row) - 1;
    const UmaStats st = Stats(slot, id);
    const float now[5] = {st.speed, st.stamina, st.power, st.guts, st.wit};
    for (int k = 0; k < 5; ++k) {
        // Uma: gain x (1 + growth %), floored (re/uma/TRAINING.md 1); never past the cap
        const float g = std::floor(s->gain[row][lv][k] * gainScale_ * (1.0f + s->growth[k] / 100.0f));
        out[k] = std::max(0.0f, std::min(g, s->cap[k] - now[k]));
    }
}

bool Training::Maxed(int slot, uint32_t id, int row) const {
    const Slot* s = Get(slot);
    if (!s || row < 0 || row >= kRows) return false;
    const UmaStats st = Stats(slot, id);
    const float now[5] = {st.speed, st.stamina, st.power, st.guts, st.wit};
    return now[row] >= s->cap[row];
}

void Training::Train(int slot, uint32_t id, int row) {
    if (!Get(slot) || !id || row < 0 || row >= kRows) return;
    if (Maxed(slot, id, row)) { printf("[Uma] training: %s is at its cap, refused\n", kStatNames[row]); return; }
    float g[5];
    Gains(slot, id, row, g);
    Progress& p = cars_[id];
    if (p.slot != slot) p = Progress{slot};  // new car, or the id's car became another Uma: start over
    for (int k = 0; k < 5; ++k) p.trained[k] += g[k];
    ++p.count[row];
    unsaved_ = true;
    printf("[Uma] training: car %08X (slot %d) %s -> +%.0f/%.0f/%.0f/%.0f/%.0f, facility level %d\n", id, slot,
           kStatNames[row], g[0], g[1], g[2], g[3], g[4], Level(slot, id, row));
}

uint32_t Training::NewId() const {
    uint32_t id;
    do {
        id = (uint32_t(rand()) << 17) ^ (uint32_t(rand()) << 2) ^ GetTickCount();
    } while (id == 0 || cars_.count(id));
    return id;
}

bool Training::Save(const std::string& file) {
    // written whole to a temp file, then moved over the old one: a crash mid-write never loses the last save
    std::string text = "; NFSUma training (Phase 4), one section per trained car (id kept in the car's own data)\n";
    for (const auto& [id, p] : cars_) {
        if (p.slot < 0 || p.slot >= int(names_.size())) continue;
        char b[320];
        snprintf(b, sizeof b, "[car_%08X]\nslot=%s\ntrained=%g %g %g %g %g\ncount=%d %d %d %d %d\n", id,
                 names_[p.slot].c_str(), p.trained[0], p.trained[1], p.trained[2], p.trained[3], p.trained[4],
                 p.count[0], p.count[1], p.count[2], p.count[3], p.count[4]);
        text += b;
    }
    const std::string dir = file.substr(0, file.find_last_of('\\'));
    CreateDirectoryA(dir.c_str(), nullptr);
    const std::string tmp = file + ".tmp";
    FILE* f = nullptr;
    if (fopen_s(&f, tmp.c_str(), "wb") || !f) { printf("[Uma] training: cannot write %s\n", tmp.c_str()); return false; }
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    if (!ok || !MoveFileExA(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        printf("[Uma] training: cannot save %s\n", file.c_str());
        return false;
    }
    unsaved_ = false;
    printf("[Uma] training saved: %s (%d cars)\n", file.c_str(), int(cars_.size()));
    return true;
}

void Training::Load(const std::string& file, bool keepUnsaved) {
    std::map<uint32_t, Progress> kept;
    if (keepUnsaved && unsaved_) kept = cars_;
    LoadFile(file);
    if (kept.empty()) return;
    for (const auto& [id, p] : kept) cars_[id] = p;
    unsaved_ = true;
    printf("[Uma] training: %d unsaved cars kept on top\n", int(kept.size()));
}

void Training::LoadFile(const std::string& file) {
    cars_.clear();
    unsaved_ = false;
    if (file.empty() || GetFileAttributesA(file.c_str()) == INVALID_FILE_ATTRIBUTES) {
        printf("[Uma] training loaded: %s (new)\n", file.empty() ? "no profile" : file.c_str());
        return;
    }
    // section names: GetPrivateProfileSectionNames, double-zero terminated
    std::vector<char> names(65536);
    const DWORD n = GetPrivateProfileSectionNamesA(names.data(), DWORD(names.size()), file.c_str());
    for (const char* sec = names.data(); sec < names.data() + n && *sec; sec += strlen(sec) + 1) {
        uint32_t id = 0;
        if (sscanf_s(sec, "car_%x", &id) != 1 || !id) continue;
        const std::string slotName = Ini(file, sec, "slot");
        const auto it = std::find(names_.begin(), names_.end(), slotName);
        if (it == names_.end()) continue;  // that Uma is not installed now
        Progress p;
        p.slot = int(it - names_.begin());
        sscanf_s(Ini(file, sec, "trained").c_str(), "%f %f %f %f %f", &p.trained[0], &p.trained[1], &p.trained[2],
                 &p.trained[3], &p.trained[4]);
        sscanf_s(Ini(file, sec, "count").c_str(), "%d %d %d %d %d", &p.count[0], &p.count[1], &p.count[2],
                 &p.count[3], &p.count[4]);
        cars_[id] = p;
    }
    printf("[Uma] training loaded: %s (%d cars)\n", file.c_str(), int(cars_.size()));
}

const char* Training::RowLabel(int slot, uint32_t id, int row) {
    if (row < 0 || row >= kRows) return "";
    const UmaStats st = Stats(slot, id);
    const float v[5] = {st.speed, st.stamina, st.power, st.guts, st.wit};
    char b[96];
    if (Maxed(slot, id, row)) snprintf(b, sizeof b, "%s %d  MAX", kStatNames[row], int(v[row]));
    else snprintf(b, sizeof b, "%s %d  Lv%d", kStatNames[row], int(v[row]), Level(slot, id, row));
    label_[row] = b;
    return label_[row].c_str();
}

const char* Training::ConfirmText(int slot, uint32_t id, int row) {
    float g[5];
    Gains(slot, id, row, g);
    std::string gains;
    for (int k = 0; k < 5; ++k)
        if (g[k] > 0) gains += (gains.empty() ? "" : ", ") + std::string(kStatNames[k]) + " +" + std::to_string(int(g[k]));
    char b[256];
    // the dialog formats this text with printf (no '%') and the game's strings treat '$' as a string reference
    // (first try 2026-11-12: "$1000" pulled in a memory-card message): no '$' either. Short: it overlapped the buttons.
    snprintf(b, sizeof b, "Train %s for %d? %s", kStatNames[row], Price(slot, id, row),
             gains.empty() ? "No gain: at the cap." : gains.c_str());
    confirm_ = b;
    return confirm_.c_str();
}

const char* Training::NoCashText(int slot, uint32_t id, int row) {
    char b[128];
    snprintf(b, sizeof b, "Not enough cash: %s training costs %d.", kStatNames[row], Price(slot, id, row));
    noCash_ = b;
    return noCash_.c_str();
}

const char* Training::MaxedText(int slot, uint32_t id, int row) {
    char b[128];
    const UmaStats st = Stats(slot, id);
    const float v[5] = {st.speed, st.stamina, st.power, st.guts, st.wit};
    snprintf(b, sizeof b, "%s is maxed out (%d). Train another stat.", RowName(row), row >= 0 && row < kRows ? int(v[row]) : 0);
    maxed_ = b;
    return maxed_.c_str();
}

}  // namespace gameplay
