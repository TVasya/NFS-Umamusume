// An Uma's voiced lines (shared code, no game addresses): the table tools/extractor/make_voice.py writes
// (NFSUmaData\<SLOT>\voice\voice.txt: category|wav|lip|clip|face|text), picked by category, and the lip sync of the
// line playing as mouth morphs (TalkA_<vowel>_L, re/uma/FACE ids).
#pragma once
#include "../core/uma_face.h"

#include <string>
#include <vector>

namespace gameplay {

class VoiceLines {
public:
    struct Line {
        std::string category, wav, lip, clip, text;  // clip = one-shot motion file in the outfit folder ("" = none)
        std::vector<uma::FaceWeight> face;            // its expression (face_type_data), may be empty
        int shape = -1;                               // face_type_data mouth_shape_type: 0 = fixed mouth, -1 = unknown
        std::vector<uma::FaceWeight> twin;            // the expression's open-mouth twin (inverce_face_type), mouth only
    };
    bool Load(const std::string& dir);  // dir ends with '\'; false if there is no voice.txt
    bool Has(const std::string& category) const;
    // a random line of that category (not the one played last), or nullptr
    const Line* Pick(const std::string& category);
    // the face while saying a line at time t: the expression (scaled by exprWeight) with its mouth talking the way the
    // game does it: swapped toward its open twin as the lip sync opens, plus a little of the vowel shapes; a fixed
    // mouth (shape 0) stays; no twin known: vowel mouths replace it. Lip sync loaded on demand.
    void Talk(const Line& l, float t, const std::vector<uma::FaceWeight>* expr, float exprWeight,
              std::vector<uma::FaceWeight>& out);
    const std::string& Dir() const { return dir_; }
    bool Empty() const { return lines_.empty(); }
    const std::vector<Line>& Lines() const { return lines_; }

private:
    // vowel mouths (TalkA_*_L) at time t and how open (0..1)
    void Vowels(const Line& l, float t, std::vector<uma::FaceWeight>& out, float& talk);
    struct Key { float t, v[5]; };  // a, i, u, e, o
    std::string dir_;
    std::vector<Line> lines_;
    const Line* last_ = nullptr;
    unsigned rng_ = 0x2545F491;
    std::string lipName_;   // the .lip loaded
    std::vector<Key> keys_;
};

}  // namespace gameplay
