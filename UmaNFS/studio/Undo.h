#pragma once
// Uma Studio undo / redo (Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z), Blender-style: whole-state snapshots, one step per finished
// gesture. The caller calls Track every frame with "busy" (a mouse button held, a drag or a modal grab running, a text
// field typing): when nothing is busy and the state differs from the last committed one, the last one goes on the undo
// stack. No per-control hooks, so every panel, gizmo and key is covered. The camera and the selection are not undone
// (Blender's view is not part of undo either); clip playback time is not compared.
// Shared code: no game, no D3D.
#include "Fk.h"
#include "StudioUi.h"
#include <cstring>
#include <deque>
#include <string>

namespace studio {

struct UndoState {
    PoseSettings pose;
    bool fkOn = false;
    std::map<std::string, FkBone> bones;
    bool groupOn[kFkGroups] = {};
    float curl[2][5] = {}, handCurl[2] = {};

    static UndoState Of(const PoseSettings& p, const Fk& fk) {
        UndoState s;
        s.pose = p;
        s.fkOn = fk.on; s.bones = fk.bones;
        memcpy(s.groupOn, fk.groupOn, sizeof s.groupOn);
        memcpy(s.curl, fk.curl, sizeof s.curl); memcpy(s.handCurl, fk.handCurl, sizeof s.handCurl);
        return s;
    }
    // back into the live state; the clip keeps playing where it is (time / playing are not part of undo)
    void To(PoseSettings& p, Fk& fk) const {
        const float t = p.time; const bool playing = p.playing;
        p = pose; p.time = t; p.playing = playing;
        fk.on = fkOn; fk.bones = bones;
        memcpy(fk.groupOn, groupOn, sizeof groupOn);
        memcpy(fk.curl, curl, sizeof curl); memcpy(fk.handCurl, handCurl, sizeof handCurl);
    }
    // a byte key to compare states. NEW PoseSettings / Fk FIELDS GO HERE too, or their changes are not undoable.
    std::string Key() const {
        std::string k;
        auto raw = [&](const void* d, size_t n) { k.append(static_cast<const char*>(d), n); };
        auto str = [&](const std::string& s) { const size_t n = s.size(); raw(&n, sizeof n); k += s; };
        const PoseSettings& p = pose;
        raw(&p.clipOn, sizeof p.clipOn); raw(&p.tpose, sizeof p.tpose); str(p.clipFile); raw(&p.speed, sizeof p.speed);
        raw(p.partFace, sizeof p.partFace); raw(p.partWeight, sizeof p.partWeight);
        for (const auto& kv : p.keys) { raw(&kv.first, sizeof kv.first); raw(&kv.second, sizeof kv.second); }
        k += '|';
        raw(&p.comicEye, sizeof p.comicEye); raw(&p.comicSize, sizeof p.comicSize); raw(&p.comicDepth, sizeof p.comicDepth);
        raw(&p.comicHideEyes, sizeof p.comicHideEyes); raw(&p.blink, sizeof p.blink); raw(&p.gaze, sizeof p.gaze);
        raw(&p.headLook, sizeof p.headLook); raw(&p.headWeight, sizeof p.headWeight); raw(&p.neckShare, sizeof p.neckShare);
        raw(p.lookTarget, sizeof p.lookTarget); raw(&p.lookTargetSet, sizeof p.lookTargetSet);
        raw(p.ikOn, sizeof p.ikOn); raw(p.ikSet, sizeof p.ikSet); raw(p.ikTarget, sizeof p.ikTarget); raw(p.ikRot, sizeof p.ikRot);
        raw(&p.hipsOn, sizeof p.hipsOn); raw(&p.hipsSet, sizeof p.hipsSet); raw(p.hipsTarget, sizeof p.hipsTarget); raw(p.hipsRot, sizeof p.hipsRot);
        raw(p.footRoll, sizeof p.footRoll); raw(p.poleOn, sizeof p.poleOn); raw(p.poleSet, sizeof p.poleSet); raw(p.poleTarget, sizeof p.poleTarget);
        raw(&p.posSet, sizeof p.posSet); raw(p.pos, sizeof p.pos); raw(&p.stayOnGround, sizeof p.stayOnGround);
        raw(p.rot, sizeof p.rot); raw(p.scale, sizeof p.scale); raw(&p.yaw, sizeof p.yaw); raw(&p.tailSway, sizeof p.tailSway);
        raw(&fkOn, sizeof fkOn); raw(groupOn, sizeof groupOn); raw(curl, sizeof curl); raw(handCurl, sizeof handCurl);
        for (const auto& kv : bones) {
            str(kv.first);
            raw(&kv.second.frozen, sizeof kv.second.frozen); raw(&kv.second.base, sizeof kv.second.base);
            raw(kv.second.euler, sizeof kv.second.euler);
        }
        return k;
    }
};

class Undo {
public:
    size_t maxSteps = 200;
    // every frame while the studio is open. ready = false (her place not seeded yet) keeps the baseline open.
    // true: a step was pushed (the caller's journal orders steps across Umas and the timeline)
    bool Track(const PoseSettings& p, const Fk& fk, bool busy, bool ready) {
        if (!ready) return false;
        if (!have_) { cur_ = UndoState::Of(p, fk); curKey_ = cur_.Key(); have_ = true; return false; }
        if (busy) return false;
        UndoState now = UndoState::Of(p, fk);
        std::string key = now.Key();
        if (key == curKey_) return false;
        undo_.push_back(std::move(cur_));
        if (undo_.size() > maxSteps) undo_.pop_front();
        redo_.clear();
        cur_ = std::move(now); curKey_ = std::move(key);
        return true;
    }
    bool StepBack(PoseSettings& p, Fk& fk) {
        if (undo_.empty()) return false;
        redo_.push_back(std::move(cur_));
        cur_ = std::move(undo_.back()); undo_.pop_back();
        curKey_ = cur_.Key();
        cur_.To(p, fk);
        return true;
    }
    bool StepForward(PoseSettings& p, Fk& fk) {
        if (redo_.empty()) return false;
        undo_.push_back(std::move(cur_));
        cur_ = std::move(redo_.back()); redo_.pop_back();
        curKey_ = cur_.Key();
        cur_.To(p, fk);
        return true;
    }
    void Clear() { undo_.clear(); redo_.clear(); have_ = false; }
    // the live state becomes the baseline without a step (the animator set it: playing / scrubbing is not undone)
    void Rebase(const PoseSettings& p, const Fk& fk) { if (!have_) return; cur_ = UndoState::Of(p, fk); curKey_ = cur_.Key(); }
    size_t UndoCount() const { return undo_.size(); }
    size_t RedoCount() const { return redo_.size(); }

private:
    bool have_ = false;
    UndoState cur_;
    std::string curKey_;
    std::deque<UndoState> undo_, redo_;
};

}  // namespace studio
