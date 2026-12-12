// DBM.bin: one car's DBModelParts in Binary's own export format (Binary DBModelPart.Serialize, Nikki
// Support.Underground2), edited in Binary and shipped as it is (NFSUmaData\<SLOT>\UG2\DBM.bin). Reader only; the
// layout is in tools/extractor/dbm.py (the reference writer / generator). The parts are turned into game parts
// by Underground2.cpp (BuildSlotParts).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace game {

struct Dbm {
    enum Type : uint8_t { Bool, Int, Float, Key, String, Unsupported };
    struct Attr {
        uint32_t key;
        Type type;
        uint32_t value;     // Bool 0/1, Int, Float bits
        std::string text;   // Key: the name (stored as its bStringHash), String: the text
        bool hasText;       // String: false = no value (-1)
    };
    struct Lod {
        bool templated = false, hasConcat = false;
        std::string concat;
        bool has[8] = {};
        std::string geom[8];  // Geometry0LodA..D, Geometry1LodA..D
    };
    struct Part {
        std::string label, debug;  // label -> name hash (bStringHash), debug = the name the lists show
        uint8_t group = 0;         // CarPartGroupID = CarPart +4 (part id)
        uint16_t upgrade = 0;      // UpgradeGroupID = CarPart +5 (level / group) and +6 (model name selector)
        bool hasLod = false;
        Lod lod;
        std::vector<Attr> attrs;
    };
    std::string name;  // collection (car type) name
    std::vector<Part> parts;

    bool Read(const std::string& path, std::string& error);
};

}  // namespace game
