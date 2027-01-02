#include <sys/mman.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "AreaHistory.hpp"
#include "AvatarSettings.hpp"
#include "CameraConfig.hpp"
#include "CullingMask.hpp"
#include "FramePacer.hpp"
#include "JsonFile.hpp"
#include "MediaClock.hpp"
#include "MovementScript.hpp"
#include "PoseMath.hpp"
#include "Scenes.hpp"
#include "beatsaber-hook/shared/inline-hook/And64InlineHook.hpp"

using namespace Qamera2;

static int failures = 0;
static void Check(bool ok, char const* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        failures++;
    }
}
static bool Near(float a, float b) { return std::abs(a - b) < 1e-4f; }

static void MediaClockTests() {
    MediaClock c;
    c.Start(1000);
    Check(c.Elapsed(1500) == 500, "clock runs from start");
    c.Pause(2000);
    Check(c.Elapsed(9000) == 1000, "clock stands still while paused");
    c.Pause(3000);
    c.Resume(5000);
    Check(c.Elapsed(6000) == 2000, "clock resumes where it paused");
    c.Resume(7000);
    Check(c.Elapsed(7000) == 3000, "clock ignores resume while running");
    c.Pause(8000);
    c.Resume(8500);
    Check(c.Elapsed(9000) == 4500, "clock adds up several pauses");
    c.Start(0);
    Check(!c.Paused() && c.Elapsed(10) == 10, "clock restart clears pauses");
}

static char const* const kCamera2Json = R"({
  "type": "Positionable",
  "worldCamVisibility": "HiddenWhilePlaying",
  "FOV": 75.0,
  "layer": 3,
  "antiAliasing": 2,
  "renderScale": 1.3,
  "orthographic": false,
  "farZ": 1000.0,
  "nearZ": 0.02,
  "visibleObjects": { "Walls": "Transparent", "Debris": false, "UI": true, "Avatar": true, "Floor": true,
                      "CutParticles": true, "Notes": "ForceCustomNotes", "EverythingElse": true, "Sabers": true },
  "viewRect": { "x": 0.7, "y": 0.0, "width": 0.3, "height": 0.3, "locked": false },
  "Smoothfollow": { "position": 6.0, "rotation": 3.0, "pivotingOffset": false,
                    "limits": { "pos_x": "-Infinity:Infinity", "rot_z": "0:0", "pos_y": "1:" } },
  "Follow360": { "enabled": false, "smoothing": 5.0 },
  "VMCProtocol": { "mode": "Disabled" },
  "targetPos": { "x": 1.5, "y": 1.2, "z": -2.0 },
  "targetRot": { "x": 10.0, "y": -30.0, "z": 0.0 },
  "MovementScript": { "scriptList": ["orbit", "sweep"], "fromOrigin": false, "enableInMenu": false }
})";

static void CameraConfigTests() {
    std::string error;
    auto c = ParseCamera("Side", kCamera2Json, &error);
    Check(c.has_value(), "Camera2 file parses");
    if (!c) return;
    Check(c->name == "Side" && c->type == CameraType::Positionable, "name and type");
    Check(Near(c->fov, 75) && c->layer == 3 && Near(c->nearZ, 0.02f), "fov, layer, near plane");
    Check(Near(c->farZ, 5000), "far plane of 1000+ becomes 5000, as in Camera2");
    Check(c->visible.walls == WallVisibility::Transparent && !c->visible.debris, "walls and debris");
    Check(c->visible.avatar == AvatarVisibility::Visible, "old bool avatar setting reads as Visible");
    Check(c->visible.notes == NoteVisibility::ForceCustomNotes, "note visibility by name");
    Check(Near(c->viewRect.x, 0.7f) && Near(c->viewRect.width, 0.3f), "view rect");
    Check(Near(c->smoothFollow.position, 6) && !c->smoothFollow.pivotingOffset, "smooth follow");
    Check(!c->smoothFollow.posX.IsSet(), "infinite bounds are unset");
    Check(c->smoothFollow.rotZ.IsSet() && Near(c->smoothFollow.rotZ.min, 0) && Near(c->smoothFollow.rotZ.max, 0), "0:0 bounds");
    Check(Near(c->smoothFollow.posY.min, 1) && std::isinf(c->smoothFollow.posY.max), "open upper bound");
    Check(!c->follow360.enabled && Near(c->follow360.smoothing, 5), "follow 360");
    Check(Near(c->targetPos[0], 1.5f) && Near(c->targetRot[1], -30), "target pose");
    Check(c->movement.scripts.size() == 2 && !c->movement.fromOrigin, "movement scripts");

    auto defaults = ParseCamera("Empty", "{}", &error);
    Check(defaults && defaults->type == CameraType::FirstPerson && Near(defaults->fov, 90), "Camera2 defaults");
    Check(!ParseCamera("Bad", "[1,2]", &error).has_value(), "non-object rejected");
    auto def = ParseCamera("Main", DefaultCameraJson(), &error);
    Check(def && def->type == CameraType::Positionable && Near(def->targetPos[2], -2.8f), "Qamera2 default camera parses");
    Check(ParseCamera("Num", R"({"type": 2})", &error)->type == CameraType::Positionable, "numeric enum");
    Check(!ParseRange("Infinity:Infinity").IsSet() && !ParseRange("-Infinity:-Infinity").IsSet(),
          "infinite bounds with the wrong sign cannot make a camera position infinite");
    Check(ParseRange("-Infinity:2").max == 2 && ParseRange("1:Infinity").min == 1,
          "valid one-sided infinite bounds still load");
}

static void CameraStyleTests() {
    using enum CameraStyle;
    struct { CameraStyle style; CanvasLayout::Area area; } const styles[]{
        {Default, {0, 0, 1, 1}}, {Side, {0, 0, .195f, .395f}}, {Back, {.8f, 0, .2f, .3f}},
        {ThirdPerson, {0, 0, 1.f / 3, 1.f / 3}}, {Avatar, {0, 0, 1.f / 3, 1.f / 3}}};
    for (auto const& [style, area] : styles) {
        auto const camera = ParseCamera("New", CameraStyleJson(style, 3).value_or(""), nullptr);
        Check(camera && camera->layer == 3 && Near(camera->viewRect.x, area.x) && Near(camera->viewRect.y, area.y) &&
              Near(camera->viewRect.width, area.width) && Near(camera->viewRect.height, area.height), "a new camera has its style's place");
    }
}

static void ExcludeAvatarsTests() {
    auto const selfie = ParseCamera("Selfie", R"({"visibleObjects": {"Avatar": "ForceVisibleInFP"}})", nullptr);
    auto edited = *selfie;
    edited.visible.excludeAvatars = true;
    auto const json = PatchCameraJson(R"({"visibleObjects": {"Avatar": "ForceVisibleInFP"}})", *selfie, edited);
    auto const saved = ParseCamera("Selfie", json.value_or(""), nullptr);
    Check(!selfie->visible.excludeAvatars && saved && saved->visible.excludeAvatars, "excluding avatars survives saving");
    Check(saved && saved->visible.avatar == AvatarVisibility::ForceVisibleInFP, "and leaves the avatar setting as it was");
}

static void CameraEditTests() {
    auto const original = ParseCamera("Side", kCamera2Json, nullptr);
    if (!original) return;
    auto edited = *original;
    edited.fov = 81;
    edited.viewRect.width = .25f;
    edited.targetPos[1] = 2.25f;
    edited.visible.walls = WallVisibility::Hidden;
    edited.smoothFollow.posX = ParseRange("-1:");
    auto const json = PatchCameraJson(kCamera2Json, *original, edited);
    Check(json.has_value(), "camera edit serializes");
    if (!json) return;
    rapidjson::Document saved;
    saved.Parse(json->c_str());
    Check(!saved.HasParseError() && saved.IsObject(), "camera edit yields an object");
    if (!saved.IsObject()) return;
    Check(saved.HasMember("VMCProtocol") && saved["antiAliasing"].GetInt() == 2 &&
          saved["viewRect"].HasMember("locked") && saved["MovementScript"].HasMember("enableInMenu"),
          "camera edit preserves PC-only fields, including nested fields");
    Check(saved["visibleObjects"]["Avatar"].IsBool() && saved["farZ"].GetFloat() == 1000.0f,
          "camera edit preserves the representation of untouched settings");
    auto const roundTrip = ParseCamera("Side", *json, nullptr);
    Check(roundTrip && Near(roundTrip->fov, 81) && Near(roundTrip->viewRect.width, .25f) &&
          Near(roundTrip->targetPos[1], 2.25f) && roundTrip->visible.walls == WallVisibility::Hidden &&
          roundTrip->smoothFollow.posX == edited.smoothFollow.posX, "camera edit round trips settings and pose");
    Check(!PatchCameraJson("{", *original, edited), "camera edit rejects malformed source");
}

static void SceneTests() {
    std::vector<std::string> const cams = {"Main", "Side", "Top"};
    auto none = ParseScenes("{}");
    Check(ResolveCameras(none, {SceneType::Playing, SceneType::Menu}, cams) == cams, "no Scenes.json: every camera");
    Check(none.usable && !ParseScenes("[]").usable && !ParseScenes(R"({"customScenes": []})").usable, "a Scenes.json of the wrong shape is flagged");

    auto def = ParseScenes(DefaultScenesJson());
    Check(def.scenes.size() == std::size(kSceneNames), "default Scenes.json lists every scene");
    Check(ResolveCameras(def, {SceneType::Playing, SceneType::Menu}, cams) == cams, "empty scenes: every camera");

    auto s = ParseScenes(R"({"scenes": {"Menu": ["Main"], "Playing": ["Side", "Gone"], "Playing360": ["Gone"]},
                            "customScenes": {"Wide": ["Top"]}})");
    Check(ResolveCameras(s, {SceneType::Playing, SceneType::Menu}, cams) == std::vector<std::string>{"Side"}, "Playing list, missing camera skipped");
    Check(ResolveCameras(s, {SceneType::Playing360, SceneType::Playing, SceneType::Menu}, cams) == std::vector<std::string>{"Side"},
          "360 list without existing cameras falls through to Playing");
    Check(ResolveCameras(s, {SceneType::Replay, SceneType::Menu}, cams) == std::vector<std::string>{"Main"}, "falls back to Menu");
    Check(s.customScenes.at("Wide") == std::vector<std::string>{"Top"}, "custom scenes parse");
}

static void MovementTests() {
    Check(Near(EaseInOutCubic01(0), 0) && Near(EaseInOutCubic01(0.5f), 0.5f) && Near(EaseInOutCubic01(1), 1), "easing ends and middle");
    Check(EaseInOutCubic01(0.25f) < 0.25f && EaseInOutCubic01(0.75f) > 0.75f, "easing is slow at both ends");

    auto s = ParseMovementScript(R"({"syncToSong": false, "loop": true, "frames": [
        {"position": {"x": 0, "y": 1, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "duration": 0, "holdTime": 1},
        {"position": {"x": 2, "y": 1, "z": 0}, "rotation": {"x": 0, "y": 90, "z": 0}, "FOV": 60, "duration": 2, "holdTime": 1, "transition": "Eased"}
    ]})");
    Check(s && s->frames.size() == 2 && Near(s->duration, 4), "Camera2 script timing");
    if (!s) return;
    Check(Near(s->frames[1].startTime, 1) && Near(s->frames[1].transitionEndTime, 3), "frame start and end");

    MovementPlayer p(&*s);
    int reached = -1;
    auto onReached = [&](int i, bool) { reached = i; };
    auto a = p.Update(0.5f, std::nullopt, onReached);
    Check(!a && reached == 0, "holding the first frame");
    a = p.Update(1.5f, std::nullopt, onReached);
    Check(a && a->first == 1 && Near(a->second, 0.5f), "halfway through an eased transition");
    a = p.Update(1.5f, std::nullopt, onReached);
    Check(!a && reached == 1, "frame 1 reached");
    reached = -1;
    a = p.Update(1.0f, std::nullopt, onReached);
    Check(!a && reached == 0, "loops back to the start");

    int calls = 0;
    auto counted = [&](int, bool) { calls++; };
    MovementPlayer hold(&*s);
    hold.Update(3.2f, std::nullopt, counted);
    calls = 0;
    hold.Update(.2f, std::nullopt, counted);
    hold.Update(.2f, std::nullopt, counted);
    Check(calls == 0, "a hold at the end reaches no keyframe again");
    auto songLoop = *s;
    songLoop.syncToSong = true;
    MovementPlayer song(&songLoop);
    song.Update(0, 4.5f, counted);
    calls = 0;
    song.Update(0, 4.6f, counted);
    song.Update(0, 4.7f, counted);
    Check(calls == 0, "a song-synced loop keeps its place in later passes");

    auto pan = ParseMovementScript(R"({"loop": true, "frames": [
        {"position": {"x": 0}, "duration": 1}, {"position": {"x": 10}, "duration": 1}]})");
    if (pan) {
        float fromX = -1;
        auto from = [&](int i, bool) { fromX = pan->frames[i].position[0]; };
        MovementPlayer play(&*pan);
        auto start = play.Update(.5f, std::nullopt, from);
        auto const studio = ScriptPointAt(*pan, .5f);
        Check(start && start->first == 0 && Near(start->second, .5f) && Near(fromX, 10) && studio.from == 1 && studio.to == 0,
              "a looping script starts from its last keyframe, as the studio shows it");
        play.Update(1.4f, std::nullopt, from);
        auto next = play.Update(.2f, std::nullopt, from);
        Check(next && next->first == 0 && Near(next->second, .1f) && Near(fromX, 10),
              "a pass ending between updates reaches its last keyframe first");
    } else {
        Check(false, "looping pan parses");
    }

    auto cp = ParseMovementScript(R"({"ActiveInPauseMenu": "true", "Movements": [
        {"StartPos": {"x": "0", "y": "1", "z": "0", "FOV": "70"}, "StartRot": {"x": 0, "y": 0, "z": 0},
         "EndPos": {"x": 1, "y": 1, "z": 0}, "EndRot": {"x": 0, "y": 45, "z": 0}, "Duration": 2, "Delay": 1, "EaseTransition": "true"}
    ]})");
    Check(cp && cp->frames.size() == 2 && !cp->syncToSong && cp->activeInPause, "CameraPlus script converts to two frames");
    auto bad = ParseMovementScript(R"({"Movements": [{"StartPos": {"x": "NaN", "y": "inf", "z": 1e39}, "EndPos": {"x": 1}, "Duration": "nan"}]})");
    Check(bad && Near(bad->frames[0].position[0], 0) && Near(bad->frames[0].position[1], 0) && Near(bad->frames[0].position[2], 0) &&
              Near(bad->duration, 0),
          "NaN and infinity in a script read as missing");
    Check(!ParseMovementScript(R"({"frames": [{"duration": 3e38}, {"duration": 3e38}]})").has_value(),
          "a script whose times add up past a float is rejected");
    if (cp) Check(Near(cp->frames[0].fov, 70) && cp->frames[1].eased && Near(cp->duration, 3), "CameraPlus fields");
    Check(!ParseMovementScript(R"({"frames": []})").has_value(), "script without frames rejected");

    auto noted = ParseMovementScript(R"({"notes": "Movements", "frames": [
        {"position": {"x": 1, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "duration": 1}]})");
    Check(noted && noted->frames.size() == 1, "a Camera2 script that mentions Movements stays a Camera2 script");

    auto once = ParseMovementScript(R"({"syncToSong": false, "loop": false, "frames": [
        {"position": {"x": 0, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "duration": 0, "holdTime": 0},
        {"position": {"x": 10, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "duration": 1, "holdTime": 0}
    ]})");
    Check(once && Near(once->duration, 1), "one-second script");
    if (once) {
        MovementPlayer q(&*once);
        reached = -1;
        q.Update(0.98f, std::nullopt, onReached);
        q.Update(0.04f, std::nullopt, onReached);
        Check(reached == 1, "a frame past the end of a non-looping script lands on its last keyframe");
        reached = -1;
        Check(!q.Update(0.5f, std::nullopt, onReached) && reached == -1, "a finished script stays put");
    }

    auto synced = ParseMovementScript(R"({"syncToSong": true, "loop": false, "frames": [
        {"position": {"x": 0, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "duration": 0, "holdTime": 0},
        {"position": {"x": 10, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "duration": 4, "holdTime": 0},
        {"position": {"x": 20, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "duration": 4, "holdTime": 0}
    ]})");
    if (synced) {
        MovementPlayer back(&*synced);
        float startX = -1;
        auto pose = [&](int i, bool) { startX = synced->frames[i].position[0]; };
        back.Update(0, 5.0f, pose);
        auto mid = back.Update(0, 2.0f, pose);
        Check(mid && mid->first == 1 && Near(mid->second, 0.5f) && Near(startX, 0),
              "seeking back into a transition starts it from the frame before");
    } else {
        Check(false, "song-synced script parses");
    }

    auto instant = ParseMovementScript(R"({"loop":false,"frames":[{"position":{"x":1}},{"position":{"x":2}}]})");
    if (instant) {
        MovementPlayer player(&*instant);
        reached = -1;
        player.Update(.01f, std::nullopt, onReached);
        Check(reached == 1, "zero-duration scripts reach the last keyframe");
        reached = -1;
        player.Update(.01f, std::nullopt, onReached);
        Check(reached == -1, "zero-duration scripts finish once without repeated callbacks");
    } else Check(false, "zero-duration script parses");

    auto zoom = ParseMovementScript(R"({"syncToSong":true,"loop":false,"frames":[{}, {"FOV":60,"duration":4}]})");
    if (zoom) {
        MovementPlayer player(&*zoom);
        float fromFov = 90;
        auto reachedFov = [&](int i, bool reset) {
            if (reset) fromFov = 90;
            if (zoom->frames[i].fov > 0) fromFov = zoom->frames[i].fov;
        };
        player.Update(0, 5, reachedFov);
        auto active = player.Update(0, 2, reachedFov);
        Check(active && Near(fromFov + (60 - fromFov) * active->second, 75),
              "backward seek restores base FOV when the starting keyframe leaves it unset");
    } else Check(false, "zoom script parses");

    auto zoomLoop = ParseMovementScript(R"({"syncToSong":true,"loop":true,"frames":[{}, {"FOV":60,"duration":4}]})");
    if (zoomLoop) {
        float fov = 90;
        auto reachedFov = [&](int i, bool reset) {
            if (reset) fov = 90;
            if (zoomLoop->frames[i].fov > 0) fov = zoomLoop->frames[i].fov;
        };
        auto zoomed = [&](std::optional<std::pair<int, float>> active) { return active && Near(fov + (60 - fov) * active->second, 75); };
        MovementPlayer fresh(&*zoomLoop);
        Check(zoomed(fresh.Update(0, 2, reachedFov)), "a looping zoom starts from the camera's own FOV");
        Check(zoomed(fresh.Update(0, 6, reachedFov)), "a looping zoom plays again in the next pass");
        fresh.Update(0, 9, reachedFov);
        Check(zoomed(fresh.Update(0, 2, reachedFov)), "a looping zoom plays again after a seek back");
    } else Check(false, "looping zoom script parses");

    auto at = [&](float t) { return ScriptPointAt(*s, t); };
    Check(at(0.5f).from == 0 && at(0.5f).to == 0, "holding the first frame at a time");
    Check(at(2).from == 0 && at(2).to == 1 && Near(at(2).progress, 0.5f), "halfway into an eased transition at a time");
    Check(at(3.5f).from == 1 && at(3.5f).to == 1 && at(99).to == 1, "holding the last frame, and past the end");
    auto first = *s;
    first.frames[0].duration = 2;
    RetimeMovementScript(first);
    Check(at(0).to == 0 && ScriptPointAt(first, 1).from == 1 && ScriptPointAt(first, 1).to == 0,
          "a looping script's first transition starts from its last frame");

    std::string const original = R"({"notes": "kept", "syncToSong": false, "frames": []})";
    auto json = MovementScriptJson(*s, &original);
    auto back = json ? ParseMovementScript(*json) : std::nullopt;
    Check(back && back->frames.size() == 2 && back->frames[1].eased && Near(back->frames[1].fov, 60) &&
              Near(back->frames[1].rotation[1], 90) && Near(back->duration, 4) && back->loop,
          "a saved script reads back the same");
    Check(json && json->find("\"notes\": \"kept\"") != std::string::npos, "saving keeps a Camera2 script's other keys");
    std::string const cameraPlusFile = R"({"ActiveInPauseMenu": "true", "Movements": []})";
    auto converted = cp ? MovementScriptJson(*cp, &cameraPlusFile) : std::nullopt;
    Check(converted && converted->find("Movements") == std::string::npos && ParseMovementScript(*converted).has_value(),
          "a CameraPlus script saves in Camera2's format");
    auto reread = converted ? ParseMovementScript(*converted) : std::nullopt;
    Check(reread && reread->activeInPause && !reread->syncToSong, "a saved CameraPlus script still moves in the pause menu");
    Check(json && json->find("activeInPauseMenu") == std::string::npos, "a Camera2 script gets no pause-menu key");
    auto fresh = DefaultMovementScript();
    Check(fresh.frames.size() == 2 && Near(fresh.duration, 5), "a new script is a five-second move");
}

static void CullingMaskTests() {
    int const everything = 0x7fffffff;
    CameraConfig all;
    all.type = CameraType::Positionable;
    int m = BuildCullingMask(everything, all);
    Check((m & Bit(Layer::Walls)) && (m & Bit(Layer::WallTextures)) && (m & Bit(Layer::Notes)), "all visible");
    Check((m & Bit(Layer::ThirdPerson)) && !(m & Bit(Layer::FirstPerson)), "third-person avatar on a positionable camera");
    Check(!(m & Bit(Layer::HmdOnly)) && (m & Bit(Layer::DesktopOnly)), "HMD-only hidden, spectator-only shown");

    CameraConfig fp;
    fp.visible.walls = WallVisibility::Transparent;
    fp.visible.everythingElse = false;
    fp.visible.ui = false;
    m = BuildCullingMask(everything, fp);
    Check((m & Bit(Layer::Walls)) && !(m & Bit(Layer::WallTextures)), "transparent walls show frames only");
    Check((m & Bit(Layer::FirstPerson)) && !(m & Bit(Layer::ThirdPerson)), "first-person avatar on a first-person camera");
    Check(!(m & Bit(Layer::UI)) && !(m & Bit(0)), "UI and everything else off");

    constexpr int avatars = Bit(Layer::Avatar) | Bit(Layer::FirstPerson) | Bit(Layer::ThirdPerson);
    for (auto type : {CameraType::FirstPerson, CameraType::Attached, CameraType::Positionable}) {
        CameraConfig c;
        c.type = type;
        int const shown = BuildCullingMask(everything, c);
        c.visible.excludeAvatars = true;
        Check((shown & avatars) && BuildCullingMask(everything, c) == (shown & ~avatars), "excluding avatars hides only avatars");
    }
}

static void CanvasTests() {
    using namespace CanvasLayout;
    Check(Nearest(720).height == 720 && Nearest(480).height == 720 && Nearest(1440).height == 1440, "presets by height");
    Check(Nearest(900).height == 720 && Nearest(1260).height == 1080 && Nearest(1300).height == 1440, "closest preset, lower on a tie");
    constexpr Area inset{.7f, .6f, .25f, .25f};
    constexpr auto selected = PreviewArea(inset, PreviewMode::Selected);
    static_assert(selected.x == inset.x && selected.y == inset.y && selected.width == inset.width && selected.height == inset.height);
    constexpr auto movedInset = Move(inset, .15f, .3f);
    static_assert(PreviewArea(movedInset, PreviewMode::Selected).x == .15f);
    static_assert(PreviewArea(movedInset, PreviewMode::All).y == .3f);
    constexpr auto alone = PreviewArea(inset, PreviewMode::Magnified);
    static_assert(alone.x == 0 && alone.y == 0 && alone.width == 1 && alone.height == 1);
    Check(Near(alone.x, 0) && Near(alone.y, 0) && Near(alone.width, 1) && Near(alone.height, 1), "a corner camera enlarged fills the canvas");
    auto const tall = PreviewArea({0, 0, .2f, .4f}, PreviewMode::Magnified);
    Check(Near(tall.height, 1) && Near(tall.width, .5f) && Near(tall.x, .25f) && Near(tall.y, 0), "an enlarged camera keeps its shape, centered");

    Area const legacy = Fit({1.5f, -0.5f, 1.8f, 0.4f});
    Check(Near(legacy.width, 1) && Near(legacy.x, 0) && Near(legacy.y, 0) && Near(legacy.height, 0.4f), "oversized legacy area fits, then shifts in");
    Area const corner = Fit({0.9f, 0.9f, 0.3f, 0.3f});
    Check(Near(corner.x, 0.7f) && Near(corner.y, 0.7f) && Near(corner.width, 0.3f), "area past the corner shifts in at its size");

    Area const full{};
    Check(Near(Move(full, 0.2f, 0.1f).x, 0) && Near(Move(full, 0.2f, 0.1f).width, 1), "a full-frame camera cannot move");
    Area const small{0.5f, 0.5f, 0.3f, 0.3f};
    Area const moved = Move(small, 0.9f, -0.2f);
    Check(Near(moved.x, 0.7f) && Near(moved.y, 0) && Near(moved.width, 0.3f), "moving stops at the edge without resizing");
    Area const grown = Resize(small, 0.8f, 0.01f);
    Check(Near(grown.x, 0.5f) && Near(grown.width, 0.5f) && Near(grown.height, kMinSize), "resizing stops at the edge, corner held");

    auto const flush = ToPixels({0.7f, 0.7f, 0.3f, 0.3f}, 1920, 1080);
    Check(flush.x + flush.width == 1920 && flush.y + flush.height == 1080, "flush against the corner, no pixel spills");
    auto const a = ToPixels({0.1f, 0.2f, 0.333f, 0.5f}, 1280, 720), b = ToPixels({0.4f, 0.3f, 0.333f, 0.5f}, 1280, 720);
    Check(a.width == b.width && a.height == b.height, "moving keeps the pixel size");
    auto const odd = ToPixels({0.6667f, 0, 0.3333f, 1}, 1280, 720);
    Check(odd.x + odd.width <= 1280 && odd.width == 427, "rounding never spills past the edge");
    Check(PortraitWidth(1280, 720) == 400 && PortraitWidth(1920, 1080) == 608 && PortraitWidth(2560, 1440) == 816,
          "portrait videos are the middle 9:16 in encoder-friendly widths");

    Pixels const screen{0, 0, 1280, 720};
    Check(Covered(screen, std::vector<Pixels>{screen}) && Covered({100, 100, 200, 200}, std::vector<Pixels>{{0, 0, 640, 720}}),
          "a camera under one that spans it is hidden");
    Check(Covered(screen, std::vector<Pixels>{{0, 0, 640, 720}, {640, 0, 640, 720}}), "two halves together hide a full camera");
    Check(!Covered(screen, std::vector<Pixels>{{0, 0, 640, 720}, {641, 0, 639, 720}}) && !Covered(screen, std::vector<Pixels>{}),
          "a one-pixel gap, or nothing over it, leaves a camera showing");
}

static void FrameDragTests() {
    using namespace CanvasLayout;
    constexpr Reach reach{.03f, .05f};
    constexpr Area full{}, inset{.6f, .1f, .3f, .3f};
    auto grip = [&](Area a, float x, float y) { return GripAt(a, x, y, reach); };
    Check(grip(inset, .75f, .25f) == Grip{0, 0}, "the middle of a frame moves it");
    Check(grip(inset, .61f, .25f) == Grip{-1, 0} && grip(inset, .89f, .25f) == Grip{1, 0} && grip(inset, .75f, .11f) == Grip{0, -1} &&
              grip(inset, .75f, .39f) == Grip{0, 1},
          "each edge resizes its own side");
    Check(grip(inset, .61f, .11f) == Grip{-1, -1} && grip(inset, .89f, .39f) == Grip{1, 1}, "a corner takes both of its edges");
    Check(grip(inset, .61f, .17f) == Grip{-1, 0} && grip(inset, .65f, .11f) == Grip{0, -1}, "a corner reaches no further along an edge than into the frame");
    Check(grip(inset, .595f, .25f) == Grip{-1, 0} && !grip(inset, .55f, .25f), "just outside an edge still grips it");
    Check(grip({.5f, .5f, .05f, .05f}, .525f, .525f) == Grip{0, 0}, "the smallest frame keeps a middle");

    auto pick = [&](std::vector<Area> frames, std::optional<size_t> selected, float x, float y) {
        auto const picked = PickFrame(frames, selected, x, y, reach);
        return picked ? int(picked->index) : -1;
    };
    Check(pick({full, inset}, 0, .75f, .25f) == 1 && pick({full, inset}, 1, .3f, .8f) == 0, "the picture under the pointer is picked");
    Check(pick({full, inset}, 0, .895f, .39f) == 1, "an inset's corner goes before the selected camera behind it");
    Check(pick({inset, full}, 1, .75f, .25f) == 0 && pick({inset, full}, 0, .3f, .8f) == 1, "a frame behind a bigger one can be picked");
    Check(pick({full, full}, 0, .5f, .5f) == 0 && pick({full, full}, 1, .5f, .5f) == 1 && pick({full, full}, {}, .5f, .5f) == 1,
          "of equal frames the selected one is picked, or else the top one");
    Check(pick({{0, 0, .5f, .5f}, {.4f, .4f, .5f, .5f}}, 0, .45f, .45f) == 1, "where two frames overlap, the top one is picked");
    Check(pick({inset}, 0, .2f, .8f) == -1 && pick({}, {}, .5f, .5f) == -1, "nothing is picked off the frames");

    auto is = [](Area a, float x, float y, float w, float h) { return Near(a.x, x) && Near(a.y, y) && Near(a.width, w) && Near(a.height, h); };
    Check(is(Drag(inset, {0, 0}, -.204f, .1f), .4f, .2f, .3f, .3f), "dragging the middle moves in hundredths");
    Check(is(Drag(inset, {0, 0}, 1, -1), .7f, 0, .3f, .3f), "a moved frame stops at the canvas's edges at its size");
    Check(is(Drag(inset, {-1, 0}, -.2f, .5f), .4f, .1f, .5f, .3f), "the left edge moves alone, and only sideways");
    Check(is(Drag(inset, {1, 0}, .05f, .5f), .6f, .1f, .35f, .3f) && is(Drag(inset, {0, 1}, .5f, .2f), .6f, .1f, .3f, .5f) &&
              is(Drag(inset, {0, -1}, .5f, .1f), .6f, .2f, .3f, .2f),
          "so do the other edges");
    Check(is(Drag(inset, {-1, 1}, -.1f, .1f), .5f, .1f, .4f, .4f), "a corner resizes both ways, the one across from it held");
    Check(is(Drag(inset, {1, 1}, 2, 2), .6f, .1f, .4f, .9f) && is(Drag(inset, {-1, -1}, -2, -2), 0, 0, .9f, .4f), "a resize stops at the canvas's edges");
    Check(is(Drag(inset, {-1, 0}, 1, 0), .85f, .1f, kMinSize, .3f) && is(Drag(inset, {1, 0}, -1, 0), .6f, .1f, kMinSize, .3f),
          "and at the smallest size, the other edge held");
    constexpr Area thirds{.3333f, 0, .3333f, .5f};
    Check(Drag(thirds, {0, 0}, .004f, 0) == thirds && Drag(thirds, {1, 0}, 0, .3f) == thirds, "a frame off the steps stays put until it moves");
    Check(is(Drag(thirds, {0, 0}, .1f, 0), .43f, 0, .3333f, .5f), "and moves onto them");
}

static void AreaHistoryTests() {
    using CanvasLayout::Area;
    Area const a{0, 0, .1f, .1f}, b{0, 0, .2f, .2f}, c{0, 0, .3f, .3f};
    AreaHistory history;
    Check(!history.ToUndo() && !history.ToRedo(), "a fresh history has nothing to undo or redo");
    history.Add({"One", a, b});
    history.Add({"Two", b, c});
    Check(history.ToUndo()->camera == "Two" && history.ToUndo()->before == b && !history.ToRedo(), "the last edit is undone first");
    history.Undone();
    Check(history.ToUndo()->camera == "One" && history.ToRedo()->camera == "Two" && history.ToRedo()->after == c, "an undone edit can be redone");
    history.Redone();
    Check(history.ToUndo()->camera == "Two" && !history.ToRedo(), "a redone edit can be undone again");
    history.Undone();
    history.Add({"Three", a, c});
    Check(history.ToUndo()->camera == "Three" && !history.ToRedo(), "a new edit drops the undone ones");
    history.Rename("One", "Uno");
    history.Undone();
    Check(history.ToUndo()->camera == "Uno" && history.ToRedo()->camera == "Three", "edits follow a renamed camera");
    history.Prune([](std::string const& name) { return name != "Uno"; });
    Check(!history.ToUndo() && history.ToRedo()->camera == "Three", "a deleted camera's edits go, and the rest keep their place");
}

static void PoseMathTests() {
    using namespace PoseMath;
    struct V { float x, y, z; };
    struct Q { float x, y, z, w; };
    auto near = [](V a, V b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); };
    V const right{1, 0, 0}, up{0, 1, 0}, forward{0, 0, 1}, v{1, -2, .5f};
    Check(near(Rotate(Euler<Q>(0, 90, 0), forward), right) && near(Rotate(Euler<Q>(90, 0, 0), forward), {0, -1, 0}) &&
              near(Rotate(Euler<Q>(0, 0, 90), right), up),
          "each Euler angle turns the way Unity's does");
    auto const x = Euler<Q>(20, 0, 0), y = Euler<Q>(0, 130, 0), z = Euler<Q>(0, 0, -35);
    V const turned = Rotate(y, Rotate(x, Rotate(z, v)));
    Check(near(Rotate(Euler<Q>(20, 130, -35), v), turned), "Euler angles turn around z, then x, then y");
    Check(near(Rotate(Mul(y, Mul(x, z)), v), turned), "a product of rotations turns by the right one first");
    for (V d : {V{1, 2, 3}, V{-2, -.5f, -1}, V{0, 3, 0}}) {
        auto const look = LookRotation<Q>(d);
        float const length = std::sqrt(Dot(d, d));
        Check(near(Rotate(look, forward), {d.x / length, d.y / length, d.z / length}) && Near(Rotate(look, right).y, 0),
              "a look rotation faces its direction and stays level");
    }
    Check(near(Rotate(LookRotation<Q>(V{0, 0, 0}), v), v), "looking nowhere turns nothing");
    Check(near(Lerp(right, up, .25f), {.75f, .25f, 0}) && near(Sub(Add(v, up), up), v), "vector sums and lerp");
}

static std::string Draws(int fps, float hz, float gameRate, int frames) {
    FramePacer pacer;
    std::string pattern;
    for (int i = 0; i < frames; ++i) pattern += pacer.Step(fps, (1 / gameRate) * (i % 2 ? 1.02f : .98f), hz) >= 0 ? 'x' : '.';
    return pattern;
}

static void FramePacerTests() {
    Check(Draws(60, 120, 120, 12) == ".x.x.x.x.x.x", "60 FPS at 120 Hz draws every 2nd frame, jitter or not");
    Check(Draws(30, 90, 90, 12) == "..x..x..x..x", "30 FPS at 90 Hz draws every 3rd frame");
    std::string const behind = Draws(60, 120, 90, 90);
    Check(std::ranges::count(behind, 'x') >= 58, "a game behind the refresh rate still gets about 60 draws a second");
    std::string const uneven = Draws(60, 90, 90, 90);
    Check(std::ranges::count(uneven, 'x') >= 59 && std::ranges::count(uneven, 'x') <= 61, "60 FPS at 90 Hz draws 60 a second");
    FramePacer stalled;
    Check(stalled.Step(30, 1.0f, 90) >= 0, "the frame after a stall draws");
    Check(stalled.Step(30, 1 / 90.0f, 90) < 0 && stalled.Step(30, 1 / 90.0f, 90) < 0, "then the usual pace, no burst");
}

static void AvatarSettingsTests() {
    using enum AvatarPart;
    auto read = [](char const* json) {
        rapidjson::Document doc;
        doc.Parse(json);
        return ReadAvatar(doc);
    };
    AvatarSettings const fresh = read("{}");
    Check(fresh == AvatarSettings{} && !fresh.enabled && fresh.scale == 1 && fresh.showIn == AvatarContext::MenusAndGameplay,
          "a config from before the avatar has it off, at its normal size");
    for (auto viewer : {AvatarViewer::Headset, AvatarViewer::FirstPerson})
        Check(!fresh.Shows(viewer, Head) && !fresh.Shows(viewer, FacialHair) && fresh.Shows(viewer, Body) &&
              fresh.Shows(viewer, LeftHand) && fresh.Shows(viewer, RightHand), "first person starts with only the body and hands");
    Check(fresh.Shows(AvatarViewer::Positionable, Head) && fresh.Shows(AvatarViewer::Positionable, Eyes) &&
          !fresh.Shows(AvatarViewer::Positionable, Glasses) && !fresh.Shows(AvatarViewer::Positionable, FacialHair),
          "positionable starts with all but glasses and facial hair");

    auto const odd = read(R"({"avatar": {"enabled": "yes", "showIn": 7, "scale": 99, "xr": [], "firstPerson": {"head": 1, "hair": true}}})");
    Check(!odd.enabled && odd.showIn == AvatarContext::MenusAndGameplay && odd.scale == 3, "bad avatar values are ignored or clamped");
    Check(odd.parts[0] == fresh.parts[0] && !odd.Shows(AvatarViewer::FirstPerson, Head) && odd.Shows(AvatarViewer::FirstPerson, Hair),
          "a bad part keeps its default, the next one still loads");
    Check(read(R"({"avatar": 5})") == fresh && read(R"({"avatar": {"scale": -1}})").scale == .5f, "a bad avatar object, a scale below the least");

    Check(fresh.glasses == AvatarGlasses::None && fresh.facialHair == AvatarFacialHair::None, "no glasses or facial hair to start with");
    auto const worn = read(R"({"avatar": {"glasses": 2, "facialHair": 4}})");
    Check(worn.glasses == AvatarGlasses::Sunglasses && worn.facialHair == AvatarFacialHair::Moustache2, "a number past the list means its last");
    for (int i = 0; i <= int(AvatarFacialHair::Moustache2); ++i) {
        AvatarSettings s;
        s.glasses = AvatarGlasses(i % 3);
        s.facialHair = AvatarFacialHair(i);
        rapidjson::Document doc(rapidjson::kObjectType);
        WriteAvatar(doc, s);
        Check(ReadAvatar(doc) == s, "glasses and facial hair survive saving");
    }

    for (int viewer = 0; viewer < 3; ++viewer) {
        for (int part = 0; part < int(std::size(kAvatarPartKeys)); ++part) {
            AvatarSettings edited;
            bool& shown = edited.Shows(AvatarViewer(viewer), AvatarPart(part));
            shown = !shown;
            rapidjson::Document doc;
            doc.Parse(R"({"fps": 60, "avatar": {"later": 1, "xr": {"tail": true}}})");
            WriteAvatar(doc, edited);
            Check(ReadAvatar(doc) == edited, "one part saves and loads alone");
            Check(doc["fps"].GetInt() == 60 && doc["avatar"]["later"].GetInt() == 1 && doc["avatar"]["xr"]["tail"].GetBool(),
                  "saving the avatar keeps unknown keys");
        }
    }

    for (int step = 0; step < kAvatarScaleSteps; ++step) {
        AvatarSettings s;
        s.scale = SnapAvatarScale(kAvatarScaleMin + float(step) / (kAvatarScaleSteps - 1) * (kAvatarScaleMax - kAvatarScaleMin));
        rapidjson::Document doc(rapidjson::kObjectType);
        WriteAvatar(doc, s);
        Check(Near(s.scale, .5f + step * .1f) && ReadAvatar(doc).scale == s.scale, "every scale step is a tenth and survives saving");
        if (step == 6) Check(JsonFile::Serialize(doc)->find("\"scale\": 1.1,") != std::string::npos, "the file reads 1.1");
    }
}

static int (*original)(int);
static int AddOne(int x) { return original(x) + 1; }
static int (*laterOriginal)(int);
static int Double(int x) { return laterOriginal(x) * 2; }

// Two mods hook one function, and the first hook's address, 0x..5897a000, reads as a load from an unmapped address.
static void SharedHookTests() {
    auto page = [](uintptr_t at) {
        auto memory = mmap(reinterpret_cast<void*>(at), 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                           MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        return memory == MAP_FAILED ? nullptr : static_cast<uint32_t*>(memory);
    };
    auto write = [](uint32_t* at, std::initializer_list<uint32_t> code) {
        std::ranges::copy(code, at);
        __builtin___clear_cache(reinterpret_cast<char*>(at), reinterpret_cast<char*>(at + code.size()));
    };
    auto writeJump = [&](uint32_t* at, void* target) {
        std::memcpy(at + 2, &target, sizeof(target));
        write(at, {0x58000051, 0xd61f0220});  // ldr x17, #8; br x17
    };
    auto call = [](uint32_t* function, int x) { return reinterpret_cast<int (*)(int)>(function)(x); };
    constexpr uint32_t kNop = 0xd503201f, kRet = 0xd65f03c0, kAdd1 = 0x11000400, kTimes16 = 0x531c6c00;

    auto const game = page(0x2100000000), hooks = page(0x205897a000);
    Check(game && hooks, "memory for the hook tests");
    if (!game || !hooks) return;
    write(hooks, {kTimes16, kRet});
    writeJump(hooks + 16, reinterpret_cast<void*>(&AddOne));

    for (int odd = 0; odd < 2; ++odd) {  // a hook on an odd word starts with a nop
        auto const theirsFirst = game + 32 * (1 + odd) + odd;
        if (odd) write(theirsFirst, {kNop});
        writeJump(theirsFirst + odd, hooks);
        A64HookFunction(theirsFirst, reinterpret_cast<void*>(&AddOne), reinterpret_cast<void**>(&original));
        Check(call(theirsFirst, 3) == 3 * 16 + 1, "a hook on another mod's hook calls it");

        auto const oursFirst = game + 32 * (3 + odd) + odd;
        write(oursFirst, {kAdd1, kAdd1, kAdd1, kAdd1, kAdd1, kRet});
        A64HookFunction(oursFirst, hooks + 16, reinterpret_cast<void**>(&original));
        Check(call(oursFirst, 3) == 3 + 5 + 1, "a hook calls the function it replaced");
        // What another mod's copy of the library does.
        laterOriginal = reinterpret_cast<int (*)(int)>(A64HookFunctionV(oursFirst, reinterpret_cast<void*>(&Double), game + 64 * (4 + odd), 200));
        Check(call(oursFirst, 3) == (3 + 5 + 1) * 2, "another mod can hook the same function later");
    }
}

int main() {
    MediaClockTests();
    FramePacerTests();
    CanvasTests();
    FrameDragTests();
    AreaHistoryTests();
    PoseMathTests();
    CameraConfigTests();
    CameraStyleTests();
    ExcludeAvatarsTests();
    CameraEditTests();
    SceneTests();
    MovementTests();
    CullingMaskTests();
    AvatarSettingsTests();
    SharedHookTests();
    std::printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
