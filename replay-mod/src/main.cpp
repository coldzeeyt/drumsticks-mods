#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>

#include <climits>
#include <sstream>

using namespace geode::prelude;

// One queued input, stored relative to the step it was waiting in so it can be
// put back into the queue at the same point with the same in-between timing.
struct Cmd {
    int button;
    bool push;
    bool p2;
    int stepOffset;     // m_step - m_currentStep
    double timeOffset;  // m_timestamp - layer m_timestamp
};

// The input queue as it looked at one call of processQueuedButtons.
struct Snapshot {
    unsigned tick;
    int call;
    std::vector<Cmd> cmds;
};

struct Run {
    uint64_t seed = 0;
    std::vector<Snapshot> snaps;
    bool empty() const { return snaps.empty(); }
};

enum class Mode { Record, Replay };

struct State {
    Mode mode = Mode::Record;
    Run current;
    Run lastAttempt;
    Run completed;          // last completed run of this level (also saved to disk)
    int levelID = 0;

    // replay playback
    Run playing;
    size_t cursor = 0;

    unsigned callTick = UINT_MAX;
    int callIdx = 0;
    bool inQueue = false;

    bool restoreTestMode = false;
    bool savedTestMode = false;

    CCNode* clickLayer = nullptr; // white circles marking every click during a replay
};

static State g;

// ---------------------------------------------------------------------------
// Saving completed runs
// ---------------------------------------------------------------------------

// Text format: first line "seed <n>", then one line per snapshot:
// "<tick> <call> <count>" followed by <count> lines of "<button> <push> <p2> <stepOffset> <timeOffset>".

static asp::fs::Path replayDir() {
    return Mod::get()->getSaveDir() / "replays";
}

static asp::fs::Path replayPath(int levelID) {
    return replayDir() / fmt::format("{}.txt", levelID);
}

static void saveRun(int levelID, Run const& run) {
    std::ostringstream out;
    out.precision(17);
    out << "seed " << run.seed << "\n";
    for (auto const& s : run.snaps) {
        out << s.tick << " " << s.call << " " << s.cmds.size() << "\n";
        for (auto const& c : s.cmds) {
            out << c.button << " " << (int)c.push << " " << (int)c.p2 << " " << c.stepOffset << " " << c.timeOffset << "\n";
        }
    }
    (void)utils::file::createDirectoryAll(replayDir());
    if (utils::file::writeString(replayPath(levelID), out.str()).isErr()) {
        log::warn("couldn't save the replay for level {}", levelID);
    }
}

static Run loadRun(int levelID) {
    Run run;
    auto text = utils::file::readString(replayPath(levelID));
    if (text.isErr()) return run;
    std::istringstream in(text.unwrap());
    std::string word;
    if (!(in >> word >> run.seed) || word != "seed") return {};
    Snapshot snap;
    size_t count = 0;
    while (in >> snap.tick >> snap.call >> count) {
        snap.cmds.clear();
        for (size_t i = 0; i < count; i++) {
            Cmd c;
            int push = 0, p2 = 0;
            if (!(in >> c.button >> push >> p2 >> c.stepOffset >> c.timeOffset)) return {};
            c.push = push != 0;
            c.p2 = p2 != 0;
            snap.cmds.push_back(c);
        }
        run.snaps.push_back(snap);
    }
    return run;
}

// ---------------------------------------------------------------------------
// Input recording and playback
// ---------------------------------------------------------------------------

static bool isPlayLayer(GJBaseGameLayer* layer) {
    auto pl = PlayLayer::get();
    return pl && static_cast<GJBaseGameLayer*>(pl) == layer;
}

static void clearClickMarks() {
    if (g.clickLayer) {
        g.clickLayer->removeFromParent();
        g.clickLayer = nullptr;
    }
}

class $modify(ReplayBaseLayer, GJBaseGameLayer) {
    void markClick(PlayerObject* player, bool release) {
        if (!player || !m_objectLayer) return;
        if (!Mod::get()->getSettingValue<bool>(release ? "show-release-circles" : "show-click-circles")) return;
        if (!g.clickLayer) {
            g.clickLayer = CCNode::create();
            g.clickLayer->setID("click-marks"_spr);
            m_objectLayer->addChild(g.clickLayer, 9999);
        }
        auto dot = CCDrawNode::create();
        float size = (float)Mod::get()->getSettingValue<double>("circle-size");
        auto col = Mod::get()->getSettingValue<ccColor3B>("circle-color");
        ccColor4F color = { col.r / 255.f, col.g / 255.f, col.b / 255.f, .9f };
        if (release) {
            // hollow ring: colored outline, see-through middle
            dot->drawCircle(player->getPosition(), size, { 0.f, 0.f, 0.f, 0.f }, std::max(1.5f, size * .3f), color, 24);
        }
        else {
            dot->drawCircle(player->getPosition(), size, color, std::max(1.5f, size * .28f), { 0.f, 0.f, 0.f, .55f }, 24);
        }
        g.clickLayer->addChild(dot);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        if (g.mode == Mode::Replay && isPlayLayer(this)) {
            // while replaying, only inputs coming out of the (replaced) queue get through
            if (!g.inQueue) return;
            GJBaseGameLayer::handleButton(down, button, isPlayer1);
            this->markClick(isPlayer1 ? m_player1 : m_player2, !down);
            return;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void processQueuedButtons(float dt, bool clearInputQueue) {
        if (!isPlayLayer(this)) {
            GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
            return;
        }

        unsigned tick = m_gameState.m_currentProgress;
        if (tick != g.callTick) {
            g.callTick = tick;
            g.callIdx = 0;
        }
        else {
            g.callIdx++;
        }

        if (g.mode == Mode::Replay) {
            m_queuedButtons.clear();
            auto& snaps = g.playing.snaps;
            while (g.cursor < snaps.size() &&
                (snaps[g.cursor].tick < tick || (snaps[g.cursor].tick == tick && snaps[g.cursor].call < g.callIdx))) {
                g.cursor++;
            }
            if (g.cursor < snaps.size() && snaps[g.cursor].tick == tick && snaps[g.cursor].call == g.callIdx) {
                for (auto const& c : snaps[g.cursor].cmds) {
                    PlayerButtonCommand cmd = {};
                    cmd.m_button = (PlayerButton)c.button;
                    cmd.m_isPush = c.push;
                    cmd.m_isPlayer2 = c.p2;
                    cmd.m_step = m_currentStep + c.stepOffset;
                    cmd.m_timestamp = m_timestamp + c.timeOffset;
                    m_queuedButtons.push_back(cmd);
                }
                g.cursor++;
            }
        }
        else if (!m_queuedButtons.empty()) {
            Snapshot snap { tick, g.callIdx, {} };
            for (auto const& cmd : m_queuedButtons) {
                snap.cmds.push_back({
                    (int)cmd.m_button, cmd.m_isPush, cmd.m_isPlayer2,
                    cmd.m_step - m_currentStep, cmd.m_timestamp - m_timestamp,
                });
            }
            g.current.snaps.push_back(std::move(snap));
        }

        g.inQueue = true;
        GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
        g.inQueue = false;
    }
};

// ---------------------------------------------------------------------------
// Attempt bookkeeping
// ---------------------------------------------------------------------------

class $modify(ReplayPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        g = State {};
        g.levelID = level ? level->m_levelID.value() : 0;
        if (g.levelID != 0) g.completed = loadRun(g.levelID);
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        g.current.seed = m_randomSeed;
        return true;
    }

    void endReplay() {
        g.mode = Mode::Record;
        g.playing = {};
        g.cursor = 0;
    }

    void restoreTestModeIfNeeded() {
        if (g.restoreTestMode && g.mode != Mode::Replay) {
            m_isTestMode = g.savedTestMode;
            g.restoreTestMode = false;
        }
    }

    void resetLevel() {
        if (g.mode == Mode::Replay) this->endReplay();
        clearClickMarks();
        this->restoreTestModeIfNeeded();
        PlayLayer::resetLevel();

        unsigned now = m_gameState.m_currentProgress;
        if (now == 0) {
            g.current = {};
            g.current.seed = m_randomSeed;
        }
        else {
            // respawned at a practice checkpoint: forget inputs after it
            std::erase_if(g.current.snaps, [now](Snapshot const& s) { return s.tick >= now; });
        }
        g.callTick = UINT_MAX;
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (object != m_anticheatSpike) {
            if (g.mode == Mode::Replay) {
                this->endReplay();
                Notification::create("Replay went off track", NotificationIcon::Warning)->show();
            }
            else if (!g.current.empty()) {
                g.lastAttempt = g.current;
            }
        }
        PlayLayer::destroyPlayer(player, object);
    }

    void levelComplete() {
        if (g.mode == Mode::Replay) {
            this->endReplay();
        }
        else if (!g.current.empty() && !m_isPracticeMode && !m_isTestMode) {
            g.completed = g.current;
            g.lastAttempt = g.current;
            if (g.levelID != 0) saveRun(g.levelID, g.completed);
        }
        PlayLayer::levelComplete();
    }

    void onQuit() {
        if (g.mode == Mode::Replay) this->endReplay();
        this->restoreTestModeIfNeeded();
        g = State {};  // the marks are children of the level and go away with it
        PlayLayer::onQuit();
    }

    void startReplay() {
        Run run;
        std::string what;
        if (!g.completed.empty()) {
            run = g.completed;
            what = "Replaying your completion";
        }
        else if (!g.lastAttempt.empty()) {
            run = g.lastAttempt;
            what = "Replaying your last attempt";
        }
        else if (!g.current.empty()) {
            run = g.current;
            what = "Replaying this attempt";
        }
        else {
            Notification::create("Play the level first", NotificationIcon::Info)->show();
            return;
        }

        if (m_isPracticeMode) this->togglePracticeMode(false);
        if (!g.restoreTestMode) {
            g.savedTestMode = m_isTestMode;
            g.restoreTestMode = true;
        }
        m_isTestMode = true; // a replay can never count as a real completion

        clearClickMarks();
        PlayLayer::resetLevel();
        m_randomSeed = run.seed;
        g.playing = std::move(run);
        g.cursor = 0;
        g.callTick = UINT_MAX;
        g.mode = Mode::Replay;
        Notification::create(what, NotificationIcon::Info)->show();
    }
};

// ---------------------------------------------------------------------------
// Pause menu button
// ---------------------------------------------------------------------------

// Every Drumstick mod puts its pause button in this one column, so they stack neatly.
static CCMenu* drumstickPauseColumn(CCLayer* pause) {
    if (auto existing = typeinfo_cast<CCMenu*>(pause->getChildByID("drumstick-pause-column"))) return existing;
    auto win = CCDirector::get()->getWinSize();
    auto menu = CCMenu::create();
    menu->setID("drumstick-pause-column");
    menu->ignoreAnchorPointForPosition(false);
    menu->setAnchorPoint({ .5f, 0.f });
    menu->setContentSize({ 40.f, win.height - 90.f });
    menu->setPosition({ win.width - 26.f, 16.f });
    menu->setLayout(ColumnLayout::create()->setGap(6.f)->setAxisAlignment(AxisAlignment::Start)->setAutoScale(true));
    pause->addChild(menu, 10);
    return menu;
}

class $modify(ReplayPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = drumstickPauseColumn(this);
        auto spr = CircleButtonSprite::createWithSprite("replay.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ReplayPauseLayer::onDrumstickReplay));
        btn->setID("replay-button"_spr);
        menu->addChild(btn, 3);
        menu->updateLayout();
    }

    void onDrumstickReplay(CCObject*) {
        auto pl = PlayLayer::get();
        if (!pl) return;
        this->onResume(nullptr);
        static_cast<ReplayPlayLayer*>(pl)->startReplay();
    }
};
