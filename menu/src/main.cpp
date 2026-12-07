#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/GameManager.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/utils/Keyboard.hpp>

#include <chrono>
#include <ctime>
#include <deque>

using namespace geode::prelude;

// ---------------------------------------------------------------------------
// The hack list. cheat = counts as hacking: shown in red, flags the attempt.

enum class Kind { Toggle, Number, Action };

struct Hack {
    std::string id;
    std::string name;
    std::string category;
    bool cheat;
    Kind kind = Kind::Toggle;
    // Number: value range
    float min = 0, max = 0, step = 0, def = 0;
};

static std::vector<Hack> const& hacks() {
    static std::vector<Hack> list = {
        { "noclip", "Noclip", "Player", true },
        { "speedhack", "Speedhack", "Player", true },
        { "speed", "Speed", "Player", true, Kind::Number, .1f, 4.f, .1f, 1.f },
        { "jump-hack", "Jump Hack", "Player", true },
        { "hitboxes", "Show Hitboxes", "Player", true },
        { "hitboxes-death", "Show Hitboxes on Death", "Player", false },
        { "instant-complete", "Instant Complete", "Player", true, Kind::Action },

        { "startpos-switcher", "Startpos Switcher (Q / E)", "Level", false },
        { "confirm-exit", "Confirm Exit", "Level", false },
        { "no-death-effect", "No Death Effect", "Level", false },
        { "safe-mode", "Safe Mode", "Level", false },
        { "auto-safe-mode", "Auto Safe Mode", "Level", false },

        { "no-shake", "No Shake", "Visual", false },
        { "no-mirror", "No Mirror", "Visual", false },
        { "hide-player", "Hide Player", "Visual", false },
        { "hide-pause-button", "Hide Pause Button", "Visual", false },

        { "show-fps", "FPS", "Status", false },
        { "show-cps", "Clicks per Second", "Status", false },
        { "show-attempts", "Attempts", "Status", false },
        { "show-session", "Session Time", "Status", false },
        { "show-clock", "Clock", "Status", false },
        { "show-best-run", "Best Run", "Status", false },
        { "show-noclip", "Noclip Deaths", "Status", false },
        { "cheat-indicator", "Cheat Indicator", "Status", false },

        { "fps-bypass", "FPS Bypass", "Universal", false },
        { "fps", "FPS", "Universal", false, Kind::Number, 30.f, 480.f, 30.f, 240.f },

        { "unlock-icons", "Unlock Icons", "Bypass", true },
    };
    return list;
}

static Hack const* findHack(std::string_view id) {
    for (auto const& h : hacks()) if (h.id == id) return &h;
    return nullptr;
}

static bool on(std::string_view id) {
    return Mod::get()->getSavedValue<bool>(std::string(id), false);
}

static float num(std::string_view id) {
    auto h = findHack(id);
    return (float)Mod::get()->getSavedValue<double>(std::string(id), h ? h->def : 0.0);
}

// Something that changes how a level plays is on right now.
static bool gameplayCheatOn() {
    return on("noclip") || (on("speedhack") && num("speed") != 1.f) || on("jump-hack") || on("hitboxes");
}

// Other Drumstick mods (Versus, Arena) read this to ignore cheated attempts.
static bool s_attemptCheated = false;
static void markCheated() {
    if (s_attemptCheated) return;
    s_attemptCheated = true;
    Mod::get()->setSavedValue("attempt-cheated", true);
}
static void clearCheated() {
    s_attemptCheated = false;
    Mod::get()->setSavedValue("attempt-cheated", false);
}

static double s_defaultInterval = 0;

static void applyGlobal() {
    auto director = CCDirector::get();
    director->getScheduler()->setTimeScale(on("speedhack") ? num("speed") : 1.f);
    if (s_defaultInterval == 0) s_defaultInterval = director->getAnimationInterval();
    if (on("fps-bypass")) director->setAnimationInterval(1.0 / std::max(30.f, num("fps")));
    else director->setAnimationInterval(s_defaultInterval);
}

// ---------------------------------------------------------------------------
// The menu window

static std::vector<std::string> const DRUMSTICK_MODS = {
    "drumstickgd.mods", "drumstickgd.arena", "drumstickgd.versus", "drumstickgd.live-overlay",
    "drumstickgd.replay-mod", "drumstickgd.ghost-mod", "drumstickgd.death-map", "drumstickgd.death-tracker",
    "drumstickgd.loop-mod", "drumstickgd.emote-mod",
};

class DrumstickMenu : public Popup {
protected:
    std::string m_category = "Player";
    CCNode* m_list = nullptr;
    CCMenu* m_tabs = nullptr;
    std::vector<std::string> m_categories;

    bool init() {
        if (!Popup::init(460.f, 300.f)) return false;
        this->setTitle("Drumstick's Menu", "goldFont.fnt", .8f, 20.f);

        for (auto const& h : hacks()) {
            if (std::find(m_categories.begin(), m_categories.end(), h.category) == m_categories.end()) {
                m_categories.push_back(h.category);
            }
        }
        if (Mod::get()->getSettingValue<bool>("drumstick-tab")) m_categories.push_back("Drumstick");
        m_category = Mod::get()->getSavedValue<std::string>("last-tab", "Player");
        if (std::find(m_categories.begin(), m_categories.end(), m_category) == m_categories.end()) m_category = "Player";

        auto legend = CCLabelBMFont::create("red = cheat", "chatFont.fnt");
        legend->setScale(.55f);
        legend->setColor({ 255, 110, 110 });
        auto box = m_bgSprite->boundingBox();
        legend->setAnchorPoint({ 1.f, .5f });
        legend->setPosition({ box.getMaxX() - 14.f, box.getMaxY() - 20.f });
        m_mainLayer->addChild(legend);

        this->buildTabs();
        this->buildList();
        return true;
    }

    void buildTabs() {
        auto box = m_bgSprite->boundingBox();
        if (m_tabs) m_tabs->removeFromParent();
        m_tabs = CCMenu::create();
        m_tabs->ignoreAnchorPointForPosition(false);
        m_tabs->setContentSize({ 100.f, box.size.height - 60.f });
        m_tabs->setAnchorPoint({ 0.f, 1.f });
        m_tabs->setPosition({ box.getMinX() + 12.f, box.getMaxY() - 42.f });
        m_tabs->setLayout(ColumnLayout::create()->setGap(4.f)->setAxisReverse(true)->setAxisAlignment(AxisAlignment::End));
        m_mainLayer->addChild(m_tabs);

        for (size_t i = 0; i < m_categories.size(); i++) {
            auto const& cat = m_categories[i];
            bool selected = cat == m_category;
            auto spr = ButtonSprite::create(cat.c_str(), 90, true, "bigFont.fnt",
                selected ? "GJ_button_02.png" : "GJ_button_04.png", 24.f, .45f);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DrumstickMenu::onTab));
            btn->setTag((int)i);
            m_tabs->addChild(btn);
        }
        m_tabs->updateLayout();
    }

    void onTab(CCObject* sender) {
        m_category = m_categories.at(static_cast<CCNode*>(sender)->getTag());
        Mod::get()->setSavedValue("last-tab", m_category);
        this->buildTabs();
        this->buildList();
    }

    CCLabelBMFont* rowLabel(std::string const& text, bool cheat) {
        auto label = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");
        label->setScale(.42f);
        label->setAnchorPoint({ 0.f, .5f });
        if (cheat) label->setColor({ 255, 85, 85 });
        geode::cocos::limitNodeWidth(label, 220.f, .42f, .2f);
        return label;
    }

    void buildList() {
        if (m_list) m_list->removeFromParent();
        auto box = m_bgSprite->boundingBox();
        m_list = CCNode::create();
        m_mainLayer->addChild(m_list);

        auto menu = CCMenu::create();
        menu->setPosition({ 0.f, 0.f });
        m_list->addChild(menu);

        float x = box.getMinX() + 130.f;
        float y = box.getMaxY() - 56.f;
        const float rowH = 26.f;

        if (m_category == "Drumstick") {
            for (auto const& id : DRUMSTICK_MODS) {
                auto mod = Loader::get()->getLoadedMod(id);
                if (!mod || !mod->hasSettings()) continue;
                auto label = this->rowLabel(mod->getName(), false);
                label->setPosition({ x + 34.f, y });
                m_list->addChild(label);
                auto gear = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
                gear->setScale(.4f);
                auto btn = CCMenuItemSpriteExtra::create(gear, this, menu_selector(DrumstickMenu::onModSettings));
                btn->setUserObject(CCString::create(id));
                btn->setPosition({ x + 12.f, y });
                menu->addChild(btn);
                y -= rowH;
            }
            return;
        }

        for (auto const& h : hacks()) {
            if (h.category != m_category) continue;
            auto label = this->rowLabel(h.name, h.cheat);
            m_list->addChild(label);

            if (h.kind == Kind::Toggle) {
                auto toggle = CCMenuItemToggler::createWithStandardSprites(this, menu_selector(DrumstickMenu::onToggle), .6f);
                toggle->toggle(on(h.id));
                toggle->setUserObject(CCString::create(h.id));
                toggle->setPosition({ x + 12.f, y });
                menu->addChild(toggle);
                label->setPosition({ x + 34.f, y });
            }
            else if (h.kind == Kind::Action) {
                auto spr = ButtonSprite::create("Go", 40, true, "goldFont.fnt", "GJ_button_06.png", 22.f, .6f);
                auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DrumstickMenu::onAction));
                btn->setUserObject(CCString::create(h.id));
                btn->setPosition({ x + 18.f, y });
                menu->addChild(btn);
                label->setPosition({ x + 44.f, y });
            }
            else {
                label->setPosition({ x + 34.f, y });
                auto value = CCLabelBMFont::create(this->formatValue(h).c_str(), "bigFont.fnt");
                value->setScale(.42f);
                value->setPosition({ x + 270.f, y });
                value->setTag(1000);
                value->setUserObject(CCString::create(h.id));
                m_list->addChild(value);
                for (int dir : { -1, 1 }) {
                    auto arrow = CCSprite::createWithSpriteFrameName("edit_leftBtn_001.png");
                    arrow->setScale(.7f);
                    arrow->setFlipX(dir > 0);
                    auto btn = CCMenuItemSpriteExtra::create(arrow, this, menu_selector(DrumstickMenu::onStep));
                    btn->setUserObject(CCString::create(h.id));
                    btn->setTag(dir);
                    btn->setPosition({ x + 270.f + dir * 36.f, y });
                    menu->addChild(btn);
                }
            }
            y -= rowH;
        }
    }

    std::string formatValue(Hack const& h) {
        float v = num(h.id);
        if (h.step < 1.f) return fmt::format("{:.1f}x", v);
        return std::to_string((int)v);
    }

    static std::string idOf(CCObject* sender) {
        auto obj = typeinfo_cast<CCString*>(static_cast<CCNode*>(sender)->getUserObject());
        return obj ? obj->getCString() : "";
    }

    void onToggle(CCObject* sender) {
        auto id = idOf(sender);
        // the toggler flips after this callback, so the new value is the opposite of the current one
        bool value = !static_cast<CCMenuItemToggler*>(sender)->isToggled();
        Mod::get()->setSavedValue(id, value);
        auto h = findHack(id);
        if (value && h && h->cheat && PlayLayer::get()) markCheated();
        applyGlobal();
    }

    void onStep(CCObject* sender) {
        auto id = idOf(sender);
        auto h = findHack(id);
        if (!h) return;
        float v = std::clamp(num(id) + h->step * static_cast<CCNode*>(sender)->getTag(), h->min, h->max);
        v = std::round(v / h->step) * h->step;
        Mod::get()->setSavedValue<double>(id, v);
        applyGlobal();
        this->buildList();
    }

    void onAction(CCObject* sender) {
        auto id = idOf(sender);
        if (id == "instant-complete") {
            auto pl = PlayLayer::get();
            if (!pl) {
                Notification::create("Open a level first", NotificationIcon::Info)->show();
                return;
            }
            markCheated();
            this->onClose(nullptr);
            pl->levelComplete();
        }
    }

    void onModSettings(CCObject* sender) {
        if (auto mod = Loader::get()->getLoadedMod(idOf(sender))) openSettingsPopup(mod);
    }

public:
    static DrumstickMenu* s_open;

    static DrumstickMenu* create() {
        auto ret = new DrumstickMenu();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    void onClose(CCObject* sender) override {
        s_open = nullptr;
        Popup::onClose(sender);
    }

    static void toggleOpen() {
        if (s_open) { s_open->onClose(nullptr); return; }
        s_open = DrumstickMenu::create();
        if (s_open) s_open->show();
    }
};
DrumstickMenu* DrumstickMenu::s_open = nullptr;

// ---------------------------------------------------------------------------
// Keys: open the menu, switch start positions

static enumKeyCodes menuKey() {
    auto key = Mod::get()->getSettingValue<std::string>("menu-key");
    if (key == "Tab") return KEY_Tab;
    if (key == "Right Shift") return KEY_RightShift;
    if (key == "Home") return KEY_Home;
    if (key == "F9") return KEY_F9;
    return KEY_Insert;
}

static void switchStartPos(int dir);

$on_mod(Loaded) {
    applyGlobal();
    KeyboardInputEvent().listen([](KeyboardInputData& data) {
        if (data.action != KeyboardInputData::Action::Press) return ListenerResult::Propagate;
        if (data.key == menuKey()) {
            DrumstickMenu::toggleOpen();
            return ListenerResult::Stop;
        }
        if (on("startpos-switcher") && PlayLayer::get() && !DrumstickMenu::s_open) {
            if (data.key == KEY_Q) switchStartPos(-1);
            else if (data.key == KEY_E) switchStartPos(1);
        }
        return ListenerResult::Propagate;
    }).leak();
}

// ---------------------------------------------------------------------------
// Gameplay hacks

class $modify(MenuBaseLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        if (down && button == 1 && on("jump-hack") && PlayLayer::get() == static_cast<GJBaseGameLayer*>(this)) {
            if (auto p = isPlayer1 ? m_player1 : m_player2) p->m_isOnGround = true;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    bool shouldDrawDebugHitboxes() {
        if (on("hitboxes")) return true;
        return GJBaseGameLayer::shouldDrawDebugHitboxes();
    }

    void shakeCamera(float duration, float strength, float interval) {
        if (on("no-shake")) return;
        GJBaseGameLayer::shakeCamera(duration, strength, interval);
    }

    void toggleFlipped(bool flip, bool noEffects) {
        GJBaseGameLayer::toggleFlipped(on("no-mirror") ? false : flip, noEffects);
    }
};

class $modify(MenuPlayerObject, PlayerObject) {
    void playDeathEffect() {
        if (on("no-death-effect")) return;
        PlayerObject::playDeathEffect();
    }
};

class $modify(MenuGameManager, GameManager) {
    bool isIconUnlocked(int id, IconType type) {
        if (on("unlock-icons")) return true;
        return GameManager::isIconUnlocked(id, type);
    }
    bool isColorUnlocked(int id, UnlockType type) {
        if (on("unlock-icons")) return true;
        return GameManager::isColorUnlocked(id, type);
    }
};

class $modify(MenuPlayLayer, PlayLayer) {
    struct Fields {
        CCLabelBMFont* status = nullptr;
        CCDrawNode* indicator = nullptr;
        CCLabelBMFont* startLabel = nullptr;
        std::vector<StartPosObject*> startPositions;
        std::deque<double> clicks;
        std::chrono::steady_clock::time_point sessionStart;
        float fps = 60.f;
        int bestRun = 0;
        int runStart = 0;
        bool drawingHitboxes = false;
        bool forcedTestMode = false;
        bool savedTestMode = false;
        // noclip stats
        int noclipDeaths = 0;
        bool touchingNow = false;
        bool touchedLastFrame = false;
        int frames = 0;
        int deadFrames = 0;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        auto f = m_fields.self();
        f->sessionStart = std::chrono::steady_clock::now();
        clearCheated();

        f->status = CCLabelBMFont::create("", "bigFont.fnt");
        f->status->setAnchorPoint({ 0.f, 1.f });
        f->status->setScale(.32f);
        f->status->setOpacity(170);
        f->status->setAlignment(kCCTextAlignmentLeft);
        auto win = CCDirector::get()->getWinSize();
        f->status->setPosition({ 6.f, win.height - 22.f });
        this->addChild(f->status, 1100);

        f->indicator = CCDrawNode::create();
        f->indicator->setPosition({ win.width - 10.f, win.height - 10.f });
        this->addChild(f->indicator, 1100);

        f->startLabel = CCLabelBMFont::create("", "bigFont.fnt");
        f->startLabel->setScale(.45f);
        f->startLabel->setPosition({ win.width / 2.f, 28.f });
        f->startLabel->setOpacity(0);
        this->addChild(f->startLabel, 1100);

        // every start position in the level, left to right
        if (m_objects) {
            for (auto obj : CCArrayExt<GameObject*>(m_objects)) {
                if (obj && obj->m_objectID == 31) f->startPositions.push_back(static_cast<StartPosObject*>(obj));
            }
            std::sort(f->startPositions.begin(), f->startPositions.end(),
                [](StartPosObject* a, StartPosObject* b) { return a->getPositionX() < b->getPositionX(); });
        }
        return true;
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (on("noclip") && object != m_anticheatSpike) {
            auto f = m_fields.self();
            f->touchingNow = true;
            markCheated();
            return;
        }
        PlayLayer::destroyPlayer(player, object);
        if (on("hitboxes-death") && object != m_anticheatSpike && m_debugDrawNode) {
            m_debugDrawNode->setVisible(true);
            this->updateDebugDraw();
        }
    }

    void startPosLabel(std::string const& text) {
        auto f = m_fields.self();
        f->startLabel->setString(text.c_str());
        f->startLabel->stopAllActions();
        f->startLabel->setOpacity(255);
        f->startLabel->runAction(CCSequence::create(CCDelayTime::create(1.2f), CCFadeOut::create(.4f), nullptr));
    }

    void switchStart(int dir) {
        auto f = m_fields.self();
        if (f->startPositions.empty()) {
            this->startPosLabel("No start positions in this level");
            return;
        }
        // index 0 = level start, 1..n = start positions
        int count = (int)f->startPositions.size();
        int current = 0;
        for (int i = 0; i < count; i++) if (f->startPositions[i] == m_startPosObject) current = i + 1;
        int next = (current + dir + count + 1) % (count + 1);
        this->switchToStartPosObject(next == 0 ? nullptr : f->startPositions[next - 1]);
        this->startPosLabel(next == 0 ? std::string("Start") : fmt::format("Start position {}/{}", next, count));
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();

        if (gameplayCheatOn()) markCheated();

        // safe mode: running in test mode means nothing gets saved
        bool safe = on("safe-mode") || (on("auto-safe-mode") && s_attemptCheated);
        if (safe && !f->forcedTestMode) { f->savedTestMode = m_isTestMode; m_isTestMode = true; f->forcedTestMode = true; }
        else if (!safe && f->forcedTestMode) { m_isTestMode = f->savedTestMode; f->forcedTestMode = false; }

        // hitboxes
        bool draw = on("hitboxes") || (on("hitboxes-death") && m_playerDied);
        if (draw && m_debugDrawNode) {
            m_debugDrawNode->setVisible(true);
            this->updateDebugDraw();
            f->drawingHitboxes = true;
        }
        else if (f->drawingHitboxes && m_debugDrawNode && !this->shouldDebugDraw()) {
            m_debugDrawNode->clear();
            f->drawingHitboxes = false;
        }

        if (m_player1) m_player1->setVisible(!on("hide-player"));
        if (m_player2 && m_gameState.m_isDualMode) m_player2->setVisible(!on("hide-player"));
        if (m_uiLayer && m_uiLayer->m_pauseBtn) m_uiLayer->m_pauseBtn->setVisible(!on("hide-pause-button"));

        // noclip deaths: count each time you start touching a hazard
        if (m_player1 && !m_player1->m_isDead) {
            f->frames++;
            if (f->touchingNow) {
                f->deadFrames++;
                if (!f->touchedLastFrame) f->noclipDeaths++;
            }
            f->touchedLastFrame = f->touchingNow;
            f->touchingNow = false;
            int pct = (int)this->getCurrentPercent();
            if (!m_isPracticeMode) f->bestRun = std::max(f->bestRun, pct - f->runStart);
        }

        if (dt > 0.f) f->fps = f->fps * .9f + (1.f / dt) * .1f;
        this->updateStatus();
    }

    void updateStatus() {
        auto f = m_fields.self();
        std::vector<std::string> lines;
        auto now = std::chrono::steady_clock::now();
        double t = std::chrono::duration<double>(now.time_since_epoch()).count();
        while (!f->clicks.empty() && t - f->clicks.front() > 1.0) f->clicks.pop_front();

        if (on("show-fps")) lines.push_back(fmt::format("{} FPS", (int)std::round(f->fps)));
        if (on("show-cps")) lines.push_back(fmt::format("{} CPS", f->clicks.size()));
        if (on("show-attempts")) lines.push_back(fmt::format("Attempt {}", m_attempts));
        if (on("show-session")) {
            int s = (int)std::chrono::duration_cast<std::chrono::seconds>(now - f->sessionStart).count();
            lines.push_back(s >= 3600 ? fmt::format("{}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60) : fmt::format("{}:{:02}", s / 60, s % 60));
        }
        if (on("show-clock")) {
            std::time_t tt = std::time(nullptr);
            std::tm local {};
            localtime_s(&local, &tt);
            int h = local.tm_hour % 12 == 0 ? 12 : local.tm_hour % 12;
            lines.push_back(fmt::format("{}:{:02} {}", h, local.tm_min, local.tm_hour < 12 ? "AM" : "PM"));
        }
        if (on("show-best-run")) lines.push_back(fmt::format("Best run {}%", f->bestRun));
        if (on("show-noclip") && on("noclip")) {
            float acc = f->frames ? 100.f * (1.f - (float)f->deadFrames / (float)f->frames) : 100.f;
            lines.push_back(fmt::format("Noclip {} deaths  {:.1f}%", f->noclipDeaths, acc));
        }

        std::string text;
        for (auto const& l : lines) text += (text.empty() ? "" : "\n") + l;
        f->status->setString(text.c_str());

        f->indicator->clear();
        if (on("cheat-indicator")) {
            ccColor4F col = s_attemptCheated ? ccColor4F { 1.f, .3f, .3f, 1.f } : ccColor4F { .3f, 1.f, .45f, 1.f };
            f->indicator->drawDot({ 0.f, 0.f }, 4.f, col);
        }
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        auto f = m_fields.self();
        if (!gameplayCheatOn()) clearCheated();
        f->runStart = (int)this->getCurrentPercent();
        f->noclipDeaths = 0;
        f->frames = f->deadFrames = 0;
        f->touchingNow = f->touchedLastFrame = false;
    }

    void onQuit() {
        if (m_fields->forcedTestMode) m_isTestMode = m_fields->savedTestMode;
        clearCheated();
        PlayLayer::onQuit();
    }

    void countClick() {
        double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        m_fields->clicks.push_back(t);
    }
};

static void switchStartPos(int dir) {
    if (auto pl = PlayLayer::get()) static_cast<MenuPlayLayer*>(pl)->switchStart(dir);
}

class $modify(MenuClickCounter, GJBaseGameLayer) {
    void processQueuedButtons(float dt, bool clearInputQueue) {
        auto pl = PlayLayer::get();
        if (pl && static_cast<GJBaseGameLayer*>(pl) == this) {
            for (auto const& cmd : m_queuedButtons) {
                if (cmd.m_isPush && cmd.m_button == PlayerButton::Jump) static_cast<MenuPlayLayer*>(pl)->countClick();
            }
        }
        GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
    }
};

// ---------------------------------------------------------------------------
// Pause menu: confirm exit, and a button to open the menu

class $modify(MenuPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("drumstick-menu"_spr);
        menu->setPosition({ win.width - 32.f, 164.f });
        this->addChild(menu, 10);
        auto spr = CircleButtonSprite::createWithSprite("menu.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        menu->addChild(CCMenuItemSpriteExtra::create(spr, this, menu_selector(MenuPauseLayer::onDrumstickMenu)));
    }

    void onDrumstickMenu(CCObject*) {
        DrumstickMenu::toggleOpen();
    }

    void onQuit(CCObject* sender) {
        static bool confirmed = false;
        if (!on("confirm-exit") || confirmed) {
            confirmed = false;
            PauseLayer::onQuit(sender);
            return;
        }
        Ref<PauseLayer> self = this;
        createQuickPopup("Leave level?", "Your attempt will end.", "Stay", "Leave", [self, sender](FLAlertLayer*, bool leave) {
            if (!leave) return;
            confirmed = true;
            self->onQuit(sender);
        });
    }
};
