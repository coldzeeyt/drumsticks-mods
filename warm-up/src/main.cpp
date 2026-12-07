#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>

#include <array>
#include <random>

using namespace geode::prelude;

// ---------------------------------------------------------------------------
// Gamemodes

enum Mode { Cube, Ship, Ball, Ufo, Wave, Robot, Spider, Swing, ModeCount };

static char const* const MODE_NAMES[ModeCount] = { "Cube", "Ship", "Ball", "UFO", "Wave", "Robot", "Spider", "Swing" };
static char const* const MODE_KEYS[ModeCount] = { "cube", "ship", "ball", "ufo", "wave", "robot", "spider", "swing" };
static int const PORTALS[ModeCount] = { 12, 13, 47, 111, 660, 745, 1331, 1933 };

static Mode modeOf(PlayerObject* p) {
    if (p->m_isShip) return Ship;
    if (p->m_isBall) return Ball;
    if (p->m_isBird) return Ufo;
    if (p->m_isDart) return Wave;
    if (p->m_isRobot) return Robot;
    if (p->m_isSpider) return Spider;
    if (p->m_isSwing) return Swing;
    return Cube;
}

static double lastAcc(int m) { return Mod::get()->getSavedValue<double>(fmt::format("last-{}", MODE_KEYS[m]), -1.0); }
static double bestAcc(int m) { return Mod::get()->getSavedValue<double>(fmt::format("best-{}", MODE_KEYS[m]), -1.0); }

// ---------------------------------------------------------------------------
// Level generation. Coordinates are level-file units: 30 per block, bottom row at y 15.

static constexpr float SECTION = 1800.f;

class Builder {
    std::string m_objects;
    std::mt19937 m_rng;
    int m_diff;  // 0 easy, 1 normal, 2 hard

public:
    Builder(int diff) : m_rng(std::random_device {}()), m_diff(diff) {}

    int rand(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(m_rng); }

    void obj(int id, float x, float y, int rot = 0) {
        m_objects += fmt::format("1,{},2,{},3,{}", id, (int)x, (int)y);
        if (rot) m_objects += fmt::format(",6,{}", rot);
        m_objects += ";";
    }

    float spacing(float easy, float hard) {
        float t = m_diff / 2.f;
        float base = easy + (hard - easy) * t;
        return base + rand(0, 60);
    }

    void section(Mode mode, float x0) {
        // low enough that a player on the ground runs into it
        obj(PORTALS[mode], x0, 45);
        float x = x0 + 300.f;
        float end = x0 + SECTION;
        switch (mode) {
            case Cube:
            case Robot:
                while (x < end) {
                    int pattern = rand(0, m_diff == 0 ? 1 : 3);
                    obj(8, x, 15);
                    if (pattern >= 1) obj(8, x + 30, 15);
                    if (pattern == 3) obj(8, x + 60, 15);
                    if (pattern == 2) { obj(1, x + 150, 15); obj(8, x + 180, 15); x += 60; }
                    x += spacing(300.f, 200.f);
                }
                break;
            case Ball:
            case Spider: {
                bool top = false;
                while (x < end) {
                    obj(8, x, top ? 285 : 15, top ? 180 : 0);
                    if (m_diff == 2 && rand(0, 1)) obj(8, x + 30, top ? 285 : 15, top ? 180 : 0);
                    top = !top;
                    x += spacing(mode == Ball ? 300.f : 240.f, mode == Ball ? 210.f : 160.f);
                }
                break;
            }
            case Ship:
            case Ufo:
            case Swing: {
                int gap = m_diff == 0 ? 5 : m_diff == 1 ? 4 : 3;
                while (x < end) {
                    int center = rand(2 + gap / 2, 7 - gap / 2);
                    int lo = center - gap / 2, hi = lo + gap;
                    for (int row = 0; row < 10; row++) if (row < lo || row >= hi) obj(1, x, 15 + 30 * row);
                    x += spacing(330.f, 240.f);
                }
                break;
            }
            case Wave: {
                int gap = m_diff == 0 ? 6 : m_diff == 1 ? 5 : 4;
                int low = rand(1, 9 - gap), dir = 1, run = 0;
                for (; x < end; x += 30.f) {
                    if (low > 0) obj(1, x, 15 + 30 * (low - 1));
                    if (low + gap < 10) obj(1, x, 15 + 30 * (low + gap));
                    if (++run >= rand(3, 7) || low + dir < 1 || low + gap + dir > 9) { dir = -dir; run = 0; }
                    low += dir;
                }
                break;
            }
            default: break;
        }
    }

    std::string finish(float endX) {
        obj(1, endX, 15);
        std::string header = "kA13,0,kA15,0,kA16,0,kA14,,kA6,0,kA7,0,kA17,0,kA18,0,kS39,0,kA2,0,kA3,0,kA8,0,kA4,0,kA9,0,kA10,0,kA11,0;";
        return header + m_objects;
    }
};

static int difficulty() {
    auto d = Mod::get()->getSettingValue<std::string>("difficulty");
    return d == "Easy" ? 0 : d == "Hard" ? 2 : 1;
}

// ---------------------------------------------------------------------------
// Running a generated level

struct Run {
    bool active = false;
    bool test = false;
    std::array<int, ModeCount> frames {};
    std::array<int, ModeCount> touched {};
};
static Run s_run;

static void play(std::vector<Mode> const& sections, bool test) {
    Builder b(difficulty());
    float x = 0.f;
    for (auto m : sections) { b.section(m, x); x += SECTION; }

    auto level = GJGameLevel::create();
    level->m_levelName = test ? "Skill Test" : "Warm-up";
    level->m_levelString = ZipUtils::compressString(b.finish(x + 300.f), false, 0, 0);
    level->m_levelType = GJLevelType::Editor;

    s_run = Run {};
    s_run.active = true;
    s_run.test = test;
    CCDirector::get()->replaceScene(CCTransitionFade::create(.5f, PlayLayer::scene(level, false)));
}

static void startSkillTest() {
    std::vector<Mode> all;
    for (int m = 0; m < ModeCount; m++) all.push_back((Mode)m);
    play(all, true);
}

static double skillScore() {
    double sum = 0;
    int n = 0;
    for (int m = 0; m < ModeCount; m++) if (lastAcc(m) >= 0) { sum += lastAcc(m); n++; }
    return n ? sum / n : -1;
}

static async::TaskHolder<web::WebResponse> s_levelFetch;

// A real rated level from the GD servers, picked to fit your skill test score.
static void startRealWarmup() {
    double skill = skillScore();
    if (skill < 0) {
        Notification::create("Take the Skill Test first", NotificationIcon::Info)->show();
        return;
    }
    Notification::create("Finding a level for you", NotificationIcon::Loading, 2.f)->show();
    s_levelFetch.spawn(web::WebRequest().get(fmt::format("https://drumsticks-arena.up.railway.app/warmup-level?skill={:.1f}", skill)),
        [](web::WebResponse res) {
            auto json = res.json();
            if (!res.ok() || json.isErr()) {
                Notification::create("Couldn't get a level right now", NotificationIcon::Error)->show();
                return;
            }
            auto v = json.unwrap();
            int id = (int)v["id"].asInt().unwrapOr(0);
            if (id <= 0) {
                Notification::create("Couldn't get a level right now", NotificationIcon::Error)->show();
                return;
            }
            auto level = GameLevelManager::get()->getSavedLevel(id);
            if (!level) {
                level = GJGameLevel::create();
                level->m_levelID = id;
                level->m_levelName = v["name"].asString().unwrapOr("Warm-up");
            }
            CCDirector::get()->pushScene(CCTransitionFade::create(.5f, LevelInfoLayer::scene(level, false)));
        });
}

static void startWarmup() {
    // weaker gamemodes come up more often
    std::array<double, ModeCount> weight {};
    for (int m = 0; m < ModeCount; m++) {
        double acc = lastAcc(m);
        weight[m] = acc < 0 ? 50.0 : std::max(5.0, 105.0 - acc);
    }
    std::mt19937 rng(std::random_device {}());
    std::discrete_distribution<int> pick(weight.begin(), weight.end());
    std::vector<Mode> sections;
    int count = (int)Mod::get()->getSettingValue<int64_t>("warmup-length");
    while ((int)sections.size() < count) {
        auto m = (Mode)pick(rng);
        if (!sections.empty() && sections.back() == m) continue;
        sections.push_back(m);
    }
    play(sections, false);
}

// shows a popup once the next screen has loaded
static void showLater(std::string title, std::string body) {
    auto node = CCNode::create();
    node->retain();
    CCDirector::get()->getActionManager()->addAction(CCSequence::create(CCDelayTime::create(.9f), CallFuncExt::create([node, title, body] {
        FLAlertLayer::create(nullptr, title.c_str(), body, "OK", nullptr, 340.f)->show();
        node->release();
    }), nullptr), node, false);
}

static std::string accText(double acc) {
    if (acc < 0) return "-";
    return fmt::format("{:.1f}%", acc);
}

static std::string results() {
    std::string body;
    for (int m = 0; m < ModeCount; m++) {
        if (!s_run.frames[m]) continue;
        double acc = 100.0 * (1.0 - (double)s_run.touched[m] / (double)s_run.frames[m]);
        if (s_run.test) {
            Mod::get()->setSavedValue(fmt::format("last-{}", MODE_KEYS[m]), acc);
            if (acc > bestAcc(m)) Mod::get()->setSavedValue(fmt::format("best-{}", MODE_KEYS[m]), acc);
        }
        char const* col = acc >= 95 ? "<cg>" : acc >= 85 ? "<cy>" : "<cr>";
        body += fmt::format("{}: {}{:.1f}%</c>\n", MODE_NAMES[m], col, acc);
    }
    return body;
}

class $modify(WarmupPlayLayer, PlayLayer) {
    struct Fields {
        CCLabelBMFont* label = nullptr;
        bool touching = false;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        if (!s_run.active) return true;
        m_isTestMode = true;  // nothing about this run is saved
        auto win = CCDirector::get()->getWinSize();
        m_fields->label = CCLabelBMFont::create("", "bigFont.fnt");
        m_fields->label->setScale(.4f);
        m_fields->label->setPosition({ win.width / 2.f, win.height - 18.f });
        this->addChild(m_fields->label, 1000);
        return true;
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (s_run.active && object != m_anticheatSpike) {
            m_fields->touching = true;
            return;
        }
        PlayLayer::destroyPlayer(player, object);
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (!s_run.active || !m_player1 || m_player1->m_isDead) return;
        auto f = m_fields.self();
        Mode m = modeOf(m_player1);
        s_run.frames[m]++;
        if (f->touching) s_run.touched[m]++;
        f->touching = false;
        if (f->label) {
            double acc = 100.0 * (1.0 - (double)s_run.touched[m] / (double)std::max(1, s_run.frames[m]));
            f->label->setString(fmt::format("{}  {:.1f}%", MODE_NAMES[m], acc).c_str());
        }
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        if (!s_run.active) return;
        // a restart starts the run over
        s_run.frames = {};
        s_run.touched = {};
    }

    void levelComplete() {
        if (!s_run.active) return PlayLayer::levelComplete();
        auto body = results();
        showLater(s_run.test ? "Skill Test" : "Warm-up done", body);
        s_run.active = false;
        Loader::get()->queueInMainThread([] { if (auto pl = PlayLayer::get()) pl->onQuit(); });
    }

    void onQuit() {
        s_run.active = false;
        PlayLayer::onQuit();
    }
};

// ---------------------------------------------------------------------------
// The Warm-up window

class WarmupPopup : public Popup {
protected:
    bool init() {
        if (!Popup::init(380.f, 280.f)) return false;
        this->setTitle("Drumstick's Warm-up", "goldFont.fnt", .8f, 20.f);
        auto box = m_bgSprite->boundingBox();

        // skill profile: one bar per gamemode
        float top = box.getMaxY() - 52.f;
        for (int m = 0; m < ModeCount; m++) {
            float y = top - m * 20.f;
            auto name = CCLabelBMFont::create(MODE_NAMES[m], "bigFont.fnt");
            name->setScale(.38f);
            name->setAnchorPoint({ 0.f, .5f });
            name->setPosition({ box.getMinX() + 24.f, y });
            m_mainLayer->addChild(name);

            float barX = box.getMinX() + 96.f, barW = 170.f;
            auto back = CCLayerColor::create({ 0, 0, 0, 90 }, barW, 9.f);
            back->setPosition({ barX, y - 4.5f });
            m_mainLayer->addChild(back);
            double acc = lastAcc(m);
            if (acc >= 0) {
                ccColor3B col = acc >= 95 ? ccColor3B { 90, 230, 110 } : acc >= 85 ? ccColor3B { 250, 210, 70 } : ccColor3B { 250, 90, 90 };
                auto fill = CCLayerColor::create({ col.r, col.g, col.b, 230 }, barW * (float)std::clamp(acc, 0.0, 100.0) / 100.f, 9.f);
                fill->setPosition({ barX, y - 4.5f });
                m_mainLayer->addChild(fill);
            }
            auto value = CCLabelBMFont::create(fmt::format("{}  best {}", accText(acc), accText(bestAcc(m))).c_str(), "chatFont.fnt");
            value->setScale(.6f);
            value->setAnchorPoint({ 0.f, .5f });
            value->setPosition({ barX + barW + 8.f, y });
            m_mainLayer->addChild(value);
        }

        auto menu = CCMenu::create();
        menu->setPosition({ 0.f, 0.f });
        m_mainLayer->addChild(menu);
        auto add = [&](char const* text, char const* bg, SEL_MenuHandler sel, float dx) {
            auto spr = ButtonSprite::create(text, 92, true, "goldFont.fnt", bg, 30.f, .6f);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, sel);
            btn->setPosition({ box.getMidX() + dx, box.getMinY() + 28.f });
            menu->addChild(btn);
        };
        add("Skill Test", "GJ_button_02.png", menu_selector(WarmupPopup::onTest), -112.f);
        add("Real Level", "GJ_button_01.png", menu_selector(WarmupPopup::onReal), 0.f);
        add("Drills", "GJ_button_04.png", menu_selector(WarmupPopup::onWarmup), 112.f);
        return true;
    }

    void onTest(CCObject*) {
        this->onClose(nullptr);
        if (PlayLayer::get()) return Notification::create("Leave the level first", NotificationIcon::Info)->show();
        startSkillTest();
    }

    void onReal(CCObject*) {
        this->onClose(nullptr);
        if (PlayLayer::get()) return Notification::create("Leave the level first", NotificationIcon::Info)->show();
        startRealWarmup();
    }

    void onWarmup(CCObject*) {
        this->onClose(nullptr);
        if (PlayLayer::get()) return Notification::create("Leave the level first", NotificationIcon::Info)->show();
        startWarmup();
    }

public:
    static WarmupPopup* create() {
        auto ret = new WarmupPopup();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};

// Drumstick's Menu opens this window through here.
extern "C" __declspec(dllexport) void drumstickOpenWarmup() {
    Loader::get()->queueInMainThread([] {
        if (auto popup = WarmupPopup::create()) popup->show();
    });
}

class $modify(WarmupMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        if (!Mod::get()->getSettingValue<bool>("title-button")) return true;
        if (auto menu = this->getChildByID("bottom-menu")) {
            auto spr = CircleButtonSprite::createWithSprite("warm-up.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::MediumAlt);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(WarmupMenuLayer::onDrumstickWarmup));
            btn->setID("warm-up-button"_spr);
            menu->addChild(btn);
            menu->updateLayout();
        }
        return true;
    }

    void onDrumstickWarmup(CCObject*) {
        if (auto popup = WarmupPopup::create()) popup->show();
    }
};
