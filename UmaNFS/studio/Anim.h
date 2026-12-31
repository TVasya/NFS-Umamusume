#pragma once
// Uma Studio animator, M1 (docs/STUDIO_PLAN.md "Animator", Vasya's answers session 28): keys of the whole studio pose
// of one Uma (her place / turn / size, FK bones incl. tail, finger curls, IK / pole / hips targets, foot roll, tail
// sway) on one scene timeline, Blender's dope sheet as the reference. A key is an UndoState snapshot (so every pose
// field Undo knows is keyed). Times are seconds (an fps change keeps them); keys and markers snap to frames.
// Shared code: no game, no D3D.
#include "Undo.h"
#include <set>
#include <string>
#include <vector>

namespace studio {

// the second face of a cross-fade between two keys: drawn with weight w on top of the pose's own (scaled 1 - w)
struct FaceBlend {
    bool on = false;
    float w = 0;
    int partFace[3] = {-1, -1, -1};
    float partWeight[3] = {1, 1, 1};
    std::map<uint32_t, float> keys;
};
bool SameFace(const PoseSettings& a, const PoseSettings& b);

enum KeyInterp { InterpSmooth = 0, InterpLinear = 1, InterpConstant = 2 };  // from this key to the next

// Keying rework (session 29, Vasya's Q1-Q5): keys per channel, as Blender's F-curves. A channel is one keyable
// thing of an Uma, named: "place", "motion" (T-pose / clip / idle, stepped), "fk:<bone>", "curl:0" / "curl:1" (a
// hand's finger curls), "ik:0..3", "pole:0..3", "hips", "roll:0" / "roll:1" (foot roll), "face" (part presets,
// blink, comic eyes), "shape:<part<<16|id<<8|side>", "look", "tail". An unkeyed channel keeps the live state.
// Channel groups for the dope sheet's sub-rows: Place, Body (FK, curls), IK (limbs, poles, hips, roll), Face (face,
// shape keys), Look, Tail, Motion.
enum ChannelGroup { GroupPlace, GroupBody, GroupIk, GroupFace, GroupLook, GroupTail, GroupMotion, kChannelGroups };
const char* ChannelGroupName(int g);
int ChannelGroupOf(const std::string& ch);
std::string ChannelLabel(const std::string& ch);  // "Place", "Bone Arm_L", "Shape 1.12.0", ...
std::vector<std::string> Channels(const UndoState& s);  // every channel this state has
// o's channel ch = a and b mixed (0 = a, 1 = b); w = 0 copies a's channel
void ChannelBlend(UndoState& o, const UndoState& a, const UndoState& b, float w, const std::string& ch);
std::string ChannelKey(const UndoState& s, const std::string& ch);  // bytes to compare one channel
std::vector<std::string> ChangedChannels(const UndoState& was, const UndoState& now);
// IK / pole / hips targets of s, made under place `from`, moved rigidly to place `to` (her pos, rot, yaw)
void CarryTargets(PoseSettings& s, const PoseSettings& from, const PoseSettings& to);

struct AnimKey {
    float t = 0;
    int interp = InterpSmooth;
    UndoState s;
    std::vector<std::string> ch;  // the channels this key holds (sorted); empty = every channel (a whole-pose key)
    bool sel = false;  // picked in the dope sheet (not saved)
    bool Has(const std::string& c) const;
    bool HasGroup(int g) const;
    std::vector<std::string> Held() const { return ch.empty() ? Channels(s) : ch; }
    // drop channels (a sub-row's delete); false = nothing left, the key goes
    bool Drop(const std::vector<std::string>& cs);
};

struct AnimTrack {
    std::vector<AnimKey> keys;  // sorted by t
    // a key at t on these channels (empty = every channel); a key on the same frame takes them over. Its index
    int Set(float t, const UndoState& s, float fps, int interp = -1, const std::vector<std::string>& channels = {});
    int Find(float t, float fps) const;  // the key on t's frame, -1 none
    void Sort();
    bool Empty() const { return keys.empty(); }
    // the pose at t: false with no keys. face (optional): when the two keys' faces differ, the next key's face and
    // its share (the face is mixed, not stepped: presets cannot be lerped as numbers)
    // base (optional): the live state the unkeyed channels keep (else the first key's)
    bool Evaluate(float t, UndoState& out, struct FaceBlend* face = nullptr, const UndoState* base = nullptr) const;
    std::set<std::string> Keyed() const;                       // every channel with a key
    std::set<std::string> KeyedAt(float t, float fps) const;   // channels keyed on t's frame
};

// a timeline marker (Blender's M); cam >= 0 = a camera switch: from here on, look through that render camera
// uma >= 0 = an Uma switch (session 41, the beat-swap shot): from here on, that added scene Uma (her id; in scene
// files her place in the file) wears outfit
// (an outfit folder, as scene files name it); before her first switch marker she wears her own (home) outfit
struct Marker {
    float t = 0;
    std::string name;
    int cam = -1;
    int uma = -1;
    std::string outfit;
};

struct Timeline {
    float fps = 30;
    float end = 4;        // seconds (shown as the end frame)
    bool loop = true;
    float time = 0;       // the playhead, seconds
    bool playing = false;
    bool autoKey = false;
    std::vector<Marker> markers;
    // the audio track (a file name in UmaStudio\audio, "" none): starts at offset (s) on the timeline, volume 0..1
    std::string audio;
    float audioOffset = 0, audioVolume = 1;
    float Snap(float t) const { return fps > 0 ? float(int(t * fps + (t >= 0 ? 0.5f : -0.5f))) / fps : t; }
    int Frame(float t) const { return int(t * fps + (t >= 0 ? 0.5f : -0.5f)); }
    // the camera the markers ask for at t (-1 none)
    int CameraAt(float t) const;
    // the outfit folder the switch markers ask scene Uma `uma` to wear at t (null: none, her own)
    const std::string* UmaOutfitAt(int uma, float t) const;
};

// Undo for the timeline (markers, every Uma's keys): the same whole-state snapshots as Undo (Undo.h); the caller
// journals which stack took a step, so Ctrl+Z walks Umas and the timeline in the order things were done
struct AnimSnap {
    std::vector<Marker> markers;
    std::vector<std::vector<AnimKey>> tracks;  // per scene Uma
    std::vector<std::vector<ObjKey>> camKeys, lightKeys;  // per render camera / light (M3)
    std::string Key() const;
};
class AnimUndo {
public:
    bool Track(const AnimSnap& now, bool busy);  // true: a step was pushed
    bool StepBack(AnimSnap& out);
    bool StepForward(AnimSnap& out);
    void Clear() { undo_.clear(); redo_.clear(); have_ = false; }
private:
    bool have_ = false;
    AnimSnap cur_;
    std::string curKey_;
    std::vector<AnimSnap> undo_, redo_;
};

// M3: scene object keys (render cameras: eye, turn, FOV; lights: place, turn, colour, strength)
std::vector<float> PackCam(const RenderCam& c);
void UnpackCam(const std::vector<float>& v, RenderCam& c);
std::vector<float> PackLight(const StudioLight& l);
std::vector<float> PackCar(const StudioCar& c);       // pos 3, rot 9, steer, spin, susp 4, slide 8, body 3
std::vector<float> PackCarGroup(const StudioCar& c, int g);  // one key group's values (StudioCar::keys)
void UnpackCarGroup(const std::vector<float>& v, int g, StudioCar& c);
const char* CarGroupName(int g);
void UnpackCar(const std::vector<float>& v, StudioCar& c);
void UnpackLight(const std::vector<float>& v, StudioLight& l);
int ObjSet(std::vector<ObjKey>& keys, float t, const std::vector<float>& v, float fps, int interp = -1);
int ObjFind(const std::vector<ObjKey>& keys, float t, float fps);
bool ObjEvaluate(const std::vector<ObjKey>& keys, float t, std::vector<float>& out);
// one value through its keys at time `at` (t ascending, n keys): Blender's default F-curve (Auto Clamped handles,
// Continuous Acceleration)
float KeyCurve(const float* t, const float* v, int n, float at);
bool SameValues(const std::vector<float>& a, const std::vector<float>& b, float eps = 1e-4f);

// a and b mixed (0 = a, 1 = b): numbers lerp, turns slerp, switches / names come from a
UndoState Blend(const UndoState& a, const UndoState& b, float w);

}  // namespace studio
