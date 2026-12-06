#include "pc/autotest.h"
#include "pc/settings.h"
#include "pc/audio.h"
#include "pc/controllerspeaker.h"
#include "pc/textmgr.h"
#include "pddi/gamepadaudio.h"
#include "extra/customtext.h"
#include "extra/fecustommenumgr.h"
#include "extra/controllerpromptstyle.h"
#include "snd/sound.h"
#include "snd/snddrct.h"
#include "snd/fesnd.h"
#include "snd/rsevent.h"
#include "ai/generator.h"
#include "ai/player.h"
#include "gen/ai.h"
#include "gen/blockmgr.h"
#include "gen/control.h"
#include "gen/world.h"
#include "gen/game.h"
#include "gen/director.h"
#include "fe/hud.h"
#include "gen/scoremgr.h"
#include "gen/time.h"
#include "p3d/context.h"
#include "p3d/input.h"
#include "pddi/pddidev.h"
#include "pc/inputaction.h"
#include "radmovie/subtitles.h"

#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <cstring>
#include <string>
#include <vector>
#include <thread>
#include <chrono>

#include "vendor/stb/stb_image_write.h"

static bool VerifyControllerVibration() {
    struct TestPad : pddiGamepad {
        bool connected = true;
        int calls = 0;
        float low = 0, high = 0;
        void Poll() override {}
        bool IsConnected() const override { return connected; }
        bool IsButtonDown(int) const override { return false; }
        float GetAxis(int axis) const override { return axis >= 4 ? -1.0f : 0.0f; }
        bool SupportsVibration() const override { return true; }
        bool SetVibration(float l, float h) override { ++calls; low = l; high = h; return true; }
    } pad;
    std::unique_ptr<pddiDevice> device(pddiCreate());
    std::unique_ptr<pddiDisplay> display(device->NewDisplay());
    PlatformInput input;
    input.SetDisplay(display.get());
    input.SetGamepad(&pad);
    input.ServiceInput();
    ActionInput desktop;
    auto* savedInput = p3d::input;
    auto* savedActions = g_actionInput;
    const s32 savedShock = GetShock();
    p3d::input = &input;
    g_actionInput = &desktop;
    SetShock(1);
    SetActuator(0, 128, 15);
    bool ok = pad.calls == 0;
    TestControllerVibration();
    ok &= pad.calls == 1 && pad.low == 1.0f && pad.high == 0.0f;
    for (int i = 0; i < 61; ++i) UpdateActuator(0);
    ok &= pad.low == 0.0f && pad.high == 0.0f;
    SetShock(0);
    int calls = pad.calls;
    TestControllerVibration();
    ok &= pad.calls == calls;
    SetShock(1);
    pad.connected = false;
    input.ServiceInput();
    TestControllerVibration();
    ok &= pad.calls == calls;
    ClearActuator();
    SetShock(savedShock);
    p3d::input = savedInput;
    g_actionInput = savedActions;
    return ok;
}

#if defined(RECHAN_VISUAL_TESTS)
struct ControllerSpeakerMenuTest {
    static bool Blocked() {
        if (ControllerSpeaker::IsSupportedController()) return false;
        const auto saved = g_settings;
        feCustomMenuMgr menu;
        Entry item{};
        item.binding = EntryBinding_ControllerSpeaker;
        item.lo = 0; item.hi = 1;
        menu.ApplyValue(item, saved.controllerSpeakerEnabled ? 0 : 1);
        item.binding = EntryBinding_ControllerSpeakerVolume;
        item.hi = 100;
        menu.ApplyValue(item, saved.controllerSpeakerVolume == 100 ? 0 : 100);
        return g_settings.controllerSpeakerEnabled == saved.controllerSpeakerEnabled
            && g_settings.controllerSpeakerVolume == saved.controllerSpeakerVolume;
    }
};
#endif

static bool VerifyControllerSpeakerFallback() {
    struct TestPad : pddiGamepad {
        bool connected = true;
        mutable int identityQueries = 0;
        unsigned int instance = 1;
        void Poll() override {}
        bool IsConnected() const override { return connected; }
        bool IsButtonDown(int) const override { return false; }
        float GetAxis(int axis) const override { return axis >= 4 ? -1.0f : 0.0f; }
        bool SupportsVibration() const override { return false; }
        bool SetVibration(float, float) override { return false; }
        bool GetAudioDevice(GamepadAudioDevice& value) const override {
            ++identityQueries;
            value = {};
            value.instance = instance; value.vendor = 0x054c; value.product = 0x0ce6;
            std::strcpy(value.path, "unavailable-speaker-test-interface");
            return connected;
        }
    } pad;
    std::unique_ptr<pddiDevice> device(pddiCreate());
    std::unique_ptr<pddiDisplay> display(device->NewDisplay());
    PlatformInput input;
    input.SetDisplay(display.get()); input.SetGamepad(&pad); input.ServiceInput();
    auto* previousInput = p3d::input;
    const GameSettings previousSettings = g_settings;
    const bool primaryInitialized = AudioEngine::IsInitialized();
    p3d::input = &input;
    g_settings.controllerSpeakerEnabled = false;
    ControllerSpeaker::Update();
    bool ok = !ControllerSpeaker::IsReady() && !ControllerSpeaker::IsSupportedController();
#if defined(RECHAN_VISUAL_TESTS)
    ok &= ControllerSpeakerMenuTest::Blocked();
#endif
    g_settings.controllerSpeakerEnabled = true;
    for (int i=0; i<5; ++i) {
        ControllerSpeaker::Update();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    s16 pcm[]{1,2};
    ok &= !ControllerSpeaker::IsReady() && !ControllerSpeaker::Play(pcm,2,48000,1,1,1);
    pad.connected = false; input.ServiceInput(); ControllerSpeaker::Update();
    ok &= !ControllerSpeaker::IsReady();
    pad.connected = true; ++pad.instance; input.ServiceInput(); ControllerSpeaker::Update();
    ok &= !ControllerSpeaker::IsReady();
    g_settings.controllerSpeakerEnabled = false; ControllerSpeaker::Update(); ControllerSpeaker::Shutdown();
    ok &= AudioEngine::IsInitialized() == primaryInitialized;
    p3d::input = previousInput; g_settings = previousSettings;
    return ok;
}

int AutoTest_VerifyLocalization(const char* outputDirectory) {
    if (!VerifyControllerSpeakerFallback()) return 16;
    std::puts("PASS controller speaker: disabled opens no audio output; unavailable USB interface, disconnect/reconnect and shutdown preserve primary audio state");
#if defined(RECHAN_VISUAL_TESTS)
    std::puts("PASS unsupported speaker controls cannot change saved enable/volume preferences");
#endif
    if (!VerifyControllerVibration()) return 15;
    std::puts("PASS native vibration menu test: keyboard/mouse activation, expiry, disabled and disconnected");
    std::error_code ec;
    std::filesystem::create_directories(outputDirectory, ec);
    if (ec) return 1;
    const auto path = std::filesystem::path(outputDirectory) / "localization-settings.ini";
    Sound sound;
    g_sound = &sound;
    g_customText.Init();
    static const char* expectedCodes[] = { "en", "de", "fr", "it", "es", "pt-BR" };
    for (s32 language = 0; language < NumLanguages; ++language) {
        g_customText.SetLanguage((GameLanguage)language);
        if (std::strcmp(g_customText.GetLanguageCode(), expectedCodes[language]) != 0) return 12;
        for (const char* movie : { "PROLOG", "FACTORY", "MAKING", "VICTORY", "CREDITS" }) {
            const std::string subtitlePath = std::string("pc/subtitles/")
                + g_customText.GetLanguageCode() + "/" + movie + ".srt";
            std::ifstream input(subtitlePath, std::ios::binary);
            if (!input) return 13;
            const std::string contents((std::istreambuf_iterator<char>(input)), {});
            MovieSubtitles subtitles;
            if (!subtitles.Parse(contents)) return 14;
        }
        for (s32 style = 0; style < ControllerPromptStyle_Count; ++style) {
            for (int enabled = 0; enabled <= 1; ++enabled) {
                g_customText.SetLanguage((GameLanguage)language);
                ControllerPromptManager::SetStyle(style);
                g_settings.subtitlesEnabled = enabled != 0;
                g_settings.controllerSpeakerEnabled = enabled != 0;
                g_settings.controllerSpeakerVolume = style * 33;
                if (!g_customText.GetString("FE_LPOR") || !g_customText.GetString("FE_SUB")
                    || !g_settings.Save(path.string().c_str())) return 2;
                g_customText.SetLanguage(LangEnglish);
                ControllerPromptManager::SetStyle(ControllerPromptStyle_Auto);
                g_settings.subtitlesEnabled = !enabled;
                g_settings.controllerSpeakerEnabled = !enabled;
                g_settings.controllerSpeakerVolume = -1;
                if (!g_settings.Load(path.string().c_str())
                    || g_customText.GetLanguage() != language
                    || ControllerPromptManager::GetPreference() != style
                    || g_settings.subtitlesEnabled != (enabled != 0)
                    || g_settings.controllerSpeakerEnabled != (enabled != 0)
                    || g_settings.controllerSpeakerVolume != style * 33) return 3;
            }
        }
    }
    g_customText.SetLanguage(LangPortugueseBrazil);
    const char* value = g_customText.GetString("FE_LPOR");
    if (!value || std::strcmp(value, "Portugu\xc3\xaas (Brasil)") != 0) return 4;
    g_customText.SetLanguage((GameLanguage)999);
    if (g_customText.GetLanguage() != LangEnglish) return 5;
    // An older settings file has no subtitle key or automatic-style value.
    FILE* legacy = std::fopen(path.string().c_str(), "wb");
    if (!legacy) return 6;
    std::fputs("[general]\nlanguage = 5\n[controls]\nprompt_style = 1\n", legacy);
    std::fclose(legacy);
    g_settings.subtitlesEnabled = false;
    if (!g_settings.Load(path.string().c_str()) || !g_settings.subtitlesEnabled
        || ControllerPromptManager::GetPreference() != ControllerPromptStyle_Switch) return 7;
    legacy = std::fopen(path.string().c_str(), "wb");
    if (!legacy) return 8;
    std::fputs("[general]\nlanguage = 5\n[controls]\nprompt_style = 0\n", legacy);
    std::fclose(legacy);
    if (!g_settings.Load(path.string().c_str())
        || ControllerPromptManager::GetPreference() != ControllerPromptStyle_Default) return 9;
    legacy = std::fopen(path.string().c_str(), "wb");
    if (!legacy) return 10;
    std::fclose(legacy);
    g_settings.Load(path.string().c_str());
    if (ControllerPromptManager::GetPreference() != ControllerPromptStyle_Auto
        || !g_settings.subtitlesEnabled || g_customText.GetLanguage() != LangEnglish
        || g_settings.controllerSpeakerEnabled || g_settings.controllerSpeakerVolume != 35) return 11;
    std::puts("PASS controller speaker settings: disabled/35 defaults, enable and independent-volume round trips");
    std::puts("PASS native catalog loading and settings round trips: 6 languages x 4 styles x 2 subtitle preferences");
    std::puts("PASS native subtitle language selection: 6 languages x 5 movies");
    g_customText.Shutdown();
    return 0;
}

static bool s_enabled = false;
static int s_deathCount = 0, s_deathsStarted = 0, s_deathsCompleted = 0, s_deathLives = 4;
static bool s_deathCheckpoint = false, s_deathPending = false, s_deathDecisionSeen = false;
static bool s_deathTransition = false, s_deathTransitionStarted = false;
static bool s_deathProgress = false;
static bool s_deathFullLevel = false;
static bool s_regionResetPending = false, s_expectedCheckpoint = false;
static s32 s_regionLives = 0, s_checkpointBlock = 0;
static LVector s_checkpointPos = {};
static int s_deathWaitFrames = 0, s_deathExpectedLives = 0;
static std::string s_benchmarkFlow;
static bool s_benchmarkTriggered = false;
static f64 s_benchmarkStarted = 0.0;
static s32 s_benchmarkScorePercent = -1;
static bool s_speakerEvents = false;
static bool s_speakerHotplug = false;
static bool s_speakerDisconnected = false;
static bool s_soundMenu = false;
static u32 s_primaryChannels = 0;
static bool s_primaryMusic = false;
static int s_speakerEvent = 0;
static s32 s_speakerNextFrame = 60;
static u64 s_speakerInitialCount = 0;
static s32 s_levelIndex = 0;
static s32 s_levelId = -1;
static s32 s_petalIndex = 0;
static s32 s_warpGenerator = -1;
static bool s_traceSpawns = false;
static s32 s_killInterval = 0;
static s32 s_frames = 300;
static s32 s_fps = 60;
static u32 s_heldButtons = 0;
static u32 s_randomInputSeed = 0;
struct AutoTestWarp {
    s32 frame;
    LVector point;
};
static std::vector<AutoTestWarp> s_warps;
static u32 s_randomInputState = 0;
static u32 s_randomButtons = 0;
static std::string s_screenshotPath;

static s32 s_playFrames = 0;
static bool s_captureRequested = false;
static bool s_captureDone = false;
static bool s_finished = false;
static int s_exitCode = 0;
static f64 s_startTime = 0.0;

static constexpr f64 kReachGameplayTimeoutSec = 180.0;

struct AutoTestButtonName {
    const char* name;
    u32 mask;
};

static const AutoTestButtonName kButtonNames[] = {
    { "up", PsxPad::Up },
    { "down", PsxPad::Down },
    { "left", PsxPad::Left },
    { "right", PsxPad::Right },
    { "cross", PsxPad::Cross },
    { "circle", PsxPad::Circle },
    { "square", PsxPad::Square },
    { "triangle", PsxPad::Triangle },
    { "l1", PsxPad::L1 },
    { "r1", PsxPad::R1 },
    { "l2", PsxPad::L2 },
    { "r2", PsxPad::R2 },
};

static u32 ParseButtons(const char* list) {
    u32 mask = 0;
    std::string token;
    for (const char* c = list;; ++c) {
        if (*c == ',' || *c == '\0') {
            for (const AutoTestButtonName& b : kButtonNames) {
                if (token == b.name) {
                    mask |= b.mask;
                }
            }
            token.clear();
            if (*c == '\0') {
                break;
            }
        }
        else {
            token += *c;
        }
    }
    return mask;
}

static void WarpToGenerator(s32 wanted) {
    Player* player = Player::s_player;
    if (!g_ai || !player) {
        return;
    }

    s32 index = 0;
    for (ccMinNode* n = g_ai->moveList.head; n; n = n->next) {
        Thing* thing = static_cast<Thing*>(n);
        if (thing->thingType != AITypes::TT_ENEMYGENERATOR) {
            continue;
        }
        if (index++ != wanted) {
            continue;
        }

        player->pos = thing->pos;
        player->homePos = thing->pos;
        player->UpdatePosition();
        if (g_blockManager) {
            const u16 block = g_blockManager->GetBlockNumber(thing->pos);
            player->blockNum = (block != 4096) ? block : thing->blockNum;
        }
        LOG_ALWAYS("[AutoTest] Warped to generator %d at (%d,%d,%d) block=%u", wanted,
                   thing->pos.x, thing->pos.y, thing->pos.z, (u32)player->blockNum);
        return;
    }
    LOG_ALWAYS("[AutoTest] Generator %d not found (%d in level)", wanted, index);
}

static void CaptureOverlay() {
    if (!s_captureRequested || s_captureDone) {
        return;
    }
    s_captureDone = true;

    std::vector<unsigned char> rgb;
    int width = 0;
    int height = 0;
    if (!p3d::display->ReadBackBuffer(rgb, width, height)
        || !stbi_write_png(s_screenshotPath.c_str(), width, height, 3, rgb.data(), width * 3)) {
        AutoTest_Fail(12, "screenshot failed");
        return;
    }
    LOG_ALWAYS("[AutoTest] Wrote %s (%dx%d)", s_screenshotPath.c_str(), width, height);
}

void AutoTest_ParseArgs(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const bool hasValue = (i + 1 < argc);
        if (std::strcmp(argv[i], "--autotest") == 0 && hasValue) {
            s_enabled = true;
            s_levelIndex = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--level-id") == 0 && hasValue) {
            s_levelId = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--warp-generator") == 0 && hasValue) {
            s_warpGenerator = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--kill-interval") == 0 && hasValue) {
            s_killInterval = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--trace-spawns") == 0) {
            s_traceSpawns = true;
        }
        else if (std::strcmp(argv[i], "--benchmark-flow") == 0 && hasValue) {
            s_benchmarkFlow = argv[++i];
        }
        else if (std::strcmp(argv[i], "--benchmark-score-percent") == 0 && hasValue) {
            s_benchmarkScorePercent = std::atoi(argv[++i]);
        }
#if defined(RECHAN_VISUAL_TESTS)
        else if (std::strcmp(argv[i], "--death-test") == 0 && hasValue) s_deathCount = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--death-lives") == 0 && hasValue) s_deathLives = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--death-checkpoint") == 0) s_deathCheckpoint = true;
        else if (std::strcmp(argv[i], "--death-after-region") == 0) s_deathTransition = true;
        else if (std::strcmp(argv[i], "--death-progress") == 0) s_deathProgress = true;
        else if (std::strcmp(argv[i], "--death-full-level") == 0) s_deathFullLevel = true;
        else if (std::strcmp(argv[i], "--speaker-events") == 0) {
            s_speakerEvents = true;
        }
        else if (std::strcmp(argv[i], "--speaker-hotplug") == 0) {
            s_speakerEvents = s_speakerHotplug = true;
        }
        else if (std::strcmp(argv[i], "--sound-menu") == 0) {
            s_soundMenu = true;
        }
#endif
        else if (std::strcmp(argv[i], "--petal") == 0 && hasValue) {
            s_petalIndex = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--frames") == 0 && hasValue) {
            s_frames = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--fps") == 0 && hasValue) {
            s_fps = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--hold") == 0 && hasValue) {
            s_heldButtons = ParseButtons(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--screenshot") == 0 && hasValue) {
            s_screenshotPath = argv[++i];
        }
        else if (std::strcmp(argv[i], "--trace-dialog") == 0) {
            jcsSetDialogTrace(true);
        }
        else if (std::strcmp(argv[i], "--warp") == 0 && hasValue) {
            int frame = 30;
            int x = 0;
            int y = 0;
            int z = 0;
            const char* spec = argv[++i];
            if (std::sscanf(spec, "%d:%d,%d,%d", &frame, &x, &y, &z) == 4
                || std::sscanf(spec, "%d,%d,%d", &x, &y, &z) == 3) {
                s_warps.push_back({ frame, { x, y, z } });
            }
        }
        else if (std::strcmp(argv[i], "--random-input") == 0 && hasValue) {
            s_randomInputSeed = static_cast<u32>(std::strtoul(argv[++i], nullptr, 10));
            s_randomInputState = s_randomInputSeed ? s_randomInputSeed : 1u;
        }
    }

    if (s_fps < 1) {
        s_fps = 60;
    }

    if (s_enabled) {
        LOG_ALWAYS("[AutoTest] level=%d petal=%d frames=%d fps=%d hold=0x%04X screenshot=%s",
                   s_levelIndex, s_petalIndex, s_frames, s_fps, s_heldButtons,
                   s_screenshotPath.empty() ? "none" : s_screenshotPath.c_str());
    }
}

bool AutoTest_IsEnabled() {
    return s_enabled;
}

s32 AutoTest_GetLevelIndex() {
    if (s_levelId >= 0 && g_game && g_game->GetWorld()) {
        const s32 index = g_game->GetWorld()->LevelIDToIndex(s_levelId);
        if (index >= 0) {
            return index;
        }
    }
    return s_levelIndex;
}

bool AutoTest_TraceSpawns() {
    return s_enabled && s_traceSpawns;
}

s32 AutoTest_GetPetalIndex() {
    return s_petalIndex;
}

s32 AutoTest_GetFps() {
    return s_fps;
}

f32 AutoTest_GetFixedDeltaTime() {
    return 1.0f / (f32)s_fps;
}

// Own xorshift so the game's RNG sequence is untouched.
static u32 NextRandomInput() {
    u32 x = s_randomInputState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_randomInputState = x;
    return x;
}

static void UpdateRandomButtons() {
    static const u32 kDirections[] = { 0, PsxPad::Up, PsxPad::Down, PsxPad::Left, PsxPad::Right,
                                       PsxPad::Up | PsxPad::Left, PsxPad::Up | PsxPad::Right };
    static const u32 kActions[] = { 0, 0, PsxPad::Cross, PsxPad::Square, PsxPad::Triangle,
                                    PsxPad::Circle, PsxPad::R1, PsxPad::L1 };
    if ((s_playFrames % 8) != 0) {
        return;
    }
    const u32 r = NextRandomInput();
    s_randomButtons = kDirections[r % 7] | kActions[(r >> 8) % 8];
}

u32 AutoTest_GetHeldButtons() {
    if (!s_enabled || s_playFrames <= 0) {
        return 0;
    }
    return s_heldButtons | s_randomButtons;
}

void AutoTest_Fail(int exitCode, const char* reason) {
    LOG_ALWAYS("[AutoTest] FAILED: %s", reason);
    s_exitCode = exitCode;
    s_finished = true;
}

bool AutoTest_Step(GameState state) {
    if (!s_enabled) {
        return true;
    }
    if (s_finished) {
        return false;
    }

    if (s_startTime == 0.0) {
        s_startTime = Time::GetTimeInSeconds();
        p3d::display->AddOverlayCallback(CaptureOverlay);
    }
    static GameState s_lastLoggedState = GameState::Play;
    static f64 s_lastStateChange = 0.0;
    if (state != s_lastLoggedState) {
        s_lastLoggedState = state;
        s_lastStateChange = Time::GetTimeInSeconds();
    }
    else if (s_playFrames > 0 && state != GameState::Play && s_deathCount == 0
             && s_benchmarkFlow.empty() && !s_speakerEvents && !s_soundMenu
             && Time::GetTimeInSeconds() - s_lastStateChange > 30.0) {
        LOG_ALWAYS("[AutoTest] Ended in state %d after %d gameplay frames", (s32)state, s_playFrames);
        s_finished = true;
        return false;
    }
#if defined(RECHAN_VISUAL_TESTS)
    if (s_deathCount > 0) {
        if (Time::GetTimeInSeconds() - s_startTime > 120) {
            AutoTest_Fail(25, "real death/reload did not finish within 120 seconds"); return false;
        }
        if (s_deathPending && state == GameState::DetermineNextGameState) s_deathDecisionSeen = true;
        if (s_deathPending && s_deathDecisionSeen && state == GameState::QueuePetalLoad && s_deathFullLevel) {
            s_deathFullLevel = false;
            LOG_ALWAYS("[DeathTest] exercising full level resource reload after actual death decision");
            g_game->GetWorld()->SetTargetLevelIndex(g_game->GetWorld()->GetCurrentLevelIndex());
            g_game->SetState(GameState::QueueLevelLoad);
            return true;
        }
        if (s_deathPending && s_deathExpectedLives <= 0 && state == GameState::EndGameLoop) {
            LOG_ALWAYS("[DeathTest] PASS actual death script reached Game Over"); s_finished = true; return false;
        }
        if (state != GameState::Play || !Player::s_player) return true;
        auto* player = Player::s_player;
        if (s_regionResetPending) {
            if (player->health != 200 || player->GetLivesLeft() != s_regionLives) {
                AutoTest_Fail(25, "region transition did not restore health while preserving lives"); return false;
            }
            LOG_ALWAYS("[DeathTest] region transition reset verified hp=%d lives=%d", player->health, player->GetLivesLeft());
            s_regionResetPending = false;
        }
        if (s_deathPending) {
            if (!s_deathDecisionSeen) return true;
            if (player->GetLivesLeft() != s_deathExpectedLives || player->health != 200) {
                AutoTest_Fail(25, "real reload did not restore living player with expected lives"); return false;
            }
            if (s_expectedCheckpoint && (!player->checkpoint.IsValid()
                || player->checkpoint.field0 != s_checkpointPos.x || player->checkpoint.field4 != s_checkpointPos.y
                || player->checkpoint.field8 != s_checkpointPos.z || player->checkpoint.field24 != s_checkpointBlock)) {
                AutoTest_Fail(25, "real reload changed checkpoint coordinates or block"); return false;
            }
            LOG_ALWAYS("[DeathTest] reload verified lives=%d hp=%d checkpoint=%d region=%u", player->GetLivesLeft(),
                player->health, player->checkpoint.IsValid(), g_game->GetWorld()->GetCurrentPetalIndex());
            ++s_deathsCompleted; s_deathPending = false; s_deathWaitFrames = 0;
            if (s_deathsCompleted == s_deathCount) {
                LOG_ALWAYS("[DeathTest] PASS actual death/reload cycles=%d", s_deathsCompleted); s_finished = true; return false;
            }
        }
        ++s_deathWaitFrames;
        if (s_deathProgress && (s_deathWaitFrames == 30 || s_deathWaitFrames == 90 || s_deathWaitFrames == 150)) {
            int count = 0;
            for (auto* node = g_ai->moveList.head; node; node = node->next)
                count += static_cast<Thing*>(node)->thingType == AITypes::TT_ENEMYGENERATOR;
            if (!count) { AutoTest_Fail(25, "no generator locations for checkpoint progression"); return false; }
            const int index = s_deathWaitFrames == 30 ? 0 : s_deathWaitFrames == 90 ? count / 2 : count - 1;
            WarpToGenerator(index);
            player->OnCheckpoint();
            LOG_ALWAYS("[DeathTest] synthetic checkpoint progression location=%d/%d block=%u", index, count, player->blockNum);
        }
        if (s_deathWaitFrames == 30 && s_warpGenerator >= 0) WarpToGenerator(s_warpGenerator);
        if (s_deathWaitFrames < (s_deathProgress ? 210 : 90) || (g_director && g_director->scriptState != 0)) return true;
        auto* world = g_game->GetWorld();
        if (s_deathTransition && !s_deathTransitionStarted) {
            if (world->GetCurrentPetalIndex() + 1 >= (u32)world->GetCurLevelPetals()) {
                AutoTest_Fail(25, "death-after-region requires another region"); return false;
            }
            world->SetTargetPetalIndex(world->GetCurrentPetalIndex() + 1);
            s_regionLives = player->GetLivesLeft();
            player->health = 37;
            s_regionResetPending = true;
            g_game->SetState(GameState::QueuePetalLoad);
            s_deathTransitionStarted = true; s_deathWaitFrames = 0; return true;
        }
        if (s_deathsStarted == 0) player->SetLivesLeft(s_deathLives);
        if (s_deathCheckpoint) player->OnCheckpoint();
        else player->checkpoint.SetValidState(0);
        s_expectedCheckpoint = player->checkpoint.IsValid();
        s_checkpointPos = {player->checkpoint.field0, player->checkpoint.field4, player->checkpoint.field8};
        s_checkpointBlock = player->checkpoint.field24;
        s_deathExpectedLives = player->GetLivesLeft() - 1;
        int activeEnemies = 0;
        if (g_ai) for (auto* node = g_ai->humanoidList.head; node; node = node->next)
            if (static_cast<Thing*>(node) != player) ++activeEnemies;
        LOG_ALWAYS("[DeathTest] active enemy humanoids=%d block=%u", activeEnemies, player->blockNum);
        LOG_ALWAYS("[DeathTest] trigger actual player death lives=%d checkpoint=%d region=%u", player->GetLivesLeft(),
            player->checkpoint.IsValid(), world->GetCurrentPetalIndex());
        player->health = 0;
        player->SetActionState(AS_DEAD, 0);
        s_deathPending = true; s_deathDecisionSeen = false; ++s_deathsStarted;
        return true;
    }
#endif

    if (!s_benchmarkFlow.empty()) {
        if (Time::GetTimeInSeconds() - s_startTime > 90.0) {
            AutoTest_Fail(13, "benchmark flow did not complete within 90 seconds");
            return false;
        }
        if (s_benchmarkTriggered) {
            const bool ready = s_benchmarkFlow == "finish"
                ? g_hud && g_hud->tally.state != 9
                : state == GameState::Play;
            if (ready) {
                LOG_ALWAYS("[Benchmark] %s ready seconds=%.6f", s_benchmarkFlow.c_str(),
                    Time::GetTimeInSeconds() - s_benchmarkStarted);
                s_finished = true;
                return false;
            }
            return true;
        }
        if (state == GameState::Play && s_playFrames >= 60 && g_game
            && (!g_director || g_director->scriptState == 0)) {
            World* world = g_game->GetWorld();
            s_benchmarkStarted = Time::GetTimeInSeconds();
            s_benchmarkTriggered = true;
            LOG_ALWAYS("[Benchmark] %s trigger", s_benchmarkFlow.c_str());
            if (s_benchmarkFlow == "finish" && g_director) {
                if (s_benchmarkScorePercent >= 0 && s_benchmarkScorePercent <= 100 && g_scoreManager) {
                    g_scoreManager->currentFightScore = (s32)((s64)g_scoreManager->parValue * s_benchmarkScorePercent / 100);
                }
                g_director->SetCodeSnip(Director::GetLevelEndScript(), Player::s_player);
            }
            else if (s_benchmarkFlow == "restart") {
                g_game->SetState(GameState::DetermineNextGameState);
            }
            else if (s_benchmarkFlow == "hub" && world) {
                world->SetTargetLevelPetal((u32)world->LevelIDToIndex(7), 0);
                g_game->SetState(GameState::QueueLevelLoad);
            }
            else if (s_benchmarkFlow == "petal" && world
                && world->GetCurrentPetalIndex() + 1 < (u32)world->GetCurLevelPetals()) {
                world->SetTargetLevelPetal(world->GetCurrentLevelIndex(), world->GetCurrentPetalIndex() + 1);
                g_game->SetState(GameState::QueuePetalLoad);
            }
            else {
                AutoTest_Fail(14, "invalid benchmark flow for this level");
                return false;
            }
            return true;
        }
    }

    if (state != GameState::Play && !(s_soundMenu && state == GameState::Menu)) {
        if (s_playFrames == 0 && Time::GetTimeInSeconds() - s_startTime > kReachGameplayTimeoutSec) {
            AutoTest_Fail(11, "never reached gameplay");
            return false;
        }
        return true;
    }

    ++s_playFrames;
    if (s_randomInputSeed != 0) {
        UpdateRandomButtons();
    }
    if ((s_playFrames % 600) == 0 && Player::s_player) {
        const Player* player = Player::s_player;
        LOG_ALWAYS("[AutoTest] frame=%d pos=(%d,%d,%d) health=%d state=%d", s_playFrames,
                   player->pos.x, player->pos.y, player->pos.z, (s32)player->health, player->actionState);
    }
#if defined(RECHAN_VISUAL_TESTS)
    if (s_soundMenu && state == GameState::Play && s_playFrames >= 30 && g_feCustomMenuMgr) {
        LOG_ALWAYS("[SpeakerMenuTest] controlsEnabled=%d", (int)ControllerSpeaker::IsSupportedController());
        const auto previousLanguage = g_customText.GetLanguage();
        g_textManager->PushState();
        g_textManager->SetFontByName("Menu");
        g_textManager->SetScale(SCREEN_SCALE_Y(0.4f));
        g_textManager->SetWrapWidth(0);
        bool fits = true;
        const float left = SCALE_AND_CENTER_X(DEF_WINDOW_CENTER_X - DEF_WINDOW_W / 2 + DEF_LABEL_X_PAD);
        const float right = SCALE_AND_CENTER_X(DEF_WINDOW_CENTER_X + DEF_WINDOW_W / 2 - DEF_VALUE_X_PAD);
        const float sliderLeft = SCALE_AND_CENTER_X(DEF_WINDOW_CENTER_X + DEF_WINDOW_W / 2 - DEF_VALUE_X_PAD
            - DEF_SLIDER_CIRCLE_SEGMENTS * DEF_SLIDER_CIRCLE_STEP + (DEF_SLIDER_CIRCLE_STEP - 12) / 2);
        for (int language = 0; language < NumLanguages; ++language) {
            g_customText.SetLanguage((GameLanguage)language);
            const float toggleWidth = std::max(g_textManager->MeasureString(g_customText.GetText("FE_ON")).width,
                g_textManager->MeasureString(g_customText.GetText("FE_OFF")).width);
            const float labelWidth = g_textManager->MeasureString(g_customText.GetText("FE_CSPK")).width;
            const float volumeWidth = g_textManager->MeasureString(g_customText.GetText("FE_CSPKV")).width;
            LOG_ALWAYS("[SpeakerMenuTest] language=%d toggle=%.1f/%.1f volume=%.1f/%.1f", language,
                labelWidth, right-left-toggleWidth, volumeWidth, sliderLeft-left);
            fits &= labelWidth + 8 < right-left-toggleWidth && volumeWidth + 8 < sliderLeft-left;
        }
        g_customText.SetLanguage(previousLanguage);
        g_textManager->PopState();
        if (!fits) { AutoTest_Fail(20, "controller speaker label overlaps its value"); return false; }
        g_feCustomMenuMgr->Activate(MenuPage_Sound);
        g_game->SetState(GameState::Menu);
    }
    if (s_speakerEvents) {
        g_settings.controllerSpeakerEnabled = true;
        g_settings.controllerSpeakerVolume = 100;
        if (Time::GetTimeInSeconds() - s_startTime > 90) {
            AutoTest_Fail(17, "speaker event test did not reach a compatible endpoint");
            return false;
        }
        if (!ControllerSpeaker::IsReady()) {
            if (s_speakerHotplug && s_speakerEvent == 2 && !s_speakerDisconnected) {
                s_speakerDisconnected = true;
                LOG_ALWAYS("[SpeakerTest] Disconnection observed; waiting for USB reconnection");
            }
            return true;
        }
        if (s_speakerHotplug && s_speakerEvent == 2 && !s_speakerDisconnected) return true;
        if (s_playFrames < s_speakerNextFrame) return true;
        if (s_speakerEvent == 0) {
            s_speakerInitialCount = ControllerSpeaker::AcceptedEffects();
            s_primaryChannels = AudioEngine::GetOutputChannels();
            s_primaryMusic = AudioEngine::IsMusicPlaying();
        }
        if (s_speakerEvent < 8) {
            const u16 id = 251 + s_speakerEvent++;
            const u64 before = ControllerSpeaker::AcceptedEffects();
            s32 result = 0;
            if (id <= 253 && g_frontEndSound) {
                g_frontEndSound->ProcessSoundEvent(id - 228);
            }
            else {
                LVector position = Player::s_player ? Player::s_player->pos : LVector{};
                if (id == 254) position.x += 1000000;
                result = CSoundDirect::PlayTransient(id, id <= 257 ? &position : nullptr, 0, 0);
            }
            const u64 copied = ControllerSpeaker::AcceptedEffects() - before;
            LOG_ALWAYS("[SpeakerTest] transient=%u result=%d copied=%llu", (unsigned int)id, result, (unsigned long long)copied);
            if (copied != (id <= 257 ? 1 : 0)) {
                AutoTest_Fail(18, "speaker event was missing, duplicated or outside the allowlist");
                return false;
            }
            s_speakerNextFrame = s_playFrames + 120;
            return true;
        }
        if (ControllerSpeaker::AcceptedEffects() != s_speakerInitialCount + 7) {
            AutoTest_Fail(18, "unexpected extra speaker events");
            return false;
        }
        if (!AudioEngine::IsInitialized() || AudioEngine::GetOutputChannels() != s_primaryChannels
            || (s_primaryMusic && !AudioEngine::IsMusicPlaying())) {
            AutoTest_Fail(19, "primary audio state changed during controller playback");
            return false;
        }
        LOG_ALWAYS("[SpeakerTest] PASS seven selected events copied once, including extra life; unselected event stayed on primary output");
        LOG_ALWAYS("[SpeakerTest] PASS primary device channel count and music state preserved");
        if (s_speakerHotplug) LOG_ALWAYS("[SpeakerTest] PASS disconnect/reconnect recovered the matched speaker endpoint");
        s_finished = true;
        return false;
    }
#endif
    if (s_playFrames == 30 && s_warpGenerator >= 0) {
        WarpToGenerator(s_warpGenerator);
    }
    for (const AutoTestWarp& warp : s_warps) {
        if (warp.frame != s_playFrames || !Player::s_player) {
            continue;
        }
        Player* player = Player::s_player;
        player->pos = warp.point;
        player->homePos = warp.point;
        player->UpdatePosition();
        if (g_blockManager) {
            const u16 block = g_blockManager->GetBlockNumber(warp.point);
            if (block != 4096) {
                player->blockNum = block;
            }
        }
        LOG_ALWAYS("[AutoTest] Warped to (%d,%d,%d) block=%u", warp.point.x, warp.point.y, warp.point.z,
                   (u32)player->blockNum);
    }
    if (s_killInterval > 0 && s_playFrames > 30 && (s_playFrames % s_killInterval) == 0 && g_ai) {
        for (ccMinNode* n = g_ai->humanoidList.head; n; n = n->next) {
            Thing* thing = static_cast<Thing*>(n);
            if (thing != Player::s_player && (thing->flags & TF_ACTIVATED) && !(thing->flags & TF_DEAD)) {
                LOG_ALWAYS("[AutoTest] Killing enemy %p", (void*)thing);
                thing->flags |= TF_DEAD;
                break;
            }
        }
    }
    if (!s_benchmarkFlow.empty() || s_playFrames < s_frames) {
        return true;
    }

    if (!s_screenshotPath.empty() && !s_captureDone) {
        s_captureRequested = true;
        return true;
    }

    if (Player::s_player) {
        const Player* player = Player::s_player;
        LOG_ALWAYS("[AutoTest] Player pos=(%d,%d,%d) health=%d lives=%d state=%d",
                   player->pos.x, player->pos.y, player->pos.z, (s32)player->health,
                   player->livesLeft, player->actionState);
    }
    LOG_ALWAYS("[AutoTest] Finished after %d gameplay frames", s_playFrames);
    s_finished = true;
    return false;
}

int AutoTest_GetExitCode() {
    return s_exitCode;
}
