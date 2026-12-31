#include <algorithm>
#include "SceneFile.h"
#include "../core/MiniJson.h"
#include <cstdio>
#include <cstring>

namespace studio {
namespace {

// a small JSON writer (the reader is core/MiniJson.h)
struct Writer {
    std::string out;
    bool first = true;
    void Sep() { if (!first) out += ','; first = false; }
    void Key(const char* k) { Sep(); out += '"'; out += k; out += "\":"; first = true; }
    void Str(const std::string& v) {
        Sep(); out += '"';
        for (char c : v) {
            if (c == '"' || c == '\\') { out += '\\'; out += c; }
            else if ((unsigned char)c < 0x20) { char b[8]; sprintf_s(b, "\\u%04x", c); out += b; }
            else out += c;
        }
        out += '"';
    }
    void Num(double v) { Sep(); char b[32]; sprintf_s(b, "%.7g", v); out += b; }
    void Bool(bool v) { Sep(); out += v ? "true" : "false"; }
    void Open(char c) { Sep(); out += c; first = true; }
    void Close(char c) { out += c; first = false; }
    void Nums(const float* v, int n) { Open('['); for (int i = 0; i < n; ++i) Num(v[i]); Close(']'); }
    void Ints(const int* v, int n) { Open('['); for (int i = 0; i < n; ++i) Num(v[i]); Close(']'); }
    void Bools(const bool* v, int n) { Open('['); for (int i = 0; i < n; ++i) Bool(v[i]); Close(']'); }
};

void ReadNums(const core::Json& j, float* v, int n) {
    for (int i = 0; i < n && i < int(j.a.size()); ++i) v[i] = float(j.a[i].n);
}
void ReadInts(const core::Json& j, int* v, int n) {
    for (int i = 0; i < n && i < int(j.a.size()); ++i) v[i] = int(j.a[i].n);
}
void ReadBools(const core::Json& j, bool* v, int n) {
    for (int i = 0; i < n && i < int(j.a.size()); ++i) v[i] = j.a[i].b;
}
bool Has(const core::Json& j, const char* k) { return j[k].type != core::Json::Null; }

void WritePose(Writer& w, const PoseSettings& p) {
    w.Open('{');
    w.Key("clipOn"); w.Bool(p.clipOn); w.Key("tpose"); w.Bool(p.tpose); w.Key("clipFile"); w.Str(p.clipFile);
    w.Key("time"); w.Num(p.time); w.Key("speed"); w.Num(p.speed); w.Key("playing"); w.Bool(p.playing);
    w.Key("partFace"); w.Ints(p.partFace, 3); w.Key("partWeight"); w.Nums(p.partWeight, 3);
    w.Key("keys"); w.Open('[');
    for (const auto& [k, v] : p.keys) { w.Open('['); w.Num(double(k)); w.Num(v); w.Close(']'); }
    w.Close(']');
    w.Key("comicEye"); w.Num(p.comicEye); w.Key("comicSize"); w.Num(p.comicSize); w.Key("comicDepth"); w.Num(p.comicDepth);
    w.Key("comicHideEyes"); w.Bool(p.comicHideEyes); w.Key("blink"); w.Bool(p.blink); w.Key("gaze"); w.Num(p.gaze);
    w.Key("headLook"); w.Num(p.headLook); w.Key("headWeight"); w.Num(p.headWeight); w.Key("neckShare"); w.Num(p.neckShare);
    w.Key("lookTarget"); w.Nums(p.lookTarget, 3); w.Key("lookTargetSet"); w.Bool(p.lookTargetSet);
    w.Key("ikOn"); w.Bools(p.ikOn, 4); w.Key("ikSet"); w.Bools(p.ikSet, 4);
    w.Key("ikTarget"); w.Nums(&p.ikTarget[0][0], 12); w.Key("ikRot"); w.Nums(&p.ikRot[0][0], 36);
    w.Key("footRoll"); w.Nums(p.footRoll, 2);
    w.Key("poleOn"); w.Bools(p.poleOn, 4); w.Key("poleSet"); w.Bools(p.poleSet, 4); w.Key("poleTarget"); w.Nums(&p.poleTarget[0][0], 12);
    w.Key("hipsOn"); w.Bool(p.hipsOn); w.Key("hipsSet"); w.Bool(p.hipsSet);
    w.Key("hipsTarget"); w.Nums(p.hipsTarget, 3); w.Key("hipsRot"); w.Nums(p.hipsRot, 9);
    w.Key("posSet"); w.Bool(p.posSet); w.Key("pos"); w.Nums(p.pos, 3); w.Key("stayOnGround"); w.Bool(p.stayOnGround);
    w.Key("rot"); w.Nums(p.rot, 9); w.Key("homeRot"); w.Nums(p.homeRot, 9); w.Key("scale"); w.Nums(p.scale, 3);
    w.Key("yaw"); w.Num(p.yaw); w.Key("tailSway"); w.Num(p.tailSway);
    w.Close('}');
}

void ReadPose(const core::Json& j, PoseSettings& p) {
    p = PoseSettings();
    if (Has(j, "clipOn")) p.clipOn = j["clipOn"].b;
    if (Has(j, "tpose")) p.tpose = j["tpose"].b;
    p.clipFile = j["clipFile"].str();
    if (Has(j, "time")) p.time = float(j["time"].n);
    if (Has(j, "speed")) p.speed = float(j["speed"].n);
    if (Has(j, "playing")) p.playing = j["playing"].b;
    ReadInts(j["partFace"], p.partFace, 3); ReadNums(j["partWeight"], p.partWeight, 3);
    for (const core::Json& kv : j["keys"].a)
        if (kv.a.size() == 2) p.keys[uint32_t(kv.a[0].n)] = float(kv.a[1].n);
    if (Has(j, "comicEye")) p.comicEye = int(j["comicEye"].n);
    if (Has(j, "comicSize")) p.comicSize = float(j["comicSize"].n);
    if (Has(j, "comicDepth")) p.comicDepth = float(j["comicDepth"].n);
    if (Has(j, "comicHideEyes")) p.comicHideEyes = j["comicHideEyes"].b;
    if (Has(j, "blink")) p.blink = j["blink"].b;
    if (Has(j, "gaze")) p.gaze = int(j["gaze"].n);
    if (Has(j, "headLook")) p.headLook = int(j["headLook"].n);
    if (Has(j, "headWeight")) p.headWeight = float(j["headWeight"].n);
    if (Has(j, "neckShare")) p.neckShare = float(j["neckShare"].n);
    ReadNums(j["lookTarget"], p.lookTarget, 3); p.lookTargetSet = j["lookTargetSet"].b;
    ReadBools(j["ikOn"], p.ikOn, 4); ReadBools(j["ikSet"], p.ikSet, 4);
    ReadNums(j["ikTarget"], &p.ikTarget[0][0], 12); ReadNums(j["ikRot"], &p.ikRot[0][0], 36);
    ReadNums(j["footRoll"], p.footRoll, 2);
    ReadBools(j["poleOn"], p.poleOn, 4); ReadBools(j["poleSet"], p.poleSet, 4); ReadNums(j["poleTarget"], &p.poleTarget[0][0], 12);
    p.hipsOn = j["hipsOn"].b; p.hipsSet = j["hipsSet"].b;
    ReadNums(j["hipsTarget"], p.hipsTarget, 3); ReadNums(j["hipsRot"], p.hipsRot, 9);
    p.posSet = j["posSet"].b; ReadNums(j["pos"], p.pos, 3);
    if (Has(j, "stayOnGround")) p.stayOnGround = j["stayOnGround"].b;
    ReadNums(j["rot"], p.rot, 9); ReadNums(j["homeRot"], p.homeRot, 9); ReadNums(j["scale"], p.scale, 3);
    if (Has(j, "yaw")) p.yaw = float(j["yaw"].n);
    if (Has(j, "tailSway")) p.tailSway = float(j["tailSway"].n);
    // a scene saved while Uma 0 was not shown (a stock car) has her unplaced: no turn (all zero) or no place. Loaded
    // onto an Uma car she lay at 0 0 0 (Vasya session 32): placed at her car instead
    float r2 = 0;
    for (int i = 0; i < 9; ++i) r2 += p.rot[i] * p.rot[i];
    if (r2 < 0.5f) p.posSet = false;
}

void WriteFk(Writer& w, bool on, const bool* groupOn, const float (*curl)[5], const float* handCurl, const std::map<std::string, FkBone>& bones) {
    w.Open('{');
    w.Key("on"); w.Bool(on); w.Key("groupOn"); w.Bools(groupOn, kFkGroups);
    w.Key("curl"); w.Nums(&curl[0][0], 10); w.Key("handCurl"); w.Nums(handCurl, 2);
    w.Key("bones"); w.Open('[');
    for (const auto& [name, b] : bones) {
        w.Open('{');
        w.Key("name"); w.Str(name); w.Key("frozen"); w.Bool(b.frozen);
        const float q[4] = {b.base.x, b.base.y, b.base.z, b.base.w};
        w.Key("base"); w.Nums(q, 4); w.Key("euler"); w.Nums(b.euler, 3);
        w.Close('}');
    }
    w.Close(']');
    w.Close('}');
}

void ReadFk(const core::Json& fk, bool& on, bool* groupOn, float (*curl)[5], float* handCurl, std::map<std::string, FkBone>& bones) {
    on = fk["on"].b;
    if (Has(fk, "groupOn")) ReadBools(fk["groupOn"], groupOn, kFkGroups);
    ReadNums(fk["curl"], &curl[0][0], 10); ReadNums(fk["handCurl"], handCurl, 2);
    for (const core::Json& jb : fk["bones"].a) {
        FkBone b;
        b.frozen = jb["frozen"].b;
        float q[4] = {0, 0, 0, 1};
        ReadNums(jb["base"], q, 4);
        b.base = {q[0], q[1], q[2], q[3]};
        ReadNums(jb["euler"], b.euler, 3);
        bones[jb["name"].str()] = b;
    }
}

void WriteObjKeys(Writer& w, const std::vector<ObjKey>& keys) {
    w.Key("keys"); w.Open('[');
    for (const ObjKey& k : keys) {
        w.Open('{'); w.Key("t"); w.Num(k.t); w.Key("interp"); w.Num(k.interp);
        w.Key("v"); w.Nums(k.v.data(), int(k.v.size())); w.Close('}');
    }
    w.Close(']');
}
void ReadObjKeys(const core::Json& j, std::vector<ObjKey>& keys) {
    for (const core::Json& jk : j["keys"].a) {
        ObjKey k; k.t = float(jk["t"].n); k.interp = int(jk["interp"].n);
        for (const core::Json& x : jk["v"].a) k.v.push_back(float(x.n));
        keys.push_back(k);
    }
}

}  // namespace

bool SaveSceneFile(const std::string& file, const SceneFile& s) {
    Writer w;
    w.Open('{');
    w.Key("version"); w.Num(SceneFile::kVersion);
    if (s.haveView) {
        w.Key("view"); w.Open('{');
        w.Key("eye"); w.Nums(s.eye, 3); w.Key("yaw"); w.Num(s.yaw); w.Key("pitch"); w.Num(s.pitch);
        w.Close('}');
    }
    w.Key("cameras"); w.Open('[');
    for (const RenderCam& cm : s.cams) {
        w.Open('{');
        w.Key("name"); w.Str(cm.name); w.Key("eye"); w.Nums(cm.eye, 3); w.Key("rot"); w.Nums(cm.rot, 9); w.Key("fov"); w.Num(cm.fov);
        w.Key("passepartout"); w.Num(cm.passepartout);
        if (cm.orbit) {  // session 41
            w.Key("orbit"); w.Num(1); w.Key("orbitSpeed"); w.Num(cm.orbitSpeed); w.Key("orbitPivot"); w.Nums(cm.orbitPivot, 3);
            w.Key("orbitEye"); w.Nums(cm.orbitEye, 3); w.Key("orbitRot"); w.Nums(cm.orbitRot, 9);
        }
        if (!cm.video.file.empty()) {
            const CamVideo& v = cm.video;
            w.Key("video"); w.Open('{');
            w.Key("file"); w.Str(v.file); w.Key("on"); w.Num(v.on ? 1 : 0); w.Key("opacity"); w.Num(v.opacity);
            w.Key("fit"); w.Num(v.fit); w.Key("byFrame"); w.Num(v.byFrame ? 1 : 0); w.Key("start"); w.Num(v.start);
            w.Key("sound"); w.Num(v.sound ? 1 : 0); w.Key("volume"); w.Num(v.volume);
            w.Close('}');
        }
        WriteObjKeys(w, cm.keys);
        w.Close('}');
    }
    w.Close(']');
    w.Key("ambient"); w.Num(s.ambient);
    if (s.mode >= 0) { w.Key("mode"); w.Num(s.mode); }
    if (!s.addedCars.empty()) {
        w.Key("cars"); w.Open('[');
        for (const StudioCar& c : s.addedCars) {
            w.Open('{');
            w.Key("model"); w.Str(c.model); w.Key("name"); w.Str(c.name);
            w.Key("pos"); w.Nums(c.pos, 3); w.Key("rot"); w.Nums(c.rot, 9);
            w.Key("steer"); w.Num(c.steer); w.Key("spin"); w.Num(c.spin); w.Key("susp"); w.Nums(c.susp, 4);
            w.Key("slide"); w.Nums(&c.slide[0][0], 8); w.Key("body"); w.Nums(c.body, 3); w.Key("autoRoll"); w.Bool(c.autoRoll);
            w.Key("groups"); w.Open('[');
            for (int g = 0; g < StudioCar::kGroups; ++g) { w.Open('{'); WriteObjKeys(w, c.keys[g]); w.Close('}'); }
            w.Close(']');
            w.Close('}');
        }
        w.Close(']');
    }
    if (s.haveCar) {
        const StudioCar& c = s.car;
        w.Key("car"); w.Open('{');
        w.Key("type"); w.Str(c.type); w.Key("pos"); w.Nums(c.pos, 3); w.Key("rot"); w.Nums(c.rot, 9);
        w.Key("steer"); w.Num(c.steer); w.Key("spin"); w.Num(c.spin); w.Key("susp"); w.Nums(c.susp, 4);
        w.Key("slide"); w.Nums(&c.slide[0][0], 8); w.Key("body"); w.Nums(c.body, 3); w.Key("autoRoll"); w.Bool(c.autoRoll);
        w.Key("groups"); w.Open('[');  // keys per channel group (PackCarGroup order)
        for (int g = 0; g < StudioCar::kGroups; ++g) { w.Open('{'); WriteObjKeys(w, c.keys[g]); w.Close('}'); }
        w.Close(']');
        w.Close('}');
    }
    if (!s.playerKind.empty()) {
        w.Key("player"); w.Open('{'); w.Key("kind"); w.Str(s.playerKind); w.Key("name"); w.Str(s.playerName); w.Close('}');
        if (!s.origin.empty()) { w.Key("origin"); w.Str(s.origin); }
    }
    w.Key("lights"); w.Open('[');
    for (const StudioLight& li : s.lights) {
        w.Open('{');
        w.Key("name"); w.Str(li.name); w.Key("kind"); w.Num(li.kind); w.Key("pos"); w.Nums(li.pos, 3);
        w.Key("rot"); w.Nums(li.rot, 9); w.Key("color"); w.Nums(li.color, 3); w.Key("strength"); w.Num(li.strength);
        WriteObjKeys(w, li.keys);
        w.Close('}');
    }
    w.Close(']');
    w.Key("timeline"); w.Open('{');
    w.Key("fps"); w.Num(s.timeline.fps); w.Key("end"); w.Num(s.timeline.end); w.Key("loop"); w.Bool(s.timeline.loop);
    w.Key("audio"); w.Str(s.timeline.audio); w.Key("audioOffset"); w.Num(s.timeline.audioOffset); w.Key("audioVolume"); w.Num(s.timeline.audioVolume);
    w.Key("markers"); w.Open('[');
    for (const Marker& mk : s.timeline.markers) {
        w.Open('{'); w.Key("t"); w.Num(mk.t); w.Key("name"); w.Str(mk.name); w.Key("cam"); w.Num(mk.cam);
        if (mk.uma >= 0) { w.Key("uma"); w.Num(mk.uma); w.Key("outfit"); w.Str(mk.outfit); }
        w.Close('}');
    }
    w.Close(']');
    w.Close('}');
    w.Key("umas"); w.Open('[');
    for (const SceneUmaFile& u : s.umas) {
        w.Open('{');
        w.Key("slot"); w.Str(u.slot); w.Key("outfit"); w.Str(u.outfit);
        w.Key("pose"); WritePose(w, u.pose);
        w.Key("fk"); WriteFk(w, u.fkOn, u.groupOn, u.curl, u.handCurl, u.bones);
        w.Key("keys"); w.Open('[');  // animator keys (M1)
        for (const AnimKey& k : u.keys) {
            w.Open('{');
            w.Key("t"); w.Num(k.t); w.Key("interp"); w.Num(k.interp);
            w.Key("pose"); WritePose(w, k.s.pose);
            w.Key("fk"); WriteFk(w, k.s.fkOn, k.s.groupOn, k.s.curl, k.s.handCurl, k.s.bones);
            if (!k.ch.empty()) {  // per-channel keys (session 29); none = a whole-pose key (older files)
                w.Key("ch"); w.Open('[');
                for (const std::string& c : k.ch) w.Str(c);
                w.Close(']');
            }
            w.Close('}');
        }
        w.Close(']');
        w.Close('}');
    }
    w.Close(']');
    w.Close('}');
    FILE* f = nullptr;
    if (fopen_s(&f, file.c_str(), "wb") != 0 || !f) return false;
    const bool ok = fwrite(w.out.data(), 1, w.out.size(), f) == w.out.size();
    fclose(f);
    return ok;
}

bool LoadSceneFile(const std::string& file, SceneFile& s, std::string* error) {
    FILE* f = nullptr;
    if (fopen_s(&f, file.c_str(), "rb") != 0 || !f) { if (error) *error = "cannot open"; return false; }
    std::string text; char buf[65536];
    for (size_t got; (got = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, got);
    fclose(f);
    std::string err;
    const core::Json j = core::Json::Parse(text, &err);
    if (!err.empty()) { if (error) *error = err; return false; }
    if (int(j["version"].n) > SceneFile::kVersion) { if (error) *error = "made by a newer NFS Umamusume"; return false; }
    s = SceneFile();
    if (Has(j, "view")) {
        s.haveView = true;
        ReadNums(j["view"]["eye"], s.eye, 3);
        s.yaw = float(j["view"]["yaw"].n); s.pitch = float(j["view"]["pitch"].n);
    }
    for (const core::Json& jc : j["cameras"].a) {
        RenderCam cm;
        cm.name = jc["name"].str();
        ReadNums(jc["eye"], cm.eye, 3); ReadNums(jc["rot"], cm.rot, 9);
        if (Has(jc, "fov")) cm.fov = float(jc["fov"].n);
        if (Has(jc, "passepartout")) cm.passepartout = float(jc["passepartout"].n);
        if (Has(jc, "orbit")) {
            cm.orbit = jc["orbit"].n != 0; cm.orbitSpeed = float(jc["orbitSpeed"].n);
            ReadNums(jc["orbitPivot"], cm.orbitPivot, 3); ReadNums(jc["orbitEye"], cm.orbitEye, 3); ReadNums(jc["orbitRot"], cm.orbitRot, 9);
        }
        if (Has(jc, "video")) {
            const core::Json& jv = jc["video"];
            cm.video.file = jv["file"].str();
            if (Has(jv, "on")) cm.video.on = jv["on"].n != 0;
            if (Has(jv, "opacity")) cm.video.opacity = float(jv["opacity"].n);
            if (Has(jv, "fit")) cm.video.fit = int(jv["fit"].n);
            if (Has(jv, "byFrame")) cm.video.byFrame = jv["byFrame"].n != 0;
            if (Has(jv, "start")) cm.video.start = float(jv["start"].n);
            if (Has(jv, "sound")) cm.video.sound = jv["sound"].n != 0;
            if (Has(jv, "volume")) cm.video.volume = float(jv["volume"].n);
        }
        ReadObjKeys(jc, cm.keys);
        s.cams.push_back(cm);
    }
    if (Has(j, "ambient")) s.ambient = float(j["ambient"].n);
    if (Has(j, "mode")) s.mode = int(j["mode"].n);
    if (Has(j, "cars"))
        for (const core::Json& jc : j["cars"].a) {
            StudioCar c;
            c.model = jc["model"].str(); c.type = c.model;
            if (Has(jc, "name")) c.name = jc["name"].str();
            ReadNums(jc["pos"], c.pos, 3); ReadNums(jc["rot"], c.rot, 9);
            c.steer = float(jc["steer"].n); c.spin = float(jc["spin"].n); ReadNums(jc["susp"], c.susp, 4);
            if (Has(jc, "slide")) ReadNums(jc["slide"], &c.slide[0][0], 8);
            if (Has(jc, "body")) ReadNums(jc["body"], c.body, 3);
            if (Has(jc, "autoRoll")) c.autoRoll = jc["autoRoll"].b;
            if (Has(jc, "groups"))
                for (int g = 0; g < StudioCar::kGroups && g < int(jc["groups"].a.size()); ++g) ReadObjKeys(jc["groups"].a[g], c.keys[g]);
            c.placed = true;
            if (!c.model.empty()) s.addedCars.push_back(c);
        }
    if (Has(j, "car")) {
        const core::Json& jc = j["car"];
        StudioCar& c = s.car;
        s.haveCar = true;
        c.type = jc["type"].str(); ReadNums(jc["pos"], c.pos, 3); ReadNums(jc["rot"], c.rot, 9);
        c.steer = float(jc["steer"].n); c.spin = float(jc["spin"].n); ReadNums(jc["susp"], c.susp, 4);
        if (Has(jc, "slide")) ReadNums(jc["slide"], &c.slide[0][0], 8);
        if (Has(jc, "body")) ReadNums(jc["body"], c.body, 3);
        if (Has(jc, "autoRoll")) c.autoRoll = jc["autoRoll"].b;
        if (Has(jc, "groups")) {
            for (int g = 0; g < StudioCar::kGroups && g < int(jc["groups"].a.size()); ++g) ReadObjKeys(jc["groups"].a[g], c.keys[g]);
        } else {  // (earlier session 33 files: one key held the whole car) -> every group keyed at those frames
            std::vector<ObjKey> whole; ReadObjKeys(jc, whole);
            for (const ObjKey& k : whole) {
                StudioCar t = c; UnpackCar(k.v, t);
                for (int g = 0; g < StudioCar::kGroups; ++g) { ObjKey kg = k; kg.v = PackCarGroup(t, g); c.keys[g].push_back(kg); }
            }
        }
    }
    if (Has(j, "player")) { s.playerKind = j["player"]["kind"].str(); s.playerName = j["player"]["name"].str(); }
    if (Has(j, "origin")) s.origin = j["origin"].str();
    for (const core::Json& jl : j["lights"].a) {
        StudioLight li;
        li.name = jl["name"].str(); li.kind = int(jl["kind"].n);
        ReadNums(jl["pos"], li.pos, 3); ReadNums(jl["rot"], li.rot, 9); ReadNums(jl["color"], li.color, 3);
        if (Has(jl, "strength")) li.strength = float(jl["strength"].n);
        ReadObjKeys(jl, li.keys);
        s.lights.push_back(li);
    }
    if (Has(j, "timeline")) {
        const core::Json& jt = j["timeline"];
        if (Has(jt, "fps")) s.timeline.fps = float(jt["fps"].n);
        if (Has(jt, "end")) s.timeline.end = float(jt["end"].n);
        if (Has(jt, "loop")) s.timeline.loop = jt["loop"].b;
        s.timeline.audio = jt["audio"].str();
        if (Has(jt, "audioOffset")) s.timeline.audioOffset = float(jt["audioOffset"].n);
        if (Has(jt, "audioVolume")) s.timeline.audioVolume = float(jt["audioVolume"].n);
        for (const core::Json& jm : jt["markers"].a) {
            Marker mk; mk.t = float(jm["t"].n); mk.name = jm["name"].str(); mk.cam = int(jm["cam"].n);
            if (jm["uma"].type == core::Json::Number) { mk.uma = int(jm["uma"].n); mk.outfit = jm["outfit"].str(); }
            s.timeline.markers.push_back(mk);
        }
    }
    for (const core::Json& ju : j["umas"].a) {
        SceneUmaFile u;
        u.slot = ju["slot"].str(); u.outfit = ju["outfit"].str();
        ReadPose(ju["pose"], u.pose);
        ReadFk(ju["fk"], u.fkOn, u.groupOn, u.curl, u.handCurl, u.bones);
        for (const core::Json& jk : ju["keys"].a) {
            AnimKey k;
            k.t = float(jk["t"].n); k.interp = int(jk["interp"].n);
            ReadPose(jk["pose"], k.s.pose);
            for (bool& g : k.s.groupOn) g = true;
            ReadFk(jk["fk"], k.s.fkOn, k.s.groupOn, k.s.curl, k.s.handCurl, k.s.bones);
            for (const core::Json& jc : jk["ch"].a) k.ch.push_back(jc.str());
            std::sort(k.ch.begin(), k.ch.end());
            u.keys.push_back(k);
        }
        s.umas.push_back(u);
    }
    if (s.umas.empty()) { if (error) *error = "no Umas in it"; return false; }
    return true;
}

}  // namespace studio
