// NFSUma.asi — Umamusume characters in NFS games. One ASI for every supported game (game::Detect).
// Phase 1: one character stands at the player car and plays a looping clip, drawn with the game's shaders.
// Layout like other UG2 mods: Scripts\NFSUma.asi + NFSUma.ini (logs: NFSUmaLogs\<run>\), data in Scripts\NFSUmaData\: one folder per
// Uma slot (<SLOT>\UG2\ = DBM.bin + GEOMETRY.BIN, <SLOT>\outfits\<model folder>\), sound\, UmaUG2_FE.BIN (shared)
// (built locally by tools/extractor, never shipped).
#include <windows.h>
#include <psapi.h>
#include "Version.h"
#pragma comment(lib, "psapi.lib")
#include <io.h>
#include <share.h>
#include <cstdio>
#include <string>
#include "game/Game.h"
#include "studio/Studio.h"
#include "studio/StudioUi.h"
#include "studio/Ik.h"
#include "studio/SceneFile.h"
#include "render/ToonShader.h"
#include "studio/Undo.h"
#include "studio/Anim.h"
#include "audio/Track.h"
#include "audio/VideoClip.h"
#include "studio/Recorder.h"
#include "render/SelectionOutline.h"
#include "render/CharacterRenderer.h"
#include "gameplay/Runner.h"
#include "audio/Footsteps.h"
#include "audio/VoicePlayer.h"
#include "gameplay/VoiceLines.h"
#include "gameplay/Training.h"
#include "render/Subtitles.h"
#include "core/MiniJson.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <atomic>
#include <mutex>
#include <thread>
#include <commdlg.h>  // Add new audio (GetOpenFileNameA); WIN32_LEAN_AND_MEAN leaves it out
#pragma comment(lib, "comdlg32.lib")
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "winmm.lib")
#include <vector>
#include <timeapi.h>

namespace {

std::atomic<DWORD> g_gameThreadId{0};  // the thread running the world step (debug profiler)
DWORD WINAPI ProfileThread(LPVOID);

render::CharacterRenderer g_chara;  // [Character] Folder: her model until an outfit is fitted
bool g_loadTried = false;
std::vector<std::string> g_outfitFolders;  // every slot's outfits, one after another ([CarSlots] SlotNOutfits), "" = default
struct SlotOutfits { int first, count, last; };  // its range in g_outfitFolders; last = last one fitted in the menus
std::vector<SlotOutfits> g_slotOutfits;          // by slot (InstallCarSlots order)
std::vector<std::string> g_slotNames;            // by slot: its type name = its NFSUmaData folder
std::vector<std::string> g_slotDisplay;          // by slot: the Uma's name (subtitles)
std::vector<std::string> g_outfitNames;          // by outfit (as g_outfitFolders): its menu name
std::vector<float> g_slotScale;  // per Uma slot: her height / 160.7529 (slots.json "height")
int g_studioOutfit0 = -1;                        // studio: her own Uma's outfit picked in the panel (-1 = her car's)
// Outfits load on demand (91 Umas x ~30 outfits, ~70 MB of decoded textures each, in a 32-bit game): the fitted one
// is prepared on a worker thread (one at a time), uploaded on the game's thread, and the last kKeptOutfits are kept.
// The previous model stays drawn until the new one is ready.
constexpr size_t kKeptOutfits = 6;  // her + up to 3 AI Umas (session 15) + menu turntable
struct LoadedOutfit { std::unique_ptr<render::CharacterRenderer> chara; uint32_t lastUse; };
std::map<int, LoadedOutfit> g_outfitCharas;  // game thread only
int g_loadingOutfit = -1;                    // outfit being prepared by OutfitThread, -1 = none
std::unique_ptr<render::CharacterRenderer> g_loadingChara;
std::atomic<bool> g_loadingDone{false};
uint32_t g_outfitClock = 0;


LARGE_INTEGER g_t0, g_freq;
// The studio's clock for her blinks, springs and a playing clip: real seconds, except while rendering, when it moves
// one video frame per rendered frame (Vasya: blinks came out fast - a frame takes longer to make than to show)
float g_renderClock = -1;
float StudioNow(bool studio) {
    if (studio && g_renderClock >= 0) return g_renderClock;
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    return float(double(now.QuadPart - g_t0.QuadPart) / double(g_freq.QuadPart));
}
std::string g_dir;      // Scripts\NFSUmaData\ (slot folders)
std::string g_asiBase;  // Scripts\UmaNFS (+ .ini)
// debug: Scripts\NFSUma.showslots = slot cars (hers too) drawn by the game, not hidden
bool ShowSlots() {
    static const bool s = GetFileAttributesA((g_asiBase + ".showslots").c_str()) != INVALID_FILE_ATTRIBUTES;
    return s;
}
std::string g_runDir;   // Scripts\NFSUmaLogs\<this run>\ (log, crash dump)
game::RenderMode g_mode = game::RenderMode::Custom;

// NFSUma.ini next to the asi
struct Config {
    std::string chara = "UWEEK\\outfits\\chara_1001_00", model = "chara_1001_00.umamdl", clip = "run02_base.umaanim";
    int modeKey = VK_F7;
    bool hidePlayerCar = false;  // test aid from before the car slots (their geometry is empty): hides any player car
    bool runner = true;         // Phase 2b: she runs, the car's driving input is off (variant A)
    bool aiRunners = true;      // [AI] Runners: AI Umas run with their own runner (session 17), else they drive as cars
    float aiJog = 6.0f;         // [AI] FinishJog: m/s an AI Uma jogs at after the finish
    float aiPace = 1.03f;       // [AI] Pace: AI Umas' cruise and spurt speed x this (session 20: equal stats were easy to leave)
    int drawUmas = 16;          // [AI] DrawUmas: the nearest this many other Umas are drawn (1..32)
    bool tankMode = false;      // [Runner] TankMode: she shoves cars aside, else she is light in collisions (Game::SetUmaTank)
    bool gauge = true;          // [Hud] Gauge: the game's tach shows her stride rate, the NOS gauge her HP
    float dialMax = 4.0f;       // [Hud] DialMax: strides per second at the end of the dial (UMA_STRIDELINES is drawn for 4)
    float clipSpeed = 18.0f;    // m/s at which the run clip plays at 1x (feet don't slide), Uma units
    float speedScale = 2.5f;    // world speed = Uma speed * this (20 m/s cruise -> 180 km/h in UG2)
    std::string idleClip = "chr1001_00_idle01_loop.umaanim";
    // gaits below the race run, file:m/s (planted-foot speed, tools/extractor/clip_speed.py, 2026-11-09)
    // (run10 cheerful with arms forward and overrun01 race cool-down did not fit, Vasya 2026-11-09)
    std::string gaits = "homewalk01_loop.umaanim:0.84, eve_type00_run06_loop.umaanim:2.5, "
                        "eve_type00_run05_loop.umaanim:4.13";
    // [Character] CruiseGait: the race run she cruises in (rac_type01_run05_base, leaned 43 deg vs run02's 23), file:m/s;
    // blended in from 80 % to 100 % of her own cruise speed, so every Uma cruises in it whatever her Speed (Vasya 2026-11-16)
    std::string cruiseGait = "run05_base.umaanim:20";
    // [Character] SpurtGait: the race's last-spurt run (leaned far forward), file:m/s; blended in above her cruise
    // speed (rac_type01_run03_base, planted foot 1.18x run02's: 18 * 1.18)
    std::string spurtGait = "run03_base.umaanim:21.3";
    std::string idleVariants = "chr1001_00_mot01_loop.umaanim, chr1001_00_mot03_loop.umaanim, chr1001_00_mot04_loop.umaanim";
    float idleVariantAfter = 8;  // seconds standing before a variant plays
    float idleVariantFor = 6;    // seconds a variant plays (whole loops, at least one)
    bool blink = true;            // [Render] Blink
    bool worldGazeCamera = false; // [Render] WorldGazeCamera: in the world too she looks at the camera (else ahead)
    float gazeCameraAfter = 3;    // [Render] GazeCameraAfter: seconds standing still before she looks at the camera (0 off)
    std::string steps;           // [Sound] Steps: footstep WAVs in the NFSUmaData sound folder
    float stepVolume = 0.45f, stepPhase = 0.0f;
    bool shadow = true;
    int firstPerson = 4;  // [Camera] FirstPersonView: game view type shown from her eyes (-1 = off)
    float eyeUp = 0.07f, eyeForward = 0.12f, lookDown = 0.0f;  // [Camera] LookDown: degrees below level  // [Camera] EyeUp / EyeForward: eyes from the Head bone (metres)
    bool springs = true;  // [Render] Springs: hair / ears / tail / skirt spring bones
    bool showColliders = false;   // [Debug] ShowColliders: her spring colliders drawn as lines
    float hairColliderScale = 0.9f;  // [Render] HairColliderScale: hair colliders' radius x this
    float hairCapsuleMaxRadius = 0.1f;  // [Render] HairCapsuleMaxRadius: hair ignores thicker capsules (m)
    float hairColliderMaxRadius = 1.0f;  // [Render] HairColliderMaxRadius: hair ignores bigger colliders (m)
    bool hairCollisions = true;  // [Render] HairCollisions: hair / ears against her body colliders
    float tailSway = 0.3f;  // [Render] TailSway: the game's idle tail sway while she stands, 0..1
    float windBase = 0.0f, windFullSpeed = 20.0f;  // [Render] Wind, WindFullSpeed: spring wind strength
    bool skirtPush = true;  // [Render] SkirtPush: knees push the skirt open
    // [Voice]: her lines (NFSUmaData\<SLOT>\voice\, tools/extractor/make_voice.py)
    bool voice = true;          // Enabled
    float voiceVolume = 0.9f;   // Volume 0..1
    float homeEvery = 35;       // HomeEvery: seconds between menu lines (randomised 0.7x..1.3x)
    float crashSpeed = 12;      // CrashSpeed: world m/s she must be running at for a wall hit to count
    float crashDrop = 0.45f;    // CrashDrop: share of that speed lost in one step = a hard hit
    int voiceKey = VK_F8;       // NextKey: the next menu line at once (0 = off)
    bool subtitles = true;      // Subtitles
    bool nativeSubtitles = true;  // NativeSubtitles (UMA_HUD.fng; 0: drawn by us)
    bool subtitleHook = true;   // SubtitleHook (0: drawn from the world draw, no EndScene hook)
    float subtitleSize = 1;     // SubtitleSize: 1 = 3.2% of the screen height
} g_cfg;

gameplay::Runner g_runner;
audio::Footsteps g_steps;
bool g_gameDriven = false;  // the game moves the car (NIS, countdown): animate to its motion, don't drive
bool g_runnerReady = false;

// Voice lines: one at a time, of one slot (the speaker); that slot's model plays the line's motion, face and lip sync.
audio::VoicePlayer g_voice;
std::map<int, gameplay::VoiceLines> g_voiceLines;  // by slot, loaded on first use (game thread)
int g_speaker = -1;
const gameplay::VoiceLines::Line* g_line = nullptr;  // the line playing (nullptr = none)
std::atomic<bool> g_crash{false};                    // a hard wall hit (SimTick), spoken by the next draw
// game events (Game::InstallVoiceEvents), spoken by the next draw: index into kEventVoice, -1 = none
// race intro NIS: a pre-race line; GO: start; crossing the line: win / result; ending NIS: postwin / postrace (other
// lines than at the line, Vasya 2026-11-14)
const char* const kEventVoice[] = {"prerace", "start", "win", "result", "notice", "postwin", "postrace"};
std::atomic<int> g_voiceEvent{-1};
std::atomic<int> g_lastPlace{0};
void OnNis(int which) { g_voiceEvent = which == 0 ? 0 : (g_lastPlace == 1 ? 5 : 6); }
void OnGo() { g_voiceEvent = 1; g_lastPlace = 0; }
void OnFinish(int place) { g_lastPlace = place; g_voiceEvent = place == 1 ? 2 : 3; }
void OnMessage() { g_voiceEvent = 4; }

gameplay::VoiceLines* SlotVoice(int slot) {
    if (slot < 0 || slot >= int(g_slotNames.size())) return nullptr;
    auto it = g_voiceLines.find(slot);
    if (it == g_voiceLines.end()) {
        it = g_voiceLines.emplace(slot, gameplay::VoiceLines()).first;
        if (!it->second.Load(g_dir + g_slotNames[slot] + "\\voice\\")) printf("[Uma] voice: none for %s\n", g_slotNames[slot].c_str());
    }
    return it->second.Empty() ? nullptr : &it->second;
}

bool Say(int slot, const char* category) {
    if (!g_cfg.voice) return false;
    gameplay::VoiceLines* v = SlotVoice(slot);
    const gameplay::VoiceLines::Line* l = v ? v->Pick(category) : nullptr;
    if (!l || !g_voice.Play(v->Dir() + l->wav, g_cfg.voiceVolume)) return false;
    g_speaker = slot;
    g_line = l;
    if (g_cfg.subtitles && !l->text.empty())
        render::subtitles::Show(slot < int(g_slotDisplay.size()) ? g_slotDisplay[slot] : "", l->text);
    printf("[Uma] says (%s, %.1f s): %s\n", category, g_voice.Length(), l->text.c_str());
    return true;
}

float SmoothStep(float a, float b, float x) {
    float t = std::min(std::max((x - a) / (b - a), 0.0f), 1.0f);
    return t * t * (3 - 2 * t);
}

// Idle + a ladder of gaits (walk, jog, slow run, race run) picked by ground speed: only neighbouring gaits blend,
// so each plays near its own speed (walk + race run alone left a band where one played too fast and the other too
// slow, Vasya 2026-11-09). All gaits share one normalised cycle phase so the feet stay in step while they blend;
// idle keeps its own time. Gait speeds are the clips' planted-foot speeds (tools/extractor/clip_speed.py).
struct Locomotion {
    struct Gait { int clip; float speed; };
    std::vector<Gait> gaits;   // sorted by speed
    std::vector<float> eased;  // per gait blend weight, eased
    int idle = -1;
    float phase = 0, idleT = 0, sIdle = 1;
    // last-spurt run: replaces the gaits from spurtFrom (her cruise speed, set each frame; off when 0) to 2.5 m/s over
    // cruise run: replaces the gaits from 80 % to 100 % of spurtFrom
    int spurtClip = -1, cruiseClip = -1;
    float spurtV = 21.3f, cruiseV = 20.0f, spurtFrom = 0, sSpurt = 0, sCruise = 0;
    std::vector<render::CharacterRenderer::Layer> layers;

    void Init(render::CharacterRenderer& c, const std::string& dir, const std::string& idleFile,
              const std::string& gaitList, float runV, const std::string& variantFiles, float after,
              const std::string& extraFiles = "", const std::string& spurtGait = "", const std::string& cruiseGait = "") {
        idle = idleFile.empty() ? -1 : c.AddClip(idleFile);
        variantAfter = after;
        auto each = [](const std::string& list, auto fn) {  // comma-separated, trimmed
            size_t a = 0;
            while (a < list.size()) {
                size_t b = list.find(',', a);
                if (b == std::string::npos) b = list.size();
                std::string f = list.substr(a, b - a);
                f.erase(0, f.find_first_not_of(' ')); f.erase(f.find_last_not_of(' ') + 1);
                if (!f.empty()) fn(f);
                a = b + 1;
            }
        };
        each(gaitList, [&](const std::string& item) {  // file:speed
            size_t colon = item.rfind(':');
            if (colon == std::string::npos) return;
            int k = c.AddClip(item.substr(0, colon));
            if (k >= 0) gaits.push_back({k, float(atof(item.c_str() + colon + 1))});
        });
        if (c.GetClip(0)) gaits.push_back({0, runV});  // the character's main clip = race run
        auto overlay = [&](const std::string& item, int& clip, float& v, const char* what) {  // file:speed
            const size_t colon = item.rfind(':');
            if (colon == std::string::npos) return;
            clip = c.AddClip(item.substr(0, colon));
            v = float(atof(item.c_str() + colon + 1));
            if (clip >= 0) printf("[Uma] %s gait %s at %.2f m/s\n", what, item.substr(0, colon).c_str(), v);
        };
        overlay(spurtGait, spurtClip, spurtV, "spurt");
        overlay(cruiseGait, cruiseClip, cruiseV, "cruise");
        std::sort(gaits.begin(), gaits.end(), [](const Gait& a, const Gait& b) { return a.speed < b.speed; });
        eased.assign(gaits.size(), 0);
        for (const auto& g : gaits) printf("[Uma] gait %s at %.2f m/s\n", c.GetClip(g.clip)->name.c_str(), g.speed);
        each(variantFiles, [&](const std::string& item) {  // [start>]loop[>end][;face morphs] (clips.txt variant=)
            const size_t semi = item.find(';');
            std::string files = item.substr(0, semi);
            int s = -1, e = -1;
            const size_t a = files.find('>'), b = files.rfind('>');
            if (a != std::string::npos && b != a) {  // start>loop>end: the motion's own way in and out
                s = c.AddClip(files.substr(0, a));
                e = c.AddClip(files.substr(b + 1));
                files = files.substr(a + 1, b - a - 1);
            }
            int k = c.AddClip(files);
            if (k < 0) return;
            if (s < 0 || e < 0) s = e = -1;
            c.SetOnce(s); c.SetOnce(e);
            variants.push_back(k);
            starts.push_back(s);
            endings.push_back(e);
            faces.push_back(semi == std::string::npos ? std::vector<uma::FaceWeight>{}
                                                      : uma::ParseFace(item.substr(semi + 1)));
        });
        each(extraFiles, [&](const std::string& item) {  // voice line motions (clips.txt extra=)
            int k = c.AddClip(item);
            if (k >= 0) extras[item] = k;
        });
    }
    // a voice line's motion: plays (looping) while she stands, until StopLine; face = its expression
    void PlayLine(const std::string& clip, const std::vector<uma::FaceWeight>& face) {
        auto it = extras.find(clip);
        lineClip = it != extras.end() ? it->second : -1;
        lineName = clip;
        lineFace = face;
        lineOn = true;
        lineT = 0;
        variantOn = false;  // the line takes over from an idle variant
    }
    void StopLine() { lineOn = false; }
    // strides per second at a steady speed: Layers' cadence with the gait weights settled (the HUD red arc starts at
    // her cruise cadence, so the needle reaches the red only in the spurt)
    float CadenceAt(float speed, const render::CharacterRenderer& c) const {
        const size_t n = gaits.size();
        if (!n) return 0;
        auto len = [&](int clip) { const uma::Clip* k = c.GetClip(clip); return k ? k->Length() : 1.0f; };
        auto rate = [&](size_t g) {
            float r = std::max(speed / gaits[g].speed, 0.6f);
            return (g + 1 < n ? std::min(r, 1.6f) : r) / len(gaits[g].clip);
        };
        size_t g = 0;
        while (g + 1 < n && speed >= gaits[g + 1].speed) ++g;
        float cps = rate(g);
        if (g + 1 < n) {
            const float t = SmoothStep(gaits[g].speed, gaits[g + 1].speed, speed);
            cps = (1 - t) * rate(g) + t * rate(g + 1);
        }
        // the cruise run takes over near her cruise speed, as in Layers (the arc started above the needle, Vasya 2026-11-16)
        if (cruiseClip >= 0 && spurtFrom > 0) {
            const float t = SmoothStep(0.8f * spurtFrom, spurtFrom, speed);
            cps = (1 - t) * cps + t * std::max(speed / cruiseV, 0.6f) / len(cruiseClip);
        }
        return cps;
    }
    // speed is signed: negative plays the gait backwards (Vasya: walking back looked like walking forward)
    const render::CharacterRenderer::Layer* Layers(float signedSpeed, float dt, const render::CharacterRenderer& c) {
        const float speed = std::fabs(signedSpeed);
        const size_t n = gaits.size();
        auto len = [&](int clip) { const uma::Clip* k = c.GetClip(clip); return k ? k->Length() : 1.0f; };
        // targets from speed, eased over ~0.2 s: her start dash crosses the bands in a few hundredths of a second,
        // which looked like a snap (Vasya 2026-11-09)
        const float firstV = n ? gaits[0].speed : 1.0f;
        float tIdle = idle >= 0 ? 1 - SmoothStep(0.1f, std::max(0.6f * firstV, 0.2f), speed) : 0;
        std::vector<float> target(n, 0.0f);
        if (n) {
            size_t g = 0;
            while (g + 1 < n && speed >= gaits[g + 1].speed) ++g;
            if (g + 1 < n) {
                float t = SmoothStep(gaits[g].speed, gaits[g + 1].speed, speed);
                target[g] = 1 - t; target[g + 1] = t;
            } else {
                target[g] = 1;
            }
        }
        float k = std::min(dt * 8.0f, 1.0f);
        if (sIdle > 0.99f && tIdle < 0.99f) phase = 0;  // leaving the idle: start the gait at its first frame
        sIdle += (tIdle - sIdle) * k;
        float sum = 0;
        for (size_t g = 0; g < n; ++g) { eased[g] += (target[g] - eased[g]) * k; sum += eased[g]; }
        const float wIdle = sIdle, moving = 1 - wIdle;
        // cycles per second: each gait at speed / its speed, kept within 0.6x..1.6x (the top gait may go faster)
        float cps = 0;
        for (size_t g = 0; g < n && sum > 1e-4f; ++g) {
            float rate = std::max(speed / gaits[g].speed, 0.6f);
            if (g + 1 < n) rate = std::min(rate, 1.6f);
            cps += eased[g] / sum * rate / len(gaits[g].clip);
        }
        const float tSpurt = spurtClip >= 0 && spurtFrom > 0 && signedSpeed > 0
                           ? SmoothStep(spurtFrom + 0.3f, spurtFrom + 2.5f, speed) : 0.0f;
        sSpurt += (tSpurt - sSpurt) * std::min(dt * 4.0f, 1.0f);
        const float tCruise = cruiseClip >= 0 && spurtFrom > 0 && signedSpeed > 0
                            ? SmoothStep(0.8f * spurtFrom, spurtFrom, speed) : 0.0f;
        sCruise += (tCruise - sCruise) * std::min(dt * 4.0f, 1.0f);
        if (cruiseClip >= 0) cps = (1 - sCruise) * cps + sCruise * std::max(speed / cruiseV, 0.6f) / len(cruiseClip);
        if (spurtClip >= 0) cps = (1 - sSpurt) * cps + sSpurt * std::max(speed / spurtV, 0.6f) / len(spurtClip);
        float before = phase;
        if (moving > 1e-3f) phase += dt * (signedSpeed < 0 ? -cps : cps);
        strideRate = moving * cps;  // strides (gait cycles) per second: the HUD gauge's needle
        // two foot landings per cycle, at stepPhase and stepPhase + 0.5
        stepped = false;
        if (moving > 0.3f)
            for (float s : {stepPhase, stepPhase + 0.5f, stepPhase + 1.0f})
                if ((before < s && phase >= s) || (before >= s && phase < s)) stepped = true;  // either way
        // loudness: 0 = walk, 1 = the fastest gait
        stepRun = n > 1 ? SmoothStep(gaits[0].speed, gaits[n - 1].speed * 0.5f, speed) : 0;
        phase -= std::floor(phase);
        idleT += dt;
        // standing still long enough: play one of her idle variants for a few seconds (whole loops), then back
        bool still = tIdle > 0.99f;
        standT = still ? standT + dt : 0;
        if (!still) variantOn = false;
        if (still && !variantOn && !lineOn && !variants.empty() && standT > variantAfter) {
            const size_t v = next++ % variants.size();
            current = variants[v];
            curStart = starts[v]; curEnd = endings[v];
            float l = len(current);
            loopLen = l * std::max(1.0f, std::ceil(variantFor / l));
            variantLeft = loopLen + (curStart >= 0 ? len(curStart) + len(curEnd) : 0);
            variantT = 0; variantOn = true;
        }
        if (variantOn && (variantLeft -= dt) <= 0) { variantOn = false; standT = 0; }
        // with its own start and end the variant fades back to the idle as the end clip finishes, not after it
        const float fadeOut = curStart >= 0 ? 0.25f : 0.0f;
        sVariant += ((variantOn && variantLeft > fadeOut ? 1.0f : 0.0f) - sVariant) * std::min(dt * 4.0f, 1.0f);
        variantT += dt;
        // the clip and its time for the variant clock: start > loops > end (the end held on its last frame)
        int vClip = current; float vT = variantT;
        if (curStart >= 0) {
            const float ls = len(curStart), le = len(curEnd);
            if (variantT < ls) vClip = curStart;
            else if (variantT < ls + loopLen) vT = variantT - ls;
            else { vClip = curEnd; vT = std::min(variantT - ls - loopLen, le); }
        }
        sLine += ((lineOn ? 1.0f : 0.0f) - sLine) * std::min(dt * 4.0f, 1.0f);
        lineT += dt;
        if (lineOn) standT = 0;  // no variant right after a line
        const float body = lineClip >= 0 ? sLine : 0.0f;  // a line without a motion keeps the idle
        layers.clear();
        layers.push_back({idle, idleT, wIdle * (1 - sVariant) * (1 - body)});
        layers.push_back({vClip, vT, wIdle * sVariant * (1 - body)});
        layers.push_back({lineClip, lineT, wIdle * body});
        for (size_t g = 0; g < n; ++g)
            layers.push_back({gaits[g].clip, phase * len(gaits[g].clip),
                              sum > 1e-4f ? moving * (1 - sSpurt) * (1 - sCruise) * eased[g] / sum : 0});
        layers.push_back({cruiseClip, cruiseClip >= 0 ? phase * len(cruiseClip) : 0, moving * (1 - sSpurt) * sCruise});
        layers.push_back({spurtClip, spurtClip >= 0 ? phase * len(spurtClip) : 0, moving * sSpurt});
        return layers.data();
    }
    int LayerCount() const { return int(layers.size()); }
    // Another outfit of the same Uma takes over (customization Outfit list): keep the clock, so her idle and
    // variant go on instead of starting again. Her outfits have the same clips in the same order (clips.txt).
    void TakeTimingFrom(const Locomotion& o) {
        phase = o.phase; idleT = o.idleT; sIdle = o.sIdle; standT = o.standT; sSpurt = o.sSpurt; sCruise = o.sCruise;
        if (eased.size() == o.eased.size()) eased = o.eased;
        variantT = o.variantT; variantLeft = o.variantLeft; sVariant = o.sVariant; variantOn = o.variantOn; next = o.next;
        loopLen = o.loopLen;
        for (size_t k = 0; k < o.variants.size() && k < variants.size(); ++k)
            if (o.variants[k] == o.current) { current = variants[k]; curStart = starts[k]; curEnd = endings[k]; }
        if (o.lineOn) { PlayLine(o.lineName, o.lineFace); lineT = o.lineT; }  // the outfit line goes on
        sLine = o.sLine;
    }
    std::map<std::string, int> extras;  // voice line motions by file name
    int lineClip = -1;
    std::string lineName;
    std::vector<uma::FaceWeight> lineFace;
    bool lineOn = false;
    float lineT = 0, sLine = 0;
    std::vector<int> variants;            // loop clip per variant
    std::vector<int> starts, endings;     // its start / end clip (-1: loop only)
    int curStart = -1, curEnd = -1;
    float loopLen = 0;                    // seconds of loops in the variant playing
    std::vector<std::vector<uma::FaceWeight>> faces;  // per variant: its expression (face_type_data), may be empty
    int current = -1, next = 0;
    // the expression of the variant playing and its blend weight (follows the variant's crossfade)
    const std::vector<uma::FaceWeight>* Face(float& weight) const {
        if (sLine > 0.01f && !lineFace.empty()) { weight = sLine; return &lineFace; }  // a line's face first
        for (size_t k = 0; k < variants.size() && k < faces.size(); ++k)
            if (variants[k] == current && !faces[k].empty()) { weight = sVariant; return &faces[k]; }
        weight = 0;
        return nullptr;
    }
    float variantAfter = 8, variantFor = 6, standT = 0, variantT = 0, variantLeft = 0, sVariant = 0;
    bool variantOn = false;
    bool stepped = false;    // a foot landed this frame
    float strideRate = 0;    // strides per second (one gait cycle = one stride)
    float stepRun = 0;       // 0 = walking, 1 = running
    float stepPhase = 0.0f;  // cycle phase of the first foot landing (NFSUma.ini [Sound] StepPhase)
} g_locomotion;  // the [Character] Folder model's

// Each model has its own clips (an Uma's own idles differ in number and order), so each has its own Locomotion.
std::map<const render::CharacterRenderer*, std::unique_ptr<Locomotion>> g_locos;  // game thread only
std::unique_ptr<Locomotion> g_loadingLoco;

// An outfit folder may name its own idle clips in clips.txt (tools/extractor/make_idles.py):
//   idle=<file>   variants=<file>, <file>...   or one line per variant: variant=<file>[;<face morphs>]
//   (part.id.side*weight, space separated: its expression); without it (or a key) the [Character] ini values
void FolderClips(const std::string& dir, std::string& idle, std::string& variants, std::string& extras) {
    idle = g_cfg.idleClip; variants = g_cfg.idleVariants; extras.clear();
    FILE* f = nullptr;
    if (fopen_s(&f, (dir + "clips.txt").c_str(), "r") || !f) return;
    char line[2048];
    bool sawVariant = false;
    while (fgets(line, sizeof line, f)) {
        std::string l = line;
        l.erase(l.find_last_not_of("\r\n ") + 1);
        if (l.rfind("idle=", 0) == 0) idle = l.substr(5);
        else if (l.rfind("variants=", 0) == 0) variants = l.substr(9);
        else if (l.rfind("extra=", 0) == 0) extras += (extras.empty() ? "" : ", ") + l.substr(6);  // voice line motions
        else if (l.rfind("variant=", 0) == 0) {  // variant=<file>[;<face morphs>], one per line, replace variants=
            if (!sawVariant) variants.clear();
            sawVariant = true;
            variants += (variants.empty() ? "" : ", ") + l.substr(8);
        }
    }
    fclose(f);
}

// Settings (session 16): the player's Scripts\NFSUma.ini first, then the mod's Scripts\NFSUmaData\NFSUma.data.ini
// (models, tuning curves; replaced by every deploy), then the code's default. Other files are read as they are.
std::string IniString(const std::string& ini, const char* sec, const char* key, const std::string& def) {
    std::string buf(8192, char(0));
    const bool user = ini == g_asiBase + ".ini";
    const char* none = "\x01";
    buf.resize(GetPrivateProfileStringA(sec, key, user ? none : def.c_str(), &buf[0], DWORD(buf.size()), ini.c_str()));
    if (user && buf == none) {
        buf.assign(8192, char(0));
        buf.resize(GetPrivateProfileStringA(sec, key, def.c_str(), &buf[0], DWORD(buf.size()), (g_dir + "NFSUma.data.ini").c_str()));
    }
    return buf;
}
int IniInt(const std::string& ini, const char* sec, const char* key, int def) {
    const std::string v = IniString(ini, sec, key, std::to_string(def));
    return v.empty() ? def : atoi(v.c_str());
}

gameplay::UmaStats g_iniStats;  // [Stats]: used for a slot without training data
gameplay::Training g_training;  // Phase 4: per slot start stats + what she trained
bool g_statsDirty = false;      // a training changed a slot's stats: the runner takes them again

// Training of a profile: Scripts\NFSUmaData\saves\<profile>.ini (not under SAVEGAMES: the profile list may take a
// folder there for a profile). Profile names are what the game allows in file names.
std::string TrainingFile(const char* profile) { return g_dir + "saves\\" + profile + ".ini"; }

// Called every frame: a new / loaded / switched profile brings its own training.
void FollowProfile() {
    static std::string current = "\x01";  // never a real name: the first call loads
    game::Current->DropStaleSavedCars();  // before any car select builds its list from them
    const char* p = game::Current->ProfileName();
    if (current == p) return;
    const bool hadNone = current.empty();
    current = p;
    // first save made from a no-profile start (game asks to create one, maybe over an old name): she keeps
    // what she trained there (Vasya 2026-11-19)
    if (*p) g_training.Load(TrainingFile(p), hadNone);
    else g_training.Load("");  // no profile: untrained
    g_statsDirty = true;
}

// The player's current stats (AI Umas scale to them, session 20) and a counter bumped on each change.
gameplay::UmaStats g_playerStats;
int g_playerStatsVer = 0;

// Her stats -> runner, then any [Runner] handling key overrides what the stats give (tests / tuning).
void SetRunnerStats(const gameplay::UmaStats& st, const char* from) {
    g_playerStats = st;
    ++g_playerStatsVer;
    const std::string ini = g_asiBase + ".ini";
    auto F = [&](const char* key, float def) {
        return float(atof(IniString(ini, "Runner", key, std::to_string(def)).c_str()));
    };
    auto& rp = g_runner.params;
    rp.FromStats(st);
    rp.blockSlack = g_cfg.tankMode ? 3.0f : 1.0f;
    rp.topSpeed = F("TopSpeed", rp.topSpeed);
    rp.sprintSpeed = F("SprintSpeed", rp.sprintSpeed);
    rp.accel = F("Accel", rp.accel);
    rp.startDash = F("StartDash", rp.startDash);
    rp.brakeDecel = F("BrakeDecel", rp.brakeDecel);
    rp.coastDecel = F("CoastDecel", rp.coastDecel);
    rp.turnRateLow = F("TurnRateLow", rp.turnRateLow);
    rp.turnRateHigh = F("TurnRateHigh", rp.turnRateHigh);
    rp.steerResponse = F("SteerResponse", rp.steerResponse);
    printf("[Uma] stats (%s) spd %.0f sta %.0f pow %.0f gut %.0f wit %.0f -> top %.1f sprint %.1f accel %.1f "
           "turn %.1f..%.1f HP %.0f\n", from, st.speed, st.stamina, st.power, st.guts, st.wit, rp.topSpeed,
           rp.sprintSpeed, rp.accel, rp.turnRateLow, rp.turnRateHigh, rp.maxHp);
}

// The driven Uma's stats: her slot's start stats + what this car trained (gameplay::Training), else [Stats].
gameplay::UmaStats SlotStats(int slot, uint32_t trainingId) {
    return g_training.Has(slot) ? g_training.Stats(slot, trainingId) : g_iniStats;
}

void LoadConfig() {
    std::string ini = g_asiBase + ".ini";
    g_cfg.chara = IniString(ini, "Character", "Folder", g_cfg.chara);
    g_cfg.model = IniString(ini, "Character", "Model", g_cfg.model);
    g_cfg.clip = IniString(ini, "Character", "Clip", g_cfg.clip);
    int mode = IniInt(ini, "Render", "Mode", 3);
    // only two modes offered (Vasya 2026-11-17): 1 game lit, 4 toon + road light; anything else -> 4
    g_mode = game::RenderMode(mode == 1 ? 1 : 4);
    g_cfg.modeKey = IniInt(ini, "Render", "ModeKey", VK_F4);  // F7 belongs to ZMenu
    g_cfg.shadow = IniInt(ini, "Render", "Shadow", 1) != 0;
    g_cfg.firstPerson = IniInt(ini, "Camera", "FirstPersonView", g_cfg.firstPerson);
    g_cfg.eyeUp = float(atof(IniString(ini, "Camera", "EyeUp", "0.07").c_str()));
    g_cfg.eyeForward = float(atof(IniString(ini, "Camera", "EyeForward", "0.12").c_str()));
    g_cfg.lookDown = float(atof(IniString(ini, "Camera", "LookDown", "0").c_str()));
    g_cfg.springs = IniInt(ini, "Render", "Springs", 1) != 0;
    g_cfg.hairCollisions = IniInt(ini, "Render", "HairCollisions", 1) != 0;
    g_cfg.hairColliderScale = float(atof(IniString(ini, "Render", "HairColliderScale", "0.9").c_str()));
    g_cfg.hairColliderMaxRadius = float(atof(IniString(ini, "Render", "HairColliderMaxRadius", "1").c_str()));
    g_cfg.hairCapsuleMaxRadius = float(atof(IniString(ini, "Render", "HairCapsuleMaxRadius", "0.1").c_str()));
    g_cfg.showColliders = IniInt(ini, "Debug", "ShowColliders", 0) != 0;
    g_cfg.tailSway = float(atof(IniString(ini, "Render", "TailSway", "0.3").c_str()));
    g_cfg.windBase = float(atof(IniString(ini, "Render", "Wind", "0").c_str()));
    g_cfg.windFullSpeed = float(atof(IniString(ini, "Render", "WindFullSpeed", "20").c_str()));
    g_cfg.skirtPush = IniInt(ini, "Render", "SkirtPush", 1) != 0;
    g_cfg.hidePlayerCar = IniInt(ini, "Debug", "HidePlayerCar", 0) != 0;
    g_cfg.blink = IniInt(ini, "Render", "Blink", 1) != 0;
    g_cfg.worldGazeCamera = IniInt(ini, "Render", "WorldGazeCamera", 0) != 0;
    g_cfg.gazeCameraAfter = float(atof(IniString(ini, "Render", "GazeCameraAfter", "3").c_str()));
    auto F = [&](const char* key, float def) {
        return float(atof(IniString(ini, "Runner", key, std::to_string(def)).c_str()));
    };
    g_cfg.runner = IniInt(ini, "Runner", "Enabled", 1) != 0;
    g_cfg.tankMode = IniInt(ini, "Runner", "TankMode", 0) != 0;
    g_cfg.aiRunners = IniInt(ini, "AI", "Runners", 1) != 0;
    g_cfg.aiJog = std::max(float(atof(IniString(ini, "AI", "FinishJog", "6").c_str())), 0.0f);
    g_cfg.aiPace = std::max(float(atof(IniString(ini, "AI", "Pace", "1.03").c_str())), 0.5f);
    g_cfg.drawUmas = std::min(std::max(IniInt(ini, "AI", "DrawUmas", 16), 1), 32);
    g_cfg.gauge = IniInt(ini, "Hud", "Gauge", 1) != 0;
    g_cfg.dialMax = std::max(0.5f, float(atof(IniString(ini, "Hud", "DialMax", "4.0").c_str())));
    g_cfg.clipSpeed = F("ClipSpeed", g_cfg.clipSpeed);
    g_cfg.idleClip = IniString(ini, "Character", "IdleClip", g_cfg.idleClip);
    g_cfg.gaits = IniString(ini, "Character", "Gaits", g_cfg.gaits);
    g_cfg.spurtGait = IniString(ini, "Character", "SpurtGait", g_cfg.spurtGait);
    g_cfg.cruiseGait = IniString(ini, "Character", "CruiseGait", g_cfg.cruiseGait);
    g_cfg.idleVariants = IniString(ini, "Character", "IdleVariants", g_cfg.idleVariants);
    g_cfg.idleVariantAfter = F("IdleVariantAfter", g_cfg.idleVariantAfter);
    g_cfg.idleVariantFor = F("IdleVariantFor", g_cfg.idleVariantFor);
    g_cfg.steps = IniString(ini, "Sound", "Steps", g_cfg.steps);
    g_cfg.stepVolume = float(atof(IniString(ini, "Sound", "StepVolume", "0.45").c_str()));
    g_cfg.stepPhase = float(atof(IniString(ini, "Sound", "StepPhase", "0.0").c_str()));
    auto V = [&](const char* key, float def) {
        return float(atof(IniString(ini, "Voice", key, std::to_string(def)).c_str()));
    };
    g_cfg.voice = IniInt(ini, "Voice", "Enabled", 1) != 0;
    g_cfg.voiceVolume = V("Volume", g_cfg.voiceVolume);
    g_cfg.homeEvery = std::max(V("HomeEvery", g_cfg.homeEvery), 5.0f);
    g_cfg.crashSpeed = V("CrashSpeed", g_cfg.crashSpeed);
    g_cfg.crashDrop = V("CrashDrop", g_cfg.crashDrop);
    g_cfg.voiceKey = IniInt(ini, "Voice", "NextKey", VK_F8);
    g_cfg.subtitles = IniInt(ini, "Voice", "Subtitles", 1) != 0;
    g_cfg.subtitleHook = IniInt(ini, "Voice", "SubtitleHook", 1) != 0;
    g_cfg.nativeSubtitles = IniInt(ini, "Voice", "NativeSubtitles", 1) != 0;
    g_cfg.subtitleSize = V("SubtitleSize", g_cfg.subtitleSize);
    g_cfg.speedScale = F("SpeedScale", g_cfg.speedScale);
    auto S = [&](const char* key, float def) {
        return float(atof(IniString(ini, "Stats", key, std::to_string(def)).c_str()));
    };
    gameplay::StatCurve& sc = gameplay::g_statCurve;  // [Runner] how stats become speed
    sc.cruiseUntrained = F("CruiseUntrained", sc.cruiseUntrained);
    sc.cruiseTrained = F("CruiseTrained", sc.cruiseTrained);
    sc.marginUntrained = F("SpurtMarginUntrained", sc.marginUntrained);
    sc.marginTrained = F("SpurtMarginTrained", sc.marginTrained);
    sc.exponent = std::max(F("StatCurveExponent", sc.exponent), 0.05f);
    gameplay::UmaStats& st = g_iniStats;  // [Stats]: a slot without training data
    st.speed = S("Speed", st.speed); st.stamina = S("Stamina", st.stamina); st.power = S("Power", st.power);
    st.guts = S("Guts", st.guts); st.wit = S("Wit", st.wit);
    SetRunnerStats(st, "ini");
    printf("[Uma] runner %d, speed scale %.2f, clip speed %.1f\n", g_cfg.runner, g_cfg.speedScale, g_cfg.clipSpeed);
    printf("[Uma] config: %s\\%s clip %s, mode %d, mode key 0x%X, hide car %d\n", g_cfg.chara.c_str(),
           g_cfg.model.c_str(), g_cfg.clip.c_str(), int(g_mode), g_cfg.modeKey, g_cfg.hidePlayerCar);
}

bool GameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

bool Key(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// Once per world step, before the game moves cars. Keyboard for now: arrows / WASD, Shift = last spurt.
float g_worldTime = 0;  // world seconds: stops while paused (animation and footsteps follow it)

constexpr float kCarTouchSlack = -0.3f;  // m/s per step against a moving body, TankMode 0 (Uma units)
float g_lastCmd = 0, g_lastPos[2] = {};  // the runner's world speed last step, the car's position (wall hits)

// AI Umas run (session 17, step 1): each Uma slot car the AI drives gets its own runner with her slot's stats; the
// car's AI steers, the runner sets the forward speed. Speed brain (session 20): cruise, gentle braking on the car AI's
// hard brakes, chase bursts while behind the player, final spurt when her HP lasts to the finish.
// a recording or a playback starts (Game::ReplayGeneration, session 41): the AI Umas and her runner start over at
// their next step, the same way in both, so the replay's world matches the recorded one step by step
bool g_aiStartOver = false, g_runnerStartOver = false;
struct AiUma {
        gameplay::Runner r; int slot = -1; float lastSeen = 0;
        float lastProgress = -1, rate = 0;  // race share per second, smoothed
        bool spurt = false, burst = false;
        float lastDiag = 0;
        int statsVer = -1;
        float stuck = 0, backUp = 0;  // seconds stopped against something; seconds left backing out
        float finishSpeed = -1;       // past the line: easing down to a jog (-1 = still racing)
};
std::map<uintptr_t, AiUma> g_ais;  // by car (file scope: replay snapshots copy it, session 41)
void StepAiUmas(float dt) {
    using Ai = AiUma;
    auto& ais = g_ais;
    if (g_aiStartOver) { ais.clear(); g_aiStartOver = false; }  // recording / playback start: as at the race's first step
    game::Game* g = game::Current;
    game::Game::OtherUma others[64];  // every Uma runs, drawn or not (Ug2Online: up to 40 players)
    const int n = g_cfg.runner && g_cfg.aiRunners ? g->OtherUmas(others, 64) : 0;
    const float playerProgress = n ? g->PlayerRaceProgress() : -1;
    for (int i = 0; i < n; ++i) {
        const auto& o = others[i];
        Ai& a = ais[o.id];
        a.lastSeen = g_worldTime;
        // her stats follow the player's training (Vasya 2026-11-18): each stat = the player's x 0.85..1.05 (fixed per
        // car), never below her own slot's start stats; recomputed when the player's stats change
        if (a.slot != o.slot || a.statsVer != g_playerStatsVer) {
            const bool fresh = a.slot != o.slot;
            a.slot = o.slot;
            a.statsVer = g_playerStatsVer;
            const float f = 0.85f + 0.20f * float((uint32_t(o.id) * 2654435761u) >> 16 & 0xFFFF) / 65535.0f;
            gameplay::UmaStats st = SlotStats(o.slot, 0);
            const gameplay::UmaStats& pl = g_playerStats;
            st.speed = std::max(st.speed, pl.speed * f);
            st.stamina = std::max(st.stamina, pl.stamina * f);
            st.power = std::max(st.power, pl.power * f);
            st.guts = std::max(st.guts, pl.guts * f);
            st.wit = std::max(st.wit, pl.wit * f);
            a.r.params.FromStats(st);
            a.r.params.topSpeed *= g_cfg.aiPace;
            a.r.params.sprintSpeed *= g_cfg.aiPace;
            a.r.params.blockSlack = g_cfg.tankMode ? 3.0f : 1.0f;
            if (fresh) { a.r.Reset(0); a.r.RefillHp(); }
            printf("[Uma] AI Uma %08X slot %d: stats x%.2f of the player's (spd %.0f) -> cruise %.1f m/s\n",
                   unsigned(o.id), o.slot, f, st.speed, a.r.params.topSpeed);
        }
        gameplay::RunnerInput in;
        in.throttle = 1;
        // speed brain (session 20, Vasya: "own AI controller", speed only; the game's AI keeps steering). She runs her
        // cruise and ignores the car AI's throttle (it lifts all the time: she fell behind an equal player). Only a hard
        // brake (a corner the car AI can't take at speed) slows her, gently: a runner's brake plants her feet
        // (60 m/s^2); never from a near stop (that walks backwards).
        // session 20 (AIDIAG): at her pace the car AI's corners need real braking, else she hits walls, spins, gets
        // reset; brake from 0.3 of the AI's brake, up to half her runner brake
        // (own steering slows her for the route's bends in DriveOtherUma: the car AI's brake no longer used)
        if (o.raceProgress < 0) {
            a.lastProgress = -1; a.rate = 0; a.spurt = false; a.burst = false;
        } else {
            // final spurt: seconds to the finish from her progress rate vs seconds her HP lasts at spurt speed
            if (a.lastProgress >= 0 && o.raceProgress >= a.lastProgress && dt > 0)
                a.rate += ((o.raceProgress - a.lastProgress) / dt - a.rate) * std::min(dt * 0.5f, 1.0f);
            a.lastProgress = o.raceProgress;
            const auto& p = a.r.params;
            const float x = p.sprintSpeed - p.topSpeed + 12.0f;
            const float hpSeconds = a.r.Hp() / (20.0f * x * x / 144.0f);
            const float left = a.rate > 1e-5f ? (1.0f - o.raceProgress) / a.rate : 1e9f;
            if (!a.spurt && o.raceProgress > 0.5f && left < 0.9f * hpSeconds) {
                a.spurt = true;
                printf("[Uma] AI Uma %08X last spurt at %.0f %% (%.0f s left, HP for %.0f s)\n", unsigned(o.id),
                       o.raceProgress * 100, left, hpSeconds);
            }
            // pace against the player: behind her by more than 1 % of the race -> chase on spare HP (a burst from
            // >= 50 % HP down to 30 %, so the final spurt keeps some); level or ahead -> cruise and save HP
            const float hpShare = a.r.Hp() / std::max(p.maxHp, 1.0f);
            const bool behind = playerProgress >= 0 && playerProgress - o.raceProgress > 0.01f;
            if (a.burst && (hpShare < 0.3f || !behind)) a.burst = false;
            else if (!a.burst && behind && hpShare >= 0.5f && o.raceProgress > 0.03f) a.burst = true;
            in.sprint = a.spurt || a.burst;
        }
        a.r.Step(in, dt, std::max(o.speed, o.groundSpeed) / g_cfg.speedScale);
        // unstick (session 20, AIDIAG: she pressed into a wall at 0 m/s for good, others piled in behind): stopped for
        // 1.5 s in a race -> back out for 1.2 s, then run again from a stand
        const float carSpeed = std::max(o.speed, o.groundSpeed) / g_cfg.speedScale;
        float cmd = a.r.Speed();
        // past the finish (all laps done, Vasya 2026-11-20: they ran on at race pace): no sprint, ease down at 4 m/s^2
        // to a jog and keep it (stopping on the racing line would block the ones still racing)
        if (o.raceProgress >= 0.9999f) {
            if (a.finishSpeed < 0) {
                a.finishSpeed = cmd;
                printf("[Uma] AI Uma %08X finished: easing down to a jog\n", unsigned(o.id));
            }
            a.finishSpeed = std::max(a.finishSpeed - 4.0f * dt, std::min(g_cfg.aiJog, a.finishSpeed));
            cmd = a.finishSpeed;
            a.r.SetSpeed(cmd);
            a.spurt = a.burst = false;
        } else a.finishSpeed = -1;
        if (a.backUp > 0) {
            a.backUp -= dt;
            cmd = -4.0f;
            if (a.backUp <= 0) { a.r.SetSpeed(0); a.stuck = 0; }
        } else if (o.raceProgress >= 0 && carSpeed < 1.0f) {
            if ((a.stuck += dt) > 1.5f) { a.backUp = 1.2f; printf("[Uma] AI Uma %08X stuck: backing out\n", unsigned(o.id)); }
        } else a.stuck = 0;
        const bool driven = g->DriveOtherUma(o.id, cmd * g_cfg.speedScale);
        // not ours this step (pre-race, or far away on the game's simple mover): keep the car's speed so she picks up
        // from it when the physics mover is back; HP kept in a race (a refill every step made bursts free)
        if (!driven) {
            a.r.SetSpeed(std::max(o.speed, o.groundSpeed) / g_cfg.speedScale);
            if (o.raceProgress < 0) a.r.RefillHp();
        }
    }
    for (auto it = ais.begin(); it != ais.end();)  // cars gone (race over, despawned)
        it = g_worldTime - it->second.lastSeen > 2 ? ais.erase(it) : std::next(it);
}

// Replay snapshots (session 41): everything of ours that steers the world, at the start of a step
struct SimSnap {
    gameplay::Runner runner;
    float lastPos[2] = {}, lastCmd = 0, worldTime = 0;
    bool runnerReady = false, gameDriven = false;
    bool aiStartOver = false, runnerStartOver = false;  // asked for, not done yet (the race's first step)
    std::map<uintptr_t, AiUma> ais;
    std::vector<uint8_t> game;  // the game layer's own (Game::SaveRaceSim)
};
std::map<uint32_t, SimSnap> g_simSnaps;  // while recording: by the game's world clock (Game::WorldClock)
void SimTick(float dt) {
    {   // replays (session 41): a recording or playback start. Mid-race replays begin a few seconds back with the
        // world put back there, and the race resumes where it was after one: our state as it was at that world time,
        // kept while recording. Not kept (a race's start, a replay from its start): everything starts over
        game::Game* gg = game::Current;
        static int replayGen = -1;
        const int rg = gg->ReplayGeneration();
        const uint32_t clock = gg->WorldClock();
        if (rg != replayGen) {
            if (replayGen >= 0) {
                // a new race's recording starts at GO, the game still driving (countdown): nothing kept is hers. The
                // clock starts again with each race load, so an old race's state could sit at this very value
                if (gg->ReplayRecording() && g_gameDriven) g_simSnaps.clear();
                const auto it = g_simSnaps.find(clock);
                if (it != g_simSnaps.end()) {
                    const SimSnap& s = it->second;
                    g_runner = s.runner; g_lastPos[0] = s.lastPos[0]; g_lastPos[1] = s.lastPos[1]; g_lastCmd = s.lastCmd;
                    g_worldTime = s.worldTime; g_runnerReady = s.runnerReady; g_gameDriven = s.gameDriven;
                    g_ais = s.ais;
                    gg->LoadRaceSim(s.game);
                    g_aiStartOver = s.aiStartOver; g_runnerStartOver = s.runnerStartOver;
                    printf("[Uma] replay: our state put back to world clock %u (%zu kept)\n", clock, g_simSnaps.size());
                } else {
                    g_aiStartOver = true; g_runnerStartOver = true; gg->ResetRaceSim();
                    if (gg->ReplayRecording()) g_simSnaps.clear();  // a new recording (race start)
                    printf("[Uma] replay: no state kept at world clock %u (%zu kept): starting over\n", clock, g_simSnaps.size());
                }
            }
            replayGen = rg;
        }
        if (gg->ReplayRecording()) {  // kept at this step's start, the last 2 minutes or so
            SimSnap& s = g_simSnaps[clock];
            s.runner = g_runner; s.lastPos[0] = g_lastPos[0]; s.lastPos[1] = g_lastPos[1]; s.lastCmd = g_lastCmd;
            s.worldTime = g_worldTime; s.runnerReady = g_runnerReady; s.gameDriven = g_gameDriven;
            s.aiStartOver = g_aiStartOver; s.runnerStartOver = g_runnerStartOver;
            s.ais = g_ais;
            s.game = gg->SaveRaceSim();
            // the oldest go, but never the race's start: a replay may begin there however long the race is
            while (g_simSnaps.size() > 8000) g_simSnaps.erase(std::next(g_simSnaps.begin()));
        }
    }
    g_worldTime += dt;
    game::Current->SetUmaTank(g_cfg.tankMode);
    StepAiUmas(dt);
    if (!g_gameThreadId) g_gameThreadId = GetCurrentThreadId();
    game::Game* g = game::Current;
    game::Game::PlayerMotion m;
    // only an Uma's car slot is hers: any other car drives (and sounds) like a car. A car swap makes a new car with
    // its own input on, so nothing has to be switched back.
    const bool hers = g->PlayerIsCarSlot();
    g->SetPlayerEngineMuted(g_cfg.runner && hers);
    g->SetPlayerHeadlightPatch(!hers);
    g->SetPlayerRunnerRules(g_cfg.runner && hers);  // no engine heat / blown engine / "totalled" for her
    float lastCmd = g_lastCmd;
    g_lastCmd = 0;  // set again at the end of a step she ran
    if (!g_cfg.runner || !hers || !g->GetPlayerMotion(m)) {
        g_runnerReady = false;
        if (!hers) g->SetHudGauge({});  // any other car: the stock tach
        return;
    }
    // every step: SetInputMode(2) after menus / resets re-enables it. Drag keeps the car's input: its left / right
    // are the drag driver's lane changes (throttle and gears do nothing there: her speed is set below)
    g->SetPlayerDrivingInput(m.laneSteered);
    static int statsSlot = -2;  // her stats follow the Uma driven and that car's training
    static uint32_t statsId = 0;
    const int slot = g->PlayerSlot();
    const uint32_t id = g->PlayerTrainingId();
    if (slot != statsSlot || id != statsId || g_statsDirty) {
        statsSlot = slot;
        statsId = id;
        g_statsDirty = false;
        SetRunnerStats(SlotStats(slot, id), slot >= 0 && slot < int(g_slotNames.size()) ? g_slotNames[slot].c_str() : "ini");
        if (id) printf("[Uma] stats from car training id %08X\n", id);
    }
    if (g_gameDriven != !m.control) printf("[Uma] %s\n", m.control ? "runner in control" : "game drives the car (NIS / countdown)");
    g_gameDriven = !m.control;
    if (g_gameDriven) {  // NIS / countdown: the game moves the car; she stands ready (Vasya: no false start)
        g_runner.Reset(m.yaw);
        g_runner.RefillHp();  // intro NIS / countdown of a new or restarted race
        return;
    }
    if (m.laneSteered) g_runner.SetYaw(m.yaw);  // drag: the lane rail's heading
    float diff = std::fabs(std::remainder(m.yaw - g_runner.Yaw(), 6.2831853f));
    if (!g_runnerReady || diff > 0.5f) {  // first step, game reset or a hard spin in a crash: follow the car
        printf("[Uma] runner reset to yaw %.2f (was %.2f, ready %d)\n", m.yaw, g_runner.Yaw(), g_runnerReady);
        g_runner.Reset(m.yaw);
        if (!g_runnerReady) g_runner.RefillHp();  // back from the menus / another car (not a spin in a crash)
        g_runnerReady = true;
    }
    // her keys as 5 bits: throttle, brake, left, right, sprint (recorded into / played back from the game's replay)
    // From the game's own bindings (controls menu; last spurt = nitrous). A game without them: arrows / WASD, Shift.
    uint8_t bits = 0;
    game::Game::DriverControls dc;
    if (g->PlayerControls(dc)) {
        bits = (dc.throttle > 0.3f ? 1 : 0) | (dc.brake > 0.3f ? 2 : 0) | (dc.steer > 0.3f ? 4 : 0) |
               (dc.steer < -0.3f ? 8 : 0) | (dc.nitro ? 16 : 0);
        static uint8_t lastBits = 0;
        if (bits != lastBits) printf("[Uma] controls: throttle %.2f brake %.2f steer %.2f nitro %d\n", dc.throttle,
                                     dc.brake, dc.steer, int(dc.nitro));
        lastBits = bits;
    } else if (GameFocused()) {
        bits = (Key(VK_UP) || Key('W') ? 1 : 0) | (Key(VK_DOWN) || Key('S') ? 2 : 0) | (Key(VK_LEFT) || Key('A') ? 4 : 0) |
               (Key(VK_RIGHT) || Key('D') ? 8 : 0) | (Key(VK_SHIFT) ? 16 : 0);
    }
    // auto-test input (debug): Scripts\NFSUma.autorun holds keys while it exists, its text = W throttle, S brake,
    // A left, D right, F sprint (e.g. "W", "WF"; empty = W). Read once a second. Recorded into replays like keys.
    {
        static float checkT = 1;
        static uint8_t autoBits = 0;
        if ((checkT += dt) >= 1) {
            checkT = 0;
            autoBits = 0;
            if (FILE* f = fopen((g_asiBase + ".autorun").c_str(), "r")) {
                char text[16] = {};
                fread(text, 1, sizeof text - 1, f);
                fclose(f);
                autoBits = text[0] ? 0 : 1;
                for (const char* c = text; *c; ++c)
                    switch (toupper(*c)) {
                        case 'W': autoBits |= 1; break; case 'S': autoBits |= 2; break;
                        case 'A': autoBits |= 4; break; case 'D': autoBits |= 8; break; case 'F': autoBits |= 16; break;
                    }
            }
        }
        bits |= autoBits;
    }
    static bool replaying = false;
    const bool replay = g->ReplayInput(bits);
    if (replay != replaying) printf("[Uma] replay %s\n", replay ? "playing back her recorded input" : "over");
    replaying = replay;
    if (g_runnerStartOver) {  // recording / playback start (SimTick): standing, full HP, no wall hit carried over
        g_runnerStartOver = false;
        g_runner.Reset(m.yaw);
        g_runner.RefillHp();
        g_lastPos[0] = m.pos[0]; g_lastPos[1] = m.pos[1];
        lastCmd = 0;
        g_crash = false;
        printf("[Uma] runner starts over (replay recording / playback)\n");
    }
    gameplay::RunnerInput in;
    in.throttle = bits & 1 ? 1.0f : 0.0f;
    in.brake = bits & 2 ? 1.0f : 0.0f;
    // yaw grows counter-clockwise seen from above (Z up): left = +
    in.steer = m.laneSteered ? 0.0f : (bits & 4 ? 1.0f : 0.0f) - (bits & 8 ? 1.0f : 0.0f);  // drag: lanes are the game's
    in.sprint = (bits & 16) != 0;
    if (m.laneSteered) g->SetLaneChange((bits & 8 ? 1 : 0) - (bits & 4 ? 1 : 0));
    // A hard wall hit: she ran fast last step and the car's physics took most of that speed away in one step (the
    // runner itself never slows that quickly). Game-agnostic: only what GetPlayerMotion reports.
    // A respawn / reset also drops the speed: it moves the car far, a wall hit does not.
    const float moved = std::hypot(m.pos[0] - g_lastPos[0], m.pos[1] - g_lastPos[1]);
    g_lastPos[0] = m.pos[0]; g_lastPos[1] = m.pos[1];
    if (lastCmd > g_cfg.crashSpeed && m.forwardSpeed < lastCmd * (1 - g_cfg.crashDrop) && moved < lastCmd * dt * 2 + 1) {
        printf("[Uma] wall hit: %.1f -> %.1f m/s\n", lastCmd, m.forwardSpeed);
        g_crash = true;
    }
    // Against a car (TankMode off): no head start over what her body really did, so leaning on a car never adds up to
    // a shove (Vasya s19: at 50 kg she still pushed cars, because every step gave her her speed back)
    // Negative while touching: she can't even hold the speed the collision left her (the car's), so pressing on a car
    // dies out instead of keeping it rolling (s19: with 0 she still pushed, only slower; TankMode 1 pushes much harder).
    g_runner.params.blockSlack = !g_cfg.tankMode && g->PlayerTouchingDynamic() ? kCarTouchSlack : g_cfg.tankMode ? 3.0f : 1.0f;
    // runner in Uma units; the world gets speed * SpeedScale
    g_runner.Step(in, dt, std::max(m.forwardSpeed, m.groundSpeed) / g_cfg.speedScale);  // ground speed: sliding along a wall/car keeps her going
    g_lastCmd = g_runner.Speed() * g_cfg.speedScale;
    g->DrivePlayer(g_runner.Yaw(), g_runner.Speed() * g_cfg.speedScale, m.laneSteered);
    static float logT = 0;
    if ((logT += dt) > 2.0f) {
        logT = 0;
        printf("[Uma] runner speed %.2f (car %.2f m/s = %.0f km/h) yaw %.2f (car %.2f) HP %.0f%s\n", g_runner.Speed(),
               m.forwardSpeed, m.forwardSpeed * 3.6f, g_runner.Yaw(), m.yaw, g_runner.Hp(),
               g_runner.Exhausted() ? " exhausted" : "");
    }
}

// Loading. Decoding her textures on the game's thread froze the menu ~1 s for 4 outfits and would grow with every
// Uma (Vasya 2026-11-10). So everything that needs no device - models, clips, decoded textures - is prepared on a
// thread started at boot (the game is still on its intro then); the first draw only creates the D3D objects.
// Each model registers its own clips (packed for its own bones) in its own Locomotion (g_locos).
std::atomic<bool> g_prepared{false};

// Files several outfits share (deploy.ps1 puts each identical file once, in the most shared place): an outfit
// folder <SLOT>\outfits\<model>, then <SLOT>\shared (the Uma's clips, head textures, face), then GENERIC (generic
// body textures used by several Umas).
std::vector<std::string> SharedDirs(const std::string& folder) {
    std::vector<std::string> out;
    const size_t s = folder.find('\\');
    if (s != std::string::npos) out.push_back(g_dir + folder.substr(0, s) + "\\shared");
    out.push_back(g_dir + "GENERIC");
    return out;
}

DWORD WINAPI PrepareThread(void*) {
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    if (!g_chara.Prepare(g_dir + g_cfg.chara, g_cfg.model, g_cfg.clip, SharedDirs(g_cfg.chara))) {
        printf("[Uma] load failed: %s\n", g_chara.Error().c_str());
    } else {
        std::string idle, variants, extras;
        FolderClips(g_dir + g_cfg.chara + "\\", idle, variants, extras);
        g_locomotion.Init(g_chara, g_dir + g_cfg.chara + "\\", idle, g_cfg.gaits, g_cfg.clipSpeed, variants,
                          g_cfg.idleVariantAfter, extras, g_cfg.spurtGait, g_cfg.cruiseGait);
        g_locomotion.variantFor = g_cfg.idleVariantFor;
    }
    QueryPerformanceCounter(&b);
    printf("[Uma] prepared her model in %.0f ms (background)\n", double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_freq.QuadPart));
    g_prepared = true;
    return 0;
}

// Prepares g_loadingChara for g_loadingOutfit (set by the game thread, which waits for g_loadingDone).
DWORD WINAPI OutfitThread(void*) {
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    const std::string& folder = g_outfitFolders[g_loadingOutfit];
    render::CharacterRenderer& c = *g_loadingChara;
    if (c.Prepare(g_dir + folder, folder.substr(folder.find_last_of('\\') + 1) + ".umamdl", g_cfg.clip, SharedDirs(folder))) {
        LARGE_INTEGER m; QueryPerformanceCounter(&m);
        printf("[Uma] outfit %d: model + textures %.0f ms, clips next\n", g_loadingOutfit,
               double(m.QuadPart - a.QuadPart) * 1000.0 / double(g_freq.QuadPart));
        std::string idle, variants, extras;
        FolderClips(g_dir + folder + "\\", idle, variants, extras);
        g_loadingLoco = std::make_unique<Locomotion>();
        g_loadingLoco->Init(c, g_dir + folder + "\\", idle, g_cfg.gaits, g_cfg.clipSpeed, variants,
                            g_cfg.idleVariantAfter, extras, g_cfg.spurtGait, g_cfg.cruiseGait);
        g_loadingLoco->variantFor = g_cfg.idleVariantFor;
        g_loadingLoco->stepPhase = g_cfg.stepPhase;
    }
    QueryPerformanceCounter(&b);
    printf("[Uma] outfit %d (%s) prepared in %.0f ms (background)\n", g_loadingOutfit, folder.c_str(),
           double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_freq.QuadPart));
    g_loadingDone = true;
    return 0;
}

std::vector<bool> g_outfitFailed;  // not retried every frame

// Game thread: the model of outfit o if it is ready, else nullptr (and its load is started when nothing loads).
// The [Character] Folder model is outfit o's too when the folder is the same.
render::CharacterRenderer* OutfitModel(int o) {
    if (o < 0 || o >= int(g_outfitFolders.size()) || g_outfitFolders[o].empty() || g_outfitFolders[o] == g_cfg.chara)
        return g_chara.Ready() ? &g_chara : nullptr;
    if (auto it = g_outfitCharas.find(o); it != g_outfitCharas.end()) {
        it->second.lastUse = ++g_outfitClock;
        return it->second.chara.get();
    }
    if (g_loadingOutfit < 0 && !g_outfitFailed[o]) {
        g_loadingOutfit = o;
        g_loadingChara = std::make_unique<render::CharacterRenderer>();
        if (HANDLE t = CreateThread(nullptr, 0, OutfitThread, nullptr, 0, nullptr)) CloseHandle(t);
        else { g_loadingChara.reset(); g_loadingOutfit = -1; g_outfitFailed[o] = true; }
    }
    return nullptr;
}

// Per model: its last skinned pose (reused by the reflection pass) and spring / clock state. Several models are drawn
// in one frame on the car select turntable, so none of this can be global.
struct ModelState { const std::vector<game::DrawBatch>* batches = nullptr; D3DXMATRIX last; float lastT = -1; bool fed = false; long long fedQpc = 0; float nextBlink = 0;
                    float gazeT = 0, stillT = 0, gazeCam = 0;  // world gaze: clock, seconds standing, 0 ahead..1 camera
                    unsigned posedPass = 0; };  // DrawOtherUmas pass that last posed it (bots sharing a model)
std::map<const render::CharacterRenderer*, ModelState> g_modelState;

// Game thread, once per frame: finish the outfit load, release the least recently used ones (never one drawn in the
// last few draw calls: the turntable shows two).
void PumpOutfits(IDirect3DDevice9* dev) {
    std::vector<bool>& failed = g_outfitFailed;
    failed.resize(g_outfitFolders.size());
    if (g_loadingOutfit >= 0 && g_loadingDone) {
        if (g_loadingChara->Prepared() && g_loadingChara->Upload(dev)) {
            g_locos[g_loadingChara.get()] = std::move(g_loadingLoco);
            g_outfitCharas[g_loadingOutfit] = {std::move(g_loadingChara), ++g_outfitClock};
        } else {
            printf("[Uma] outfit %d not loaded: %s\n", g_loadingOutfit, g_loadingChara->Error().c_str());
            failed[g_loadingOutfit] = true;
        }
        g_loadingChara.reset();
        g_loadingOutfit = -1;
        g_loadingDone = false;
    }
    while (g_outfitCharas.size() > kKeptOutfits) {
        auto lru = g_outfitCharas.end();
        for (auto it = g_outfitCharas.begin(); it != g_outfitCharas.end(); ++it)
            if (it->second.lastUse + 32 < g_outfitClock &&  // ~4 frames with her + 3 AI Umas, both passes
                (lru == g_outfitCharas.end() || it->second.lastUse < lru->second.lastUse))
                lru = it;
        if (lru == g_outfitCharas.end()) break;
        printf("[Uma] outfit %d released\n", lru->first);
        g_modelState.erase(lru->second.chara.get());
        g_locos.erase(lru->second.chara.get());
        g_outfitCharas.erase(lru);
    }
}

// The model to draw for an Uma slot: its wanted outfit; while that loads, the same Uma's outfit drawn before; else
// none (never another Uma: the default model is one particular Uma).
render::CharacterRenderer* SlotModel(int slot, int o) {
    static std::vector<int> shown;  // by slot: the outfit last drawn
    if (slot < 0) return OutfitModel(o);
    if (slot >= int(shown.size())) shown.resize(slot + 1, -1);
    if (render::CharacterRenderer* c = OutfitModel(o)) { shown[slot] = o; return c; }
    if (shown[slot] >= 0 && shown[slot] != o) {
        const int s = shown[slot];
        if (g_outfitFolders[s].empty() || g_outfitFolders[s] == g_cfg.chara) return g_chara.Ready() ? &g_chara : nullptr;
        if (auto it = g_outfitCharas.find(s); it != g_outfitCharas.end()) {
            it->second.lastUse = ++g_outfitClock;  // still drawn: not the one to release (vanished on long scrolls)
            return it->second.chara.get();
        }
    }
    return nullptr;
}

// Spring bones input: dt and her movement since the last frame (the previous model space in this frame's, from the
// model-to-world matrix; row vectors). A new model (outfit switch) or a jump of more than 5 m (reset, race start)
// starts the springs again from the animated pose.
float g_tailSwayNow = -1;  // the Uma being drawn: her studio tail sway (-1: the ini's); FeedSprings used to overwrite it
void FeedSprings(render::CharacterRenderer& c, float dt, const D3DXMATRIX& m) {
    ModelState& st = g_modelState[&c];
    D3DXMATRIX& last = st.last;
    bool reset = !st.fed;  // first time drawn (or released since)
    // a stalled frame (Windows' snipping tool froze the screen while G moved her, Vasya session 32: the hair stayed
    // broken afterwards): springs start over from the pose instead of taking the whole jump in one clamped step
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    if (st.fedQpc && double(q.QuadPart - st.fedQpc) / double(g_freq.QuadPart) > 0.25) reset = true;
    st.fedQpc = q.QuadPart;
    float motion[12];
    bool have = false;
    D3DXMATRIX inv;
    if (!reset && D3DXMatrixInverse(&inv, nullptr, &m)) {
        D3DXMATRIX d = last * inv;  // p_now = p_before * last * inv(m)
        if (d._41 * d._41 + d._42 * d._42 + d._43 * d._43 > 25.0f) {
            reset = true;
        } else {
            for (int r = 0; r < 3; ++r) {
                for (int k = 0; k < 3; ++k) motion[r * 4 + k] = d.m[k][r];
                motion[r * 4 + 3] = d.m[3][r];
            }
            have = true;
        }
    }
    last = m;
    st.fed = true;
    c.SetSpringOptions(g_cfg.windBase, g_cfg.windFullSpeed, g_cfg.skirtPush, g_cfg.hairCollisions);
    c.SetTailSway(g_tailSwayNow >= 0 ? g_tailSwayNow : g_cfg.tailSway);  // the studio's keyed one when set
    c.SetHairColliderScale(g_cfg.hairColliderScale, g_cfg.hairColliderMaxRadius);
    c.SetHairCapsuleMaxRadius(g_cfg.hairCapsuleMaxRadius);
    c.SetSpringInput(dt, have ? motion : nullptr, reset, g_cfg.springs);
}

bool g_overlay = false;  // the game calls OverlayCallback after its HUD: subtitles are drawn there

// Collider view ([Debug] ShowColliders): her colliders as wire shapes in world space, built in her draw, drawn in
// the overlay. Yellow = only the hair tests it, cyan = body / tail / skirt, grey = hair while HairCollisions is off.
std::vector<float> g_debugXyz;
std::vector<uint32_t> g_debugColor;
void BuildColliderLines(const render::CharacterRenderer& c, const D3DXMATRIX& m) {
    g_debugXyz.clear(); g_debugColor.clear();
    std::vector<uma::SpringSet::DebugColl> cs;
    c.DebugColliders(cs);
    auto seg = [&](const uma::Vec3& a, const uma::Vec3& b, uint32_t col) {
        D3DXVECTOR3 p, q;
        D3DXVec3TransformCoord(&p, &D3DXVECTOR3(a.x, a.y, a.z), &m);
        D3DXVec3TransformCoord(&q, &D3DXVECTOR3(b.x, b.y, b.z), &m);
        g_debugXyz.insert(g_debugXyz.end(), {p.x, p.y, p.z, q.x, q.y, q.z});
        g_debugColor.push_back(col);
    };
    auto circle = [&](const uma::Vec3& o, float r, int plane, uint32_t col) {
        const int n = 24;
        auto pt = [&](int i) {
            float a = 6.2831853f * i / n, s = sinf(a) * r, k = cosf(a) * r;
            return plane == 0 ? uma::Vec3{o.x, o.y + s, o.z + k} : plane == 1 ? uma::Vec3{o.x + s, o.y, o.z + k}
                                                                               : uma::Vec3{o.x + s, o.y + k, o.z};
        };
        for (int i = 0; i < n; ++i) seg(pt(i), pt(i + 1), col);
    };
    for (const auto& d : cs) {
        if (d.skipped) continue;  // too big for hair (HairColliderMaxRadius), no one else uses it: not drawn
        const uint32_t col0 = !d.hair ? 0xFF00E0FF : g_cfg.hairCollisions ? 0xFFFFE000 : 0xFF808080;  // hair (shared too) yellow
        const uint32_t col = d.hair && d.hairSkips && d.body ? 0xFF00E0FF : col0;  // shared but too big for hair: body colour
        if (d.type == 0 || d.type == 2) {
            for (int pl = 0; pl < 3; ++pl) circle(d.a, d.radius, pl, col);
            if (d.type == 2) {
                for (int pl = 0; pl < 3; ++pl) circle(d.b, d.radius, pl, col);
                for (int k = 0; k < 4; ++k) {
                    const float o[4][3] = {{d.radius, 0, 0}, {-d.radius, 0, 0}, {0, d.radius, 0}, {0, 0, d.radius}};
                    seg({d.a.x + o[k][0], d.a.y + o[k][1], d.a.z + o[k][2]}, {d.b.x + o[k][0], d.b.y + o[k][1], d.b.z + o[k][2]}, col);
                }
            }
        } else if (d.type == 3) {  // plane: its normal from a point on it
            seg(d.a, {d.a.x + d.b.x * 0.3f, d.a.y + d.b.y * 0.3f, d.a.z + d.b.z * 0.3f}, col);
        }
    }
}

// Live tuning: the ini's collider / tail keys are read again when the file changes (edit it while playing)
void ReloadTuning() {
    static DWORD next = 0;
    static FILETIME last{};
    if (GetTickCount() < next) return;
    next = GetTickCount() + 500;
    const std::string ini = g_asiBase + ".ini";
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(ini.c_str(), GetFileExInfoStandard, &a)) return;
    if (!CompareFileTime(&a.ftLastWriteTime, &last)) return;
    const bool first = !last.dwLowDateTime && !last.dwHighDateTime;
    last = a.ftLastWriteTime;
    if (first) return;  // LoadConfig read it already
    g_cfg.hairCollisions = IniInt(ini, "Render", "HairCollisions", 1) != 0;
    g_cfg.hairColliderScale = float(atof(IniString(ini, "Render", "HairColliderScale", "0.9").c_str()));
    g_cfg.hairColliderMaxRadius = float(atof(IniString(ini, "Render", "HairColliderMaxRadius", "1").c_str()));
    g_cfg.hairCapsuleMaxRadius = float(atof(IniString(ini, "Render", "HairCapsuleMaxRadius", "0.1").c_str()));
    g_cfg.showColliders = IniInt(ini, "Debug", "ShowColliders", 0) != 0;
    g_cfg.tailSway = float(atof(IniString(ini, "Render", "TailSway", "0.3").c_str()));
    printf("[Uma] ini changed: HairCollisions %d HairColliderScale %.2f MaxRadius %.2f ShowColliders %d TailSway %.2f\n",
           int(g_cfg.hairCollisions), g_cfg.hairColliderScale, g_cfg.hairColliderMaxRadius, int(g_cfg.showColliders), g_cfg.tailSway);
}

studio::Studio g_studio;
studio::Ui g_studioUi;
// Phase 5: one studio Uma = one object (her model, pose, FK / IK / look, undo and her screen caches from her last
// main draw). g_su is the Uma being updated / drawn / edited; scene Uma 0 is the player's (her car slot's model).
inline int NextStudioUmaId() { static int next = 1; return next++; }
struct StudioUma {
    render::CharacterRenderer* model = nullptr;   // drawn; Uma 0 borrows the car slot's model
    studio::PoseSettings pose;                    // what the panel set for her
    std::vector<std::string> clips;               // her clip files (her folder + shared), for the panel
    std::vector<studio::FacePreset> faces;        // her idle variants' and voice lines' expressions
    const render::CharacterRenderer* listsFor = nullptr;  // the model the lists were made for
    float clipLen = 0;
    std::string uma;
    studio::Fk fk;                                // her FK (Kinematics); applied in her studio Updates only
    bool copyFk = false;                          // the panel's Copy: after her next Update
    std::vector<studio::PanelData::BoneDot> dots; // her FK bones on screen, from her last main draw
    float focus[3] = {}; bool haveFocus = false;  // orbit pivot: picked bone, else her hip
    studio::PanelData::Gizmo gizmo;               // the picked bone's rotate rings, from her last main draw
    std::vector<studio::PanelData::SelBoneAx> selBones;  // every selected bone's axes (multiple selection)
    std::vector<int> faceIds[3];                  // her face rig's morph ids per part (shape key sliders)
    unsigned pupils = 7;                          // her eye atlas' own pupil columns (PupilA / B / C bits)
    studio::LookAt look;                          // head look-at (phase 4)
    studio::TwoBoneIk ik;                         // hand / foot IK (phase 4): targets in model space, set before Update
    float lookTarget[3] = {}; bool lookOn = false;  // model space, set before her Update
    bool bakeIk = false;                          // IK panel: Bake to FK (done in the pose hook)
    bool haveRoot = false; float root[3] = {};
    std::vector<float> limbs;                     // her limb segments in the world (6 floats each): click / box picking
    bool haveFoot[2] = {}; float footAx[2][9] = {}, footSole[2][3] = {};  // foot plates (world rows, offset)
    bool haveFinger[2][5] = {}; float fingerBase[2][5][3] = {}, fingerTip[2][5][3] = {};
    bool haveHand[2] = {}; float handAx[2][9] = {}, handAt[2][3] = {}, handHalf[2][3] = {};  // hand boxes
    DWORD drawnAt = 0;                            // GetTickCount of her last main draw (Uma 0 is absent on a stock car)
    bool snap = false;                            // Place: Snap to ground pressed
    bool slideSnap = false;                       // G G: the snap looks only a step up (a wall's top is not a floor)
    float lastXY[2] = {1e30f, 1e30f};             // Stay on ground: her x / y at the last draw
    const std::vector<game::DrawBatch>* outBatches = nullptr; D3DXMATRIX outAt;  // this frame's draw (outline)
    studio::Undo undo;                            // Ctrl+Z / redo over her pose, FK, place (studio/Undo.h)
    float head[3] = {}, headFwd[3] = {};
    std::vector<uma::FaceWeight> faceMix;         // the studio face mix (SetFace keeps the pointer until Update)
    float lastT = -1;                             // her clip time at the last studio Update
    // an added Uma (scene index > 0): her own model (never the outfit cache's, so two of one outfit work), loaded on
    // a worker thread (StudioUmaThread), uploaded on the game thread (PumpStudioUmas)
    int outfit = -1, slot = -1;
    // her own outfit / Uma (Add Uma, the outfit list, scene files, undo); Uma switch markers change outfit / slot for
    // a while, never these (-1: as outfit / slot)
    int homeOutfit = -1, homeSlot = -1;
    // the model drawn while the next one loads (an outfit change / Uma switch shows the old one until the new is up)
    std::unique_ptr<render::CharacterRenderer> oldOwn;
    std::unique_ptr<render::CharacterRenderer> own;
    std::unique_ptr<Locomotion> ownLoco;
    std::atomic<bool> loading{false};
    bool dead = false;                            // deleted: freed once her load has finished
    int id = NextStudioUmaId();                   // stable across deletes (the scene undo finds her by it)
    int wantOutfit = -1;                          // a scene load: switch to this outfit once the current load ends
    studio::AnimTrack anim;                       // animator keys (M1)
    std::string animKey;                          // UndoState key of the pose the animator last set / keyed (auto-key compares)
    studio::UndoState animState;                  // ...and that pose (auto-key keys only the channels changed from it)
    studio::FaceBlend faceBlend;                  // between two keys with different faces: the next key's face, mixed in
};
std::vector<std::unique_ptr<StudioUma>> g_scene;  // the studio's Umas; [0] the player's
StudioUma* g_su = nullptr;                        // the current one (updated / drawn / edited)
int g_activeUma = 0;                              // the one the panels edit
StudioUma& StudioCur() {
    if (g_scene.empty()) g_scene.push_back(std::make_unique<StudioUma>());
    if (!g_su) g_su = g_scene[0].get();
    return *g_su;
}
StudioUma& StudioActive() {
    StudioCur();
    if (g_activeUma < 0 || g_activeUma >= int(g_scene.size())) g_activeUma = 0;
    return *g_scene[g_activeUma];
}
std::string g_studioShot;
// a picture through a camera (session 36): the view goes to the camera's own FOV (no passepartout room), taken 2 frames
// later; Take picture on a camera not looked through looks through it for the shot and goes back after
int g_shotWait = 0, g_shotBackTo = -2;
std::string g_shotPath; DWORD g_shotAt = 0;
float g_nearNow = 0;                             // the studio camera's near clip this frame (System panel)
// the near clip for a camera at eye (0 = the game's): Auto = the game's 0.5 m, lowered to half the distance to the
// nearest Uma's body (root - head line, 0.35 m round) when closer, so depth precision and the fog stay the game's
float StudioNearFor(const float* e);
studio::Timeline g_tl;
std::map<std::string, std::unique_ptr<audio::VideoClip>> g_videos;
std::map<std::string, std::unique_ptr<audio::Track>> g_videoSounds;  // camera videos' own sound (Sound on), by full path  // camera video overlays by full path
audio::Track g_studioAudio;                      // the timeline's audio track
// Add new audio (Vasya): the Windows file picker on its own thread (the game keeps drawing), the file copied into
// UmaStudio\audio and picked for the timeline on the next frame
std::mutex g_audioPickM; std::string g_audioPicked; std::atomic<bool> g_audioPicking{false}; bool g_audioRelist = false;
// a video for camera cam: a Windows file picker, the file copied into UmaStudio\video (as the audio track's)
std::atomic<bool> g_videoPicking{false};
std::mutex g_videoPickM; std::string g_videoPicked; int g_videoPickCam = -1;
void PickVideoFile(const std::string& dir, int cam) {
    if (g_videoPicking.exchange(true)) return;
    std::thread([dir, cam]() {
        char file[MAX_PATH] = {};
        OPENFILENAMEA o{};
        o.lStructSize = sizeof o;
        o.lpstrFilter = "Video (mp4 mov m4v wmv avi mkv webm)\0*.mp4;*.mov;*.m4v;*.wmv;*.avi;*.mkv;*.webm\0All files\0*.*\0";
        o.lpstrFile = file; o.nMaxFile = MAX_PATH;
        o.lpstrTitle = "Uma Studio: add a video overlay";
        o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
        if (GetOpenFileNameA(&o)) {
            std::string src = file, name = src.substr(src.find_last_of("\\/") + 1);
            CreateDirectoryA(dir.c_str(), nullptr);
            const std::string dst = dir + "\\" + name;
            const bool same = _stricmp(src.c_str(), dst.c_str()) == 0;
            if (same || CopyFileA(src.c_str(), dst.c_str(), FALSE)) {
                std::lock_guard<std::mutex> l(g_videoPickM);
                g_videoPicked = name; g_videoPickCam = cam;
                printf("[Uma] studio video added: %s\n", name.c_str());
            } else printf("[Uma] studio video: could not copy %s\n", src.c_str());
        }
        g_videoPicking = false;
    }).detach();
}
void PickAudioFile(const std::string& dir) {
    if (g_audioPicking.exchange(true)) return;
    std::thread([dir]() {
        char file[MAX_PATH] = {};
        OPENFILENAMEA o{};
        o.lStructSize = sizeof o;
        o.lpstrFilter = "Audio (wav mp3 ogg flac m4a wma)\0*.wav;*.mp3;*.ogg;*.flac;*.m4a;*.wma\0All files\0*.*\0";
        o.lpstrFile = file; o.nMaxFile = MAX_PATH;
        o.lpstrTitle = "Uma Studio: add an audio track";
        o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
        if (GetOpenFileNameA(&o)) {
            std::string src = file, name = src.substr(src.find_last_of("\\/") + 1);
            CreateDirectoryA(dir.c_str(), nullptr);
            const std::string dst = dir + "\\" + name;
            const bool same = _stricmp(src.c_str(), dst.c_str()) == 0;
            if (same || CopyFileA(src.c_str(), dst.c_str(), FALSE)) {
                std::lock_guard<std::mutex> l(g_audioPickM);
                g_audioPicked = name;
                printf("[Uma] studio audio added: %s\n", name.c_str());
            } else printf("[Uma] studio audio: could not copy %s\n", src.c_str());
        }
        g_audioPicking = false;
    }).detach();
}                           // the animator's scene timeline (M1)
float g_tlApplied = -1;                          // the playhead time the poses were last set for
bool g_animPosed = false;                        // AnimStep posed the scene from its keys this frame (scene undo)
// undo across the studio (Vasya: markers were not undone): each Uma keeps her own pose stack (Undo.h), the timeline
// its own (markers + keys); this journal says which one took each step, so Ctrl+Z / redo walk them in order
// one step = every stack changed in one frame (session 33: several selected Umas moved together undo together)
std::vector<std::vector<const void*>> g_undoJournal, g_redoJournal;  // StudioUma*s and / or &g_animUndo (the scene)
std::vector<studio::RenderCam> g_cams;           // render cameras (phase 5 M4), studio-wide
int g_lookCam = -1;                              // looked through (-1 = the viewport camera)
// The scene's undo (session 32, was the timeline's only): which Umas are in the scene (by id) with their keys, the
// render cameras and lights whole (place, turn, settings, keys), the markers. Adding / deleting an Uma, a camera or a
// light and moving a camera / light are steps now (Vasya: adding / deleting an Uma was not undone). Each Uma's pose
// keeps its own stack (Undo.h); a deleted Uma comes back from her last known state (g_umaLast).
struct SceneSnap {
    studio::AnimSnap anim;               // markers + tracks (parallel to ids); camKeys / lightKeys unused (in cams)
    std::vector<int> ids, outfits;       // outfits parallel to ids (Uma 0: the studio's pick for her, -1 her car's)
    float fps = 30, end = 4, audioOffset = 0, audioVolume = 1; bool loop = true; std::string audio;  // timeline settings
    std::vector<studio::RenderCam> cams;
    std::vector<studio::StudioLight> lights;
    float ambient = 1;
    std::vector<float> car; std::vector<studio::ObjKey> carKeys[studio::StudioCar::kGroups];  // the studio car's pose (PackCar) and keys
    std::vector<studio::StudioCar> added;  // cars added by model (session 34), whole
    // not compared: each Uma's pose (parallel to ids) and the playhead as they were. A step back over changed keys
    // puts her pose back as it was, instead of posing her from the keys (which threw away a move not keyed yet)
    std::vector<studio::UndoState> poses;
    float time = 0;
    std::string Key() const {
        std::string k = anim.Key();
        auto raw = [&](const void* d, size_t n) { k.append(static_cast<const char*>(d), n); };
        raw(ids.data(), ids.size() * sizeof(int)); raw(outfits.data(), outfits.size() * sizeof(int)); k += '#';
        raw(&fps, sizeof fps); raw(&end, sizeof end); raw(&loop, sizeof loop); raw(&audioOffset, sizeof audioOffset);
        raw(&audioVolume, sizeof audioVolume); k += audio; k += '#';
        auto keys = [&](const std::vector<studio::ObjKey>& ks) {
            for (const auto& o : ks) { raw(&o.t, sizeof o.t); raw(&o.interp, sizeof o.interp); raw(o.v.data(), o.v.size() * 4); }
            k += '/';
        };
        for (const auto& c : cams) {
            k += c.name; k += '|';
            const auto v = studio::PackCam(c); raw(v.data(), v.size() * 4);
            raw(&c.passepartout, sizeof c.passepartout);
            k += c.video.file; raw(&c.video.on, sizeof c.video.on); raw(&c.video.opacity, sizeof c.video.opacity);
            raw(&c.video.fit, sizeof c.video.fit); raw(&c.video.byFrame, sizeof c.video.byFrame); raw(&c.video.start, sizeof c.video.start);
            raw(&c.video.sound, sizeof c.video.sound); raw(&c.video.volume, sizeof c.video.volume);
            keys(c.keys);
        }
        k += '#';
        for (const auto& l : lights) {
            k += l.name; k += '|'; raw(&l.kind, sizeof l.kind);
            const auto v = studio::PackLight(l); raw(v.data(), v.size() * 4);
            keys(l.keys);
        }
        raw(&ambient, sizeof ambient);
        k += '#'; raw(car.data(), car.size() * 4); for (const auto& ck : carKeys) keys(ck);
        for (const auto& c : added) { k += c.model; k += '|'; const auto v = studio::PackCar(c); raw(v.data(), v.size() * 4); for (const auto& ck : c.keys) keys(ck); }
        return k;
    }
};
class SceneUndo {
public:
    // the animator just posed the scene (scrubbing, playing): cameras, lights and cars moved by their keys are not an
    // edit. now becomes the state without a step, unless something else changed too (keys, settings, what is in it):
    // each scrub of a scene with a keyed camera was an undo step and emptied the redo list (Vasya session 41)
    void Rebase(const SceneSnap& now) {
        if (!have_) return;
        SceneSnap a = cur_, b = now;
        for (SceneSnap* s : {&a, &b}) {
            for (auto& c : s->cams) if (!c.keys.empty() || c.orbit) { studio::RenderCam o; memcpy(c.eye, o.eye, sizeof c.eye); memcpy(c.rot, o.rot, sizeof c.rot); c.fov = o.fov; }
            for (auto& l : s->lights) if (!l.keys.empty()) {
                studio::StudioLight o; memcpy(l.pos, o.pos, sizeof l.pos); memcpy(l.rot, o.rot, sizeof l.rot); memcpy(l.color, o.color, sizeof l.color); l.strength = o.strength;
            }
            bool carKeyed = false;
            for (const auto& ck : s->carKeys) carKeyed |= !ck.empty();
            if (carKeyed) s->car.clear();
            for (auto& c : s->added) {
                bool keyed = false;
                for (const auto& ck : c.keys) keyed |= !ck.empty();
                if (keyed) studio::UnpackCar(std::vector<float>(29, 0.0f), c);
            }
        }
        if (a.Key() == b.Key()) { cur_ = now; curKey_ = now.Key(); }
    }
    bool Track(const SceneSnap& now, bool busy) {
        if (!have_) { cur_ = now; curKey_ = now.Key(); have_ = true; return false; }
        if (busy) return false;
        std::string key = now.Key();
        if (key == curKey_) { cur_.poses = now.poses; cur_.time = now.time; return false; }
        undo_.push_back(std::move(cur_));
        if (undo_.size() > 200) undo_.erase(undo_.begin());
        redo_.clear();
        cur_ = now; curKey_ = std::move(key);
        return true;
    }
    bool StepBack(SceneSnap& out) {
        if (undo_.empty()) return false;
        redo_.push_back(std::move(cur_)); cur_ = std::move(undo_.back()); undo_.pop_back();
        curKey_ = cur_.Key(); out = cur_; return true;
    }
    bool StepForward(SceneSnap& out) {
        if (redo_.empty()) return false;
        undo_.push_back(std::move(cur_)); cur_ = std::move(redo_.back()); redo_.pop_back();
        curKey_ = cur_.Key(); out = cur_; return true;
    }
    void Clear() { undo_.clear(); redo_.clear(); have_ = false; }
private:
    bool have_ = false;
    SceneSnap cur_;
    std::string curKey_;
    std::vector<SceneSnap> undo_, redo_;
};
SceneUndo g_animUndo;  // (the name kept from the timeline-only undo)
struct UmaRestore { int slot = -1, outfit = -1; studio::PoseSettings pose; studio::Fk fk; };
std::map<int, UmaRestore> g_umaLast;  // each added Uma's last state, by id (a deleted one comes back from it)
std::vector<studio::StudioLight> g_lights;       // studio lights (phase 5 M5)
studio::StudioCar g_car;                         // the studio car: the player's stock car (session 33)
std::vector<studio::StudioCar> g_addedCars;      // cars added by model (session 34): render-only, the game loads them
int g_addedCarNo = 0;                            // their names: Car 2, Car 3...
std::vector<std::string> g_carModels;            // Add > Car: the game's stock models (asked once in the world)
std::vector<studio::StudioCar*> StudioCars() {   // [0] the player's car, then the added ones (PanelData::cars order)
    std::vector<studio::StudioCar*> v{&g_car};
    for (auto& c : g_addedCars) v.push_back(&c);
    return v;
}
studio::StudioCar& ActiveStudioCar() {
    auto v = StudioCars();
    const int i = g_studioUi.ActiveCar();
    return *(i >= 0 && i < int(v.size()) ? v[i] : v[0]);
}
// a new list of added cars (undo, scene load): handles are kept for the same model at the same place, the rest unloaded
void SetAddedCars(std::vector<studio::StudioCar> nw) {
    for (size_t i = 0; i < g_addedCars.size(); ++i) {
        const int h = g_addedCars[i].handle;
        if (!h) continue;
        if (i < nw.size() && nw[i].model == g_addedCars[i].model) { nw[i].handle = h; nw[i].present = g_addedCars[i].present; nw[i].type = g_addedCars[i].type; memcpy(nw[i].wheel, g_addedCars[i].wheel, sizeof nw[i].wheel); nw[i].ground = g_addedCars[i].ground; }
        else game::Current->StudioCarRemove(h);
    }
    for (size_t i = g_addedCars.size(); i < nw.size(); ++i) { nw[i].handle = 0; nw[i].present = false; }
    g_addedCars = std::move(nw);
    for (auto& c : g_addedCars) { c.failed = false; for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) c.applied[gr] = studio::PackCarGroup(c, gr); }
}
int g_carHold = 0;                               // frames the car stays given back (Back to the game's place)
float g_ambient = 1;                             // the game light's share while studio lights are on
render::StudioLighting g_lighting;
bool g_studioHaveView = false; float g_studioVp[16], g_studioInv[16], g_studioPort[4];
bool g_studioPanelShot = false;
std::vector<std::string> g_studioPoses;           // *.umapose in <game>\UmaStudio\poses
void DrawComicEyes(const render::CharacterRenderer& c, const D3DXMATRIX& m);  // studio comic eyes (below)
float g_studioCamFwd[2] = {1, 0};                 // the camera's heading on the ground (Move Controller)
void StudioFkHook(void*, const uma::Model& m, std::vector<uma::LocalPose>& pose) {
    if (StudioCur().pose.tpose) studio::BindPose(m, pose);  // the base: T-pose instead of the motion
    StudioCur().fk.Apply(m, pose);
    StudioCur().ik.Apply(m, pose);  // on top of FK, before the head looks (it may turn with the body)
    if (StudioCur().bakeIk) {  // Rigify's IK -> FK snap: the solved limb rotations become frozen FK bones, IK off
        StudioCur().bakeIk = false;
        static const int group[4] = {2, 3, 6, 7};  // FkGroups: Arm L, Arm R, Leg L, Leg R
        int n = 0;
        for (int l = 0; l < 4; ++l) {
            if (!StudioCur().ik.on[l]) continue;
            for (const char* name : {studio::IkRootBone(l), studio::IkMidBone(l), studio::IkEndBone(l)})
                for (int i = 0; i < int(m.bones.size()) && i < int(pose.size()); ++i) {
                    if (m.bones[i].name != name) continue;
                    studio::FkBone b; b.frozen = true; b.base = pose[i].rot;
                    StudioCur().fk.bones[name] = b; ++n;
                    break;
                }
            StudioCur().fk.groupOn[group[l]] = true;
            StudioCur().pose.ikOn[l] = false; StudioCur().pose.poleOn[l] = false;
        }
        StudioCur().fk.on = true;
        printf("[Uma] studio: IK baked into FK (%d bones)\n", n);
    }
    if (StudioCur().lookOn) {
        StudioCur().look.weight = StudioCur().pose.headWeight;
        StudioCur().look.neckShare = StudioCur().pose.neckShare;
        StudioCur().look.Apply(m, pose, StudioCur().lookTarget);
    }
}
// the studio's look target (world) in her model space (rows of m are her axes in the world); false until placed
// a world point into her model space (the inverse of her model -> world; right with her turn and size)
void StudioToModel(const D3DXMATRIX& m, const float* w, float out[3]) {
    D3DXMATRIX inv;
    if (!D3DXMatrixInverse(&inv, nullptr, &m)) { out[0] = out[1] = out[2] = 0; return; }
    D3DXVECTOR3 r; D3DXVec3TransformCoord(&r, &D3DXVECTOR3(w[0], w[1], w[2]), &inv);
    out[0] = r.x; out[1] = r.y; out[2] = r.z;
}
bool StudioFreeLook(const D3DXMATRIX& m, float out[3]) {
    if (!StudioCur().pose.lookTargetSet) return false;
    StudioToModel(m, StudioCur().pose.lookTarget, out);
    return true;
}
// the main view and her face for the panel's look target (from her last main draw)
// her batches and matrix of this frame's main draw (the selection outline is drawn over the scene at the overlay)
std::string StudioPoseDir() {
    std::string dir = g_asiBase;
    for (int k = 0; k < 2; ++k) { const size_t cut = dir.find_last_of("\\/"); if (cut != std::string::npos) dir.resize(cut); }
    return dir + "\\UmaStudio\\poses";
}
void ListStudioPoses() {
    g_studioPoses.clear();
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((StudioPoseDir() + "\\*.umapose").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do g_studioPoses.push_back(fd.cFileName); while (FindNextFileA(h, &fd));
    FindClose(h);
    std::sort(g_studioPoses.begin(), g_studioPoses.end());
}                   // the panel's Screenshot button: taken next frame, without the panel

// Phase 5: an added Uma's model on a worker thread (OutfitThread's steps, into her own CharacterRenderer)
DWORD WINAPI StudioUmaThread(void* p) {
    StudioUma& u = *static_cast<StudioUma*>(p);
    const std::string folder = g_outfitFolders[u.outfit].empty() ? g_cfg.chara : g_outfitFolders[u.outfit];
    const std::string file = g_outfitFolders[u.outfit].empty() ? g_cfg.model : folder.substr(folder.find_last_of('\\') + 1) + ".umamdl";
    if (u.own->Prepare(g_dir + folder, file, g_cfg.clip, SharedDirs(folder))) {
        std::string idle, variants, extras;
        FolderClips(g_dir + folder + "\\", idle, variants, extras);
        u.ownLoco = std::make_unique<Locomotion>();
        u.ownLoco->Init(*u.own, g_dir + folder + "\\", idle, g_cfg.gaits, g_cfg.clipSpeed, variants,
                        g_cfg.idleVariantAfter, extras, g_cfg.spurtGait, g_cfg.cruiseGait);
        u.ownLoco->variantFor = g_cfg.idleVariantFor;
    }
    printf("[Uma] studio: added Uma %s prepared\n", folder.c_str());
    u.loading = false;
    return 0;
}
bool LoadStudioUmaOutfit(StudioUma& u, int o, bool home = true);
// game thread: upload finished loads, free deleted Umas (never while their thread runs)
void PumpStudioUmas(IDirect3DDevice9* dev) {
    for (size_t i = 1; i < g_scene.size();) {
        StudioUma& u = *g_scene[i];
        if (u.loading) { ++i; continue; }
        if (!u.dead && u.wantOutfit >= 0) {  // a scene's outfit for an Uma added in her first one
            const int o = u.wantOutfit; u.wantOutfit = -1;
            LoadStudioUmaOutfit(u, o);  // (a scene load / undo: her own)
            ++i; continue;
        }
        if (!u.dead && u.own && u.model != u.own.get()) {
            if (u.own->Prepared() && u.own->Upload(dev)) {
                if (u.model) { g_modelState.erase(u.model); g_locos.erase(u.model); }  // the old one shown meanwhile
                u.model = u.own.get();
                u.listsFor = nullptr;
                g_locos[u.model] = std::move(u.ownLoco);
                u.oldOwn.reset();
            } else {
                printf("[Uma] studio: added Uma not loaded: %s\n", u.own->Error().c_str());
                u.own.reset(); u.ownLoco.reset();
                if (u.model) u.own = std::move(u.oldOwn);  // the old one stays
                else u.dead = true;
            }
        }
        if (u.dead) {
            if (u.model) { g_modelState.erase(u.model); g_locos.erase(u.model); }
            if (g_su == &u) g_su = g_scene[0].get();
            g_scene.erase(g_scene.begin() + i);
            if (g_activeUma >= int(i)) g_activeUma = g_activeUma == int(i) ? 0 : g_activeUma - 1;
            continue;
        }
        ++i;
    }
}
// Add Uma: outfit o beside the active one (to the right on screen), same turn, on the ground, T-pose
// start loading outfit o into u (her own new model); the old one is freed (game thread, not while it loads)
int SlotOfOutfit(int o) {
    for (size_t s = 0; s < g_slotOutfits.size(); ++s)
        if (o >= g_slotOutfits[s].first && o < g_slotOutfits[s].first + g_slotOutfits[s].count) return int(s);
    return -1;
}
int OutfitByFolderAny(const std::string& folder) {
    for (size_t o = 0; o < g_outfitFolders.size(); ++o) if (_stricmp(g_outfitFolders[o].c_str(), folder.c_str()) == 0) return int(o);
    return -1;
}
int HomeOutfit(const StudioUma& u) { return u.homeOutfit >= 0 ? u.homeOutfit : u.outfit; }
int HomeSlot(const StudioUma& u) { return u.homeSlot >= 0 ? u.homeSlot : u.slot; }
// home: her own outfit from now on (false: an Uma switch marker's, for a while)
bool LoadStudioUmaOutfit(StudioUma& u, int o, bool home) {
    if (u.loading || o < 0 || o >= int(g_outfitFolders.size())) return false;
    // the drawn model stays drawn until the new one is uploaded (PumpStudioUmas); one loaded but not uploaded yet goes
    if (u.own && u.model == u.own.get()) u.oldOwn = std::move(u.own);
    u.own.reset(); u.ownLoco.reset();
    u.outfit = o;
    const int s = SlotOfOutfit(o);
    if (s >= 0) u.slot = s;
    if (home) { u.homeOutfit = o; u.homeSlot = u.slot; }
    u.own = std::make_unique<render::CharacterRenderer>();
    u.loading = true;
    if (HANDLE t = CreateThread(nullptr, 0, StudioUmaThread, &u, 0, nullptr)) { CloseHandle(t); return true; }
    u.loading = false; u.dead = true;
    return false;
}
void AddStudioUma(int slot) {
    if (slot < 0 || slot >= int(g_slotOutfits.size()) || g_slotOutfits[slot].count <= 0) return;
    const int o = g_slotOutfits[slot].first;
    StudioUma& a = StudioActive();
    // the active Uma not shown (Uma 0 on a stock car) or never placed: her pose is stale or empty (the new one lay on
    // her back in the air, or at the menu's coordinates in the world, Vasya session 32): in front of the camera instead
    const bool shown = a.pose.posSet && (&a != g_scene[0].get() || GetTickCount() - a.drawnAt < 300);
    auto u = std::make_unique<StudioUma>();
    u->slot = slot;
    auto& p = u->pose;
    p = studio::PoseSettings();
    p.tpose = true;
    p.posSet = true;
    const float rx = g_studioCamFwd[1], ry = -g_studioCamFwd[0];  // the screen's right on the ground
    p.pos[0] = a.pose.pos[0] + rx * 1.2f; p.pos[1] = a.pose.pos[1] + ry * 1.2f; p.pos[2] = a.pose.pos[2];
    memcpy(p.rot, a.pose.rot, sizeof p.rot); memcpy(p.homeRot, a.pose.homeRot, sizeof p.homeRot);
    p.yaw = a.pose.yaw; p.stayOnGround = a.pose.stayOnGround;
    if (!shown) {
        game::Game* g = game::Current;
        float e[3] = {}, f[3] = {1, 0, 0}, at[3];
        if (g_studio.FreeCamera()) {
            g_studio.Camera(e, at);
            for (int k = 0; k < 3; ++k) f[k] = at[k] - e[k];
        } else if (g->CameraPosition(e)) g->CameraForward(f);
        float fx = f[0], fy = f[1];
        const float l = std::sqrt(fx * fx + fy * fy);
        if (l > 1e-4f) { fx /= l; fy /= l; } else { fx = 1; fy = 0; }
        p.pos[0] = e[0] + fx * 3; p.pos[1] = e[1] + fy * 3; p.pos[2] = e[2] - 1.2f;
        float z;
        if (g->MenuFloor(z)) p.pos[2] = z;  // the menus: the turntables' floor (the snap finds no road there)
        // upright, facing the camera: rows = her left, up (world Z), forward (model x left, y up, z forward)
        const float fw[3] = {-fx, -fy, 0}, up[3] = {0, 0, 1};
        const float lf[3] = {up[1] * fw[2] - up[2] * fw[1], up[2] * fw[0] - up[0] * fw[2], up[0] * fw[1] - up[1] * fw[0]};
        for (int k = 0; k < 3; ++k) { p.rot[k] = lf[k]; p.rot[3 + k] = up[k]; p.rot[6 + k] = fw[k]; }
        memcpy(p.homeRot, p.rot, sizeof p.rot);
        p.yaw = 0;
        for (int k = 0; k < 3; ++k) p.scale[k] = 1;
    }
    memcpy(p.homePos, p.pos, sizeof p.pos); p.homeSet = true;  // Reset place (the snap lowers her onto the road again)
    u->snap = true;
    StudioUma* raw = u.get();
    g_scene.push_back(std::move(u));
    LoadStudioUmaOutfit(*raw, o);
    printf("[Uma] studio: adding %s (scene Umas: %d)\n", g_outfitFolders[o].c_str(), int(g_scene.size()));
}

// Phase 5 M3: scene files (studio/SceneFile.h) in <game>\\UmaStudio\\scenes, a PNG thumbnail beside each
std::string StudioSceneDir() {
    std::string dir = StudioPoseDir();
    return dir.substr(0, dir.find_last_of('\\')) + "\\scenes";
}
struct SceneListEntry { std::string name; IDirect3DTexture9* thumb = nullptr; };
std::vector<SceneListEntry> g_sceneList;
bool g_sceneListDirty = true;
std::string g_sceneStatus, g_sceneSavePending;
bool g_autosaveDue = false;  // a change since the last save / autosave
bool g_sceneDirty = false;  // an undo step since the scene was saved / loaded / made new (Unsaved changes popup)
void ListStudioScenes(IDirect3DDevice9* dev) {
    for (auto& e : g_sceneList) if (e.thumb) e.thumb->Release();
    g_sceneList.clear();
    g_sceneListDirty = false;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((StudioSceneDir() + "\\*.umascene").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        SceneListEntry e;
        e.name = fd.cFileName; e.name.resize(e.name.size() - 9);  // no .umascene
        const std::string png = StudioSceneDir() + "\\" + e.name + ".png";
        if (dev && GetFileAttributesA(png.c_str()) != INVALID_FILE_ATTRIBUTES)
            // X8: the thumbnails were taken with the back buffer's alpha (DOF terms, mostly 0): drawn see-through
            D3DXCreateTextureFromFileExA(dev, png.c_str(), 512, 288, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, D3DX_DEFAULT,
                                         D3DX_DEFAULT, 0, nullptr, nullptr, &e.thumb);
        g_sceneList.push_back(e);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    std::sort(g_sceneList.begin(), g_sceneList.end(), [](const SceneListEntry& a, const SceneListEntry& b) { return _stricmp(a.name.c_str(), b.name.c_str()) < 0; });
}
// Look through a render camera (-1: back to the viewport camera, where it was before, Vasya)
void SetLookCam(int cam) {
    static studio::Studio::ViewState before;
    const int was = g_lookCam;
    g_lookCam = cam >= 0 && cam < int(g_cams.size()) ? cam : -1;
    if (was < 0 && g_lookCam >= 0) before = g_studio.SaveView();
    if (was >= 0 && g_lookCam < 0) g_studio.RestoreView(before);
    if (g_lookCam >= 0) {  // the view jumps to the camera (and then carries it)
        float yaw, pitch;
        studio::CamYawPitch(g_cams[g_lookCam], yaw, pitch);
        g_studio.SetView(g_cams[g_lookCam].eye, yaw, pitch);
    }
}

// Animator M1 (studio/Anim.h), after the panel: a playhead move (play, scrub, step) or a key edit poses every Uma
// that has keys (her undo baseline moves with it: playback is not undone); I keys the active Uma; with Auto-key, a
// finished edit of the active Uma (undo's "not busy") keys her at the playhead. Camera switch markers look through
// their camera when the playhead passes them.
// Export as clip (animator M2): one Uma's keyed animation, frame 0 .. end at the timeline's fps, as a UANM v2 clip in
// <game>\UmaStudio\clips (the Motion list shows it, any Uma can play it). Tracks: her body bones (position + turn)
// after FK / IK, not her face (the face rig sets it), not the spring bones (hair, ears, skirt: simulated) except the
// tail when a key turns it. Her place / turn in the world is not in it (a clip moves her bones, not her spot).
struct ClipExport {
    bool on = false, waiting = false;
    const StudioUma* uma = nullptr;
    std::string name;
    int frame = 0, frames = 0;
    float time0 = 0;
    std::vector<std::vector<uma::LocalPose>> poses;
    std::vector<D3DXMATRIX> places;  // her place (model -> world) on each exported frame: its movement goes in the root
} g_export;
// her model -> world matrix from her place (as DrawUmaBody builds it, without the road drop)
D3DXMATRIX StudioPlaceMatrix(const studio::PoseSettings& sp) {
    D3DXMATRIX m;
    D3DXMatrixIdentity(&m);
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m.m[r][c] = sp.rot[r * 3 + c] * sp.scale[r];
    D3DXMATRIX rz; D3DXMatrixRotationZ(&rz, sp.yaw * 0.0174533f);
    m = m * rz;
    m._41 = sp.pos[0]; m._42 = sp.pos[1]; m._43 = sp.pos[2];
    return m;
}
std::string g_exportStatus;
std::string StudioClipDir() {
    const std::string dir = StudioPoseDir();
    return dir.substr(0, dir.find_last_of('\\')) + "\\clips";
}
void StartClipExport(const std::string& name) {
    StudioUma& u = StudioCur();
    if (u.anim.Empty() || !u.model) { g_exportStatus = "nothing to export: key her first"; return; }
    g_export = ClipExport();
    g_export.on = true; g_export.uma = &u; g_export.name = name;
    g_export.frames = g_tl.Frame(g_tl.end) + 1;
    g_export.time0 = g_tl.time;
    g_exportStatus = "exporting " + name + "...";
}
void FinishClipExport(StudioUma& u) {
    g_export.on = false;
    const uma::Model& m = u.model->Skeleton();
    bool tailKeyed = false;
    for (const auto& k : u.anim.keys)
        for (const auto& [bone, b] : k.s.bones)
            if (bone.rfind("Sp_Hi_Tail", 0) == 0 && (b.frozen || b.euler[0] != 0 || b.euler[1] != 0 || b.euler[2] != 0)) tailKeyed = true;
    // under the head = the face rig's bones (eyes, jaw, ...): left out
    std::vector<bool> underHead(m.bones.size(), false);
    for (size_t i = 0; i < m.bones.size(); ++i) {
        const int p = m.bones[i].parent;
        underHead[i] = p >= 0 && (underHead[p] || m.bones[p].name == "Head");
    }
    // polish: her keyed Place movement goes into the root bone(s), in frame 0's model space (a walk across the set
    // exports as a walk, not on the spot). T_i = M_i * M_0^-1 (row vectors): frame i's model -> frame 0's model
    bool placeKeyed = false;
    for (const auto& k : u.anim.keys) placeKeyed |= k.Has("place");
    std::vector<D3DXMATRIX> carry;
    if (placeKeyed && g_export.places.size() == g_export.poses.size() && !g_export.places.empty()) {
        D3DXMATRIX inv0;
        if (D3DXMatrixInverse(&inv0, nullptr, &g_export.places[0]))
            for (const D3DXMATRIX& mi : g_export.places) carry.push_back(mi * inv0);
    }
    auto carried = [&](size_t f, uma::LocalPose lp) {
        if (f >= carry.size()) return lp;
        const D3DXMATRIX& T = carry[f];
        D3DXVECTOR3 p; D3DXVec3TransformCoord(&p, &D3DXVECTOR3(lp.pos.x, lp.pos.y, lp.pos.z), &T);
        lp.pos = {p.x, p.y, p.z};
        // T's turn (scale divided out) as a column-vector rotation, then on top of the bone's own
        float c[9];
        for (int r = 0; r < 3; ++r) {
            const float l = std::sqrt(T.m[r][0] * T.m[r][0] + T.m[r][1] * T.m[r][1] + T.m[r][2] * T.m[r][2]);
            for (int k = 0; k < 3; ++k) c[k * 3 + r] = l > 1e-6f ? T.m[r][k] / l : (r == k ? 1.0f : 0.0f);
        }
        uma::Quat q;
        const float tr = c[0] + c[4] + c[8];
        if (tr > 0) { const float k = std::sqrt(tr + 1) * 2; q = {(c[7] - c[5]) / k, (c[2] - c[6]) / k, (c[3] - c[1]) / k, 0.25f * k}; }
        else if (c[0] > c[4] && c[0] > c[8]) { const float k = std::sqrt(1 + c[0] - c[4] - c[8]) * 2; q = {0.25f * k, (c[1] + c[3]) / k, (c[2] + c[6]) / k, (c[7] - c[5]) / k}; }
        else if (c[4] > c[8]) { const float k = std::sqrt(1 + c[4] - c[0] - c[8]) * 2; q = {(c[1] + c[3]) / k, 0.25f * k, (c[5] + c[7]) / k, (c[2] - c[6]) / k}; }
        else { const float k = std::sqrt(1 + c[8] - c[0] - c[4]) * 2; q = {(c[2] + c[6]) / k, (c[5] + c[7]) / k, 0.25f * k, (c[3] - c[1]) / k}; }
        const uma::Quat b = lp.rot;  // q * b
        lp.rot = {q.w * b.x + q.x * b.w + q.y * b.z - q.z * b.y, q.w * b.y - q.x * b.z + q.y * b.w + q.z * b.x,
                  q.w * b.z + q.x * b.y - q.y * b.x + q.z * b.w, q.w * b.w - q.x * b.x - q.y * b.y - q.z * b.z};
        return lp;
    };
    uma::Clip c;
    c.name = g_export.name; c.rate = g_tl.fps; c.frames = uint32_t(g_export.poses.size());
    for (size_t i = 0; i < m.bones.size(); ++i) {
        const std::string& n = m.bones[i].name;
        const bool spring = n.rfind("Sp_", 0) == 0, tail = n.rfind("Sp_Hi_Tail", 0) == 0;
        if (underHead[i] || (spring && !(tail && tailKeyed))) continue;
        uma::Track t;
        t.boneName = n; t.bone = uint16_t(i); t.mask = 3; t.stride = 7;
        for (size_t f = 0; f < g_export.poses.size(); ++f) {
            const auto& pose = g_export.poses[f];
            uma::LocalPose lp = i < pose.size() ? pose[i] : uma::LocalPose{m.bones[i].restPos, m.bones[i].restRot, m.bones[i].restScale};
            if (m.bones[i].parent < 0) lp = carried(f, lp);  // a root: her Place movement
            const float v[7] = {lp.pos.x, lp.pos.y, lp.pos.z, lp.rot.x, lp.rot.y, lp.rot.z, lp.rot.w};
            t.data.insert(t.data.end(), v, v + 7);
        }
        c.tracks.push_back(std::move(t));
    }
    const std::string dir = StudioClipDir();
    CreateDirectoryA(dir.substr(0, dir.find_last_of('\\')).c_str(), nullptr);
    CreateDirectoryA(dir.c_str(), nullptr);
    const std::string file = dir + "\\" + g_export.name + ".umaanim";
    const bool ok = c.frames > 0 && c.Save(file.c_str());
    g_exportStatus = ok ? "exported " + g_export.name + " (" + std::to_string(c.frames) + " frames, " + std::to_string(c.tracks.size()) + " bones)"
                        : "could not write " + file;
    printf("[Uma] studio clip %s\n", g_exportStatus.c_str());
    for (auto& up : g_scene) up->listsFor = nullptr;  // the Motion lists again (with the new clip)
    g_export.poses.clear(); g_export.places.clear();
    if (!carry.empty()) printf("[Uma] studio clip: her Place movement is in the root bone(s)\n");
}

// the studio Umas' springs start over, settled at their pose (a playhead jump: render start / end, a loop, a click far
// away - Blender restarts its simulation too; Vasya: the jump to frame 0 made the cloth react to a teleport)
void ResetStudioSprings() {
    for (auto& up : g_scene) if (up->model) g_modelState[up->model].fed = false;
}

// Render (animator): frame 0 .. end through the view (camera switch markers, a looked-through camera), the back buffer
// before the panel is drawn = no UI. Each frame: the playhead is set (AnimStep), two game frames later (the view and
// the poses both drawn with it) the frame is taken (RenderCapture, before the panel). PNG / MP4 by studio::Recorder.
struct RenderJob {
    bool on = false;
    int frame = 0, frames = 0, wait = 0;
    float time0 = 0;
    float clock0 = 0;    // StudioNow at the start: the render clock counts video time from it
    bool world = false;  // the world runs one video frame of game time per frame (traffic, environment)
    // her idle / expression state before a world render (it runs on world time: the render ended mid-crossfade and
    // the frozen studio kept her eyes half closed, Vasya), put back at the end
    std::map<Locomotion*, Locomotion> locoBefore;
    std::string name, dir;
    studio::Recorder rec;
} g_render;
std::string g_renderStatus;
void StartRender(const std::string& name, bool png, bool mp4, bool world) {
    if (g_render.on || g_export.on) return;
    const std::string base = StudioClipDir().substr(0, StudioClipDir().find_last_of('\\')) + "\\renders";
    CreateDirectoryA(base.substr(0, base.find_last_of('\\')).c_str(), nullptr);
    CreateDirectoryA(base.c_str(), nullptr);
    g_render.dir = base + "\\" + name;
    CreateDirectoryA(g_render.dir.c_str(), nullptr);
    studio::Recorder::Audio au;
    if (g_studioAudio.Ready() && !g_tl.audio.empty()) {
        au.rate = g_studioAudio.Rate(); au.channels = g_studioAudio.Channels();
        au.offset = g_tl.audioOffset; au.length = g_studioAudio.Length();
        au.read = [](long long first, int count, std::vector<short>& out) { g_studioAudio.ReadPcm(first, count, out); };
    }
    if (!g_render.rec.Start(game::Current->Device(), g_render.dir, name, g_tl.fps, png, mp4, au.read ? &au : nullptr)) {
        g_renderStatus = "render failed: " + g_render.rec.Error();
        printf("[Uma] studio %s\n", g_renderStatus.c_str());
        return;
    }
    if (!g_render.rec.Error().empty()) printf("[Uma] studio render: %s\n", g_render.rec.Error().c_str());
    g_render.on = true; g_render.name = name;
    g_render.world = world && game::Current->StepWorldForRender(true);
    g_render.locoBefore.clear();
    if (g_render.world) {
        g_render.locoBefore[&g_locomotion] = g_locomotion;
        for (auto& [model, lp] : g_locos) if (lp) g_render.locoBefore[lp.get()] = *lp;
    }
    g_render.frame = 0; g_render.frames = g_tl.Frame(g_tl.end) + 1; g_render.wait = 0;
    g_render.clock0 = StudioNow(false);
    g_render.time0 = g_tl.time;
    printf("[Uma] studio render %s: %d frames, %dx%d\n", name.c_str(), g_render.frames, g_render.rec.Width(), g_render.rec.Height());
}
void EndRender(bool done) {
    g_render.rec.Finish();
    g_renderClock = -1;
    if (g_render.world) {
        game::Current->StepWorldForRender(false);
        for (auto& [lp, saved] : g_render.locoBefore) {
            bool alive = lp == &g_locomotion;
            for (auto& [model, p] : g_locos) alive |= p.get() == lp;
            if (alive) *lp = saved;
        }
        g_render.locoBefore.clear();
    }
    g_render.on = false;
    g_tl.time = g_render.time0; g_tlApplied = -1;
    ResetStudioSprings();
    g_renderStatus = (done ? "rendered " : "stopped ") + g_render.name + " (" + std::to_string(g_render.frame) + " frames) to UmaStudio\\renders";
    printf("[Uma] studio %s\n", g_renderStatus.c_str());
}
bool StudioUmaLoading();
// before the panel: this frame's picture is frame i once the waits are over
void RenderCapture() {
    if (!g_render.on || g_render.wait <= 0) return;
    if (g_render.world && game::Current->WorldTimePending()) return;  // the world still stepping to this frame
    if (StudioUmaLoading()) { g_render.wait = 2; return; }  // an Uma switch loading: her frame after it is drawn
    if (--g_render.wait > 0) return;
    g_render.rec.AddFrame(game::Current->Device(), g_render.frame);
    ++g_render.frame;
}

// the time the scene is posed at. Playing, a timeline slower than the screen steps on its frames (10 fps looks like 10
// fps); one about as fast as the screen runs smoothly: stepping it showed some frames twice and skipped others, as the
// two rates never quite meet (Vasya session 41: jerky). Renders stand on exact frames (not playing)
float TimelineShown() {
    return g_tl.playing && g_tl.fps < 45 ? std::floor(g_tl.time * g_tl.fps + 1e-4f) / g_tl.fps : g_tl.time;
}
// Uma switch markers (session 41): each added Uma wears the outfit the markers ask for at t, else her own; one load
// at a time per Uma (a switch asked while she loads waits for it). markers false: her own (not animating)
void ApplyUmaSwitches(float t, bool markers) {
#ifndef NFSUMA_SHOWCASE
    markers = false;  // a showcase-build tool (session 41): the public build keeps every Uma in her own outfit
#endif
    for (size_t i = 1; i < g_scene.size(); ++i) {
        StudioUma& u = *g_scene[i];
        if (u.dead || u.loading || u.wantOutfit >= 0) continue;
        int want = HomeOutfit(u);
        if (markers)
            if (const std::string* f = g_tl.UmaOutfitAt(u.id, t)) { const int o = OutfitByFolderAny(*f); if (o >= 0) want = o; }
        if (want >= 0 && want != u.outfit && LoadStudioUmaOutfit(u, want, false))
            printf("[Uma] studio: Uma %d switch -> %s (t %.3f)\n", u.id, g_outfitFolders[want].c_str(), t);
    }
}
// the render waits while an Uma switch / outfit is still loading (its frame would show the old Uma)
bool StudioUmaLoading() {
    for (size_t i = 1; i < g_scene.size(); ++i) {
        const StudioUma& u = *g_scene[i];
        if (!u.dead && (u.loading || u.wantOutfit >= 0 || (u.own && u.model != u.own.get()))) return true;
    }
    return false;
}

void AnimStep(const studio::PanelActions& a) {
    if (!a.exportClip.empty() && !g_export.on) StartClipExport(a.exportClip);
    if (!a.render.empty()) StartRender(a.render, a.renderPng, a.renderMp4, a.renderWorld);
    if (a.renderCancel && g_render.on) EndRender(false);
    if (g_render.on && g_render.wait <= 0) {  // the next frame (the last one taken in RenderCapture)
        if (g_render.frame >= g_render.frames) EndRender(true);
        else {
            g_tl.playing = false;
            g_tl.time = float(g_render.frame) / g_tl.fps;
            g_tlApplied = -1;
            if (g_render.frame == 0) ResetStudioSprings();
            g_render.wait = 2;
            g_renderClock = g_render.clock0 + float(g_render.frame) / g_tl.fps;
            if (g_render.world && g_render.frame > 0) game::Current->QueueWorldTime(1.0f / g_tl.fps);
        }
        char b[48]; sprintf_s(b, "%d / %d", std::min(g_render.frame, g_render.frames), g_render.frames);
        if (g_render.on) g_renderStatus = b;
    }
    if (a.addAudio) PickAudioFile(StudioClipDir().substr(0, StudioClipDir().find_last_of('\\')) + "\\audio");
    if (a.addVideo >= 0) PickVideoFile(StudioClipDir().substr(0, StudioClipDir().find_last_of('\\')) + "\\video", a.addVideo);
    {   // the audio track (not while exporting a clip, not in Image mode)
        static float lastT = -1;
        const bool on = g_studioUi.Animating() && !g_export.on && !g_render.on;
        if (!on) g_studioAudio.Stop();
        else g_studioAudio.Sync(g_tl.time, g_tl.audioOffset, g_tl.playing, !g_tl.playing && g_tl.time != lastT, 1.0f / g_tl.fps, g_tl.audioVolume);
        // camera videos with Sound on (By time): their first audio stream through the same Track (Media Foundation
        // reads mp4 / mkv audio as well), starting at the video's start
        const std::string vdir = StudioClipDir().substr(0, StudioClipDir().find_last_of('\\')) + "\\video";
        std::set<std::string> want;
        for (const auto& cm : g_cams) {
            const studio::CamVideo& v = cm.video;
            if (v.file.empty() || !v.sound || v.byFrame) continue;
            const std::string path = vdir + "\\" + v.file;
            if (!want.insert(path).second) continue;
            auto& tr = g_videoSounds[path];
            if (!tr) { tr.reset(new audio::Track()); tr->Load(path); }
            if (on) tr->Sync(g_tl.time, v.start, g_tl.playing, !g_tl.playing && g_tl.time != lastT, 1.0f / g_tl.fps, v.volume);
            else tr->Stop();
        }
        for (auto it = g_videoSounds.begin(); it != g_videoSounds.end();) it = want.count(it->first) ? std::next(it) : g_videoSounds.erase(it);
        lastT = g_tl.time;
    }
    if (!g_studioUi.Animating() && !g_export.on) { g_tlApplied = -1; ApplyUmaSwitches(0, false); return; }
    ApplyUmaSwitches(TimelineShown(), true);
    StudioUma& act = StudioCur();
    auto stateOf = [](const StudioUma& u) { return studio::UndoState::Of(u.pose, u.fk); };
    // playing: the pose steps on the timeline's frames (10 fps looks like 10 fps); scrubbing snaps already
    // clip export (M2): one frame per game frame. The playhead goes to frame i, the Uma's next Update keeps its pose
    // after FK / IK (CharacterRenderer::capturePose), the frame after reads it; at the end the clip is written
    if (g_export.on) {
        StudioUma* u = nullptr;
        for (auto& up : g_scene) if (up.get() == g_export.uma && !up->dead && up->model) u = up.get();
        if (!u) { g_export.on = false; g_exportStatus = "export stopped: the Uma is gone"; }
        else {
            if (g_export.waiting && u->model->captured) {
                g_export.poses.push_back(u->model->capturedPose);
                g_export.places.push_back(StudioPlaceMatrix(u->pose));
                ++g_export.frame; g_export.waiting = false;
            }
            if (!g_export.waiting && g_export.frame >= g_export.frames) {
                FinishClipExport(*u);
                g_tl.time = g_export.time0; g_tlApplied = -1;
            } else if (!g_export.waiting) {
                g_tl.playing = false;
                g_tl.time = float(g_export.frame) / g_tl.fps;
                u->model->captured = false; u->model->capturePose = true;
                g_export.waiting = true;
                g_tlApplied = -1;
            }
        }
    }
    const float t = TimelineShown();
    const int selCam = g_studioUi.SelectedCamIndex(), selLight = g_studioUi.SelectedLightIndex();
    if (a.insertKey && selCam >= 0 && selCam < int(g_cams.size())) {  // M3: a render camera
        studio::RenderCam& c = g_cams[selCam];
        c.applied = studio::PackCam(c);
        studio::ObjSet(c.keys, g_tl.Snap(t), c.applied, g_tl.fps);
        printf("[Uma] studio key: %s frame %d (%zu keys)\n", c.name.c_str(), g_tl.Frame(t), c.keys.size());
        return;
    }
    if (a.insertKey && selLight >= 0 && selLight < int(g_lights.size())) {  // M3: a light
        studio::StudioLight& l = g_lights[selLight];
        l.applied = studio::PackLight(l);
        studio::ObjSet(l.keys, g_tl.Snap(t), l.applied, g_tl.fps);
        printf("[Uma] studio key: %s frame %d (%zu keys)\n", l.name.c_str(), g_tl.Frame(t), l.keys.size());
        return;
    }
    if (a.insertKey && g_studioUi.CarSelected()) {  // the studio car (session 33)
        // the picked controller's groups (the car: its place; a wheel: heights, slides, roll; steer; body)
        studio::StudioCar& ac = ActiveStudioCar();
        for (int gr : g_studioUi.CarKeyGroups()) {
            ac.applied[gr] = studio::PackCarGroup(ac, gr);
            studio::ObjSet(ac.keys[gr], g_tl.Snap(t), ac.applied[gr], g_tl.fps);
            printf("[Uma] studio key: %s %s frame %d (%zu keys)\n", ac.name.c_str(), studio::CarGroupName(gr), g_tl.Frame(t), ac.keys[gr].size());
        }
        return;
    }
    if (a.insertKey && act.pose.posSet) {
        const studio::UndoState s = stateOf(act);
        act.anim.Set(g_tl.Snap(t), s, g_tl.fps, -1, a.keyChannels);  // the hovered field's / selection's channels (none = all)
        act.animKey = s.Key(); act.animState = s;
        act.faceBlend = studio::FaceBlend();
        printf("[Uma] studio key: Uma %d frame %d (%zu keys, %s)\n", g_activeUma, g_tl.Frame(t), act.anim.keys.size(),
               a.keyChannels.empty() ? "every channel" : a.keyChannels.size() == 1 ? a.keyChannels[0].c_str() : "selection");
        return;
    }
    if (t != g_tlApplied || a.keysEdited) {
        // a jump, not a step. Playing: only a loop back or a long stall (a 60 fps timeline in a game at 30 fps moves 2
        // frames at a time: hair and skirts started over every frame, Vasya session 41)
        const float moved = t - g_tlApplied;
        if (g_tlApplied >= 0 && (g_tl.playing ? moved < 0 || moved > 0.25f : std::fabs(moved) > 1.5f / g_tl.fps)) ResetStudioSprings();
        g_tlApplied = t;
        g_animPosed = true;
        for (auto& up : g_scene) {
            StudioUma& u = *up;
            if (u.dead || u.anim.Empty()) continue;
            studio::UndoState s;
            const studio::UndoState live = stateOf(u);
            if (!u.anim.Evaluate(t, s, &u.faceBlend, &live)) continue;  // per channel; unkeyed ones stay as they are
            s.To(u.pose, u.fk);
            u.pose.posSet = true;
            u.lastXY[0] = u.pose.pos[0]; u.lastXY[1] = u.pose.pos[1];  // the keyed height, not dropped to the road
            u.animState = stateOf(u); u.animKey = u.animState.Key();
            u.undo.Rebase(u.pose, u.fk);
        }
        // M3: render cameras and lights; the camera looked through takes the view with it
        for (int i = 0; i < int(g_cams.size()); ++i) {
            studio::RenderCam& c = g_cams[i];
            std::vector<float> v;
            const bool keyed = studio::ObjEvaluate(c.keys, t, v);
#ifdef NFSUMA_SHOWCASE
            const bool orbit = c.orbit;
#else
            const bool orbit = false;  // the showcase build's camera orbit (session 41): off in the public build
#endif
            if (!keyed && !orbit) continue;
            if (keyed) studio::UnpackCam(v, c);
            if (orbit) {  // session 41: round orbitPivot from orbitEye / orbitRot, turned about world Z by speed x t
                const float ang = c.orbitSpeed * t * 0.0174533f, ca = std::cos(ang), sa = std::sin(ang);
                auto turn = [&](const float* in, float* out) { out[0] = in[0] * ca - in[1] * sa; out[1] = in[0] * sa + in[1] * ca; out[2] = in[2]; };
                const float d[3] = {c.orbitEye[0] - c.orbitPivot[0], c.orbitEye[1] - c.orbitPivot[1], c.orbitEye[2] - c.orbitPivot[2]};
                float r[3];
                turn(d, r);
                for (int k = 0; k < 3; ++k) c.eye[k] = c.orbitPivot[k] + r[k];
                for (int row = 0; row < 3; ++row) turn(c.orbitRot + row * 3, c.rot + row * 3);
            }
            c.applied = studio::PackCam(c);
            if (i == g_lookCam) {
                float yaw, pitch;
                studio::CamYawPitch(c, yaw, pitch);
                g_studio.SetView(c.eye, yaw, pitch);
            }
        }
        for (studio::StudioLight& l : g_lights) {
            std::vector<float> v;
            if (!studio::ObjEvaluate(l.keys, t, v)) continue;
            studio::UnpackLight(v, l);
            l.applied = studio::PackLight(l);
        }
        for (studio::StudioCar* cp : StudioCars())
            for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) {  // each group from its own keys
                std::vector<float> v;
                if (!studio::ObjEvaluate(cp->keys[gr], t, v)) continue;
                studio::UnpackCarGroup(v, gr, *cp);
                cp->placed = true;
                cp->applied[gr] = studio::PackCarGroup(*cp, gr);
            }
        // camera markers: a pinned preview follows them and the view stays the animator's (Vasya: pose in the
        // viewport, watch the shot); otherwise (and always while rendering) the view looks through them
        const int cam = g_tl.CameraAt(t);
        if (cam >= 0 && g_studioUi.pinCam >= 0 && !g_render.on) { if (cam != g_lookCam) g_studioUi.pinCam = cam; }
        else if (cam >= 0 && cam != g_lookCam) SetLookCam(cam);
        return;
    }
    // M3 auto-key: a finished edit of the picked camera / light keys it here
    if (g_tl.autoKey && !g_tl.playing && !g_studioUi.Busy()) {
        if (selCam >= 0 && selCam < int(g_cams.size())) {
            studio::RenderCam& c = g_cams[selCam];
            std::vector<float> v = studio::PackCam(c);
            if (!c.applied.empty() && !studio::SameValues(v, c.applied)) { studio::ObjSet(c.keys, g_tl.Snap(t), v, g_tl.fps); printf("[Uma] studio auto-key: %s\n", c.name.c_str()); }
            c.applied = std::move(v);
        }
        if (g_studioUi.CarSelected()) {
            studio::StudioCar& ac = ActiveStudioCar();
            for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) {  // only the groups this edit changed
                std::vector<float> v = studio::PackCarGroup(ac, gr);
                if (!ac.applied[gr].empty() && !studio::SameValues(v, ac.applied[gr])) {
                    studio::ObjSet(ac.keys[gr], g_tl.Snap(t), v, g_tl.fps);
                    printf("[Uma] studio auto-key: %s %s\n", ac.name.c_str(), studio::CarGroupName(gr));
                }
                ac.applied[gr] = std::move(v);
            }
        }
        if (selLight >= 0 && selLight < int(g_lights.size())) {
            studio::StudioLight& l = g_lights[selLight];
            std::vector<float> v = studio::PackLight(l);
            if (!l.applied.empty() && !studio::SameValues(v, l.applied)) { studio::ObjSet(l.keys, g_tl.Snap(t), v, g_tl.fps); printf("[Uma] studio auto-key: %s\n", l.name.c_str()); }
            l.applied = std::move(v);
        }
    }
    // an edit of the active Uma (her state no longer the one the animator set): the in-between face goes
    if (act.faceBlend.on && !g_studioUi.Busy() && stateOf(act).Key() != act.animKey) act.faceBlend = studio::FaceBlend();
    if (g_tl.autoKey && !g_tl.playing && !g_studioUi.Busy() && act.pose.posSet) {
        const studio::UndoState s = stateOf(act);
        std::string k = s.Key();
        if (k != act.animKey) {
            if (!act.animKey.empty() || !act.anim.Empty()) {  // not the first look at her: a real edit
                // only the channels this edit changed (Blender's auto-key: what was touched)
                const std::vector<std::string> ch = act.animKey.empty() ? std::vector<std::string>() : studio::ChangedChannels(act.animState, s);
                if (act.animKey.empty() || !ch.empty()) {
                    act.anim.Set(g_tl.Snap(t), s, g_tl.fps, -1, ch);
                    printf("[Uma] studio auto-key: Uma %d frame %d (%zu channels)\n", g_activeUma, g_tl.Frame(t), ch.size());
                }
            }
            act.animKey = std::move(k); act.animState = s;
        }
    }
}

// the scene as it is now -> file (+ the thumbnail: this frame's back buffer, taken before the panel is drawn)
// autosave = the periodic crash copy (session 36): written to a .tmp and moved over the last one (a crash mid-write
// keeps the previous), the scene stays "unsaved" (the Unsaved changes popup still asks)
// the scene being worked on (session 41): set by a save and a load; an autosave keeps it as its origin, and loading
// the autosave puts it back in the panel's name box (g_sceneNameSerial tells the panel)
std::string g_sceneName;
int g_sceneNameSerial = 0;
void SaveStudioScene(const std::string& name, bool autosave = false) {
    studio::SceneFile s;
    if (autosave) s.origin = g_sceneName;
    s.haveView = true;
    g_studio.GetView(s.eye, s.yaw, s.pitch);
    s.cams = g_cams;
    s.lights = g_lights; s.ambient = g_ambient;
    s.timeline = g_tl;
    s.mode = g_studioUi.Animating() ? 1 : 0;  // Vasya: a scene opens in the mode it was saved in
    // the car (shown or kept from a loaded scene) and who the player is now (session 33)
    bool carKeyed = false; for (const auto& ck : g_car.keys) carKeyed |= !ck.empty();
    if (g_car.placed || carKeyed) {
        s.haveCar = true; s.car = g_car;
        for (auto& ck : s.car.keys) for (auto& k : ck) k.sel = false;
    }
    s.addedCars = g_addedCars;
    for (auto& c : s.addedCars) for (auto& ck : c.keys) for (auto& k : ck) k.sel = false;
    if (g_car.present) { s.playerKind = "car"; s.playerName = g_car.type; }
    else { s.playerKind = "uma"; if (!g_scene.empty() && g_scene[0]->slot >= 0 && g_scene[0]->slot < int(g_slotNames.size())) s.playerName = g_slotNames[g_scene[0]->slot]; }
    std::vector<int> savedIds;  // by s.umas
    for (size_t i = 0; i < g_scene.size(); ++i) {
        const StudioUma& u = *g_scene[i];
        if (i > 0 && (u.dead || !u.model)) continue;
        studio::SceneUmaFile f;
        const int hs = HomeSlot(u), ho = HomeOutfit(u);  // her own, not an Uma switch marker's
        if (hs >= 0 && hs < int(g_slotNames.size())) f.slot = g_slotNames[hs];
        if (ho >= 0 && ho < int(g_outfitFolders.size())) f.outfit = g_outfitFolders[ho];
        f.pose = u.pose;
        f.fkOn = u.fk.on; f.bones = u.fk.bones;
        memcpy(f.groupOn, u.fk.groupOn, sizeof f.groupOn);
        memcpy(f.curl, u.fk.curl, sizeof f.curl); memcpy(f.handCurl, u.fk.handCurl, sizeof f.handCurl);
        f.keys = u.anim.keys;
        for (auto& k : f.keys) k.sel = false;
        s.umas.push_back(f);
        savedIds.push_back(u.id);
    }
    for (auto& mk : s.timeline.markers) {  // Uma switch markers: the Uma's id -> her place in the file
        if (mk.uma < 0) continue;
        const auto at = std::find(savedIds.begin(), savedIds.end(), mk.uma);
        mk.uma = at == savedIds.end() ? -1 : int(at - savedIds.begin());
        if (mk.uma < 0) mk.outfit.clear();
    }
    const std::string dir = StudioSceneDir();
    CreateDirectoryA(dir.substr(0, dir.find_last_of('\\')).c_str(), nullptr);
    CreateDirectoryA(dir.c_str(), nullptr);
    const std::string file = dir + "\\" + name + ".umascene";
    bool ok;
    if (autosave) {
        ok = studio::SaveSceneFile(file + ".tmp", s) && MoveFileExA((file + ".tmp").c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (ok) studio::SaveScreenshotTo(game::Current->Device(), dir + "\\" + name + ".png");
        time_t t = time(nullptr); tm lt; localtime_s(&lt, &t);
        char hm[16]; strftime(hm, sizeof hm, "%H:%M", &lt);
        g_sceneStatus = ok ? std::string("autosaved at ") + hm + " (Scene list: " + name + ")" : "autosave failed";
    } else {
        ok = studio::SaveSceneFile(file, s);
        if (ok) studio::SaveScreenshotTo(game::Current->Device(), dir + "\\" + name + ".png");
        if (ok) { g_sceneDirty = false; g_sceneName = name; }
        g_sceneStatus = ok ? "saved " + name + " (" + std::to_string(s.umas.size()) + " Umas)" : "could not save " + name;
    }
    printf("[Uma] studio scene %s\n", g_sceneStatus.c_str());
    g_sceneListDirty = true;
}
int SlotByName(const std::string& n) {
    for (size_t i = 0; i < g_slotNames.size(); ++i) if (_stricmp(g_slotNames[i].c_str(), n.c_str()) == 0) return int(i);
    return -1;
}
int OutfitByFolder(int slot, const std::string& folder) {
    if (slot < 0 || slot >= int(g_slotOutfits.size())) return -1;
    for (int k = 0; k < g_slotOutfits[slot].count; ++k)
        if (_stricmp(g_outfitFolders[g_slotOutfits[slot].first + k].c_str(), folder.c_str()) == 0) return g_slotOutfits[slot].first + k;
    return -1;
}
void ApplySceneUma(StudioUma& u, const studio::SceneUmaFile& f) {
    u.pose = f.pose;
    // as saved: a scene saved on a stock car has Uma 0 unplaced (posSet false, identity turn = lying down); forcing it
    // put her at 0 0 0 on her back (Vasya session 32). Unplaced, she is placed at her car (menus or world)
    u.pose.posSet = f.pose.posSet;
    u.fk.on = f.fkOn; u.fk.bones = f.bones;
    memcpy(u.fk.groupOn, f.groupOn, sizeof f.groupOn);
    memcpy(u.fk.curl, f.curl, sizeof f.curl); memcpy(u.fk.handCurl, f.handCurl, sizeof f.handCurl);
    u.lastXY[0] = u.pose.pos[0]; u.lastXY[1] = u.pose.pos[1]; u.snap = false;  // the saved height, not re-snapped
    u.undo.Clear();
    u.anim.keys = f.keys; u.animKey.clear();
}
// file -> scene: her own Uma takes [0]'s pose (and its outfit when it is her slot's), the rest are added anew
void LoadStudioScene(const std::string& name) {
    studio::SceneFile s;
    std::string err;
    if (!studio::LoadSceneFile(StudioSceneDir() + "\\" + name + ".umascene", s, &err)) {
        g_sceneStatus = "could not load " + name + ": " + err;
        printf("[Uma] studio scene %s\n", g_sceneStatus.c_str());
        return;
    }
    for (size_t i = 1; i < g_scene.size(); ++i) g_scene[i]->dead = true;
    g_activeUma = 0;
    StudioUma& me = *g_scene[0];
    if (me.slot < 0) {  // not drawn yet (her slot is set by her first draw): the warning had no name, her outfit no slot
        game::Game* g = game::Current;
        me.slot = g->InMenus() ? g->FrontEndSlot() : (g->PlayerIsCarSlot() ? g->PlayerSlot() : -1);
        printf("[Uma] studio scene: Uma 0 not drawn yet, her slot from the game: %d (menus %d, Uma car %d)\n", me.slot,
               g->InMenus() ? 1 : 0, g->PlayerIsCarSlot() ? 1 : 0);
    }
    ApplySceneUma(me, s.umas[0]);
    const int o0 = OutfitByFolder(me.slot, s.umas[0].outfit);
    g_studioOutfit0 = o0;
    me.listsFor = nullptr;
    int missing = 0;
    std::vector<int> loadedIds(s.umas.size(), -1);  // by s.umas: the Uma's id (Uma switch markers)
    loadedIds[0] = me.id;
    for (size_t i = 1; i < s.umas.size(); ++i) {
        const int slot = SlotByName(s.umas[i].slot);
        if (slot < 0) { ++missing; continue; }
        AddStudioUma(slot);
        StudioUma& u = *g_scene.back();
        loadedIds[i] = u.id;
        ApplySceneUma(u, s.umas[i]);
        memcpy(u.pose.homePos, u.pose.pos, sizeof u.pose.pos); u.pose.homeSet = true;  // Reset place: as loaded
        memcpy(u.pose.homeRot, u.pose.rot, sizeof u.pose.rot);
        const int o = OutfitByFolder(slot, s.umas[i].outfit);
        if (o >= 0 && o != u.outfit) {
            // AddStudioUma started the first outfit: the saved one once that load ends (PumpStudioUmas)
            u.wantOutfit = o;
        }
    }
    if (s.haveView) g_studio.SetView(s.eye, s.yaw, s.pitch);
    g_cams = s.cams; g_lookCam = -1;
    g_lights = s.lights; g_ambient = s.ambient;
    SetAddedCars(s.addedCars);  // added cars (session 34): loaded again by model
    g_addedCarNo = int(g_addedCars.size());
    {   // the car (session 33): its place and keys, kept even when the player is an Uma (not shown then)
        const std::string typeNow = g_car.present ? g_car.type : std::string();
        g_car = studio::StudioCar();
        if (s.haveCar) {
            g_car = s.car; g_car.type = typeNow.empty() ? s.car.type : typeNow; g_car.placed = true;
            for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) g_car.applied[gr] = studio::PackCarGroup(g_car, gr);
        }
        // who the player is now against who saved it: a warning when they differ
        const bool carNow = !typeNow.empty();
        const std::string nameNow = carNow ? typeNow : (!g_scene.empty() && g_scene[0]->slot >= 0 && g_scene[0]->slot < int(g_slotNames.size()) ? g_slotNames[g_scene[0]->slot] : std::string());
        // nobody known yet (just after a world loads the player's car is not reported yet): no warning with an empty
        // name (Vasya session 39: "you are  (an Uma)")
        if (!s.playerKind.empty() && !nameNow.empty() &&
            (s.playerKind != (carNow ? "car" : "uma") || _stricmp(s.playerName.c_str(), nameNow.c_str()) != 0)) {
            std::string w = "Saved with " + s.playerName + (s.playerKind == "car" ? " (a car)" : " (an Uma)") + ", you are " + nameNow + (carNow ? " (a car)." : " (an Uma).");
            if (s.haveCar && !carNow) w += " The scene's car keeps its place and keys but is not shown: your car is an Uma.";
            else if (s.playerKind == "car" && carNow) w += " Your car takes the saved car's place and keys.";
            else if (s.playerKind == "uma" && carNow) w += " Her place and keys are kept, but she is not shown: your car is a stock car.";
            else w += " Your Uma takes the saved Uma's pose and keys.";
            g_studioUi.Warn(w);
            printf("[Uma] studio scene: %s\n", w.c_str());
        }
    }
    g_tl.fps = s.timeline.fps; g_tl.end = s.timeline.end; g_tl.loop = s.timeline.loop; g_tl.markers = s.timeline.markers;
    for (auto& mk : g_tl.markers)  // Uma switch markers: her place in the file -> her id
        if (mk.uma >= 0) mk.uma = mk.uma < int(loadedIds.size()) ? loadedIds[mk.uma] : -1;
    g_tl.audio = s.timeline.audio; g_tl.audioOffset = s.timeline.audioOffset; g_tl.audioVolume = s.timeline.audioVolume;
    g_tl.time = 0; g_tl.playing = false; g_tlApplied = -1;  // the keyed pose at frame 0 next frame
    if (s.mode >= 0) g_studioUi.SetAnimating(s.mode == 1);
    g_animUndo.Clear(); g_undoJournal.clear(); g_redoJournal.clear();
    g_su = &StudioActive();
    g_sceneDirty = false;
    g_sceneName = _stricmp(name.c_str(), "Autosave") == 0 ? s.origin : name;  // an autosave: the scene it was made from
    ++g_sceneNameSerial;
    g_sceneStatus = "loaded " + name + (missing ? " (" + std::to_string(missing) + " Umas not installed)" : "")
                  + (g_sceneName != name && !g_sceneName.empty() ? ", autosave of " + g_sceneName : "");
    printf("[Uma] studio scene %s\n", g_sceneStatus.c_str());
}

// New scene (Vasya): only her, where she stands, in the T-pose; no cameras, lights, keys, markers or audio
// a scene undo / redo step: Umas no longer in it leave, deleted ones come back (their last state, their keys),
// cameras / lights / markers as they were
void RestoreSceneSnap(const SceneSnap& s) {
    const bool sameTime = std::fabs(s.time - g_tl.time) < 0.5f / std::max(1.0f, g_tl.fps);
    g_tl.markers = s.anim.markers;
    auto live = [](int id) -> StudioUma* {
        for (auto& up : g_scene) if (!up->dead && up->id == id) return up.get();
        return nullptr;
    };
    for (size_t i = 1; i < g_scene.size(); ++i) {
        StudioUma& u = *g_scene[i];
        if (!u.dead && std::find(s.ids.begin(), s.ids.end(), u.id) == s.ids.end()) {
            u.dead = true;
            if (g_activeUma == int(i)) g_activeUma = 0;
            printf("[Uma] studio undo: Uma %d removed\n", u.id);
        }
    }
    for (size_t k = 0; k < s.ids.size(); ++k) {
        StudioUma* u = live(s.ids[k]);
        if (!u) {
            auto it = g_umaLast.find(s.ids[k]);
            if (it == g_umaLast.end() || it->second.outfit < 0) continue;
            auto nu = std::make_unique<StudioUma>();
            nu->id = s.ids[k];
            nu->slot = it->second.slot;
            nu->pose = it->second.pose;
            nu->fk = it->second.fk;
            nu->lastXY[0] = nu->pose.pos[0]; nu->lastXY[1] = nu->pose.pos[1];
            u = nu.get();
            g_scene.push_back(std::move(nu));
            LoadStudioUmaOutfit(*u, it->second.outfit);
            printf("[Uma] studio undo: Uma %d back (%s)\n", u->id, g_outfitFolders[it->second.outfit].c_str());
        }
        if (k < s.anim.tracks.size()) {
            studio::AnimSnap was, will;
            was.tracks.push_back(u->anim.keys); will.tracks.push_back(s.anim.tracks[k]);
            for (auto& key : was.tracks[0]) key.sel = false;
            const bool changed = was.Key() != will.Key();
            u->anim.keys = s.anim.tracks[k];
            if (changed && sameTime && k < s.poses.size()) {  // her keys changed: her pose as it was with those keys
                s.poses[k].To(u->pose, u->fk);
                u->lastXY[0] = u->pose.pos[0]; u->lastXY[1] = u->pose.pos[1];
                u->undo.Rebase(u->pose, u->fk);
                u->animState = studio::UndoState::Of(u->pose, u->fk); u->animKey = u->animState.Key();
            }
        }
        if (k < s.outfits.size()) {  // an outfit change is a step too
            const int o = s.outfits[k];
            if (u == g_scene[0].get()) { if (g_studioOutfit0 != o) { g_studioOutfit0 = o; u->listsFor = nullptr; } }
            else if (o >= 0 && o != HomeOutfit(*u) && o != u->wantOutfit) {
                if (u->loading) u->wantOutfit = o; else LoadStudioUmaOutfit(*u, o);
            }
        }
    }
    g_tl.fps = s.fps; g_tl.end = s.end; g_tl.loop = s.loop; g_tl.audio = s.audio;
    g_tl.audioOffset = s.audioOffset; g_tl.audioVolume = s.audioVolume;
    g_cams = s.cams; g_lights = s.lights; g_ambient = s.ambient;
    if (g_car.placed && s.car.size() >= 18) {
        studio::UnpackCar(s.car, g_car);
        for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) g_car.applied[gr] = studio::PackCarGroup(g_car, gr);
    }
    for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) g_car.keys[gr] = s.carKeys[gr];
    SetAddedCars(s.added);
    if (g_lookCam >= int(g_cams.size())) g_lookCam = -1;
    if (g_studioUi.pinCam >= int(g_cams.size())) g_studioUi.pinCam = -1;
    // the snapshot holds everything as it stood at its playhead: posing the scene from its keys again would undo the
    // part of the step that was not keyed, count as a new edit and empty the redo list (Vasya session 41: undo, then
    // redo did nothing). Only when the playhead has moved since are the keys asked
    g_tlApplied = sameTime ? TimelineShown() : -1.0f;
    if (g_lookCam >= 0) {  // looking through: the view goes with the camera, or it would drag it straight back
        float yaw, pitch;
        studio::CamYawPitch(g_cams[g_lookCam], yaw, pitch);
        g_studio.SetView(g_cams[g_lookCam].eye, yaw, pitch);
    }
    g_su = &StudioActive();
}
void NewStudioScene() {
    for (size_t i = 1; i < g_scene.size(); ++i) g_scene[i]->dead = true;
    g_activeUma = 0;
    StudioUma& me = *g_scene[0];
    studio::PoseSettings p;
    p.posSet = me.pose.posSet; p.stayOnGround = me.pose.stayOnGround;
    memcpy(p.pos, me.pose.pos, sizeof p.pos); memcpy(p.rot, me.pose.rot, sizeof p.rot); memcpy(p.homeRot, me.pose.homeRot, sizeof p.homeRot);
    p.yaw = me.pose.yaw;
    me.pose = p;
    me.fk.on = false; me.fk.bones.clear();
    for (bool& g : me.fk.groupOn) g = true;
    memset(me.fk.curl, 0, sizeof me.fk.curl); memset(me.fk.handCurl, 0, sizeof me.fk.handCurl);
    me.anim.keys.clear(); me.animKey.clear(); me.faceBlend = studio::FaceBlend();
    me.undo.Clear();
    g_cams.clear(); g_lookCam = -1;
    g_lights.clear(); g_ambient = 1;
    g_car = studio::StudioCar();  // taken again where the game's car is
    SetAddedCars({}); g_addedCarNo = 0;
    g_tl = studio::Timeline(); g_tlApplied = -1;
    g_animUndo.Clear(); g_undoJournal.clear(); g_redoJournal.clear();
    g_su = &StudioActive();
    g_sceneDirty = false;
    g_sceneName.clear(); ++g_sceneNameSerial;
    g_sceneStatus = "new scene";
    printf("[Uma] studio scene %s\n", g_sceneStatus.c_str());
}

// Studio (docs/STUDIO_PLAN.md, phase 1): F3 opens it (was F6: ExtraOptions' autopilot key) (world frozen, no HUD), C free camera on / off, P screenshot
// into <game>\Screenshots. Keys from [Studio] in the ini.
void StudioFrame() {
    static bool keysRead = false;
    if (!keysRead) {
        keysRead = true;
        const std::string ini = g_asiBase + ".ini";
        g_studio.keys.toggle = IniInt(ini, "Studio", "Key", g_studio.keys.toggle);
        g_studio.keys.camera = IniInt(ini, "Studio", "CameraKey", g_studio.keys.camera);
        g_studio.keys.shot = IniInt(ini, "Studio", "ShotKey", g_studio.keys.shot);
        g_studio.keys.panel = IniInt(ini, "Studio", "PanelKey", g_studio.keys.panel);
        g_studio.keys.fly = IniInt(ini, "Studio", "FlyKey", g_studio.keys.fly);  // 0 = none (toolbar Orbit / Fly)
        g_studio.moveSpeed = float(atof(IniString(ini, "Studio", "MoveSpeed", "4").c_str()));
        g_studio.nearClip = float(atof(IniString(ini, "Studio", "NearClip", "0.05").c_str()));
        // [Studio] FaceNames = English (default) / Game: the shape keys' names (System panel switches it too)
        g_studioUi.englishNames_ = _stricmp(IniString(ini, "Studio", "FaceNames", "English").c_str(), "Game") != 0;
    }
    game::Game* g = game::Current;
    float cam[3] = {}, at[3] = {};
    const bool haveCam = g->CameraPosition(cam);
    game::Game::PlayerMotion m;
    D3DXMATRIX feM;
    if (g->GetPlayerMotion(m)) for (int i = 0; i < 3; ++i) at[i] = m.pos[i];
    // the menu Uma, only while she is drawn (a stock car shown: an Uma car still in the list put the camera at another
    // turntable, Vasya session 32); else straight ahead of the game's camera
    else if (g->InMenus() && !g_scene.empty() && GetTickCount() - g_scene[0]->drawnAt < 300 && g->MenuUmaPlace(feM)) { at[0] = feM._41; at[1] = feM._42; at[2] = feM._43 + 1; }
    else if (float fw[3]; haveCam && g->CameraForward(fw)) for (int i = 0; i < 3; ++i) at[i] = cam[i] + fw[i] * 5;
    else if (haveCam) { at[0] = cam[0] + 1; at[1] = cam[1]; at[2] = cam[2]; }
    static bool applied = false;  // the freeze / HUD state set for (the panel's Close button acts between frames)
    // menus too (session 32): FrontEnd() is false here (true only inside her menu draw)
    g_studio.closeGuard = g_sceneDirty && g_studioUi.visible && g_studioUi.Ready();
    bool shot = !g->FrontEnd() && g_studio.Update(GameFocused(), haveCam ? cam : nullptr, at, g_studioUi.WantsKeyboard());
    if (g_studio.panelToggled) g_studioUi.visible = !g_studioUi.visible;
    shot = (shot || g_studioPanelShot) && g_studio.Open();
    g_studioPanelShot = false;
    if (shot && g_shotWait == 0 && g_lookCam >= 0 && g_studio.FreeCamera() && !g_render.on) { g_shotWait = 3; shot = false; }
    if (g_studio.Open() != applied) {
        applied = g_studio.Open();
        g->SetInputBlocked(g_studio.Open());  // the game gets no input while the studio is open, paused or not
        g->SetHudHidden(g_studio.Open());
        g_activeUma = 0; g_su = &StudioActive(); g_studioOutfit0 = -1;
        for (size_t i = 1; i < g_scene.size(); ++i) g_scene[i]->dead = true;  // added Umas leave with the studio
        if (!g_studio.Open()) StudioCur().pose.posSet = false;
        else StudioCur().pose.tpose = true;  // opens in the T-pose (Vasya)
        StudioCur().undo.Clear();
    }
    {   // menus <-> world: Uma 0's place was the other one's (the menu's coordinates near 0 0 0 in the world, Vasya
        // session 32): she is placed at her car again
        static int wasMenus = -1;
        const int nowMenus = g->InMenus() ? 1 : 0;
        // a new scene on the switch (Vasya session 32: a free-roam camera stayed in the garage, stuck on screen; the
        // places of one mean nothing in the other). Her place: at her car again
        if (wasMenus >= 0 && nowMenus != wasMenus && !g_scene.empty()) {
            NewStudioScene();
            g_scene[0]->pose.posSet = false;
        }
        wasMenus = nowMenus;
    }
    {   // System > Pause world (off by default, Vasya session 32; was always on): the game's speed while open
        // [Studio] FreezeSpeed: game speed while paused (0 = stopped: her clock and springs hold; CameraToolkit uses 0.01)
        static const float speed = float(atof(IniString(g_asiBase + ".ini", "Studio", "FreezeSpeed", "0").c_str()));
        static bool frozen = false;
        const bool want = g_studio.Open() && g_studioUi.pauseWorld;
        if (want != frozen) { frozen = want; g->SetWorldFrozen(want, speed); }
    }
    {   // the camera's heading on the ground: the free camera's, else from the game's camera to her
        float e[3], a[3];
        if (g_studio.FreeCamera()) g_studio.Camera(e, a);
        else for (int i = 0; i < 3; ++i) { e[i] = cam[i]; a[i] = at[i]; }
        const float fx = a[0] - e[0], fy = a[1] - e[1], l = std::sqrt(fx * fx + fy * fy);
        if (l > 1e-4f && (g_studio.FreeCamera() || haveCam)) { g_studioCamFwd[0] = fx / l; g_studioCamFwd[1] = fy / l; }
    }
    if (g_lookCam >= int(g_cams.size()) || !g_studio.Open()) g_lookCam = -1;
    {   // studio lights -> the toon shader (the first key, the first rim; directions toward the light)
        g_lighting = render::StudioLighting();
        g_lighting.ambient = g_ambient;
        for (const auto& li : g_lights) {
            bool& on = li.kind ? g_lighting.rim : g_lighting.key;
            if (on) continue;
            on = true;
            float* dir = li.kind ? g_lighting.rimDir : g_lighting.keyDir;
            float* col = li.kind ? g_lighting.rimColor : g_lighting.keyColor;
            for (int k = 0; k < 3; ++k) { dir[k] = -li.rot[k]; col[k] = li.color[k] * li.strength; }
        }
        render::SetStudioLighting(g_studio.Open() && !g_lights.empty() ? &g_lighting : nullptr);
    }
    {   // the studio car (session 33): the player's stock car takes the studio's pose (world only; an Uma car has no
        // model). Closed / menus / an Uma: the game has it back where it was taken
        game::Game::StudioCarData info;
        if (g_carHold > 0) { --g_carHold; g_car.placed = false; }  // a world step with the car given back: it is home
        const bool have = g_studio.Open() && g_carHold == 0 && g->StudioCarInfo(info);  // menus too (session 34: the garage's car)
        if (!g_studio.Open()) g_car.placed = false;  // the next opening takes it where it is then
        g_car.present = have;
        if (have) {
            g_car.type = info.type; g_car.ground = info.ground;
            memcpy(g_car.wheel, info.wheel, sizeof g_car.wheel);
            if (!g_car.placed) {
                memcpy(g_car.pos, info.now.pos, 12); memcpy(g_car.rot, info.now.rot, 36);
                g_car.steer = 0; g_car.spin = info.now.spin; memset(g_car.susp, 0, sizeof g_car.susp);
                g_car.placed = true;
                for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) g_car.applied[gr] = studio::PackCarGroup(g_car, gr);
            }
            // auto roll (Rigacar's bake, live): the wheels turn by the distance the car moved along its forward / the
            // wheel radius; a jump (> 5 m: a scene load, a reset) does not count. Forward = the roll angle going up (checked in game)
            if (g_car.haveLast && g_car.autoRoll) {
                float d = 0, dd = 0, r = 0;
                for (int k = 0; k < 3; ++k) { const float m = g_car.pos[k] - g_car.lastPos[k]; d += m * g_car.rot[k]; dd += m * m; }
                for (int w = 0; w < 4; ++w) r += g_car.wheel[w][3] * 0.25f;
                if (dd < 25 && r > 0.05f) g_car.rolled += d / r * 57.29578f;  // (Vasya: was reversed)
            }
            memcpy(g_car.lastPos, g_car.pos, 12); g_car.haveLast = true;
            game::Game::StudioCarPose p;
            studio::CarBodyPose(g_car, p.pos, p.rot, p.susp);
            p.steer = g_car.steer; p.spin = g_car.spin + (g_car.autoRoll ? g_car.rolled : 0);
            memcpy(p.slide, g_car.slide, sizeof p.slide);
            g->StudioCarSet(&p);
        } else g->StudioCarSet(nullptr);
    }
    {   // cars added by model (session 34): loaded while the studio is open in the world, unloaded when it closes
        const bool world = g_studio.Open();  // the world or the menus (session 34: menu cars there)
        // the list again every 3 s (session 35: the player's cars change - bought, customized, another profile)
        static DWORD modelsAt = 0;
        if (world && (g_carModels.empty() || GetTickCount() - modelsAt > 3000)) { modelsAt = GetTickCount(); g->StudioCarModels(g_carModels); }
        for (auto& c : g_addedCars) {
            if (!world) {
                if (c.handle) g->StudioCarRemove(c.handle);
                c.handle = 0; c.present = false; c.failed = false;
                continue;
            }
            if (!c.handle && !c.failed) { c.handle = g->StudioCarAdd(c.model.c_str()); c.failed = c.handle == 0; }
            if (!c.handle) continue;
            game::Game::StudioCarData info; bool failed = false;
            c.present = g->StudioCarInfoOf(c.handle, info, &failed);
            c.failed = failed;
            if (!c.present) continue;
            c.type = info.type; c.ground = info.ground;
            memcpy(c.wheel, info.wheel, sizeof c.wheel);
            if (c.haveLast && c.autoRoll) {  // auto roll, as the player's car
                float d = 0, dd = 0, r = 0;
                for (int k = 0; k < 3; ++k) { const float m = c.pos[k] - c.lastPos[k]; d += m * c.rot[k]; dd += m * m; }
                for (int w = 0; w < 4; ++w) r += c.wheel[w][3] * 0.25f;
                if (dd < 25 && r > 0.05f) c.rolled += d / r * 57.29578f;
            }
            memcpy(c.lastPos, c.pos, 12); c.haveLast = true;
            game::Game::StudioCarPose p;
            studio::CarBodyPose(c, p.pos, p.rot, p.susp);
            p.steer = c.steer; p.spin = c.spin + (c.autoRoll ? c.rolled : 0);
            memcpy(p.slide, c.slide, sizeof p.slide);
            g->StudioCarSetOf(c.handle, p);
        }
    }
    if (g_studio.FreeCamera()) {
        float e[3], a[3];
        g_studio.Camera(e, a);
        // Auto near clip: the game's 0.5 m, lowered to half the distance to the nearest Uma's body (root - head
        // line, 0.35 m round) when the camera is closer, so depth precision and the fog stay the game's elsewhere
        const float nearClip = StudioNearFor(e);
        g_nearNow = nearClip > 0 ? nearClip : 0.5f;
        if (g_lookCam >= 0) {  // Blender's camera to view: the view moves the camera, its roll and FOV are its own
            studio::RenderCam& rc = g_cams[g_lookCam];
            float ey[3], yaw, pitch;
            g_studio.GetView(ey, yaw, pitch);
            // only when the view moved: rewriting it every frame (roll read back and set again) changed its floats a
            // little each time - an undo step and a new streaming point every frame, 60 -> 4 fps while looking
            // through (Vasya's studio lag, session 39)
            float cy, cp;
            studio::CamYawPitch(rc, cy, cp);
            // radians; the view's yaw may have gone round (CamYawPitch gives -pi..pi): the wrapped difference
            bool moved = std::fabs(std::remainder(cy - yaw, 6.2831853f)) > 1e-4f || std::fabs(cp - pitch) > 1e-4f;
            for (int k = 0; k < 3; ++k) moved |= std::fabs(rc.eye[k] - ey[k]) > 1e-4f;
            if (moved) {
                const float roll = studio::CamRoll(rc);
                for (int k = 0; k < 3; ++k) rc.eye[k] = ey[k];
                studio::CamSet(rc, yaw, pitch, roll);
            }
            // Blender's camera view: the view is wider so the shot is a frame inside it (the passepartout round
            // it, StudioUi CameraFrame); renders use the camera's own FOV
            float fov = rc.fov;
            const float fs = std::min(1.0f, std::max(0.2f, g_studioUi.frameSize));
            if (fs < 1 && !g_render.on && g_shotWait == 0) fov = 2 * std::atan(std::tan(rc.fov * 0.5f * 0.0174533f) / fs) * 57.2957795f;
            g->SetStudioCamera(e, a, rc.rot + 6, std::min(fov, 170.0f), nearClip);
        } else {
            // the viewport's own field of view (Vasya session 32: the menus' ~32 deg is too narrow to work in);
            // [Studio] ViewFov, 0 = the game camera's as it was when the studio camera came on
            static const float viewFov = float(atof(IniString(g_asiBase + ".ini", "Studio", "ViewFov", "50").c_str()));
            g->SetStudioCamera(e, a, nullptr, viewFov, nearClip);
        }
        g->SetStreamingPoint(e);  // the map streams in around the studio camera, not her car
    } else { g->SetStudioCamera(nullptr, nullptr); g->SetStreamingPoint(nullptr); }
    if (!g_sceneSavePending.empty() && g_studio.Open()) { SaveStudioScene(g_sceneSavePending); g_autosaveDue = false; }
    {   // debug: Scripts\NFSUma.studiotest = a scene name. Once the world runs: opens the studio, loads that scene, then
        // logs Uma 0 once a second while the file exists (placed, absent, last drawn, place) - the scene-in-another-
        // place bug (Vasya session 39: spawned at the airport, scene elsewhere: wrong place, picking and gizmo broken)
        static int stage = 0;  // 0 waiting, 1 opened, 2 loaded
        static DWORD lastLog = 0, since = 0;
        const DWORD now = GetTickCount();
        if (now - lastLog >= 1000 && !g->InMenus()) {
            lastLog = now;
            std::string name;
            if (FILE* f = fopen((g_asiBase + ".studiotest").c_str(), "r")) {
                char b[128] = {};
                fread(b, 1, sizeof b - 1, f);
                fclose(f);
                name = b;
                while (!name.empty() && (name.back() == '\n' || name.back() == '\r' || name.back() == ' ')) name.pop_back();
            }
            // "<scene> view": the normal view put at camera 1's spot instead of looking through it (is the lag the place?)
            bool viewOnly = false;
            if (name.size() > 5 && name.compare(name.size() - 5, 5, " view") == 0) { viewOnly = true; name.resize(name.size() - 5); }
            if (name.empty()) stage = 0;
            else if (stage == 0) { g_studio.ForceOpen(); stage = 1; since = now; printf("[Uma] studiotest: studio opened\n"); }
            else if (stage == 1 && g_studio.Open() && now - since >= 2000) { LoadStudioScene(name); stage = 2; since = now; }
            else if (stage == 2 && now - since >= 3000 && !g_cams.empty()) {
                if (viewOnly) {
                    float y, p; studio::CamYawPitch(g_cams[0], y, p);
                    g_studio.SetView(g_cams[0].eye, y, p);
                    printf("[Uma] studiotest: view at %s's spot (not looking through)\n", g_cams[0].name.c_str());
                } else { SetLookCam(0); printf("[Uma] studiotest: looking through %s\n", g_cams[0].name.c_str()); }
                stage = 3;
            }
            if (stage == 3 && g_studioHaveView) {  // the picking view (her draw's) against the camera looked through
                D3DXMATRIX inv(g_studioInv);
                auto ray = [&](float nx, float ny, D3DXVECTOR3& d) {
                    D3DXVECTOR3 a, b;
                    D3DXVec3TransformCoord(&a, &D3DXVECTOR3(nx, ny, 0), &inv);
                    D3DXVec3TransformCoord(&b, &D3DXVECTOR3(nx, ny, 1), &inv);
                    d = b - a; D3DXVec3Normalize(&d, &d);
                };
                D3DXVECTOR3 c, l, r, t, bo;
                ray(0, 0, c); ray(-1, 0, l); ray(1, 0, r); ray(0, 1, t); ray(0, -1, bo);
                float e[3], at[3];
                g_studio.Camera(e, at);
                D3DXVECTOR3 want(at[0] - e[0], at[1] - e[1], at[2] - e[2]); D3DXVec3Normalize(&want, &want);
                printf("[Uma] studiotest: pick view dir %.3f %.3f %.3f, studio camera dir %.3f %.3f %.3f (off %.2f deg); "
                       "pick FOV h %.1f v %.1f, game FOV %.1f, camera FOV %.1f, port %.0fx%.0f\n",
                       c.x, c.y, c.z, want.x, want.y, want.z, std::acos(std::min(1.0f, D3DXVec3Dot(&c, &want))) * 57.2958f,
                       std::acos(D3DXVec3Dot(&l, &r)) * 57.2958f, std::acos(D3DXVec3Dot(&t, &bo)) * 57.2958f,
                       g->CameraFov(), g_cams[0].fov, g_studioPort[2], g_studioPort[3]);
            }
            if (!name.empty() && !g_scene.empty()) {
                const StudioUma& u = *g_scene[0];
                printf("[Uma] studiotest: Uma0 posSet %d pos %.1f %.1f %.1f drawn %lu ms ago, undo steps %zu, status \"%s\"\n",
                       u.pose.posSet ? 1 : 0, u.pose.pos[0], u.pose.pos[1], u.pose.pos[2], now - u.drawnAt,
                       g_undoJournal.size(), g_sceneStatus.c_str());
            }
        }
    }
    {   // autosave (session 36, Vasya: a game crash lost the scene): [Studio] AutosaveMinutes (0 = off) after the first
        // change since the last save / autosave, as the scene "Autosave"; not mid-render, mid-picture or while dragging
        static const int mins = IniInt(g_asiBase + ".ini", "Studio", "AutosaveMinutes", 2);
        static DWORD dueSince = 0;
        if (!g_autosaveDue) dueSince = 0;
        else if (!dueSince) dueSince = GetTickCount();
        if (mins > 0 && g_autosaveDue && g_studio.Open() && !g_render.on && !g_export.on && g_shotWait == 0 &&
            !g_studioUi.Busy() && GetTickCount() - dueSince >= DWORD(mins) * 60000) {
            SaveStudioScene("Autosave", true);
            g_autosaveDue = false;
            // the wait starts over: without this a change later in this same frame kept the old start, so every
            // following change autosaved at once (875 autosaves + screenshots in one session = the studio lag, Vasya
            // session 39; it stopped while a menu was open, as the studio counts as busy then)
            dueSince = 0;
        }
    }
    RenderCapture();  // a render's frame: before the panel (no UI in it)
    g_sceneSavePending.clear();
    if (g_shotWait > 0 && (!g_studio.Open() || g_lookCam < 0)) g_shotWait = 0;  // closed / stopped looking meanwhile
    else if (g_shotWait > 0 && --g_shotWait == 0) shot = true;
    if (shot) {
        std::string dir = g_asiBase;
        for (int k = 0; k < 2; ++k) { const size_t cut = dir.find_last_of("\\/"); if (cut != std::string::npos) dir.resize(cut); }
        g_studioShot = studio::SaveScreenshot(g->Device(), dir + "\\Screenshots");
        g_shotPath = g_studioShot.empty() ? "FAILED (see NFSUma.log)" : g_studioShot; g_shotAt = GetTickCount();
        const size_t cut = g_studioShot.find_last_of('\\');
        if (cut != std::string::npos) g_studioShot.erase(0, cut + 1);
    }
    if (g_shotWait == 0 && g_shotBackTo != -2) { SetLookCam(g_shotBackTo); g_shotBackTo = -2; }
}

// Studio panel (phase 2), drawn last (after the subtitles; the screenshot was taken before both)
void StudioPanel() {
    game::Game* g = game::Current;
    if (!g_studio.Open() || g->FrontEnd() || !g_studioUi.visible) { g_studioUi.Idle(); g_studioAudio.Stop(); g_tl.playing = false; return; }
    if (!g_studioUi.Ready()) {
        if (!GameFocused()) return;
        if (g_studioUi.panelFile.empty()) g_studioUi.panelFile = g_asiBase + ".panels.ini";  // Scripts/NFSUma.panels.ini
        if (!g_studioUi.Init(g->Device(), GetForegroundWindow())) return;
    }
    g_su = &StudioActive();  // the panels edit the active Uma
    studio::PanelData d;
    d.activeUma = g_activeUma;
    for (size_t i = 0; i < g_scene.size(); ++i) {
        StudioUma& u = *g_scene[i];
        studio::PanelData::SceneUma s;
        // Uma 0 follows the player's / menu car: on a stock car she is not drawn, and her last frame's bones, focus
        // and gizmo were left over (Vasya, session 32: ghost entries, an orbit around nothing)
        // Only a stock car makes her absent. "Not drawn for 300 ms" alone was taken for that, and a heavy frame
        // (loading a scene: its file, the added Umas' models) is longer: her place was cleared, she went back to her
        // car (Vasya at the airport, the scene 2 km away) while her IK targets stayed in the scene's place - drawn
        // there, picked and moved at the car, selection and gizmo dropped each time (session 39)
        // A gap in her drawing on an Uma car keeps her as she is (selection, gizmo); never drawn yet (her model still
        // loading) shows "no Uma" without clearing anything.
        // menus or world as the menus <-> world switch above tells them (FrontEnd() is also true while this panel is
        // drawn in the world: taken for "menus" it made her absent every frame, session 39)
        const bool umaCar = g->InMenus() ? g->FrontEndSlot() >= 0 : g->PlayerIsCarSlot();
        if (i == 0 && (!umaCar || (u.drawnAt == 0 && !u.model))) {
            s.absent = true; s.name = "no Uma";
            if (!umaCar) {
                u.haveFocus = false; u.haveRoot = false; u.dots.clear(); u.gizmo.on = false; u.selBones.clear();
                u.pose.posSet = false;  // back on an Uma car: placed at that car again, not where the last one was
            }
            d.sceneUmas.push_back(s);
            continue;
        }
        s.name = u.slot >= 0 && u.slot < int(g_slotDisplay.size()) && !g_slotDisplay[u.slot].empty() ? g_slotDisplay[u.slot]
               : u.outfit >= 0 ? g_outfitFolders[u.outfit] : u.uma;
        s.loading = i > 0 && !u.model;
        s.id = u.id;
        s.haveRoot = u.haveRoot; memcpy(s.root, u.root, sizeof s.root); memcpy(s.head, u.head, sizeof s.head); s.limbs = u.limbs;
        s.pose = &g_scene[i]->pose;
        d.sceneUmas.push_back(s);
    }
    {
        static std::vector<std::pair<std::string, int>> addList;  // Umas by name (the outfit is picked in her panel)
        if (addList.empty()) {
            for (size_t s = 0; s < g_slotOutfits.size(); ++s) {
                if (g_slotOutfits[s].count <= 0) continue;
                std::string n = s < g_slotDisplay.size() && !g_slotDisplay[s].empty() ? g_slotDisplay[s]
                              : s < g_slotNames.size() ? g_slotNames[s] : "?";
                addList.push_back({n, int(s)});
            }
            std::sort(addList.begin(), addList.end());
        }
        d.addList = addList;
        // (name, her first outfit's folder) in the game's order (slots as the car select lists them)
        static std::vector<std::pair<std::string, std::string>> switchList;
        if (switchList.empty())
            for (size_t sl = 0; sl < g_slotOutfits.size(); ++sl) {
                if (g_slotOutfits[sl].count <= 0) continue;
                std::string n = sl < g_slotDisplay.size() && !g_slotDisplay[sl].empty() ? g_slotDisplay[sl]
                              : sl < g_slotNames.size() ? g_slotNames[sl] : "?";
                switchList.push_back({n, g_outfitFolders[g_slotOutfits[sl].first]});
            }
        d.switchList = switchList;
        const StudioUma& act = StudioActive();
        if (act.slot >= 0 && act.slot < int(g_slotOutfits.size())) {
            for (int k = 0; k < g_slotOutfits[act.slot].count; ++k) {
                const int o = g_slotOutfits[act.slot].first + k;
                const std::string& f = g_outfitFolders[o];
                d.outfits.push_back({o < int(g_outfitNames.size()) && !g_outfitNames[o].empty() ? g_outfitNames[o]
                                     : f.empty() ? std::string("default") : f.substr(f.find_last_of('\\') + 1), o});
            }
            d.outfit = act.outfit;
        }
    }
    {
        PROCESS_MEMORY_COUNTERS_EX pm{}; pm.cb = sizeof pm;
        if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm))
            d.memMB = float(pm.PrivateUsage) / (1024.0f * 1024.0f);
    }
    if (g_sceneListDirty) ListStudioScenes(g->Device());
    for (const auto& e : g_sceneList) d.scenes.push_back({e.name, e.thumb});
    d.sceneStatus = g_sceneStatus;
    d.sceneName = g_sceneName; d.sceneNameSerial = g_sceneNameSerial;
    d.cams = &g_cams; d.lookCam = g_lookCam;
    d.lights = &g_lights; d.ambient = &g_ambient; d.cars = StudioCars(); d.carModels = g_carModels; d.carRoom = g->StudioCarRoom(); d.carsAdded = int(g_addedCars.size());
    // the preview: the pinned camera's (Vasya), else the selected one's
    const int prevCam = g_studioUi.pinCam >= 0 && g_studioUi.pinCam < int(g_cams.size()) && g_studioUi.pinCam != g_lookCam ? g_studioUi.pinCam : g_studioUi.SelectedCamIndex();
    if (prevCam >= 0 && prevCam < int(g_cams.size()) && prevCam != g_lookCam) {
        const studio::RenderCam& rc = g_cams[prevCam];
        const float at[3] = {rc.eye[0] + rc.rot[0], rc.eye[1] + rc.rot[1], rc.eye[2] + rc.rot[2]};
        const float pn = StudioNearFor(rc.eye);
        d.camPreview = g->CameraPreview(rc.eye, at, rc.rot + 6, rc.fov, pn > 0 ? pn : 0.5f);  // its own near clip
    }
    d.uma = StudioCur().uma;
    d.clips = &StudioCur().clips;
    d.faces = &StudioCur().faces;
    d.clipLength = StudioCur().pose.clipOn ? StudioCur().clipLen : 0;
    d.freeCamera = g_studio.FreeCamera();
    d.lastShot = g_studioShot;
    d.shotToast = g_shotPath; d.shotToastAge = g_shotPath.empty() ? 99 : (GetTickCount() - g_shotAt) / 1000.0f;
    d.shooting = g_shotWait > 0;
    d.moveSpeed = &g_studio.moveSpeed;
    d.nearClip = &g_studio.nearClip;
    d.nearAuto = &g_studio.nearAuto;
    d.nearNow = g_nearNow;
    d.timeline = &g_tl;
    d.renderStatus = g_renderStatus; d.rendering = g_render.on;
    {   // camera video overlays (UmaStudio\video): files listed every 2 s; a decoder per file in use, asked for the
        // frame only for the cameras on show (looked through, selected / its preview, the timeline's strip)
        static std::vector<std::string> files; static DWORD listed = 0;
        const std::string dir = StudioClipDir().substr(0, StudioClipDir().find_last_of('\\')) + "\\video";
        {
            std::lock_guard<std::mutex> l(g_videoPickM);
            if (!g_videoPicked.empty()) {
                if (g_videoPickCam >= 0 && g_videoPickCam < int(g_cams.size())) { g_cams[g_videoPickCam].video.file = g_videoPicked; g_cams[g_videoPickCam].video.on = true; }
                g_videoPicked.clear(); listed = 0;
            }
        }
        if (GetTickCount() - listed > 2000) { listed = GetTickCount(); CreateDirectoryA(dir.c_str(), nullptr); files = audio::ListVideo(dir); }
        d.videoFiles = files;
        std::set<std::string> used;
        d.camVideo.assign(g_cams.size(), studio::PanelData::CamVideoInfo());
        const int sel = g_studioUi.SelectedCamIndex();
        for (int i = 0; i < int(g_cams.size()); ++i) {
            const studio::CamVideo& v = g_cams[i].video;
            if (v.file.empty()) continue;
            const std::string path = dir + "\\" + v.file;
            used.insert(path);
            auto& clip = g_videos[path];
            if (!clip) clip.reset(new audio::VideoClip(path));
            studio::PanelData::CamVideoInfo& in = d.camVideo[i];
            in.status = clip->Error();
            if (!clip->Ready()) { if (in.status.empty()) in.status = "loading..."; continue; }
            in.length = clip->Length(); in.fps = clip->Fps(); in.w = clip->Width(); in.h = clip->Height();
            if (!v.on || (i != g_lookCam && i != sel && i != g_studioUi.pinCam)) continue;
            const float vt = g_studioUi.cueCam == i ? g_studioUi.cueTime : studio::CamVideoTime(v, g_tl.time, g_tl.fps, in.fps);
            if (vt < 0 || vt > in.length) continue;  // before its start / after its end: nothing shown
            clip->Want(vt);
            in.tex = clip->Texture(g->Device());
            in.shown = clip->ShownTime();
        }
        for (auto it = g_videos.begin(); it != g_videos.end();) it = used.count(it->first) ? std::next(it) : g_videos.erase(it);
    }
    {   // the audio track: files listed every 2 s, the picked one loaded (UmaStudio\audio)
        static std::vector<std::string> files; static DWORD listed = 0;
        const std::string dir = StudioClipDir().substr(0, StudioClipDir().find_last_of('\\')) + "\\audio";
        {
            std::lock_guard<std::mutex> l(g_audioPickM);
            if (!g_audioPicked.empty()) { g_tl.audio = g_audioPicked; g_audioPicked.clear(); listed = 0; }
        }
        if (g_audioRelist || GetTickCount() - listed > 2000) { g_audioRelist = false; listed = GetTickCount(); CreateDirectoryA(dir.c_str(), nullptr); files = audio::ListAudio(dir); }
        d.audioFiles = files;
        g_studioAudio.Load(g_tl.audio.empty() ? std::string() : dir + "\\" + g_tl.audio);
        d.audioPeaks = &g_studioAudio.Peaks(); d.audioPeakRate = audio::Track::kPeakRate; d.audioLength = g_studioAudio.Length();
        d.audioStatus = g_studioAudio.Loading() ? "loading..." : g_studioAudio.Error();
    }
    {   // the active Uma's keyed pose here: the panels colour animated fields (Blender)
        static studio::UndoState eval;
        const StudioUma& au = StudioCur();
        const float t = TimelineShown();  // as AnimStep poses
        static std::set<std::string> keyed, keyedHere;
        const studio::UndoState live = studio::UndoState::Of(au.pose, au.fk);
        if (g_studioUi.Animating() && !au.anim.Empty() && au.anim.Evaluate(t, eval, nullptr, &live)) {
            d.animEval = &eval;
            d.animKeyHere = au.anim.Find(t, g_tl.fps) >= 0;
            keyed = au.anim.Keyed(); keyedHere = au.anim.KeyedAt(t, g_tl.fps);
            d.animKeyed = &keyed; d.animKeyedHere = &keyedHere;
        }
    }
    d.exportStatus = g_exportStatus;
    d.exporting = g_export.on;
    for (auto& u : g_scene) d.tracks.push_back(&u->anim);
    d.tailSwayIni = g_cfg.tailSway;
    d.sceneDirty = g_sceneDirty;
    d.askClose = g_studio.closeAsked; g_studio.closeAsked = false;
    static bool slotsRead = false;
    const std::string slotFile = g_asiBase + ".studio.ini";  // Scripts\NFSUma.studio.ini
    if (!slotsRead) { slotsRead = true; g_studio.LoadSlots(slotFile); }
    for (int i = 0; i < 10; ++i) if (g_studio.slots[i].used) d.slotsUsed |= 1u << i;
    static bool posesListed = false;
    if (!posesListed) { posesListed = true; ListStudioPoses(); }
    d.fk = &StudioCur().fk;
    static_assert(sizeof(game::RenderMode) == sizeof(int), "RenderMode as int");
    d.renderMode = reinterpret_cast<int*>(&g_mode);
    d.dots = &StudioCur().dots;
    d.gizmo = StudioCur().gizmo;
    d.selBones = StudioCur().selBones;
    d.poseFiles = &g_studioPoses;
    d.faceIds = StudioCur().faceIds;
    d.pupils = StudioCur().pupils;
    d.haveView = g_studioHaveView;
    // no Uma drawn (the player's stock car, session 33): the view straight from the game, so the car, cameras and lights
    // still get their outline, picking and gizmo (her draw is where the view was taken before)
    if (g_scene.empty() || GetTickCount() - g_scene[0]->drawnAt > 300) {
        D3DXMATRIX vp, inv; D3DVIEWPORT9 port;
        if (game::Current->ViewProjection(vp, port) && D3DXMatrixInverse(&inv, nullptr, &vp)) {
            memcpy(g_studioVp, &vp, sizeof g_studioVp); memcpy(g_studioInv, &inv, sizeof g_studioInv);
            g_studioPort[0] = float(port.X); g_studioPort[1] = float(port.Y);
            g_studioPort[2] = float(port.Width); g_studioPort[3] = float(port.Height);
            d.haveView = true;
        }
    }
    if (d.haveView) {
        memcpy(d.vp, g_studioVp, sizeof d.vp); memcpy(d.inv, g_studioInv, sizeof d.inv);
        memcpy(d.port, g_studioPort, sizeof d.port);
        memcpy(d.headPos, StudioCur().head, sizeof d.headPos); memcpy(d.headFwd, StudioCur().headFwd, sizeof d.headFwd);
    }
    d.haveRoot = StudioCur().haveRoot; memcpy(d.rootPos, StudioCur().root, sizeof d.rootPos);
    for (int f = 0; f < 2; ++f) {
        d.haveFoot[f] = StudioCur().haveFoot[f];
        memcpy(d.footAx[f], StudioCur().footAx[f], sizeof d.footAx[f]); memcpy(d.footSole[f], StudioCur().footSole[f], sizeof d.footSole[f]);
        d.haveHand[f] = StudioCur().haveHand[f];
        memcpy(d.haveFinger[f], StudioCur().haveFinger[f], sizeof d.haveFinger[f]);
        memcpy(d.fingerBase[f], StudioCur().fingerBase[f], sizeof d.fingerBase[f]); memcpy(d.fingerTip[f], StudioCur().fingerTip[f], sizeof d.fingerTip[f]);
        memcpy(d.handAx[f], StudioCur().handAx[f], sizeof d.handAx[f]); memcpy(d.handAt[f], StudioCur().handAt[f], sizeof d.handAt[f]);
        memcpy(d.handHalf[f], StudioCur().handHalf[f], sizeof d.handHalf[f]);
    }
    d.fly = g_studio.fly;
    d.undoSteps = g_undoJournal.size(); d.redoSteps = g_redoJournal.size();
    d.camFwd[0] = g_studioCamFwd[0]; d.camFwd[1] = g_studioCamFwd[1];
    // Blender's selected-object outline around her (before the panel, so the panel stays on top)
    if (StudioCur().outBatches && g_studioUi.UmaSelected() && d.haveView)
        render::DrawSelectionOutline(g->Device(), StudioCur().outBatches->data(), int(StudioCur().outBatches->size()), StudioCur().outAt, g_studioVp);
    StudioCur().outBatches = nullptr;
    {   // the studio car's outline (session 33): its parts as the game drew them, livelink's stencil outline
        const int ac = g_studioUi.ActiveCar();  // the active car: the player's (0) or an added one (session 34)
        const studio::StudioCar* oc = ac == 0 ? &g_car : ac - 1 < int(g_addedCars.size()) ? &g_addedCars[ac - 1] : nullptr;
        const bool want = oc && oc->present && g_studioUi.CarInSelection();
        g->SetStudioCarOutlineTarget(oc && ac > 0 ? oc->handle : 0);
        g->SetStudioCarOutline(want);
        static std::vector<game::DrawBatch> cb; static std::vector<D3DXMATRIX> cw;
        if (want && d.haveView && g->StudioCarParts(cb, cw))
            render::DrawSelectionOutline(g->Device(), cb.data(), int(cb.size()), cw.data(), g_studioVp,
                                         g_studioUi.CarSelected() ? 0xFFFFAA40 : 0xFFF15800);
    }
    // her place before the panel's edits: a hand move (gizmo, Move Controller, fields) carries her IK / pole / hips
    // targets with her (Vasya: with IK on she could not be moved - the world targets pinned her; Blender: the
    // controls are parented to the rig). Animation carries them in AnimTrack::Evaluate already
    // (every scene Uma: several selected move together)
    std::vector<std::pair<StudioUma*, studio::PoseSettings>> placesBefore;
    for (auto& up : g_scene) {
        const studio::PoseSettings& p = up->pose;
        studio::PoseSettings pb;
        memcpy(pb.pos, p.pos, sizeof p.pos); memcpy(pb.rot, p.rot, sizeof p.rot); pb.yaw = p.yaw;
        pb.posSet = p.posSet;
        placesBefore.push_back({up.get(), pb});
    }
    studio::PanelActions a = g_studioUi.Frame(g->Device(), StudioCur().pose, d);
    for (auto& [u, pb] : placesBefore) {
        bool alive = false;
        for (auto& up : g_scene) alive |= up.get() == u;
        if (alive && pb.posSet && u->pose.posSet) studio::CarryTargets(u->pose, pb, u->pose);
    }
    if (a.selectUma >= 0 && a.selectUma < int(g_scene.size()) && (a.selectUma == 0 || g_scene[a.selectUma]->model)) {
        g_activeUma = a.selectUma; g_su = &StudioActive();
        printf("[Uma] studio: active Uma %d\n", g_activeUma);
    }
    if (a.addUma >= 0) AddStudioUma(a.addUma);
    if (a.addCam) {  // a render camera where the view is (its FOV: the game camera's now)
        studio::RenderCam rc;
        rc.name = "Camera " + std::to_string(g_cams.size() + 1);
        float yaw, pitch;
        g_studio.GetView(rc.eye, yaw, pitch);
        studio::CamSet(rc, yaw, pitch, 0);
        const float fov = g->CameraFov();
        if (fov > 5 && fov < 150) rc.fov = fov;
        g_cams.push_back(rc);
        printf("[Uma] studio: %s added (FOV %.0f)\n", rc.name.c_str(), rc.fov);
    }
    if (a.addLight >= 0) {  // 2 m in front of the view; a key shines the way the view looks, a rim back at it
        studio::StudioLight li;
        li.kind = a.addLight;
        int n = 1;
        for (const auto& o : g_lights) n += o.kind == li.kind;
        li.name = std::string(li.kind ? "Rim light " : "Key light ") + std::to_string(n);
        float eye[3], yaw, pitch;
        g_studio.GetView(eye, yaw, pitch);
        studio::RenderCam frame;
        studio::CamSet(frame, li.kind ? yaw + 3.14159265f : yaw, li.kind ? 0.3f : pitch - 0.5f, 0);
        memcpy(li.rot, frame.rot, sizeof li.rot);
        const float f[3] = {std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), std::sin(pitch)};
        for (int k = 0; k < 3; ++k) li.pos[k] = eye[k] + f[k] * (li.kind ? 4.0f : 1.0f) + (k == 2 ? 1.0f : 0.0f);
        if (li.kind) { li.color[0] = 0.75f; li.color[1] = 0.85f; li.color[2] = 1.0f; }
        g_lights.push_back(li);
        printf("[Uma] studio: %s added\n", li.name.c_str());
    }
    if (a.resetCar) { g_carHold = 3; g->StudioCarSet(nullptr); }
    if (!a.addCar.empty()) {  // Add > Car (session 34): the model on the road 8 m in front of the view, facing away
        studio::StudioCar c;
        c.model = a.addCar; c.type = a.addCar;
        c.name = "Car " + std::to_string(++g_addedCarNo + 1);
        float eye[3], yaw, pitch;
        g_studio.GetView(eye, yaw, pitch);
        c.pos[0] = eye[0] + std::cos(yaw) * 8; c.pos[1] = eye[1] + std::sin(yaw) * 8; c.pos[2] = eye[2] - 1.5f;
        float z;
        if (g->GroundAt(c.pos[0], c.pos[1], eye[2] + 2, z)) c.pos[2] = z;
        const float f[3] = {std::cos(yaw), std::sin(yaw), 0};
        c.rot[0] = f[0]; c.rot[1] = f[1]; c.rot[2] = 0; c.rot[3] = -f[1]; c.rot[4] = f[0]; c.rot[5] = 0; c.rot[6] = 0; c.rot[7] = 0; c.rot[8] = 1;
        c.placed = true;
        for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) c.applied[gr] = studio::PackCarGroup(c, gr);
        g_addedCars.push_back(c);
        printf("[Uma] studio: %s added (%s)\n", c.name.c_str(), c.model.c_str());
    }
    if (!a.deleteCars.empty()) {  // index in StudioCars(): 1.. = added
        std::vector<int> del = a.deleteCars;
        std::sort(del.rbegin(), del.rend());
        for (int i : del) {
            const int k = i - 1;
            if (k < 0 || k >= int(g_addedCars.size())) continue;
            if (g_addedCars[k].handle) g->StudioCarRemove(g_addedCars[k].handle);
            printf("[Uma] studio: %s deleted\n", g_addedCars[k].name.c_str());
            g_addedCars.erase(g_addedCars.begin() + k);
        }
    }
    {   // deletes: the panels' buttons (one) and Del (the selection), highest index first
        std::vector<int> lights = a.deleteLights, cams = a.deleteCams;
        if (a.deleteLight >= 0) lights.push_back(a.deleteLight);
        if (a.deleteCam >= 0) cams.push_back(a.deleteCam);
        for (auto* v : {&lights, &cams}) { std::sort(v->rbegin(), v->rend()); v->erase(std::unique(v->begin(), v->end()), v->end()); }
        for (int l : lights) if (l >= 0 && l < int(g_lights.size())) g_lights.erase(g_lights.begin() + l);
        for (int c : cams) {
            if (c < 0 || c >= int(g_cams.size())) continue;
            if (g_studioUi.pinCam == c) g_studioUi.pinCam = -1;
            else if (g_studioUi.pinCam > c) --g_studioUi.pinCam;
            if (g_lookCam == c) g_lookCam = -1;
            else if (g_lookCam > c) --g_lookCam;
            for (auto& mk : g_tl.markers)  // camera switch markers keep pointing at their camera
                if (mk.cam == c) mk.cam = -1; else if (mk.cam > c) --mk.cam;
            g_cams.erase(g_cams.begin() + c);
        }
    }
    if (a.lookCam >= -1) SetLookCam(a.lookCam);
    if (!a.saveScene.empty()) g_sceneSavePending = a.saveScene;  // next frame, before the panel (clean thumbnail)
    if (!a.loadScene.empty()) LoadStudioScene(a.loadScene);
    if (a.newScene) NewStudioScene();
    if (!a.deleteScene.empty()) {
        const std::string base = StudioSceneDir() + "\\" + a.deleteScene;
        DeleteFileA((base + ".umascene").c_str()); DeleteFileA((base + ".png").c_str());
        g_sceneStatus = "deleted " + a.deleteScene;
        g_sceneListDirty = true;
    }
    if (a.changeOutfit >= 0 && g_activeUma == 0) { g_studioOutfit0 = a.changeOutfit; StudioActive().listsFor = nullptr; }
    if (a.changeOutfit >= 0 && g_activeUma > 0 && LoadStudioUmaOutfit(StudioActive(), a.changeOutfit))
        printf("[Uma] studio: Uma %d outfit -> %s\n", g_activeUma, g_outfitFolders[a.changeOutfit].c_str());
    {
        std::vector<int> umas = a.deleteUmas;
        if (a.deleteUma && g_activeUma > 0) umas.push_back(g_activeUma);
        bool any = false;
        for (int u : umas) if (u > 0 && u < int(g_scene.size())) { g_scene[u]->dead = true; any = true; }
        if (any) { g_activeUma = 0; g_su = &StudioActive(); }
    }
    if (a.copyFk) StudioCur().copyFk = true;
    if (a.toggleFly) g_studio.fly = !g_studio.fly;
    if (a.snapGround) StudioCur().snap = true;
    for (int u : a.snapUmas) {  // (-1 the active one)
        const int i = u < 0 ? g_activeUma : u;
        if (i >= 0 && i < int(g_scene.size())) g_scene[i]->snap = true;
    }
    for (int u : a.slideUmas) {
        const int i = u < 0 ? g_activeUma : u;
        if (i >= 0 && i < int(g_scene.size())) { g_scene[i]->snap = true; g_scene[i]->slideSnap = true; }
    }
    if (a.bakeIk) StudioCur().bakeIk = true;
    // undo: a step back / forward puts her x / y as "already snapped", so Stay on ground does not change the restored
    // height (which would be a new step and drop the redo list); then record finished gestures
    if (a.undo || a.redo) {
        auto& from = a.undo ? g_undoJournal : g_redoJournal;
        auto& to = a.undo ? g_redoJournal : g_undoJournal;
        bool ok = false;
        while (!from.empty() && !ok) {
          const std::vector<const void*> group = std::move(from.back()); from.pop_back();
          std::vector<const void*> done;
          // Umas first, then the scene (a step of a deleted Uma is skipped: her pointer is gone)
          for (const void* who : group) {
            bool one = false;
            if (who == &g_animUndo) {
                SceneSnap s;
                one = a.undo ? g_animUndo.StepBack(s) : g_animUndo.StepForward(s);
                if (one) RestoreSceneSnap(s);
            } else
                for (auto& up : g_scene)
                    if (up.get() == who && !up->dead) {
                        StudioUma& u = *up;
                        one = a.undo ? u.undo.StepBack(u.pose, u.fk) : u.undo.StepForward(u.pose, u.fk);
                        if (one) { u.lastXY[0] = u.pose.pos[0]; u.lastXY[1] = u.pose.pos[1]; u.animKey = studio::UndoState::Of(u.pose, u.fk).Key(); }
                    }
            if (one) done.push_back(who);
          }
          ok = !done.empty();
          if (ok) to.push_back(std::move(done));
        }
        printf("[Uma] studio %s%s (%zu / %zu)\n", a.undo ? "undo" : "redo", ok ? "" : ": nothing", g_undoJournal.size(), g_redoJournal.size());
    }
    std::vector<const void*> stepGroup;  // every stack that took a step this frame: one journal entry
    for (auto& up : g_scene)  // all Umas, not only the active one (the Place panel / gizmo move every selected Uma)
        if (!up->dead && up->undo.Track(up->pose, up->fk, g_studioUi.Busy(), up->pose.posSet)) stepGroup.push_back(up.get());
    AnimStep(a);
    // (not while playing: the whole scene copied and compared every frame cost playback time; what changed meanwhile is
    // seen when it stops)
    if (g_tl.playing && g_studioUi.Animating()) {
        if (!stepGroup.empty()) { g_undoJournal.push_back(std::move(stepGroup)); g_redoJournal.clear(); g_sceneDirty = true; g_autosaveDue = true; }
    } else {   // the scene's undo (Umas in it, cameras, lights, markers, keys), after the animator's own changes of this frame
        SceneSnap s;
        s.anim.markers = g_tl.markers;
        for (auto& up : g_scene) {
            if (up->dead) continue;
            s.ids.push_back(up->id);
            s.outfits.push_back(up.get() == g_scene[0].get() ? g_studioOutfit0 : (up->wantOutfit >= 0 ? up->wantOutfit : HomeOutfit(*up)));
            s.anim.tracks.push_back(up->anim.keys);
            s.poses.push_back(studio::UndoState::Of(up->pose, up->fk));
            if (up.get() != g_scene[0].get()) {  // an added Uma's last state: she comes back from it after a delete
                UmaRestore& r = g_umaLast[up->id];
                r.slot = HomeSlot(*up); r.outfit = HomeOutfit(*up); r.pose = up->pose; r.fk = up->fk;
            }
        }
        for (auto& t : s.anim.tracks) for (auto& k : t) k.sel = false;
        s.cams = g_cams; s.lights = g_lights; s.ambient = g_ambient;
        if (g_car.placed) s.car = studio::PackCar(g_car);
        for (int gr = 0; gr < studio::StudioCar::kGroups; ++gr) { s.carKeys[gr] = g_car.keys[gr]; for (auto& k : s.carKeys[gr]) k.sel = false; }
        s.added = g_addedCars;
        for (auto& c : s.added) { c.handle = 0; for (auto& ck : c.keys) for (auto& k : ck) k.sel = false; }
        s.fps = g_tl.fps; s.end = g_tl.end; s.loop = g_tl.loop; s.audio = g_tl.audio; s.audioOffset = g_tl.audioOffset; s.audioVolume = g_tl.audioVolume;
        for (auto& c : s.cams) { c.applied.clear(); for (auto& k : c.keys) k.sel = false; }
        for (auto& l : s.lights) { l.applied.clear(); for (auto& k : l.keys) k.sel = false; }
        s.time = g_tl.time;
        if (g_animPosed) g_animUndo.Rebase(s);
        g_animPosed = false;
        if (g_animUndo.Track(s, g_studioUi.Busy())) stepGroup.push_back(&g_animUndo);
        if (!stepGroup.empty()) { g_undoJournal.push_back(std::move(stepGroup)); g_redoJournal.clear(); g_sceneDirty = true; g_autosaveDue = true; }
        if (g_undoJournal.size() > 400) g_undoJournal.erase(g_undoJournal.begin());
    }
    if (!a.savePose.empty()) {
        const std::string dir = StudioPoseDir();
        CreateDirectoryA(dir.substr(0, dir.find_last_of('\\')).c_str(), nullptr);
        CreateDirectoryA(dir.c_str(), nullptr);
        printf("[Uma] studio pose %s: %s\n", a.savePose.c_str(), StudioCur().fk.Save(dir + "\\" + a.savePose) ? "saved" : "FAILED");
        ListStudioPoses();
    }
    if (!a.loadPose.empty())
        printf("[Uma] studio pose %s: %s\n", a.loadPose.c_str(), StudioCur().fk.Load(StudioPoseDir() + "\\" + a.loadPose) ? "loaded" : "FAILED");
    if (a.toggleCamera) g_studio.ToggleCamera();
    if (a.close) { g_studio.Close(); g_sceneDirty = false; }  // discarded on purpose: no more asking (it stays in memory)
    if (a.storeSlot >= 0) {
        g_studio.StoreSlot(a.storeSlot);
        g_studio.SaveSlots(slotFile);
        printf("[Uma] studio camera slot %d saved\n", a.storeSlot + 1);
    }
    if (a.recallSlot >= 0 && g_studio.RecallSlot(a.recallSlot)) printf("[Uma] studio camera slot %d\n", a.recallSlot + 1);
    if (a.screenshot) g_studioPanelShot = true;
    if (a.camShot >= 0 && a.camShot < int(g_cams.size()) && g_shotWait == 0 && !g_render.on) {
        if (g_lookCam != a.camShot) { g_shotBackTo = g_lookCam; SetLookCam(a.camShot); }
        if (!g_studio.FreeCamera()) g_studio.ToggleCamera();
        g_studioPanelShot = true;
    }
    {   // no Uma on screen (a stock car, an empty menu): Blender's view centre, 5 m ahead of the camera (session 32)
        float ahead[3] = {};
        if (!StudioCur().haveFocus && !a.haveFocus) {
            float e[3], at[3];
            g_studio.Camera(e, at);
            float d[3] = {at[0] - e[0], at[1] - e[1], at[2] - e[2]};
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (int k = 0; k < 3; ++k) ahead[k] = e[k] + (l > 1e-4f ? d[k] / l * 5 : 0);
        }
        const float* f = a.haveFocus ? a.focus : !StudioCur().haveFocus ? ahead : StudioCur().gizmo.on ? StudioCur().gizmo.c : StudioCur().focus;
        // looking through a narrow render camera: turns and pans slower by its FOV against the viewport's (Vasya
        // session 32: at a low FOV a small drag swung the shot far)
        static const float viewFovS = float(atof(IniString(g_asiBase + ".ini", "Studio", "ViewFov", "50").c_str()));
        const float sens = g_lookCam >= 0 && g_lookCam < int(g_cams.size())
                         ? std::min(1.0f, std::max(0.05f, g_cams[g_lookCam].fov / (viewFovS > 1 ? viewFovS : 50.0f))) : 1.0f;
        g_studio.mouseTurn = 0.004f * sens;  // Fly's look too
        a.orbit[0] *= sens; a.orbit[1] *= sens; a.pan[0] *= sens; a.pan[1] *= sens;
        if (a.pan[0] != 0 || a.pan[1] != 0) g_studio.Pan(f, a.pan[0], a.pan[1]);
        if (a.orbit[0] != 0 || a.orbit[1] != 0) {
            g_studio.Orbit(f, a.orbit[0], a.orbit[1]);
            static DWORD logged = 0;  // diagnostic (session 32: orbit refused on a stock car in free roam)
            if (GetTickCount() - logged > 500) {
                logged = GetTickCount();
                float e[3], at[3]; g_studio.Camera(e, at);
                printf("[Uma] studio orbit %.3f %.3f focus %s (%.1f %.1f %.1f) eye %.1f %.1f %.1f free %d\n", a.orbit[0], a.orbit[1],
                       a.haveFocus ? "panel" : StudioCur().haveFocus ? "uma" : "ahead", f[0], f[1], f[2], e[0], e[1], e[2], int(g_studio.FreeCamera()));
            }
        }
        if (a.dolly != 0) g_studio.Dolly(f, a.dolly);
        if (a.frame && (a.haveFocus || StudioCur().haveFocus)) g_studio.Frame(f, StudioCur().gizmo.on ? 0.8f : 2.5f);
    }
}

void OverlayCallback() {
    StudioFrame();  // first: a screenshot is the frame without our overlays (subtitles)
    FollowProfile();  // every frame, menus included (game thread)
    ReloadTuning();
    // collider tuning keys, only while the collider view is on (numpad is the debug camera's otherwise):
    // num + / num - scale the hair colliders by 5 %, num * hair collisions on / off; written into the ini
    if (g_cfg.showColliders && GameFocused()) {
        bool changed = false;
        if (GetAsyncKeyState(VK_ADD) & 1) { g_cfg.hairColliderScale *= 1.05f; changed = true; }
        if (GetAsyncKeyState(VK_SUBTRACT) & 1) { g_cfg.hairColliderScale /= 1.05f; changed = true; }
        if (GetAsyncKeyState(VK_MULTIPLY) & 1) { g_cfg.hairCollisions = !g_cfg.hairCollisions; changed = true; }
        if (changed) {
            const std::string ini = g_asiBase + ".ini";
            char b[32];
            snprintf(b, sizeof b, "%.3f", g_cfg.hairColliderScale);
            WritePrivateProfileStringA("Render", "HairColliderScale", b, ini.c_str());
            WritePrivateProfileStringA("Render", "HairCollisions", g_cfg.hairCollisions ? "1" : "0", ini.c_str());
            printf("[Uma] hair colliders: %s, scale %.3f (saved)\n", g_cfg.hairCollisions ? "on" : "off", g_cfg.hairColliderScale);
        }
    }
    if (g_cfg.showColliders && !g_debugColor.empty())
        game::Current->DrawDebugLines(g_debugXyz.data(), g_debugColor.data(), int(g_debugColor.size()));
    if (!g_cfg.showColliders) { g_debugXyz.clear(); g_debugColor.clear(); }
    // the line ended: checked here, every frame, not in her draw (which returns early while she is not drawn: loading
    // into free roam, a stock car), else a line still showing when free roam was entered stayed forever (2026-11-17)
    if (g_line && !g_voice.Playing()) { g_line = nullptr; render::subtitles::Hide(); }
    if (g_prepared && g_loadTried && g_cfg.subtitles) {
        // native first (the game's own front end draws it, [Voice] NativeSubtitles); else drawn by us
        bool native = false;
        if (g_cfg.nativeSubtitles) {
            std::string sp, tx; float a, sc;
            render::subtitles::Step(sp, tx, a, sc);
            native = game::Current->NativeSubtitle(sp.c_str(), tx.c_str(), a, sc);
        }
        if (!native) render::subtitles::DrawOverlay(game::Current->Device());
    }
    StudioPanel();
}

const render::CharacterRenderer* g_playerModel = nullptr;  // the model drawn for the player last frame

// AI Umas (session 15, [AI] Opponents): every other Uma slot car in the world is drawn as her, in her first outfit,
// posed on the car, gaits by the car's ground speed (in Uma units, / SpeedScale). Each AI car's model is its own
// (its Uma's outfit); one that is the player's model this frame is skipped (one skinned pose per model per frame).
void DrawOtherUmas(bool reflection) {
    game::Game* g = game::Current;
    game::Game::OtherUma others[32];
    const int n = g->OtherUmas(others, g_cfg.drawUmas);  // the nearest first
    if (n <= 0) return;
    if (!reflection) PumpOutfits(g->Device());
    struct AiState { float lastWorld = -1, speed = 0, cruise = -1; };
    static std::map<uintptr_t, AiState> ai;
    static unsigned pass = 0;
    if (!reflection) ++pass;
    for (int i = 0; i < n; ++i) {
        const auto& o = others[i];
        if (o.slot < 0 || o.slot >= int(g_slotOutfits.size()) || g_slotOutfits[o.slot].count <= 0) continue;
        // the outfit fitted to her car (a ghost's is her player's choice), else her first
        const SlotOutfits& so = g_slotOutfits[o.slot];
        const int own = o.outfit >= 0 && o.outfit < so.count ? so.first + o.outfit : so.first;
        render::CharacterRenderer* model = SlotModel(o.slot, own);
        // her twin (an AI car of the player's Uma, e.g. a drag opponent, s16): the player's model is posed once per
        // frame, so the twin wears her next outfit (its own model) instead of not being drawn at all
        if (model && model == g_playerModel && so.count > 1)
            model = SlotModel(o.slot, so.first + (own - so.first + 1) % so.count);
        if (!model || model == g_playerModel) continue;
        ModelState& state = g_modelState[model];
        D3DXMATRIX m = o.toWorld;  // her own height (g_slotScale), as the player's
        if (o.slot < int(g_slotScale.size()) && g_slotScale[o.slot] != 1.0f) {
            D3DXMATRIX sc; D3DXMatrixScaling(&sc, g_slotScale[o.slot], g_slotScale[o.slot], g_slotScale[o.slot]); m = sc * m;
        }
        // one pose per model per frame: bots of the same Uma and outfit share the model, and each posing advanced its
        // animation clock again (39 bots online, Vasya 2026-11-16: their runs played several times too fast)
        if ((!reflection || !state.batches) && state.posedPass != pass) {
            state.posedPass = pass;
            auto lc = g_locos.find(model);
            Locomotion& loco = lc != g_locos.end() && lc->second ? *lc->second : ::g_locomotion;
            AiState& a = ai[o.id];
            const float dt = a.lastWorld < 0 ? 0.0f : std::min(std::max(g_worldTime - a.lastWorld, 0.0f), 0.1f);
            a.lastWorld = g_worldTime;
            a.speed += (o.speed / g_cfg.speedScale - a.speed) * std::min(dt * 6.0f, 1.0f);
            // her cruise and spurt runs need a cruise speed; AI cars have no runner stats, so their own speed over the
            // last ~4 s stands in: steady speed = cruise run, pulling away faster than that = spurt run
            a.cruise = a.cruise < 0 ? a.speed : a.cruise + (a.speed - a.cruise) * std::min(dt * 0.25f, 1.0f);
            loco.spurtFrom = std::max(a.cruise, 14.0f);  // not below a slow cruise (run05 is a race run)
            if (model->HasFace()) {  // blink now and then, eyes ahead
                LARGE_INTEGER now; QueryPerformanceCounter(&now);
                const float t = float(double(now.QuadPart - g_t0.QuadPart) / double(g_freq.QuadPart));
                if (state.nextBlink <= 0) state.nextBlink = t + 1.0f + float(rand() % 3000) / 1000.0f;
                float blink = 0, s = t - state.nextBlink;
                if (s >= 0.16f) state.nextBlink = t + 2.5f + float(rand() % 3500) / 1000.0f;
                else if (s >= 0) blink = s < 0.06f ? s / 0.06f : 1 - (s - 0.06f) / 0.1f;
                const float target[3] = {0, 1.4f, 10};
                model->SetFace(g_cfg.blink ? blink : 0, target);
            }
            const auto* layers = loco.Layers(a.speed, dt, *model);
            const float rot[9] = {m._11, m._12, m._13, m._21, m._22, m._23, m._31, m._32, m._33};
            FeedSprings(*model, dt, m);
            state.batches = &model->Update(layers, loco.LayerCount(), rot);
        }
        if (!reflection && g_cfg.shadow) {
            D3DXVECTOR3 feet[2];
            float a[3], b[3];
            const bool haveFeet = model->BonePosition("Ankle_L", a) && model->BonePosition("Ankle_R", b);
            if (haveFeet) {
                D3DXVec3TransformCoord(&feet[0], &D3DXVECTOR3(a[0], a[1], a[2]), &m);
                D3DXVec3TransformCoord(&feet[1], &D3DXVECTOR3(b[0], b[1], b[2]), &m);
            }
            g->DrawShadow(m, haveFeet ? feet : nullptr);
        }
        const auto& batches = *state.batches;
        D3DXMATRIX at; D3DXMatrixTranslation(&at, m._41, m._42, m._43);
        if (!g->BlinkHidden(o.id)) g->DrawBatches(batches.data(), int(batches.size()), at, g_mode, reflection);
    }
    if (ai.size() > 64) ai.clear();  // cars of past races
}

// the current studio Uma's matrix from her pose (the first time from m = her car); Stay on ground / Snap
void StudioPlace(game::Game* g, D3DXMATRIX& m, bool reflection) {
        auto& sp = StudioCur().pose;
        if (!sp.posSet) {  // from her car: place, turn (its rows, unit), size 1
            // her IK / hips / elbow-knee targets are world points: they come along from where she was (session 39:
            // left behind 2 km away they kept her body there while her place was at the car)
            studio::PoseSettings before;
            memcpy(before.pos, sp.pos, sizeof sp.pos); memcpy(before.rot, sp.rot, sizeof sp.rot); before.yaw = sp.yaw;
            const bool wasPlaced = sp.pos[0] != 0 || sp.pos[1] != 0 || sp.pos[2] != 0;
            sp.pos[0] = m._41; sp.pos[1] = m._42; sp.pos[2] = m._43; sp.posSet = true;
            for (int r = 0; r < 3; ++r) {
                D3DXVECTOR3 v(m.m[r][0], m.m[r][1], m.m[r][2]); D3DXVec3Normalize(&v, &v);
                sp.rot[r * 3] = sp.homeRot[r * 3] = v.x; sp.rot[r * 3 + 1] = sp.homeRot[r * 3 + 1] = v.y; sp.rot[r * 3 + 2] = sp.homeRot[r * 3 + 2] = v.z;
                sp.scale[r] = 1;
            }
            sp.yaw = 0;
            if (wasPlaced) studio::CarryTargets(sp, before, sp);
        }
        // Stay on ground: when she moved across the ground (x / y changed), onto the road under her; a height-only
        // move (Z arrow, Height) keeps its height
        float* lastXY = StudioCur().lastXY;
        if (!reflection && StudioCur().snap) {  // Snap to ground, G G (the Stay on ground switch is gone, session 31)
            float z;
            // her targets ride the snap too (Vasya: moved with IK on, the targets were carried by the unsnapped move and
            // drifted up each frame; she rose and Esc did not bring her down)
            // G G: the road is looked for from a step (0.5 m) above her, so sliding into a wall does not lift her onto its
            // top (Vasya: she flew up and stayed); she passes through it at her height (walls are not limits: people
            // may walk where cars are gated). Snap to ground looks from 1.5 m
            const float probe = StudioCur().slideSnap ? 0.5f : 1.5f;
            // (G G: a hit more than 0.3 m above her in one frame is a wall's face, not a floor - the probe started inside
            // the wall and returned its own height, and she climbed it 0.5 m a frame, Vasya: "up to infinity")
            if (g->GroundAt(sp.pos[0], sp.pos[1], sp.pos[2] + probe, z) && !(StudioCur().slideSnap && z > sp.pos[2] + 0.3f)) {
                if (z != sp.pos[2]) {
                    studio::PoseSettings before;
                    memcpy(before.pos, sp.pos, sizeof sp.pos); memcpy(before.rot, sp.rot, sizeof sp.rot); before.yaw = sp.yaw;
                    sp.pos[2] = z;
                    studio::CarryTargets(sp, before, sp);
                }
            } else if (StudioCur().snap && !StudioCur().slideSnap) printf("[Uma] studio: no road under her to snap to\n");
        }
        if (!reflection) { StudioCur().snap = false; StudioCur().slideSnap = false; lastXY[0] = sp.pos[0]; lastXY[1] = sp.pos[1]; }
        D3DXMatrixIdentity(&m);  // her own turn and size (the car's only seeded them)
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m.m[r][c] = sp.rot[r * 3 + c] * sp.scale[r];
        D3DXMATRIX rz; D3DXMatrixRotationZ(&rz, sp.yaw * 0.0174533f);
        m = m * rz;
        m._41 = sp.pos[0]; m._42 = sp.pos[1]; m._43 = sp.pos[2];
}
// one Uma's update and draw (the player's, or an added studio Uma: extra = no voice, car proxy or first person)
void DrawUmaBody(game::Game* g, IDirect3DDevice9* dev, render::CharacterRenderer* model, D3DXMATRIX m, bool reflection,
                 bool inStudio, bool menu, int slot, int o, int fitted, bool extra) {
    {   // her own height (all Umas share one rig size; the game scales each at her root)
        const int sl = slot >= 0 ? slot : (g_su ? g_su->slot : -1);
        const float k = sl >= 0 && sl < int(g_slotScale.size()) ? g_slotScale[sl] : 1.0f;
        if (k != 1.0f) { D3DXMATRIX sc; D3DXMatrixScaling(&sc, k, k, k); m = sc * m; }
    }
    render::CharacterRenderer& g_chara = *model;  // the drawn model from here on (shadows the default)
    ModelState& state = g_modelState[model];
    const std::vector<game::DrawBatch>*& g_lastBatches = state.batches;
    auto loco = g_locos.find(model);
    Locomotion& g_locomotion = loco != g_locos.end() && loco->second ? *loco->second : ::g_locomotion;
    if (inStudio && !reflection && StudioCur().listsFor != model) {  // the panel's lists for this model
        StudioCur().listsFor = model;
        StudioCur().clips = model->ListClipFiles();
        {   // the animator's exported clips (UmaStudio\clips), by full path
            WIN32_FIND_DATAA fd;
            const std::string dir = StudioClipDir();
            HANDLE h = FindFirstFileA((dir + "\\*.umaanim").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do StudioCur().clips.push_back(dir + "\\" + fd.cFileName); while (FindNextFileA(h, &fd));
                FindClose(h);
            }
        }
        for (int p = 0; p < 3; ++p) StudioCur().faceIds[p] = model->Face().Ids(p);
        StudioCur().pupils = model->PupilMask();
        StudioCur().faces.clear();
        auto add = [](const std::string& name, const std::vector<uma::FaceWeight>& w) {
            if (w.empty()) return;
            for (const auto& f : StudioCur().faces)
                if (f.weights.size() == w.size() &&
                    std::equal(w.begin(), w.end(), f.weights.begin(), [](const uma::FaceWeight& a, const uma::FaceWeight& b) {
                        return a.part == b.part && a.id == b.id && a.side == b.side && a.weight == b.weight; }))
                    return;
            StudioCur().faces.push_back({name, w});
        };
        for (size_t k = 0; k < g_locomotion.variants.size() && k < g_locomotion.faces.size(); ++k)
            if (const uma::Clip* c = model->GetClip(g_locomotion.variants[k])) add("idle: " + c->name, g_locomotion.faces[k]);
        if (gameplay::VoiceLines* v = SlotVoice(slot))
            for (const auto& l : v->Lines()) {
                std::string t = l.text.size() > 42 ? l.text.substr(0, 40) + "..." : l.text;
                add(l.category + ": " + t, l.face);
            }
        StudioCur().uma = o >= 0 ? g_outfitFolders[o] : "default outfit";
        printf("[Uma] studio: %d clips, %d faces for %s\n", int(StudioCur().clips.size()), int(StudioCur().faces.size()), StudioCur().uma.c_str());
    }
    if (!reflection && !extra) {  // a new model for the same slot (outfit switch): hand over the animation clock
        static std::map<int, const Locomotion*> lastLoco;  // by slot
        const Locomotion*& last = lastLoco[slot];
        if (last && last != &g_locomotion) {
            bool alive = last == &::g_locomotion;
            for (const auto& [c, l] : g_locos) alive = alive || l.get() == last;
            if (alive) g_locomotion.TakeTimingFrom(*last);
        }
        last = &g_locomotion;
    }
    if (!reflection && !extra && inStudio && g_locomotion.lineOn) g_locomotion.StopLine();  // the studio: no voice
    if (!reflection && !extra && !inStudio) {
        // Voice lines. Menus: a home line now and then while she stands there, an outfit line once a newly fitted
        // outfit stays for a second (scrolling the list does not chatter). World: a short reaction to a hard wall hit.
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        const float t = float(double(now.QuadPart - g_t0.QuadPart) / double(g_freq.QuadPart));
        auto later = [&](float every) { return t + every * (0.7f + 0.6f * float(rand() % 1000) / 1000.0f); };
        static float nextHome = 0, lastMenu = -10, crashAt = -10;
        static std::map<int, std::pair<int, float>> fittedSeen;  // by slot: outfit, since when
        if (menu) {
            if (t - lastMenu > 1.0f) nextHome = t + 12;  // just came into the menus: not at once
            lastMenu = t;
            auto& f = fittedSeen.try_emplace(slot, fitted, -1.0f).first->second;
            if (fitted != f.first) f = {fitted, f.first >= 0 ? t : -1.0f};  // a change, not the first fitted value
            else if (f.second >= 0 && t - f.second > 1.0f) {
                f.second = -1;
                if (fitted >= 0 && Say(slot, "outfit")) nextHome = later(g_cfg.homeEvery);
            }
            // [Voice] NextKey (default F8): the next home line at once (checking faces / lip sync)
            const bool next = g_cfg.voiceKey && GameFocused() && (GetAsyncKeyState(g_cfg.voiceKey) & 1);
            if ((t > nextHome && !g_voice.Playing()) || next) {
                Say(slot, "home");
                nextHome = later(g_cfg.homeEvery);
            }
        } else if (g_crash.exchange(false) && t - crashAt > 3.0f) {
            crashAt = t;
            if (!g_line || g_line->category != "crash") Say(slot, "crash");
        }
        // game events: a race / message line replaces whatever she was saying (they matter more than chatter)
        // (GO cuts a pre-race line still playing: a restarted race skips the intro NIS, Vasya 2026-11-14)
        int ev = g_voiceEvent.exchange(-1);
        if (ev >= 5 && g_voice.Playing()) {  // ending NIS: after the finish-line reaction, not over it
            int none = -1;
            g_voiceEvent.compare_exchange_strong(none, ev);
            ev = -1;
        }
        if (ev >= 0 && !Say(slot, kEventVoice[ev])) printf("[Uma] voice: no %s line\n", kEventVoice[ev]);
        // auto-test: a file Scripts\NFSUma.subtest says one line now (home in menus, crash in the world), then is removed
        static float subtestAt = 0;
        if (t - subtestAt > 1.0f) {
            subtestAt = t;
            const std::string trig = g_asiBase + ".subtest";
            if (GetFileAttributesA(trig.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileA(trig.c_str());
                printf("[Uma] subtest: %s\n", Say(slot, menu ? "home" : "crash") ? "line" : "no line");
            }
        }
        const bool speaking = g_line && slot == g_speaker;
        if (speaking && (!g_locomotion.lineOn || g_locomotion.lineName != g_line->clip))
            g_locomotion.PlayLine(g_line->clip, g_line->face);
        else if (!speaking && g_locomotion.lineOn)
            g_locomotion.StopLine();
    }
    // every frame (car swaps / resets recreate the flag). Her own car slot is never drawn: it is only her physics
    // proxy, and drawing it (fallback brakes, models it lacks) cost a lot of fps (Vasya 2026-11-09).
    if (!extra && (g_cfg.hidePlayerCar || (!g->FrontEnd() && g->PlayerIsCarSlot() && !ShowSlots()))) g->SetPlayerCarVisible(false);
    // Eyes: blink every few seconds (close ~0.06 s, open ~0.1 s); in menus she looks at the camera, in the world
    // straight ahead of her (far along her forward axis at head height, so her eyes hold it when the head sways).
    if (!reflection) g_chara.SetHeadHidden(!g->FrontEnd() && g->FirstPersonActive());  // first person: head gone
    if (!reflection && g_chara.HasFace()) {
        const float t = StudioNow(inStudio);
        if (state.nextBlink <= 0) state.nextBlink = t + 1.0f + float(rand() % 3000) / 1000.0f;
        float blink = 0, s = t - state.nextBlink;
        if (s >= 0.16f) state.nextBlink = t + 2.5f + float(rand() % 3500) / 1000.0f;
        else if (s >= 0) blink = s < 0.06f ? s / 0.06f : 1 - (s - 0.06f) / 0.1f;
        float cam[3], target[3];
        bool look = false;
        if (!g_cfg.blink) blink = 0;
        // In the world: ahead while she moves; standing still GazeCameraAfter seconds, her eyes turn to the camera
        // (photos, Vasya 2026-11-12), eased both ways (state.gazeCam 0..1).
        const float dt = state.gazeT > 0 ? std::min(t - state.gazeT, 0.1f) : 0;
        state.gazeT = t;
        const bool still = g_locomotion.sIdle > 0.99f;
        state.stillT = still ? state.stillT + dt : 0;
        bool toCam = g_cfg.worldGazeCamera || (g_cfg.gazeCameraAfter > 0 && state.stillT > g_cfg.gazeCameraAfter);
        if (inStudio && StudioCur().pose.gaze == 1) toCam = true;   // studio: eyes to the camera / straight ahead
        if (inStudio && (StudioCur().pose.gaze == 2 || StudioCur().pose.gaze == 3)) toCam = false;
        state.gazeCam += ((toCam ? 1.0f : 0.0f) - state.gazeCam) * std::min(dt * 3.0f, 1.0f);
        if (inStudio && StudioCur().pose.gaze) state.gazeCam = toCam ? 1.0f : 0.0f;  // at once (the world is stopped)
        if (inStudio && !StudioCur().pose.blink) blink = 0;
        float camLocal[3];
        bool haveCam = false;
        if ((menu || state.gazeCam > 0.001f) && g->CameraPosition(cam)) {  // world -> model space (rows of m are her axes in the world)
            StudioToModel(m, cam, camLocal);
            haveCam = true;
        }
        // menus: at the camera, as the game's showroom does; in the studio only for Game's / Camera, Ahead and Target as
        // in the world (Vasya session 41: the eye target did nothing in the menus)
        if (menu && !(inStudio && StudioCur().pose.gaze >= 2)) {
            if (haveCam) { for (int i = 0; i < 3; ++i) target[i] = camLocal[i]; look = true; }
        } else {
            // blend the directions from her eyes (~1.4 m up), ahead and to the camera, 10 m out
            const float eye[3] = {0, 1.4f, 0}, ahead[3] = {0, 0, 1};
            float dir[3] = {0, 0, 1};
            if (haveCam) {
                float c[3] = {camLocal[0] - eye[0], camLocal[1] - eye[1], camLocal[2] - eye[2]};
                const float l = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                if (l > 1e-3f)
                    for (int i = 0; i < 3; ++i) dir[i] = ahead[i] + (c[i] / l - ahead[i]) * state.gazeCam;
            }
            for (int i = 0; i < 3; ++i) target[i] = eye[i] + dir[i] * 10;
            if (inStudio && StudioCur().pose.gaze == 3) StudioFreeLook(m, target);
            // studio Ahead: straight out of her head, eyes at rest (a point in front of her body made them stay on it as
            // the head turned, like Target; Vasya session 41)
            look = !(inStudio && StudioCur().pose.gaze == 2);
        }
        // studio head look-at: its target for this Update (the camera needs camLocal, made above when asked)
        StudioCur().lookOn = false;
        if (inStudio && StudioCur().pose.headLook == 2) StudioCur().lookOn = StudioFreeLook(m, StudioCur().lookTarget);
        for (int l = 0; l < 4; ++l) {  // IK targets: world -> her model space
            StudioCur().ik.on[l] = inStudio && StudioCur().pose.ikOn[l] && StudioCur().pose.ikSet[l];
            if (!StudioCur().ik.on[l]) continue;
            StudioToModel(m, StudioCur().pose.ikTarget[l], StudioCur().ik.target[l]);
            {   // its orientation into model space: O_m = O_w M^T (rows), as columns for the solver
                const float* O = StudioCur().pose.ikRot[l];
                StudioCur().ik.endOn[l] = O[0] != 0 || O[1] != 0 || O[2] != 0;  // set with the target
                float M[9];
                for (int r = 0; r < 3; ++r) {
                    D3DXVECTOR3 v(m.m[r][0], m.m[r][1], m.m[r][2]); D3DXVec3Normalize(&v, &v);
                    M[r * 3] = v.x; M[r * 3 + 1] = v.y; M[r * 3 + 2] = v.z;
                }
                for (int a = 0; a < 3; ++a) for (int c = 0; c < 3; ++c)  // row a of O_m = O_w[a] . M[c]; column a of endRot
                    StudioCur().ik.endRot[l][c * 3 + a] = O[a * 3] * M[c * 3] + O[a * 3 + 1] * M[c * 3 + 1] + O[a * 3 + 2] * M[c * 3 + 2];
            }
            StudioCur().ik.roll[l] = l >= 2 ? StudioCur().pose.footRoll[l - 2] : 0;
            StudioCur().ik.poleOn[l] = StudioCur().pose.poleOn[l] && StudioCur().pose.poleSet[l];
            if (StudioCur().ik.poleOn[l]) {
                StudioToModel(m, StudioCur().pose.poleTarget[l], StudioCur().ik.pole[l]);
            }
        }
        StudioCur().ik.hipsOn = inStudio && StudioCur().pose.hipsOn && StudioCur().pose.hipsSet;
        if (StudioCur().ik.hipsOn) {
            StudioToModel(m, StudioCur().pose.hipsTarget, StudioCur().ik.hips);
            // the world turn D (rows: v' = v * D) seen in her model space: M D M^T with M = her unit rows; then as
            // column vectors (uma::Mat4): the transpose
            float M[9];
            for (int r = 0; r < 3; ++r) {
                D3DXVECTOR3 v(m.m[r][0], m.m[r][1], m.m[r][2]); D3DXVec3Normalize(&v, &v);
                M[r * 3] = v.x; M[r * 3 + 1] = v.y; M[r * 3 + 2] = v.z;
            }
            const float* D = StudioCur().pose.hipsRot;
            float MD[9], K[9];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c)
                MD[r * 3 + c] = M[r * 3] * D[c] + M[r * 3 + 1] * D[3 + c] + M[r * 3 + 2] * D[6 + c];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c)  // (M D) M^T
                K[r * 3 + c] = MD[r * 3] * M[c * 3] + MD[r * 3 + 1] * M[c * 3 + 1] + MD[r * 3 + 2] * M[c * 3 + 2];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) StudioCur().ik.hipsTurn[r * 3 + c] = K[c * 3 + r];
        }
        if (inStudio && StudioCur().pose.headLook == 1) {
            float c[3];
            if (g->CameraPosition(c)) {
                StudioToModel(m, c, StudioCur().lookTarget);
                StudioCur().lookOn = true;
            }
        }
        float exprWeight = 0;
        const std::vector<uma::FaceWeight>* expr = g_locomotion.Face(exprWeight);
        // studio: Eyes / Brows / Mouth each from a preset (else neutral), then the free shape keys on top
        std::vector<uma::FaceWeight>& studioMix = StudioCur().faceMix;  // kept alive: SetFace keeps the pointer until Update
        if (inStudio) {
            const bool hideEyes = StudioCur().pose.comicEye >= 0 && StudioCur().pose.comicHideEyes;
            const studio::FaceBlend& fb = StudioCur().faceBlend;
            bool any = !StudioCur().pose.keys.empty() || hideEyes || fb.on;
            for (int p = 0; p < 3; ++p) any |= StudioCur().pose.partFace[p] >= 0 && StudioCur().pose.partFace[p] < int(StudioCur().faces.size());
            if (any) {
                studioMix.clear();
                // one face (presets per part, else the game's, then the shape keys) at a share of the mix
                // keyShare: shape keys are lerped per channel by the animator, so only the presets cross-fade
                auto addFace = [&](const int* partFace, const float* partWeight, const std::map<uint32_t, float>& keys, float share, float keyShare) {
                    for (int p = 0; p < 3; ++p) {
                        const int f = partFace[p];
                        const bool own = f >= 0 && f < int(StudioCur().faces.size());
                        // a part with no preset is neutral, as the whole face is with none set (session 32); it used to
                        // follow the idle variants' expressions, so touching one shape key brought her idle grins back
                        // (Vasya session 41)
                        const std::vector<uma::FaceWeight>* src = own ? &StudioCur().faces[f].weights : nullptr;
                        const float w = (own ? partWeight[p] : 0.0f) * share;
                        if (src) for (uma::FaceWeight x : *src) if (x.part == p) { x.weight *= w; studioMix.push_back(x); }
                    }
                    for (const auto& [k, w] : keys)
                        studioMix.push_back({uint8_t(k >> 16), uint8_t(k >> 8 & 0xff), uint8_t(k & 0xff), w * keyShare});
                };
                const float wb = fb.on ? fb.w : 0;
                addFace(StudioCur().pose.partFace, StudioCur().pose.partWeight, StudioCur().pose.keys, 1 - wb, 1);
                if (fb.on) addFace(fb.partFace, fb.partWeight, fb.keys, wb, 0);  // animator: the next key's face
                if (hideEyes)  // EyeHideA under the comic eyes
                    for (uint8_t side = 0; side < 2; ++side) studioMix.push_back({0, 22, side, 1.0f});
                expr = &studioMix;
                exprWeight = 1;
            } else { expr = nullptr; exprWeight = 0; }  // no studio face: neutral, not the menu's idle faces (session 32)
        }
        // eyes already set by the expression (smiling eyes): no blink over them
        if (expr) for (const auto& x : *expr) if (x.part == 0 && x.weight > 0) { blink *= 1 - exprWeight; break; }
        // talking: the line's lip sync over its expression (gameplay::VoiceLines::Talk)
        static std::vector<uma::FaceWeight> talking;  // kept alive: SetFace keeps the pointer until Update
        if (g_line && slot == g_speaker && !inStudio) {
            if (gameplay::VoiceLines* v = SlotVoice(slot)) v->Talk(*g_line, g_voice.Time(), expr, exprWeight, talking);
            expr = &talking;
            exprWeight = 1;
        }
        g_chara.SetFace(blink, look ? target : nullptr, expr, exprWeight);
    }
    // studio FK on the player's Uma only (her model, this Update)
    if (inStudio) g_chara.SetPoseHook(&StudioFkHook, nullptr);
    // The reflection pass reuses the pose skinned for the main view (one frame old, not visible).
    if (!reflection || !g_lastBatches) {
        float t = StudioNow(inStudio);
        const float rot[9] = {m._11, m._12, m._13, m._21, m._22, m._23, m._31, m._32, m._33};
        const bool menu = g->FrontEnd();
        float& studioLastT = StudioCur().lastT;
        const float studioDt = studioLastT < 0 ? 0.0f : std::min(std::max(t - studioLastT, 0.0f), 0.1f);
        studioLastT = t;
        int studioClip = -1;
        if (inStudio && StudioCur().pose.clipOn && !StudioCur().pose.clipFile.empty()) {
            static std::map<std::pair<const void*, std::string>, int> loaded;  // AddClip once per model and file
            auto it = loaded.find({model, StudioCur().pose.clipFile});
            if (it == loaded.end()) {
                it = loaded.emplace(std::make_pair((const void*)model, StudioCur().pose.clipFile), g_chara.AddClip(StudioCur().pose.clipFile)).first;
                printf("[Uma] studio clip %s: %s\n", StudioCur().pose.clipFile.c_str(), it->second >= 0 ? "loaded" : "FAILED");
            }
            studioClip = it->second;
        }
        if (const uma::Clip* sc = g_chara.GetClip(studioClip)) {
            // studio: one clip, its own clock in real time (the world is stopped); springs run in real time too,
            // so hair and skirt settle around the new pose
            const float len = std::max(sc->Length(), 1.0f / 30);
            StudioCur().clipLen = len;
            if (StudioCur().pose.playing) StudioCur().pose.time += studioDt * StudioCur().pose.speed;
            if (sc->once || !StudioCur().pose.playing) StudioCur().pose.time = std::min(std::max(StudioCur().pose.time, 0.0f), len);
            else StudioCur().pose.time = std::fmod(std::fmod(StudioCur().pose.time, len) + len, len);
            const render::CharacterRenderer::Layer layer{studioClip, StudioCur().pose.time, 1.0f};
            FeedSprings(g_chara, studioDt, m);
            g_lastBatches = &g_chara.Update(&layer, 1, rot);
        } else if (menu) {
            // menus: no world clock and no runner, she idles on the menu car's spot in real time
            float dt = state.lastT < 0 ? 0.0f : std::min(std::max(t - state.lastT, 0.0f), 0.1f);
            state.lastT = t;
            const auto* layers = g_locomotion.Layers(0.0f, dt, g_chara);
            FeedSprings(g_chara, dt, m);
            g_lastBatches = &g_chara.Update(layers, g_locomotion.LayerCount(), rot);
        } else if (g_cfg.runner) {
            // world time, not wall time: paused = frozen pose, no footsteps (Vasya 2026-11-09)
            static float lastWorld = g_worldTime;
            float dt = std::min(std::max(g_worldTime - lastWorld, 0.0f), 0.1f);
            lastWorld = g_worldTime;
            // a studio render with the world running: her idle (and its expressions) holds as in the studio playback;
            // the world's time is for traffic and the environment (Vasya: a slow "blink" with a smile appeared)
            if (inStudio && g_renderClock >= 0) dt = 0;
            // her animation speed (Uma units): ours when she runs; when the game moves the car (NIS intros) the
            // ground distance she covered per frame, eased so frame jitter doesn't flicker the gait
            static float lastPos[2] = {m._41, m._42}, gameSpeed = 0;
            float dx = m._41 - lastPos[0], dy = m._42 - lastPos[1];
            lastPos[0] = m._41; lastPos[1] = m._42;
            if (dt > 1e-4f) {
                // NIS moves her in real metres: no SpeedScale here (dividing by it made her NIS walk 2.5x too slow)
                float v = std::sqrt(dx * dx + dy * dy) / dt;
                if (v > 80) v = 0;  // teleport (reset, NIS cut)
                gameSpeed += (v - gameSpeed) * std::min(dt * 6.0f, 1.0f);
            }
            // turning on the spot: step around at a walk instead of sliding (0.4 m per radian)
            static float lastYaw = g_runner.Yaw();
            float turn = dt > 1e-4f ? std::fabs(std::remainder(g_runner.Yaw() - lastYaw, 6.2831853f)) / dt * 0.4f : 0;
            lastYaw = g_runner.Yaw();
            float animSpeed = g_gameDriven ? gameSpeed
                            : std::fabs(g_runner.Speed()) >= turn ? g_runner.Speed() : turn;
            g_locomotion.spurtFrom = g_gameDriven ? 0.0f : g_runner.params.topSpeed;
            const auto* layers = g_locomotion.Layers(animSpeed, dt, g_chara);
            if (g_cfg.gauge) {  // the game's tach: her stride rate on the needle, her HP on the NOS gauge
                game::Game::HudGauge hud;
                hud.on = g->PlayerIsCarSlot();
                // Raw on purpose: slowing through the run -> walk blend the rate rises a little before falling, like
                // revs after a downshift. Clamping it (hold, fall with speed, rise only with speed) paused, jumped or
                // lagged the needle each time; Vasya 2026-11-13 kept the car-like bump.
                hud.needle = g_locomotion.strideRate / g_cfg.dialMax;  // fraction of the dial
                hud.hp = g_runner.params.maxHp > 0 ? g_runner.Hp() / g_runner.params.maxHp : 1.0f;
                hud.redline = g_locomotion.CadenceAt(g_runner.params.topSpeed, g_chara);  // her cruise cadence
                // [Hud] RedArcScaleX/Y, RedArcOffsetX/Y: red arc image tuning, read once; numpad hotkeys while she runs:
                // 4/6 scale X -/+, 8/2 scale Y +/-, Ctrl + those = move, Alt = 5x step (Shift turns numpad keys into arrows), 7 = full reference circle on/off, 5 = reset, 0 = save to ini
                // Drag (session 16): its own tach, so its own set, [Hud] DragRedArc*. Any tuning key shows the full
                // reference arc until saved (Vasya: fit it on the whole dial, not on her short arc).
                static float arcs[2][4] = {{1, 1, 0, 0}, {1.32f, 1.22f, 70, 18}};
                static bool arcLoaded = false, arcRef = false;
                // the race type, not her control mode: that is not "drag" in the countdown or after the finish, and a
                // fit made there went to the race keys (Vasya s16)
                const int set = g->RaceIsDrag() ? 1 : 0;
                float* arc = arcs[set];
                const std::string ini = g_asiBase + ".ini";
                const char* raceKeys[4] = {"RedArcScaleX", "RedArcScaleY", "RedArcOffsetX", "RedArcOffsetY"};
                const char* dragKeys[4] = {"DragRedArcScaleX", "DragRedArcScaleY", "DragRedArcOffsetX", "DragRedArcOffsetY"};
                const char* const* arcKeys = set ? dragKeys : raceKeys;
                if (!arcLoaded) {
                    arcLoaded = true;
                    // defaults: the race arc as fitted into its textures; the drag arc as Vasya fitted it (s16)
                    const char* defs[4] = {"1", "1", "0", "0"};
                    const char* dragDefs[4] = {"1.32", "1.22", "70", "18"};
                    for (int i = 0; i < 4; ++i) {
                        arcs[0][i] = float(atof(IniString(ini, "Hud", raceKeys[i], defs[i]).c_str()));
                        arcs[1][i] = float(atof(IniString(ini, "Hud", dragKeys[i], dragDefs[i]).c_str()));
                    }
                }
                // numpad fitting only when asked: the debug camera uses the same keys (Vasya 2026-11-19)
                static const bool arcFitting = IniInt(ini, "Hud", "ArcFitting", 0) != 0;
                if (hud.on && arcFitting && GameFocused()) {
                    const bool move = Key(VK_CONTROL);
                    const float k = Key(VK_MENU) ? 5.0f : 1.0f, step = move ? 0.5f * k : 0.01f * k;
                    const int ix = move ? 2 : 0, iy = move ? 3 : 1;
                    const float sy = move ? 1.0f : -1.0f;  // scale: 8 = taller; move: 2 = down (+y)
                    bool changed = false;
                    if (GetAsyncKeyState(VK_NUMPAD4) & 1) { arc[ix] -= step; changed = true; }
                    if (GetAsyncKeyState(VK_NUMPAD6) & 1) { arc[ix] += step; changed = true; }
                    if (GetAsyncKeyState(VK_NUMPAD8) & 1) { arc[iy] -= sy * step; changed = true; }
                    if (GetAsyncKeyState(VK_NUMPAD2) & 1) { arc[iy] += sy * step; changed = true; }
                    if (GetAsyncKeyState(VK_NUMPAD7) & 1) {
                        arcRef = !arcRef;
                        printf("[Uma] red arc: reference circle %s\n", arcRef ? "on" : "off");
                    }
                    if (GetAsyncKeyState(VK_NUMPAD5) & 1) { arc[0] = arc[1] = 1; arc[2] = arc[3] = 0; changed = true; }
                    arc[0] = std::max(0.1f, arc[0]); arc[1] = std::max(0.1f, arc[1]);
                    if (changed && !arcRef) {
                        arcRef = true;
                        printf("[Uma] red arc: full reference arc while fitting (numpad 0 saves and shows hers again)\n");
                    }
                    if (GetAsyncKeyState(VK_NUMPAD0) & 1) {
                        for (int i = 0; i < 4; ++i) {
                            char v[32];
                            sprintf_s(v, "%.3f", arc[i]);
                            WritePrivateProfileStringA("Hud", arcKeys[i], v, ini.c_str());
                        }
                        arcRef = false;
                        printf("[Uma] %sred arc tuning saved: ScaleX=%.3f ScaleY=%.3f OffsetX=%.2f OffsetY=%.2f\n",
                               set ? "drag " : "", arc[0], arc[1], arc[2], arc[3]);
                    } else if (changed) {
                        printf("[Uma] %sred arc: ScaleX=%.3f ScaleY=%.3f OffsetX=%.2f OffsetY=%.2f (numpad 0 saves)\n",
                               set ? "drag " : "", arc[0], arc[1], arc[2], arc[3]);
                    }
                }
                for (int i = 0; i < 4; ++i) hud.arc[i] = arc[i];
                hud.arcRef = arcRef;
                g->SetHudGauge(hud);
                static float logT = 0;
                if (hud.on && (logT += dt) > 2.0f) {  // for tuning
                    logT = 0;
                    printf("[Uma] gauge: %.2f strides/s (needle %.2f of dial) at %.1f m/s, HP %.2f, cruise %.1f m/s = %.2f\n",
                           g_locomotion.strideRate, hud.needle, animSpeed, hud.hp, g_runner.params.topSpeed, hud.redline);
                }
            }
            // studio: the world clock is stopped, but FK / place changes still move bones: springs in real time
            // (else hair and ears stayed where they were while the head turned, Vasya 2026-11-21)
            FeedSprings(g_chara, inStudio ? studioDt : dt, m);
            g_lastBatches = &g_chara.Update(layers, g_locomotion.LayerCount(), rot);
            if (g_locomotion.stepped) {  // walk quiet, run louder with speed
                float v = std::min(std::fabs(animSpeed) / g_runner.params.topSpeed, 1.2f);
                g_steps.Step(g_cfg.stepVolume * (0.35f + 0.65f * g_locomotion.stepRun * std::min(0.5f + 0.5f * v, 1.0f)));
            }
        } else {
            static float lastT = t;
            FeedSprings(g_chara, std::min(std::max(t - lastT, 0.0f), 0.1f), m);
            lastT = t;
            g_lastBatches = &g_chara.Update(t, rot);
        }
        if (g_cfg.modeKey && (GetAsyncKeyState(g_cfg.modeKey) & 1)) {  // GameLit <-> GroundLit
            g_mode = g_mode == game::RenderMode::GameLit ? game::RenderMode::GroundLit : game::RenderMode::GameLit;
            printf("[Uma] render mode %d\n", int(g_mode));
        }
    }
    if (!reflection && g_cfg.shadow) {
        D3DXVECTOR3 feet[2];
        float a[3], b[3];
        bool haveFeet = g_chara.BonePosition("Ankle_L", a) && g_chara.BonePosition("Ankle_R", b);
        if (haveFeet) {
            D3DXVec3TransformCoord(&feet[0], &D3DXVECTOR3(a[0], a[1], a[2]), &m);
            D3DXVec3TransformCoord(&feet[1], &D3DXVECTOR3(b[0], b[1], b[2]), &m);
        }
        g->DrawShadow(m, haveFeet ? feet : nullptr);
    }
    if (inStudio) {
        g_chara.SetPoseHook(nullptr, nullptr);
        if (!reflection && StudioCur().copyFk) {
            StudioCur().copyFk = false;
            StudioCur().fk.CopyFrom(g_chara.Skeleton(), g_chara.AnimatedPose());
            printf("[Uma] studio FK: %d bones copied from the motion\n", int(StudioCur().fk.bones.size()));
        }
        if (!reflection) {  // her FK bones on screen for the panel's dots
            StudioCur().dots.clear();
            StudioCur().gizmo.on = false;
            StudioCur().root[0] = m._41; StudioCur().root[1] = m._42; StudioCur().root[2] = m._43;  // her root (scene tree marker)
            for (int f = 0; f < 2; ++f) {
                // foot plates (Rigify's foot widget, flat on the sole): the sole's frame and centre from the bind pose
                // (she stands on y = 0, +Y up; forward = ankle -> toe made level), kept in the ankle's frame, so the
                // plate turns with the foot as posed
                StudioCur().haveFoot[f] = false;
                const auto& sk = g_chara.Skeleton().bones;
                int ia = -1, it = -1;
                for (int i = 0; i < int(sk.size()); ++i) {
                    if (sk[i].name == (f ? "Ankle_R" : "Ankle_L")) ia = i;
                    else if (sk[i].name == (f ? "Toe_R" : "Toe_L")) it = i;
                }
                const uma::Mat4* cur = ia >= 0 ? g_chara.BoneMatrixAt(ia) : nullptr;
                if (ia < 0 || it < 0 || !cur) continue;
                const float* B = sk[ia].bindWorld.m; const float* T = sk[it].bindWorld.m;
                auto unitCols = [](const float* M, float R[9]) {  // R[r*3+c], columns normalised
                    for (int c = 0; c < 3; ++c) {
                        const float l = std::sqrt(M[c] * M[c] + M[4 + c] * M[4 + c] + M[8 + c] * M[8 + c]);
                        for (int r = 0; r < 3; ++r) R[r * 3 + c] = l > 1e-8f ? M[r * 4 + c] / l : 0;
                    }
                };
                float Rb[9], Rc[9];
                unitCols(B, Rb); unitCols(cur->m, Rc);
                if (StudioCur().ik.on[2 + f] && StudioCur().ik.endOn[2 + f]) memcpy(Rc, StudioCur().ik.endRot[2 + f], sizeof Rc);  // IK: the target's turn (the plate stays while the foot rolls)
                float fw[3] = {T[3] - B[3], 0, T[11] - B[11]};
                const float fl = std::sqrt(fw[0] * fw[0] + fw[2] * fw[2]);
                if (fl < 1e-4f) continue;
                fw[0] /= fl; fw[2] /= fl;
                const float up[3] = {0, 1, 0}, side[3] = {up[1] * fw[2] - up[2] * fw[1], up[2] * fw[0] - up[0] * fw[2], up[0] * fw[1] - up[1] * fw[0]};
                // the sole's centre: a little ahead of the ankle, just above the ground
                const float cb[3] = {B[3] + fw[0] * 0.04f, 0.01f, B[11] + fw[2] * 0.04f};
                const float* axes[3] = {fw, side, up};
                float* F = StudioCur().footAx[f];
                for (int a = 0; a < 3; ++a) {
                    float loc[3], mdl[3];
                    for (int r = 0; r < 3; ++r) loc[r] = Rb[r] * axes[a][0] + Rb[3 + r] * axes[a][1] + Rb[6 + r] * axes[a][2];  // Rb^T v
                    for (int r = 0; r < 3; ++r) mdl[r] = Rc[r * 3] * loc[0] + Rc[r * 3 + 1] * loc[1] + Rc[r * 3 + 2] * loc[2];  // Rc v
                    D3DXVECTOR3 w; D3DXVec3TransformNormal(&w, &D3DXVECTOR3(mdl[0], mdl[1], mdl[2]), &m); D3DXVec3Normalize(&w, &w);
                    F[a * 3] = w.x; F[a * 3 + 1] = w.y; F[a * 3 + 2] = w.z;
                }
                {
                    const float dv[3] = {cb[0] - B[3], cb[1] - B[7], cb[2] - B[11]};
                    float loc[3], mdl[3];
                    for (int r = 0; r < 3; ++r) loc[r] = Rb[r] * dv[0] + Rb[3 + r] * dv[1] + Rb[6 + r] * dv[2];
                    for (int r = 0; r < 3; ++r) mdl[r] = cur->m[r * 4 + 3] + Rc[r * 3] * loc[0] + Rc[r * 3 + 1] * loc[1] + Rc[r * 3 + 2] * loc[2];
                    D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(mdl[0], mdl[1], mdl[2]), &m);
                    {  // kept as an offset from the end bone (wrist / ankle): the UI draws it at the IK target
                        D3DXVECTOR3 e; D3DXVec3TransformCoord(&e, &D3DXVECTOR3(cur->m[3], cur->m[7], cur->m[11]), &m);
                        w -= e;
                    }
                    StudioCur().footSole[f][0] = w.x; StudioCur().footSole[f][1] = w.y; StudioCur().footSole[f][2] = w.z;
                }
                StudioCur().haveFoot[f] = true;
            }
            for (int hn = 0; hn < 2; ++hn) {  // finger masters: _01 to a bit past _03 (the fingertip), as posed
                static const char* const fn[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
                for (int fi = 0; fi < 5; ++fi) {
                    char n1[32], n2[32], n3[32];
                    sprintf_s(n1, "%s_01_%s", fn[fi], hn ? "R" : "L"); sprintf_s(n2, "%s_02_%s", fn[fi], hn ? "R" : "L"); sprintf_s(n3, "%s_03_%s", fn[fi], hn ? "R" : "L");
                    float p1[3], p2[3], p3[3];
                    StudioCur().haveFinger[hn][fi] = g_chara.BonePosition(n1, p1) && g_chara.BonePosition(n2, p2) && g_chara.BonePosition(n3, p3);
                    if (!StudioCur().haveFinger[hn][fi]) continue;
                    const float tip[3] = {p3[0] + (p3[0] - p2[0]) * 0.8f, p3[1] + (p3[1] - p2[1]) * 0.8f, p3[2] + (p3[2] - p2[2]) * 0.8f};
                    D3DXVECTOR3 w;
                    D3DXVec3TransformCoord(&w, &D3DXVECTOR3(p1[0], p1[1], p1[2]), &m);
                    StudioCur().fingerBase[hn][fi][0] = w.x; StudioCur().fingerBase[hn][fi][1] = w.y; StudioCur().fingerBase[hn][fi][2] = w.z;
                    D3DXVec3TransformCoord(&w, &D3DXVECTOR3(tip[0], tip[1], tip[2]), &m);
                    StudioCur().fingerTip[hn][fi][0] = w.x; StudioCur().fingerTip[hn][fi][1] = w.y; StudioCur().fingerTip[hn][fi][2] = w.z;
                }
            }
            for (int f = 0; f < 2; ++f) {
                // hand boxes (Rigify's hand widget): along the fingers = wrist -> Middle_03 (+ its tip), across = index ->
                // pinky knuckles, thin along the palm normal; sizes from the bind pose, the frame kept in the wrist's
                StudioCur().haveHand[f] = false;
                const char* s = f ? "_R" : "_L";
                const auto& sk = g_chara.Skeleton().bones;
                auto find = [&](const char* n) { std::string full = std::string(n) + s; for (int i = 0; i < int(sk.size()); ++i) if (sk[i].name == full) return i; return -1; };
                const int iw = find("Wrist"), im = find("Middle_03"), ii = find("Index_01"), ip = find("Pinky_01");
                const uma::Mat4* cur = iw >= 0 ? g_chara.BoneMatrixAt(iw) : nullptr;
                if (iw < 0 || im < 0 || ii < 0 || ip < 0 || !cur) continue;
                auto P = [&](int i, float o[3]) { const float* M = sk[i].bindWorld.m; o[0] = M[3]; o[1] = M[7]; o[2] = M[11]; };
                float W[3], Mt[3], I[3], Pk[3];
                P(iw, W); P(im, Mt); P(ii, I); P(ip, Pk);
                float fw[3] = {Mt[0] - W[0], Mt[1] - W[1], Mt[2] - W[2]};
                const float len = std::sqrt(fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2]);
                if (len < 1e-4f) continue;
                for (float& x : fw) x /= len;
                float ac[3] = {Pk[0] - I[0], Pk[1] - I[1], Pk[2] - I[2]};
                const float d0 = ac[0] * fw[0] + ac[1] * fw[1] + ac[2] * fw[2];
                for (int k = 0; k < 3; ++k) ac[k] -= fw[k] * d0;
                const float wid = std::sqrt(ac[0] * ac[0] + ac[1] * ac[1] + ac[2] * ac[2]);
                if (wid < 1e-4f) continue;
                for (float& x : ac) x /= wid;
                const float nm[3] = {fw[1] * ac[2] - fw[2] * ac[1], fw[2] * ac[0] - fw[0] * ac[2], fw[0] * ac[1] - fw[1] * ac[0]};
                const float tip = len + 0.025f;  // the last joint to the fingertip
                const float mid[3] = {(I[0] + Pk[0]) * 0.5f, (I[1] + Pk[1]) * 0.5f, (I[2] + Pk[2]) * 0.5f};
                float cb[3];  // centre: halfway along the hand, across at the knuckles' middle
                const float off = (mid[0] - W[0]) * ac[0] + (mid[1] - W[1]) * ac[1] + (mid[2] - W[2]) * ac[2];
                for (int k = 0; k < 3; ++k) cb[k] = W[k] + fw[k] * tip * 0.5f + ac[k] * off;
                StudioCur().handHalf[f][0] = tip * 0.5f + 0.01f; StudioCur().handHalf[f][1] = wid * 0.5f + 0.015f; StudioCur().handHalf[f][2] = 0.02f;
                const float* B = sk[iw].bindWorld.m;
                float Rb[9], Rc[9];
                for (int col = 0; col < 3; ++col) {
                    const float lb = std::sqrt(B[col] * B[col] + B[4 + col] * B[4 + col] + B[8 + col] * B[8 + col]);
                    const float lc = std::sqrt(cur->m[col] * cur->m[col] + cur->m[4 + col] * cur->m[4 + col] + cur->m[8 + col] * cur->m[8 + col]);
                    for (int r = 0; r < 3; ++r) { Rb[r * 3 + col] = lb > 1e-8f ? B[r * 4 + col] / lb : 0; Rc[r * 3 + col] = lc > 1e-8f ? cur->m[r * 4 + col] / lc : 0; }
                }
                if (StudioCur().ik.on[f] && StudioCur().ik.endOn[f]) memcpy(Rc, StudioCur().ik.endRot[f], sizeof Rc);  // IK: the target's turn
                auto toWorldDir = [&](const float v[3], float out[3]) {
                    float loc[3], mdl[3];
                    for (int r = 0; r < 3; ++r) loc[r] = Rb[r] * v[0] + Rb[3 + r] * v[1] + Rb[6 + r] * v[2];
                    for (int r = 0; r < 3; ++r) mdl[r] = Rc[r * 3] * loc[0] + Rc[r * 3 + 1] * loc[1] + Rc[r * 3 + 2] * loc[2];
                    D3DXVECTOR3 w; D3DXVec3TransformNormal(&w, &D3DXVECTOR3(mdl[0], mdl[1], mdl[2]), &m); D3DXVec3Normalize(&w, &w);
                    out[0] = w.x; out[1] = w.y; out[2] = w.z;
                };
                toWorldDir(fw, &StudioCur().handAx[f][0]); toWorldDir(ac, &StudioCur().handAx[f][3]); toWorldDir(nm, &StudioCur().handAx[f][6]);
                {
                    const float dv[3] = {cb[0] - W[0], cb[1] - W[1], cb[2] - W[2]};
                    float loc[3], mdl[3];
                    for (int r = 0; r < 3; ++r) loc[r] = Rb[r] * dv[0] + Rb[3 + r] * dv[1] + Rb[6 + r] * dv[2];
                    for (int r = 0; r < 3; ++r) mdl[r] = cur->m[r * 4 + 3] + Rc[r * 3] * loc[0] + Rc[r * 3 + 1] * loc[1] + Rc[r * 3 + 2] * loc[2];
                    D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(mdl[0], mdl[1], mdl[2]), &m);
                    {  // kept as an offset from the end bone (wrist / ankle): the UI draws it at the IK target
                        D3DXVECTOR3 e; D3DXVec3TransformCoord(&e, &D3DXVECTOR3(cur->m[3], cur->m[7], cur->m[11]), &m);
                        w -= e;
                    }
                    StudioCur().handAt[f][0] = w.x; StudioCur().handAt[f][1] = w.y; StudioCur().handAt[f][2] = w.z;
                }
                // her size: the box in metres of the model, so scale it with her (the rows of m are unit * size)
                const float sz = D3DXVec3Length(&D3DXVECTOR3(m._11, m._12, m._13));
                for (float& x : StudioCur().handHalf[f]) x *= sz;
                StudioCur().haveHand[f] = true;
            }
            StudioCur().haveRoot = true;
            {   // her limbs as world segments: a click / box on an arm or a leg picks her (session 33, Vasya)
                static const char* const chains[][5] = {{"Hip", "Waist", "Spine", "Chest", "Neck"},
                    {"Chest", "Shoulder_L", "Arm_L", "Elbow_L", "Wrist_L"}, {"Chest", "Shoulder_R", "Arm_R", "Elbow_R", "Wrist_R"},
                    {"Hip", "Thigh_L", "Knee_L", "Ankle_L", "Toe_L"}, {"Hip", "Thigh_R", "Knee_R", "Ankle_R", "Toe_R"}};
                auto& L = StudioCur().limbs; L.clear();
                for (const auto& ch : chains) {
                    bool have = false; D3DXVECTOR3 prev;
                    for (const char* bnm : ch) {
                        float bp[3];
                        if (!g_chara.BonePosition(bnm, bp)) continue;  // (a missing bone: the chain skips it)
                        D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(bp[0], bp[1], bp[2]), &m);
                        if (have) { const float s6[6] = {prev.x, prev.y, prev.z, w.x, w.y, w.z}; L.insert(L.end(), s6, s6 + 6); }
                        prev = w; have = true;
                    }
                }
                for (int f = 0; f < 2; ++f) {  // wrist -> the hand box's centre (handAt: an offset from the wrist)
                    float wp[3];
                    if (!StudioCur().haveHand[f] || !g_chara.BonePosition(f ? "Wrist_R" : "Wrist_L", wp)) continue;
                    D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(wp[0], wp[1], wp[2]), &m);
                    const float* h = StudioCur().handAt[f];
                    const float s6[6] = {w.x, w.y, w.z, w.x + h[0], w.y + h[1], w.z + h[2]}; L.insert(L.end(), s6, s6 + 6);
                }
            }
            {   // her hip in the world: the orbit pivot when no bone is picked
                float hp[3];
                if (g_chara.BonePosition("Hip", hp)) {
                    D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(hp[0], hp[1], hp[2]), &m);
                    StudioCur().focus[0] = w.x; StudioCur().focus[1] = w.y; StudioCur().focus[2] = w.z;
                    StudioCur().haveFocus = true;
                }
            }
            D3DXMATRIX vp; D3DVIEWPORT9 port;
            g_studioHaveView = false;
            if (g->ViewProjection(vp, port)) {
                {   // the view and her face (Head bone, its bind forward +Z turned with it) for the look target
                    D3DXMATRIX inv;
                    const auto& bn = g_chara.Skeleton().bones;
                    for (int i = 0; i < int(bn.size()); ++i) {
                        if (bn[i].name != "Head") continue;
                        const uma::Mat4* hm = g_chara.BoneMatrixAt(i);
                        if (!hm || !D3DXMatrixInverse(&inv, nullptr, &vp)) break;
                        const float* ib = bn[i].invBind.m;
                        float f[3];  // (world * invBind) * (0, 0, 1): column 2 of the product's rotation
                        for (int r = 0; r < 3; ++r) f[r] = hm->m[r * 4] * ib[2] + hm->m[r * 4 + 1] * ib[6] + hm->m[r * 4 + 2] * ib[10];
                        D3DXVECTOR3 hp, hf;
                        D3DXVec3TransformCoord(&hp, &D3DXVECTOR3(hm->m[3], hm->m[7] + 0.08f, hm->m[11]), &m);
                        D3DXVec3TransformNormal(&hf, &D3DXVECTOR3(f[0], f[1], f[2]), &m);
                        D3DXVec3Normalize(&hf, &hf);
                        memcpy(g_studioVp, &vp, sizeof g_studioVp);
                        memcpy(g_studioInv, &inv, sizeof g_studioInv);
                        g_studioPort[0] = float(port.X); g_studioPort[1] = float(port.Y);
                        g_studioPort[2] = float(port.Width); g_studioPort[3] = float(port.Height);
                        StudioCur().head[0] = hp.x; StudioCur().head[1] = hp.y; StudioCur().head[2] = hp.z;
                        StudioCur().headFwd[0] = hf.x; StudioCur().headFwd[1] = hf.y; StudioCur().headFwd[2] = hf.z;
                        g_studioHaveView = true;
                        break;
                    }
                    // IK targets switched on (or "to the pose"): placed on the hand / foot as drawn now
                    for (int l = 0; l < 4; ++l) {  // elbow / knee targets: 0.4 m out from the joint (studio::PlacePole)
                        if (!StudioCur().pose.ikOn[l] || !StudioCur().pose.poleOn[l] || StudioCur().pose.poleSet[l]) continue;
                        float a[3], b[3], c[3];
                        const char* root = l < 2 ? (l == 0 ? "Arm_L" : "Arm_R") : (l == 2 ? "Thigh_L" : "Thigh_R");
                        if (!g_chara.BonePosition(root, a) || !g_chara.BonePosition(studio::IkMidBone(l), b) ||
                            !g_chara.BonePosition(studio::IkEndBone(l), c)) continue;
                        float at[3];
                        studio::PlacePole(l, a, b, c, 0.4f, at);
                        const D3DXVECTOR3 p(at[0], at[1], at[2]);
                        D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &p, &m);
                        StudioCur().pose.poleTarget[l][0] = w.x; StudioCur().pose.poleTarget[l][1] = w.y; StudioCur().pose.poleTarget[l][2] = w.z;
                        StudioCur().pose.poleSet[l] = true;
                    }
                    if (StudioCur().pose.hipsOn && !StudioCur().pose.hipsSet) {
                        float p[3];
                        if (g_chara.BonePosition("Hip", p)) {
                            D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(p[0], p[1], p[2]), &m);
                            StudioCur().pose.hipsTarget[0] = w.x; StudioCur().pose.hipsTarget[1] = w.y; StudioCur().pose.hipsTarget[2] = w.z;
                            StudioCur().pose.hipsSet = true;
                            for (int k = 0; k < 9; ++k) StudioCur().pose.hipsRot[k] = k % 4 == 0 ? 1.0f : 0.0f;
                        }
                    }
                    for (int l = 0; l < 4; ++l) {
                        if (!StudioCur().pose.ikOn[l] || StudioCur().pose.ikSet[l]) continue;
                        float p[3];
                        if (!g_chara.BonePosition(studio::IkEndBone(l), p)) continue;
                        D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(p[0], p[1], p[2]), &m);
                        StudioCur().pose.ikTarget[l][0] = w.x; StudioCur().pose.ikTarget[l][1] = w.y; StudioCur().pose.ikTarget[l][2] = w.z;
                        StudioCur().pose.ikSet[l] = true;
                        // its orientation now, in the world: rows = the bone's axes (model columns) times her unit rows
                        const auto& sk = g_chara.Skeleton().bones;
                        float* O = StudioCur().pose.ikRot[l];
                        for (int k = 0; k < 9; ++k) O[k] = k % 4 == 0 ? 1.0f : 0.0f;
                        for (int bi = 0; bi < int(sk.size()); ++bi) {
                            if (sk[bi].name != studio::IkEndBone(l)) continue;
                            const uma::Mat4* bm = g_chara.BoneMatrixAt(bi);
                            if (!bm) break;
                            float M[9];
                            for (int r = 0; r < 3; ++r) {
                                D3DXVECTOR3 v(m.m[r][0], m.m[r][1], m.m[r][2]); D3DXVec3Normalize(&v, &v);
                                M[r * 3] = v.x; M[r * 3 + 1] = v.y; M[r * 3 + 2] = v.z;
                            }
                            for (int a = 0; a < 3; ++a) {  // axis a of the bone in model space: column a, unit
                                float ax[3] = {bm->m[a], bm->m[4 + a], bm->m[8 + a]};
                                const float ln = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                                if (ln < 1e-8f) break;
                                for (int c = 0; c < 3; ++c) O[a * 3 + c] = (ax[0] * M[c] + ax[1] * M[3 + c] + ax[2] * M[6 + c]) / ln;
                            }
                            break;
                        }
                    }
                }
                // the picked bone's gizmo: centre, its own axes in the world, a ring ~7 % of the camera distance
                const std::string& sel = g_studioUi.SelectedBone();
                const auto& sb = g_chara.Skeleton().bones;
                for (int i = 0; i < int(sb.size()) && !sel.empty(); ++i) {
                    if (sb[i].name != sel) continue;
                    const uma::Mat4* bm = g_chara.BoneMatrixAt(i);
                    float cam[3];
                    D3DXMATRIX inv;
                    if (!bm || !g->CameraPosition(cam) || !D3DXMatrixInverse(&inv, nullptr, &vp)) break;
                    auto& gz = StudioCur().gizmo;
                    D3DXVECTOR3 c; D3DXVec3TransformCoord(&c, &D3DXVECTOR3(bm->m[3], bm->m[7], bm->m[11]), &m);
                    gz.c[0] = c.x; gz.c[1] = c.y; gz.c[2] = c.z;
                    for (int k = 0; k < 3; ++k) {
                        D3DXVECTOR3 a; D3DXVec3TransformNormal(&a, &D3DXVECTOR3(bm->m[k], bm->m[4 + k], bm->m[8 + k]), &m);
                        D3DXVec3Normalize(&a, &a);
                        gz.ax[k][0] = a.x; gz.ax[k][1] = a.y; gz.ax[k][2] = a.z;
                    }
                    const float dx = cam[0] - c.x, dy = cam[1] - c.y, dz = cam[2] - c.z;
                    gz.r = std::max(0.04f, std::sqrt(dx * dx + dy * dy + dz * dz) * 0.07f);
                    memcpy(gz.vp, &vp, sizeof gz.vp);
                    memcpy(gz.inv, &inv, sizeof gz.inv);
                    gz.port[0] = float(port.X); gz.port[1] = float(port.Y); gz.port[2] = float(port.Width); gz.port[3] = float(port.Height);
                    gz.bone = sel;
                    gz.on = true;
                    break;
                }
                {   // multiple selection: every selected bone's own axes in the world, and whether an ancestor is selected
                    const std::vector<std::string> selAll = g_studioUi.SelectedBones();
                    auto& out = StudioCur().selBones;
                    out.clear();
                    for (const std::string& nm : selAll)
                        for (int i = 0; i < int(sb.size()); ++i) {
                            if (sb[i].name != nm) continue;
                            const uma::Mat4* bm = g_chara.BoneMatrixAt(i);
                            if (!bm) break;
                            studio::PanelData::SelBoneAx e; e.bone = nm;
                            { D3DXVECTOR3 c; D3DXVec3TransformCoord(&c, &D3DXVECTOR3(bm->m[3], bm->m[7], bm->m[11]), &m); e.c[0] = c.x; e.c[1] = c.y; e.c[2] = c.z; }
                            for (int k = 0; k < 3; ++k) {
                                D3DXVECTOR3 a; D3DXVec3TransformNormal(&a, &D3DXVECTOR3(bm->m[k], bm->m[4 + k], bm->m[8 + k]), &m);
                                D3DXVec3Normalize(&a, &a);
                                e.ax[k][0] = a.x; e.ax[k][1] = a.y; e.ax[k][2] = a.z;
                            }
                            for (int p = sb[i].parent, guard = 0; p >= 0 && p < int(sb.size()) && guard < 256 && !e.underSel; p = sb[p].parent, ++guard)
                                for (const std::string& o : selAll) if (o == sb[p].name) { e.underSel = true; break; }
                            out.push_back(e);
                            break;
                        }
                }
                const auto& bones = g_chara.Skeleton().bones;
                const auto& fkGroups = studio::FkGroups();
                for (int gi = 0; gi < int(fkGroups.size()); ++gi)
                    if (gi < studio::kFkGroups && StudioCur().fk.groupOn[gi])  // groups switched off show no dots
                    for (const char* name : fkGroups[gi].bones)
                        for (int i = 0; i < int(bones.size()); ++i) {
                            if (bones[i].name != name) continue;
                            float p[3];
                            if (!g_chara.BonePositionAt(i, p)) break;
                            D3DXVECTOR3 w; D3DXVec3TransformCoord(&w, &D3DXVECTOR3(p[0], p[1], p[2]), &m);
                            D3DXVECTOR4 c; D3DXVec3Transform(&c, &w, &vp);
                            if (c.w <= 0.05f) break;
                            studio::PanelData::BoneDot dot{};
                            dot.bone = name;
                            dot.w[0] = w.x; dot.w[1] = w.y; dot.w[2] = w.z;
                            dot.x = port.X + (c.x / c.w * 0.5f + 0.5f) * port.Width;
                            dot.y = port.Y + (0.5f - c.y / c.w * 0.5f) * port.Height;
                            // Rigify's FK circle: round the bone, a quarter of the way to its first child (no child:
                            // along the parent -> bone line), radius a third of the bone's length
                            float q[3]; bool haveQ = false, toChild = true;
                            for (int k = 0; k < int(bones.size()) && !haveQ; ++k)
                                if (bones[k].parent == i && g_chara.BonePositionAt(k, q)) haveQ = true;
                            if (!haveQ && bones[i].parent >= 0 && g_chara.BonePositionAt(bones[i].parent, q)) { haveQ = true; toChild = false; }
                            dot.ringOk = false;
                            if (haveQ) {
                                float dir[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
                                if (!toChild) for (float& x : dir) x = -x;
                                float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                                if (len > 1e-4f) {
                                    for (float& x : dir) x /= len;
                                    len = std::min(len, 0.4f);
                                    const std::string bn = bones[i].name;
                                    const bool finger = bn.rfind("Thumb", 0) == 0 || bn.rfind("Index", 0) == 0 || bn.rfind("Middle", 0) == 0 ||
                                                        bn.rfind("Ring", 0) == 0 || bn.rfind("Pinky", 0) == 0;
                                    const float rad = finger ? std::max(0.005f, std::min(0.011f, len * 0.3f))  // fingers: small (Vasya)
                                                             : std::max(0.025f, std::min(0.09f, len * 0.33f));
                                    const float ctr[3] = {p[0] + dir[0] * len * 0.25f, p[1] + dir[1] * len * 0.25f, p[2] + dir[2] * len * 0.25f};
                                    const float t[3] = {std::fabs(dir[1]) < 0.9f ? 0.0f : 1.0f, std::fabs(dir[1]) < 0.9f ? 1.0f : 0.0f, 0};
                                    float u[3] = {dir[1] * t[2] - dir[2] * t[1], dir[2] * t[0] - dir[0] * t[2], dir[0] * t[1] - dir[1] * t[0]};
                                    const float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
                                    for (float& x : u) x /= ul;
                                    const float v[3] = {dir[1] * u[2] - dir[2] * u[1], dir[2] * u[0] - dir[0] * u[2], dir[0] * u[1] - dir[1] * u[0]};
                                    dot.ringOk = true;
                                    for (int k = 0; k < 24 && dot.ringOk; ++k) {
                                        const float a = 6.2831853f * k / 24, ca = std::cos(a) * rad, sa = std::sin(a) * rad;
                                        D3DXVECTOR3 pw; D3DXVec3TransformCoord(&pw, &D3DXVECTOR3(ctr[0] + u[0] * ca + v[0] * sa,
                                            ctr[1] + u[1] * ca + v[1] * sa, ctr[2] + u[2] * ca + v[2] * sa), &m);
                                        D3DXVECTOR4 cc; D3DXVec3Transform(&cc, &pw, &vp);
                                        if (cc.w <= 0.05f) { dot.ringOk = false; break; }
                                        dot.ring[k][0] = port.X + (cc.x / cc.w * 0.5f + 0.5f) * port.Width;
                                        dot.ring[k][1] = port.Y + (0.5f - cc.y / cc.w * 0.5f) * port.Height;
                                    }
                                }
                            }
                            StudioCur().dots.push_back(dot);
                            break;
                        }
            }
        }
    }
    if (!reflection && g_cfg.showColliders) BuildColliderLines(*model, m);  // menus too (the garage turntable)
    const auto& batches = *g_lastBatches;
    D3DXMATRIX at; D3DXMatrixTranslation(&at, m._41, m._42, m._43);  // rotation is baked into the vertices
    // first person: her eyes for the next camera update (Head bone, a bit up and forward; looking along her facing)
    if (!extra && !menu && !reflection && g_cfg.firstPerson >= 0) {
        float h[3];
        if (g_chara.BonePosition("Head", h)) {
            D3DXVECTOR3 e, t;
            D3DXVec3TransformCoord(&e, &D3DXVECTOR3(h[0], h[1] + g_cfg.eyeUp, h[2] + g_cfg.eyeForward), &m);
            D3DXVec3TransformCoord(&t, &D3DXVECTOR3(h[0], h[1] + g_cfg.eyeUp - 20.0f * tanf(g_cfg.lookDown * 0.0174533f), h[2] + 20.0f), &m);
            g->SetFirstPersonEye(&e.x, &t.x);
        } else {
            g->SetFirstPersonEye(nullptr, nullptr);
        }
    }
    // looking back in first person: not drawn, as the game hides the car (her tail clipped into the view)
    if (menu || (!g->BlinkHidden(0) && !g->FirstPersonLookingBack())) g->DrawBatches(batches.data(), int(batches.size()), at, g_mode, reflection);
    if (inStudio && !reflection && StudioCur().pose.comicEye >= 0) DrawComicEyes(g_chara, m);
    if (inStudio && !reflection) { StudioCur().outBatches = &batches; StudioCur().outAt = at; }
}

void DrawStudioExtras(game::Game* g, IDirect3DDevice9* dev, bool reflection);
void DrawCallbackInner(bool reflection) {
    game::Game* g = game::Current;
    // NIS heartbeat: a race intro NIS once froze, flicking between 2 frames, with nothing in the log (Vasya
    // 2026-11-13, not reproduced). Once a second while the game drives the car: frames drawn and world clock, so a
    // repeat shows whether drawing or the game's simulation stalled.
    if (!reflection && g_gameDriven) {
        static LARGE_INTEGER last{};
        static int frames = 0;
        static float lastWorld = 0;
        ++frames;
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        double sec = double(now.QuadPart - last.QuadPart) / double(g_freq.QuadPart);
        if (!last.QuadPart || sec > 5.0) { last = now; lastWorld = g_worldTime; frames = 0; sec = 0; }  // a new NIS
        if (sec >= 1.0) {
            printf("[Uma] NIS heartbeat: %d frames in %.1f s, world clock +%.2f s\n", frames, sec, g_worldTime - lastWorld);
            last = now; frames = 0; lastWorld = g_worldTime;
        }
    }
    if (!g_overlay) FollowProfile();  // no overlay point: follow the profile from here
    IDirect3DDevice9* dev = g->Device();
    if (!dev || !g_prepared) return;  // still preparing: she simply isn't drawn yet, nothing waits
    // without the game's overlay point: EndScene hook (or the world draw), checked every frame
    if (!reflection && g_cfg.subtitles && !g_overlay) render::subtitles::Install(dev, g_cfg.subtitleHook);
    if (!g_loadTried) {
        render::subtitles::SetScale(g_cfg.subtitleSize);
        render::subtitles::SetFont(g_dir + "fonts\\", IniString(g_asiBase + ".ini", "Voice", "SubtitleFont", "Conduit ITC"));
        g_loadTried = true;
        LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
        if (g_chara.Prepared() && g_chara.Upload(dev)) {
            std::vector<std::string> files;  // comma-separated names in the NFSUmaData sound folder
            for (size_t a = 0; a < g_cfg.steps.size();) {
                size_t b = g_cfg.steps.find(',', a);
                if (b == std::string::npos) b = g_cfg.steps.size();
                std::string n = g_cfg.steps.substr(a, b - a);
                n.erase(0, n.find_first_not_of(' ')); n.erase(n.find_last_not_of(' ') + 1);
                if (!n.empty()) files.push_back(g_dir + "sound\\" + n);
                a = b + 1;
            }
            if (!files.empty()) g_steps.Load(files);
            g_locomotion.stepPhase = g_cfg.stepPhase;
        }
        QueryPerformanceCounter(&b);
        printf("[Uma] uploaded to the device in %.0f ms (game thread)\n",
               double(b.QuadPart - a.QuadPart) * 1000.0 / double(g_freq.QuadPart));
    }
    if (!g->FrontEnd()) DrawOtherUmas(reflection);
    if (!reflection) g_playerModel = nullptr;
    D3DXMATRIX m;
    if (!g_chara.Ready() || !g->CharacterToWorld(m)) return;
    if (!g->FrontEnd() && !g->PlayerIsCarSlot()) return;  // in the world only on her own car slot
    // studio: placed / turned by the panel (Place), around her own spot (world Z up)
    // (menus too, session 32: the first menu Uma; a second one on the turning car select turntable is not drawn meanwhile)
    if (g->FrontEnd() && g_studio.Open() && !g->FrontEndFirstCar()) return;
    const bool inStudio = g_studio.Open();
    if (inStudio) { g_su = g_scene.empty() ? &StudioCur() : g_scene[0].get(); StudioPlace(g, m, reflection); }
    // outfit = the part fitted to the Uma's menu car (customization Outfit); races keep the last one fitted to that
    // Uma in the menus, else her first outfit (a race started without menus, e.g. FRSFastTest)
    // (called once per Uma car: the car select turntable shows two while it turns)
    const bool menu = g->FrontEnd();
    const int slot = menu ? g->FrontEndSlot() : g->PlayerSlot();
    int o = -1, fitted = -1;
    if (slot >= 0 && slot < int(g_slotOutfits.size()) && g_slotOutfits[slot].count > 0) {
        SlotOutfits& s = g_slotOutfits[slot];
        fitted = menu ? g->FrontEndOutfit() : g->PlayerOutfit();  // in the world: the part on her own car
        if (fitted >= 0 && fitted < s.count) s.last = s.first + fitted;
        o = s.last >= 0 ? s.last : s.first;
    }
    if (inStudio && g_studioOutfit0 >= 0 && slot >= 0 && slot < int(g_slotOutfits.size()) &&
        g_studioOutfit0 >= g_slotOutfits[slot].first && g_studioOutfit0 < g_slotOutfits[slot].first + g_slotOutfits[slot].count)
        o = g_studioOutfit0;  // the studio's pick for her (her car keeps its part)
    if (!reflection) PumpOutfits(dev);
    render::CharacterRenderer* model = SlotModel(slot, o);
    // Menus: once she is on screen, the idle loader fetches the next and previous Uma slots' outfits (the car lists
    // go in slot order), so scrolling to them shows her at once instead of an empty spot while she loads (Vasya,
    // session 15). One load at a time: OutfitModel starts the next only when nothing loads.
    if (menu && !reflection && model && slot >= 0)
        for (int d : {1, -1}) {
            const int ns = slot + d;
            if (ns < 0 || ns >= int(g_slotOutfits.size()) || g_slotOutfits[ns].count <= 0) continue;
            const SlotOutfits& n = g_slotOutfits[ns];
            if (!OutfitModel(n.last >= 0 ? n.last : n.first)) break;  // loading (or failed): one at a time
        }
    if (!reflection) {
        static std::map<int, std::pair<int, const void*>> logged;  // by slot: outfit, model
        auto& l = logged[slot];
        if (l.first != o || l.second != model) {
            printf("[Uma] slot %d outfit %d (%s)%s\n", slot, o, o >= 0 ? g_outfitFolders[o].c_str() : "default",
                   model ? "" : ": loading, not drawn");
            l = {o, model};
        }
    }
    if (!model) {
        if (!menu && g->PlayerIsCarSlot() && !ShowSlots()) g->SetPlayerCarVisible(false);  // still her proxy, not a car to show
        return;
    }
    if (!reflection && !menu) g_playerModel = model;
    g_su = g_scene.empty() ? &StudioCur() : g_scene[0].get();
    if (!reflection) { g_su->model = model; g_su->slot = slot; g_su->outfit = o; g_su->drawnAt = GetTickCount(); }  // hers (Uma 0 is selectable when set)
    g_tailSwayNow = inStudio ? g_su->pose.tailSway : -1;  // keyable in the studio (FeedSprings applies it)
    DrawUmaBody(g, dev, model, m, reflection, inStudio, menu, slot, o, fitted, false);
    if (inStudio) DrawStudioExtras(g, dev, reflection);
    g_su = &StudioActive();
    g_tailSwayNow = -1;
}
// phase 5: the added Umas, each placed by her own pose. Also when Uma 0 is not drawn (a stock car in the menus or the
// world: they stayed "loading", Vasya session 32): DrawCallback draws them after the inner draw returned early.
bool g_extrasDrawn = false;
void DrawStudioExtras(game::Game* g, IDirect3DDevice9* dev, bool reflection) {
    g_extrasDrawn = true;
    if (!reflection) PumpStudioUmas(dev);
    for (size_t i = 1; i < g_scene.size(); ++i) {
        StudioUma& u = *g_scene[i];
        if (!u.model || u.dead) continue;
        g_su = &u;
        D3DXMATRIX mu;
        StudioPlace(g, mu, reflection);
        g_tailSwayNow = u.pose.tailSway;
        DrawUmaBody(g, dev, u.model, mu, reflection, true, false, -1, u.outfit, -1, true);
    }
}
void DrawCallback(bool reflection) {
    g_extrasDrawn = false;
    DrawCallbackInner(reflection);
    game::Game* g = game::Current;
    IDirect3DDevice9* dev = g->Device();
    // a menu frame with two Uma turntable cars calls this twice: the extras once (the first car's call)
    // menus: only in the menu pass (the world flush runs there too: a second copy in the world's light)
    if (g_studio.Open() && !g_extrasDrawn && dev && g_prepared && (g->FrontEnd() ? g->FrontEndFirstCar() : !g->InMenus())) {
        DrawStudioExtras(g, dev, reflection);
        g_su = &StudioActive();
        g_tailSwayNow = -1;
    }
}

// Studio comic eyes: the game's charaemotion eye effects (pfb_eff_chr_emo_eye_000..003, read from their prefabs:
// one quad per eye, 0.05 / 0.05 / 0.06 / 0.04 m, the sparkle tinted (1, 0.91, 0.24), "invert" = the left eye mirrored
// for > < and the ring). Placed at Eye_L / Eye_R, facing along her head (its turn since the bind pose applied to her
// forward +Z / up +Y), pushed out by [depth]. Textures: NFSUmaData\fx\ (deploy.ps1, local assets only).
void DrawComicEyes(const render::CharacterRenderer& c, const D3DXMATRIX& m) {
    struct Fx { const char* file; float size; uint32_t color; bool invert; };
    static const Fx fx[4] = {{"tex_eff_chr_emo_eye_000.png", 0.05f, 0xFFFFFFFF, false},
                             {"tex_eff_chr_emo_eye_001.png", 0.05f, 0xFFFFE83D, false},
                             {"mtl_eff_chr_emo_eye_002.png", 0.06f, 0xFFFFFFFF, true},
                             {"mtl_eff_chr_emo_eye_003.png", 0.04f, 0xFFFFFFFF, true}};
    static IDirect3DTexture9* tex[4] = {};
    static bool tried[4] = {};
    const int k = StudioCur().pose.comicEye;
    if (k < 0 || k > 3) return;
    game::Game* g = game::Current;
    if (!tried[k]) {
        tried[k] = true;
        const std::string f = g_dir + "fx\\" + fx[k].file;
        if (FAILED(D3DXCreateTextureFromFileExA(g->Device(), f.c_str(), D3DX_DEFAULT, D3DX_DEFAULT, D3DX_DEFAULT, 0, D3DFMT_A8R8G8B8,
                                                D3DPOOL_MANAGED, D3DX_DEFAULT, D3DX_DEFAULT, 0, nullptr, nullptr, &tex[k])))
            { tex[k] = nullptr; printf("[Uma] studio comic eyes: %s missing (deploy.ps1 copies assets\\fx_emo)\n", f.c_str()); }
    }
    if (!tex[k]) return;
    const auto& bones = c.Skeleton().bones;
    int head = -1, eye[2] = {-1, -1};
    for (int i = 0; i < int(bones.size()); ++i) {
        if (bones[i].name == "Head") head = i;
        else if (bones[i].name == "Eye_R") eye[0] = i;
        else if (bones[i].name == "Eye_L") eye[1] = i;
    }
    const uma::Mat4* hm = c.BoneMatrixAt(head);
    if (!hm || eye[0] < 0 || eye[1] < 0) return;
    // the head's turn since the bind pose (column vectors): R = world * invBind, applied to forward / up
    const float* w = hm->m;
    const float* ib = bones[head].invBind.m;
    float r[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[i * 3 + j] = w[i * 4 + 0] * ib[0 * 4 + j] + w[i * 4 + 1] * ib[1 * 4 + j] + w[i * 4 + 2] * ib[2 * 4 + j];
    auto turn = [&](float x, float y, float z, D3DXVECTOR3& out) {
        const D3DXVECTOR3 l(r[0] * x + r[1] * y + r[2] * z, r[3] * x + r[4] * y + r[5] * z, r[6] * x + r[7] * y + r[8] * z);
        D3DXVec3TransformNormal(&out, &l, &m);
        D3DXVec3Normalize(&out, &out);
    };
    D3DXVECTOR3 fwd, up, right;
    turn(0, 0, 1, fwd); turn(0, 1, 0, up);
    D3DXVec3Cross(&right, &up, &fwd); D3DXVec3Normalize(&right, &right);
    const float half = fx[k].size * StudioCur().pose.comicSize * 0.5f;
    float corners[2 * 4 * 3];
    for (int s = 0; s < 2; ++s) {
        float p[3];
        if (!c.BonePositionAt(eye[s], p)) return;
        D3DXVECTOR3 e; D3DXVec3TransformCoord(&e, &D3DXVECTOR3(p[0], p[1], p[2]), &m);
        e += fwd * StudioCur().pose.comicDepth;
        // her right eye (s 0) is on the viewer's left; the left one mirrored for the "invert" effects
        // mirrored on her right eye (s 0): the other way showed < > (Vasya 2026-11-22)
        const float mx = fx[k].invert && s == 0 ? -1.0f : 1.0f;
        const D3DXVECTOR3 cx = right * (half * mx), cy = up * half;
        const D3DXVECTOR3 q[4] = {e - cx + cy, e + cx + cy, e + cx - cy, e - cx - cy};
        for (int i = 0; i < 4; ++i) { corners[(s * 4 + i) * 3] = q[i].x; corners[(s * 4 + i) * 3 + 1] = q[i].y; corners[(s * 4 + i) * 3 + 2] = q[i].z; }
    }
    g->DrawQuads(tex[k], corners, 2, fx[k].color);
}

// Stack words that point into a module's code, as module+offset (a rough backtrace without symbols).
void PrintStack(const uintptr_t* sp, int words) {
    for (int i = 0; i < words; ++i) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(sp + i, &mi, sizeof mi) || mi.State != MEM_COMMIT) break;
        HMODULE m = nullptr; char name[MAX_PATH];
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCSTR)sp[i], &m) || !m) continue;
        if (!VirtualQuery((void*)sp[i], &mi, sizeof mi) || !(mi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE))) continue;
        GetModuleFileNameA(m, name, MAX_PATH);
        printf("  +%03X %08X %s+%X\n", i * 4, unsigned(sp[i]), strrchr(name, '\\') + 1, unsigned(sp[i] - uintptr_t(m)));
    }
}

// An access violation inside ntdll (heap corruption: no crash handler gets to write a dump) writes NFSUma_crash.dmp
// and the code addresses on the stack to the log, once.
LONG CALLBACK CrashCatcher(EXCEPTION_POINTERS* ep) {
    static std::atomic<bool> done{false};
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    HMODULE mod = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)ep->ExceptionRecord->ExceptionAddress, &mod);
    if (mod != GetModuleHandleA("ntdll.dll") || done.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;
    printf("[Uma] access violation in ntdll at %p (reading %p), stack:\n", ep->ExceptionRecord->ExceptionAddress,
           (void*)ep->ExceptionRecord->ExceptionInformation[1]);
    PrintStack((const uintptr_t*)ep->ContextRecord->Esp, 512);
    HANDLE f = CreateFileA((g_runDir + "NFSUma_crash.dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), ep, FALSE};
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpWithIndirectlyReferencedMemory, &mei, nullptr, nullptr);
        CloseHandle(f);
        printf("[Uma] dump written: %sNFSUma_crash.dmp\n", g_runDir.c_str());
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void Init(HMODULE self) {
    char path[MAX_PATH]; GetModuleFileNameA(self, path, MAX_PATH);
    std::string p = path;
    g_dir = p.substr(0, p.find_last_of('\\') + 1) + "NFSUmaData\\";
    g_asiBase = p.substr(0, p.find_last_of('.'));  // ...\Scripts\UmaNFS
    // one folder per run: Scripts\NFSUmaLogs\<date>_<time>\NFSUma.log (+ NFSUma_crash.dmp), newest kLogRuns kept
    // (Vasya 2026-11-12: a restart overwrote the log of a run worth looking at)
    {
        const std::string logs = p.substr(0, p.find_last_of('\\') + 1) + "NFSUmaLogs\\";
        CreateDirectoryA(logs.c_str(), nullptr);
        std::vector<std::string> runs;
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA((logs + "*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.') runs.push_back(fd.cFileName);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        std::sort(runs.begin(), runs.end());  // names sort by time
        constexpr size_t kLogRuns = 20;
        for (size_t i = 0; i + kLogRuns <= runs.size(); ++i) {  // room for this run
            const std::string dir = logs + runs[i] + "\\";
            HANDLE g = FindFirstFileA((dir + "*").c_str(), &fd);
            if (g != INVALID_HANDLE_VALUE) {
                do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileA((dir + fd.cFileName).c_str()); }
                while (FindNextFileA(g, &fd));
                FindClose(g);
            }
            RemoveDirectoryA(dir.c_str());
        }
        SYSTEMTIME st; GetLocalTime(&st);
        char name[32];
        snprintf(name, sizeof name, "%04d-%02d-%02d_%02d-%02d-%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        g_runDir = logs + name + "\\";
        if (!CreateDirectoryA(g_runDir.c_str(), nullptr)) g_runDir = p.substr(0, p.find_last_of('\\') + 1);
    }
    FILE* f = nullptr;
    freopen_s(&f, "NUL", "w", stdout);  // gives stdout a descriptor, then point it at a log others can read
    if (FILE* log = _fsopen((g_runDir + "NFSUma.log").c_str(), "w", _SH_DENYNO)) _dup2(_fileno(log), _fileno(stdout));
    setvbuf(stdout, nullptr, _IONBF, 0);
    printf("[Uma] NFS Umamusume " NFSUMA_VERSION " (built " __DATE__ " " __TIME__ ")\n");
    QueryPerformanceFrequency(&g_freq); QueryPerformanceCounter(&g_t0);
    AddVectoredExceptionHandler(1, CrashCatcher);
    LoadConfig();
    game::Current = game::Detect();
    // [Render] DrawBeforeWorld: 1 = the Umas before the world's flush (car windows in front of her, session 32), 0 = after
    if (game::Current) game::Current->SetDrawBeforeWorld(IniInt(g_asiBase + ".ini", "Render", "DrawBeforeWorld", 1) != 0);
    if (!game::Current) { printf("[Uma] unsupported game exe, doing nothing\n"); return; }
    printf("[Uma] %s detected\n", game::Current->Name());
    // Car slots (Phase 3): Scripts\NFSUmaData\slots.json (session 16; was [CarSlots] SlotN lines), extra car types
    // added before the game loads its car table, in file order:
    // {"slots": [{"name": NAME, "donor": stock type, "display": menu name, "outfits": [{"name", "folder"}, ...]}]}
    std::vector<game::Game::CarSlot> slots;
    core::Json slotList;
    if (FILE* f = _fsopen((g_dir + "slots.json").c_str(), "rb", _SH_DENYNO)) {
        std::string text;
        char buf[65536];
        for (size_t got; (got = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, got);
        fclose(f);
        std::string err;
        slotList = core::Json::Parse(text, &err);
        if (!err.empty()) printf("[Uma] slots.json: %s - no Uma slots\n", err.c_str());
    } else printf("[Uma] no %sslots.json - no Uma slots\n", g_dir.c_str());
    for (const core::Json& js : slotList["slots"].a) {
        if (slots.size() >= 255) break;  // Unlimiter's car type limit; the part type table check is in InstallCarSlots
        const std::string& name = js["name"].str();
        if (name.empty() || js["donor"].str().empty()) continue;
        game::Game::CarSlot s{};
        strncpy_s(s.name, name.c_str(), _TRUNCATE);
        strncpy_s(s.donor, js["donor"].str().c_str(), _TRUNCATE);
        strncpy_s(s.display, js["display"].str().empty() ? s.name : js["display"].str().c_str(), _TRUNCATE);
        strncpy_s(s.files, (g_dir + s.name + "\\UG2\\").c_str(), _TRUNCATE);  // DBM.bin, GEOMETRY.BIN
        // outfits: the customization Outfit list; folder = a character folder in NFSUmaData\<SLOT>\outfits\ with
        // <folder>.umamdl and its own clips (built by tools/extractor)
        const int first = int(g_outfitFolders.size());
        std::string names;
        for (const core::Json& o : js["outfits"].a) {
            const std::string& item = o["name"].str();
            if (item.empty()) continue;
            const std::string& folder = o["folder"].str();
            names += (names.empty() ? "" : "|") + item;
            g_outfitFolders.push_back(folder.empty() ? folder : std::string(s.name) + "\\outfits\\" + folder);
            g_outfitNames.push_back(item);
        }
        g_slotOutfits.push_back({first, int(g_outfitFolders.size()) - first, -1});
        g_slotNames.push_back(s.name);
        g_slotDisplay.push_back(s.display);
        // her height (cm, master.mdb chara_data.scale; session 32: all Umas were one size): model x height / 160.7529,
        // UmaViewer's SetHeight. Missing (an old slots.json): 1
        g_slotScale.push_back(js["height"].n > 50 ? float(js["height"].n) / 160.7529f : 1.0f);
        g_outfitFailed.resize(g_outfitFolders.size());  // OutfitModel may run (reflection pass) before PumpOutfits
        strncpy_s(s.outfits, names.c_str(), _TRUNCATE);
        slots.push_back(s);
    }
    printf("[Uma] slots.json: %d Uma slots, %d outfits\n", int(slots.size()), int(g_outfitFolders.size()));
    // The default model ([Character] Folder) is one particular Uma, Special Week. A player who extracted others only had
    // no default, and nothing at all was drawn for the player's Uma (player report 2027-01-01): the first installed
    // outfit takes its place.
    auto installed = [](const std::string& folder, const std::string& model) {
        return GetFileAttributesA((g_dir + folder + "\\" + model).c_str()) != INVALID_FILE_ATTRIBUTES;
    };
    if (!installed(g_cfg.chara, g_cfg.model))
        for (const std::string& f : g_outfitFolders) {
            const std::string model = f.substr(f.find_last_of('\\') + 1) + ".umamdl";
            if (f.empty() || !installed(f, model)) continue;
            printf("[Uma] default model %s is not installed: using %s\n", g_cfg.chara.c_str(), f.c_str());
            g_cfg.chara = f; g_cfg.model = model;
            break;
        }
    game::Current->InstallCarSlots(slots.data(), int(slots.size()));
    // [Studio] SpareCars: traffic cars made at every session, traffic off too - the studio's added cars borrow them
    game::Current->SetSpareTrafficCars(IniInt(g_asiBase + ".ini", "Studio", "SpareCars", 4));
    // added cars: 11 at most, fixed (session 35, Vasya: no setting - more would need more traffic cars than the game makes)
    game::Current->SetStudioCarRoom(11);
    {  // [AI] Opponents=match|mixed|cars|umas (default match)
        std::string m = IniString(g_asiBase + ".ini", "AI", "Opponents", "match");
        for (auto& c : m) c = char(tolower(c));
        game::Current->SetAiOpponents(m == "umas" ? 2 : m == "mixed" ? 1 : m == "cars" ? 0 : 3);
    }
    {  // Phase 4 training: start stats / gains per slot, the performance shop of an Uma slot trains her
        const std::string ini = g_asiBase + ".ini";
        g_training.Init(g_dir, g_slotNames, IniInt(ini, "Training", "PriceBase", 750),
                        IniInt(ini, "Training", "PricePerLevel", 250));
        g_training.SetGainScale(float(IniInt(ini, "Training", "GainScale", 5)));
        game::Game::TrainingMenu menu;
        // the car being customized owns the training (its id); a car's first training gives it one
        menu.rowLabel = [](int slot, int row) {
            return g_training.RowLabel(slot, game::Current->FrontEndTrainingId(), row);
        };
        menu.confirmText = [](int slot, int row) {
            return g_training.ConfirmText(slot, game::Current->FrontEndTrainingId(), row);
        };
        menu.noCashText = [](int slot, int row) {
            return g_training.NoCashText(slot, game::Current->FrontEndTrainingId(), row);
        };
        menu.maxedText = [](int slot, int row) {
            return g_training.MaxedText(slot, game::Current->FrontEndTrainingId(), row);
        };
        menu.maxed = [](int slot, int row) { return g_training.Maxed(slot, game::Current->FrontEndTrainingId(), row); };
        menu.price = [](int slot, int row) { return g_training.Price(slot, game::Current->FrontEndTrainingId(), row); };
        menu.train = [](int slot, int row) {
            uint32_t id = game::Current->FrontEndTrainingId();
            if (!id) {
                id = g_training.NewId();
                game::Current->SetFrontEndTrainingId(id);
                printf("[Uma] training: new car id %08X (slot %d)\n", id, slot);
            }
            g_training.Train(slot, id, row);
            g_statsDirty = true;
        };
        menu.unsaved = [] { return g_training.Unsaved(); };
        menu.saved = [](const char* profile) { g_training.Save(TrainingFile(profile)); };
        menu.deleted = [](const char* profile) {
            if (DeleteFileA(TrainingFile(profile).c_str())) printf("[Uma] training of deleted profile %s removed\n", profile);
        };
        game::Current->InstallTraining(menu);
        // stat bars where the stock screens show a car's ratings: fill = stat / 1200 (Uma's top), rank letter
        game::Game::StatBars bars;
        bars.get = [](int slot, uint32_t id, float fill[5], const char* rank[5]) {
            if (!g_training.Has(slot)) return false;
            const gameplay::UmaStats s = g_training.Stats(slot, id);
            const float v[5] = {s.speed, s.stamina, s.power, s.guts, s.wit};
            for (int i = 0; i < 5; ++i) {
                fill[i] = std::clamp(v[i] / 1200.0f, 0.0f, 1.0f);
                rank[i] = gameplay::Training::Rank(v[i]);
            }
            return true;
        };
        bars.after = [](int slot, uint32_t id, int row, float fill[5]) {
            if (!g_training.Has(slot)) return false;
            const gameplay::UmaStats s = g_training.Stats(slot, id);
            const float v[5] = {s.speed, s.stamina, s.power, s.guts, s.wit};
            float g[5];
            g_training.Gains(slot, id, row, g);
            for (int i = 0; i < 5; ++i) fill[i] = std::clamp((v[i] + g[i]) / 1200.0f, 0.0f, 1.0f);
            return true;
        };
        game::Current->InstallStatBars((g_dir + "fng").c_str(), bars);
    }
    if (g_cfg.gauge && g_cfg.runner) game::Current->InstallHudGauge();
    if (g_cfg.firstPerson >= 0) game::Current->InstallFirstPerson(g_cfg.firstPerson);
    if (g_cfg.voice) game::Current->InstallVoiceEvents({&OnNis, &OnGo, &OnFinish, &OnMessage});
    if (HANDLE t = CreateThread(nullptr, 0, PrepareThread, nullptr, 0, nullptr)) CloseHandle(t);  // her models, now
    if (GetFileAttributesA((g_asiBase + ".profile").c_str()) != INVALID_FILE_ATTRIBUTES) {
        printf("[Uma] PROFILE thread created\n");
        if (HANDLE t = CreateThread(nullptr, 0, ProfileThread, nullptr, 0, nullptr)) CloseHandle(t);
    }
    game::Current->Install(&DrawCallback);
    g_overlay = game::Current->InstallOverlay(&OverlayCallback);
    if (g_cfg.runner && !game::Current->InstallSimTick(&SimTick)) printf("[Uma] runner: no sim tick hook\n");
    if (g_cfg.runner) game::Current->SetPlayerEngineMuted(true);
    game::Current->SetFootOffset(float(atof(IniString(g_asiBase + ".ini", "Render", "FootOffset", "0").c_str())));
    game::Current->SetOutlineWidth(float(atof(IniString(g_asiBase + ".ini", "Render", "OutlineWidth", "0.0008").c_str())));
    game::Current->SetGroundLightStrength(float(atof(IniString(g_asiBase + ".ini", "Render", "GroundLightStrength", "1.0").c_str())));
}

// Debug: Scripts\NFSUma.profile = sample the game thread's EIP (~1 kHz) for 20 s once the world runs, then log the
// hottest 64-byte code blocks (map them to functions in IDA). Game-agnostic.
void CopyStack(uint32_t* out, size_t bytes, uintptr_t esp) {
    __try { memcpy(out, (const void*)esp, bytes); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

DWORD WINAPI ProfileThread(LPVOID) {
    std::map<uint32_t, int> callers;
    while (!g_gameThreadId) Sleep(200);
    HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, g_gameThreadId);
    printf("[Uma] PROFILE start, thread %lu, handle %p\n", g_gameThreadId.load(), th);
    if (!th) return 0;
    timeBeginPeriod(1);
    std::map<uint32_t, int> hits;
    int total = 0;
    for (DWORD end = GetTickCount() + 6000; GetTickCount() < end; Sleep(1)) {
        if (SuspendThread(th) == DWORD(-1)) break;
        CONTEXT c{}; c.ContextFlags = CONTEXT_CONTROL;
        const bool ok = GetThreadContext(th, &c) != 0;
        uint32_t stack[1024] = {};
        if (ok) CopyStack(stack, sizeof stack, c.Esp);
        ResumeThread(th);  // before any allocation: the game thread may hold the heap lock
        if (ok) { ++hits[c.Eip & ~63u]; ++total; }
        // callers of the hot code (Scripts\NFSUma.profile range: 0x5D6000..0x5E1000 = zone polygon lookups): count
        // stack words that are return addresses (preceded by an E8 call) in the game's code
        if (ok && c.Eip >= 0x5D6000 && c.Eip < 0x5E1000)
            for (uint32_t w : stack)
                if (w > 0x401005 && w < 0x790000 && *(const uint8_t*)(w - 5) == 0xE8) ++callers[w];
    }
    timeEndPeriod(1);
    CloseHandle(th);
    std::vector<std::pair<int, uint32_t>> v;
    for (auto& [a, n] : hits) v.push_back({n, a});
    std::sort(v.rbegin(), v.rend());
    printf("[Uma] PROFILE %d samples, top blocks:\n", total);
    for (size_t i = 0; i < v.size() && i < 50; ++i)
        printf("[Uma] PROFILE %08X %5d %5.1f%%\n", v[i].second, v[i].first, 100.0 * v[i].first / std::max(total, 1));
    v.clear();
    for (auto& [a, n] : callers) v.push_back({n, a});
    std::sort(v.rbegin(), v.rend());
    for (size_t i = 0; i < v.size() && i < 60; ++i) printf("[Uma] PROFILE caller %08X %5d\n", v[i].second, v[i].first);
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE self, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) Init(self);
    if (reason == DLL_PROCESS_DETACH && reserved) {  // process exit: who called ExitProcess is on this stack
        printf("[Uma] process exiting, stack:\n");
        PrintStack((const uintptr_t*)_AddressOfReturnAddress(), 1024);
    }
    return TRUE;
}

namespace {
float StudioNearFor(const float* e) {
    float nearClip = g_studio.nearClip;
    if (!g_studio.nearAuto) return nearClip;
    float dmin = 1e9f;
    for (auto& up : g_scene) {
        const StudioUma& u = *up;
        if (u.dead || !u.haveRoot) continue;
        float ab[3], ap[3], l2 = 0, d = 0;
        for (int k = 0; k < 3; ++k) { ab[k] = u.head[k] - u.root[k]; ap[k] = e[k] - u.root[k]; l2 += ab[k] * ab[k]; d += ap[k] * ab[k]; }
        const float s = l2 > 1e-6f ? std::max(0.0f, std::min(1.0f, d / l2)) : 0;
        float q = 0;
        for (int k = 0; k < 3; ++k) { const float c = ap[k] - ab[k] * s; q += c * c; }
        dmin = std::min(dmin, std::sqrt(q) - 0.35f);
    }
    return dmin >= 1.0f ? 0 : std::max(0.03f, std::min(0.5f, dmin * 0.5f));
}
}  // namespace
