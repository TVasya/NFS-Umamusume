#include "VoiceLines.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace gameplay {
namespace {

std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t a = 0;
    for (;;) {
        size_t b = s.find(sep, a);
        out.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) return out;
        a = b + 1;
    }
}

// mouth morph ids of TalkA_A_L, TalkA_I_L, TalkA_U_L, TalkA_E_L, TalkA_O_L (Gallop FacialMouthId)
const uint8_t kTalk[5] = {24, 26, 28, 30, 32};

}  // namespace

bool VoiceLines::Load(const std::string& dir) {
    dir_ = dir;
    lines_.clear();
    last_ = nullptr;
    FILE* f = nullptr;
    if (fopen_s(&f, (dir + "voice.txt").c_str(), "r") || !f) return false;
    char buf[2048];
    while (fgets(buf, sizeof buf, f)) {
        std::string l = buf;
        l.erase(l.find_last_not_of("\r\n") + 1);
        auto p = Split(l, '|');
        if (p.size() < 6 || p[1].empty()) continue;
        Line line{p[0], p[1], p[2], p[3], p[5], uma::ParseFace(p[4])};
        if (p.size() > 6 && !p[6].empty()) {  // mouth shape type;open twin mouth
            const size_t semi = p[6].find(';');
            line.shape = atoi(p[6].c_str());
            if (semi != std::string::npos) line.twin = uma::ParseFace(p[6].substr(semi + 1));
        }
        lines_.push_back(std::move(line));
    }
    fclose(f);
    printf("[Uma] voice: %zu lines in %s\n", lines_.size(), dir.c_str());
    return !lines_.empty();
}

bool VoiceLines::Has(const std::string& category) const {
    return std::any_of(lines_.begin(), lines_.end(), [&](const Line& l) { return l.category == category; });
}

const VoiceLines::Line* VoiceLines::Pick(const std::string& category) {
    std::vector<const Line*> c;
    for (const auto& l : lines_) if (l.category == category) c.push_back(&l);
    if (c.empty()) return nullptr;
    rng_ = rng_ * 1103515245u + 12345u;
    size_t i = (rng_ >> 16) % c.size();
    if (c.size() > 1 && c[i] == last_) i = (i + 1) % c.size();  // no immediate repeat
    return last_ = c[i];
}

void VoiceLines::Talk(const Line& l, float t, const std::vector<uma::FaceWeight>* expr, float exprWeight,
                      std::vector<uma::FaceWeight>& out) {
    out.clear();
    std::vector<uma::FaceWeight> vowels;
    float open = 0;
    if (l.shape != 0) Vowels(l, t, vowels, open);
    const bool twin = !l.twin.empty();
    if (expr) for (auto x : *expr) {
        // with a twin the expression's mouth swaps to it as she opens; without one the vowels replace it
        x.weight *= exprWeight * (x.part == 2 ? 1 - open : 1.0f);
        out.push_back(x);
    }
    for (auto x : l.twin) { x.weight *= exprWeight * open; out.push_back(x); }
    const float vowelShare = twin ? 0.4f : 1.0f;  // the twin already opens the mouth: vowels only shape it
    for (auto x : vowels) { x.weight *= vowelShare; out.push_back(x); }
}

void VoiceLines::Vowels(const Line& l, float t, std::vector<uma::FaceWeight>& out, float& talk) {
    talk = 0;
    if (l.lip.empty()) return;
    if (lipName_ != l.lip) {  // u32 n; n x float t, a, i, u, e, o
        lipName_ = l.lip;
        keys_.clear();
        FILE* f = nullptr;
        if (!fopen_s(&f, (dir_ + l.lip).c_str(), "rb") && f) {
            uint32_t n = 0;
            if (fread(&n, 4, 1, f) == 1 && n < 100000) {
                keys_.resize(n);
                keys_.resize(fread(keys_.data(), sizeof(Key), n, f));
            }
            fclose(f);
        }
    }
    if (keys_.empty()) return;
    auto it = std::upper_bound(keys_.begin(), keys_.end(), t, [](float x, const Key& k) { return x < k.t; });
    if (it == keys_.end()) return;  // past the last key: closed
    const Key& b = *it;
    const Key& a = it == keys_.begin() ? b : *(it - 1);
    const float s = b.t > a.t ? std::min(std::max((t - a.t) / (b.t - a.t), 0.0f), 1.0f) : 1.0f;
    for (int v = 0; v < 5; ++v) {
        const float w = a.v[v] + (b.v[v] - a.v[v]) * s;
        if (w <= 0.001f) continue;
        out.push_back({2, kTalk[v], 0, w});
        talk += w;
    }
    talk = std::min(talk, 1.0f);
}

}  // namespace gameplay
