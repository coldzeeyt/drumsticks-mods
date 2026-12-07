#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/GameManager.hpp>
#include <Geode/modify/CCTextInputNode.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/modify/CCCircleWave.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/utils/Keyboard.hpp>

#include <chrono>
#include <ctime>
#include <deque>
#include <set>
#include <array>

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
        { "speedhack-audio", "Speedhack Audio", "Player", true },
        { "jump-hack", "Jump Hack", "Player", true },
        { "hitboxes", "Show Hitboxes", "Player", true },
        { "hitboxes-death", "Show Hitboxes on Death", "Player", false },
        { "auto-clicker", "Auto Clicker", "Player", true },
        { "auto-clicker-cps", "Auto Clicker CPS", "Player", true, Kind::Number, 1.f, 30.f, 1.f, 10.f },
        { "instant-complete", "Instant Complete", "Player", true, Kind::Action },

        { "startpos-switcher", "Startpos Switcher (Q / E)", "Level", false },
        { "confirm-exit", "Confirm Exit", "Level", false },
        { "confirm-restart", "Confirm Restart", "Level", false },
        { "confirm-practice", "Confirm Practice", "Level", false },
        { "restart-level", "Restart Level", "Level", false, Kind::Action },
        { "no-death-effect", "No Death Effect", "Level", false },
        { "safe-mode", "Safe Mode", "Level", false },
        { "auto-safe-mode", "Auto Safe Mode", "Level", false },

        { "no-shake", "No Shake", "Visual", false },
        { "no-mirror", "No Mirror", "Visual", false },
        { "no-circles", "No Circle Effects", "Visual", false },
        { "no-new-best", "No New Best Popup", "Visual", false },
        { "hide-player", "Hide Player", "Visual", false },
        { "hide-pause-button", "Hide Pause Button", "Visual", false },
        { "hide-attempts", "Hide Attempt Count", "Visual", false },
        { "hide-progress", "Hide Progress Bar", "Visual", false },
        { "no-trail", "No Trail", "Visual", false },
        { "no-wave-trail", "No Wave Trail", "Visual", false },
        { "rainbow-icon", "Rainbow Icon", "Visual", false },

        { "hide-status", "Hide Status", "Status", false },
        { "status-font", "Font", "Status", false, Kind::Number, 0.f, 3.f, 1.f, 0.f },
        { "status-corner", "Position", "Status", false, Kind::Number, 0.f, 3.f, 1.f, 0.f },
        { "status-scale", "Scale", "Status", false, Kind::Number, .2f, 1.f, .1f, .4f },
        { "status-opacity", "Opacity", "Status", false, Kind::Number, .1f, 1.f, .1f, .7f },
        { "show-message", "Message (set it in the mod's settings)", "Status", false },
        { "show-testmode", "Testmode", "Status", false },
        { "cheat-indicator", "Cheat Indicator", "Status", false },
        { "show-fps", "FPS Counter", "Status", false },
        { "show-cps", "CPS Counter", "Status", false },
        { "show-best-run", "Best Run", "Status", false },
        { "show-noclip-acc", "Noclip Accuracy", "Status", false },
        { "show-noclip", "Noclip Deaths", "Status", false },
        { "show-attempts", "Attempts", "Status", false },
        { "show-total-attempts", "Total Attempts", "Status", false },
        { "show-attempt-jumps", "Jumps", "Status", false },
        { "show-jumps", "Total Jumps", "Status", false },
        { "show-percent", "Percentage", "Status", false },
        { "accurate-percent", "Accurate Percentage", "Status", false },
        { "show-level-time", "Level Time", "Status", false },
        { "show-session", "Session Time", "Status", false },
        { "show-clock", "Clock", "Status", false },
        { "show-frame", "Frame Counter", "Status", false },
        { "show-position", "Position", "Status", false },
        { "show-velocity", "Velocity", "Status", false },
        { "show-dead", "Dead", "Status", false },
        { "show-heart-rate", "Heart Rate (set up in the mod's settings)", "Status", false },

        { "fps-bypass", "FPS Bypass", "Universal", false },
        { "fps", "FPS", "Universal", false, Kind::Number, 30.f, 480.f, 30.f, 240.f },

        { "unlock-icons", "Unlock Icons", "Bypass", true },
        { "text-length", "Text Length Bypass", "Bypass", false },
        { "verify-hack", "Verify Hack", "Creator", true },
        { "copy-hack", "Copy Hack", "Creator", true },
        { "char-filter", "Character Filter Bypass", "Bypass", false },

        { "smart-checkpoints", "Smart Checkpoints", "Practice", false },
        { "section-drill", "Section Drill", "Practice", false },
        { "drill-end", "Drill ends at %", "Practice", false, Kind::Number, 5.f, 100.f, 5.f, 50.f },
        { "jump-to", "Jump to %", "Practice", false, Kind::Number, 0.f, 95.f, 5.f, 50.f },
        { "jump-section", "Jump to Section", "Practice", false, Kind::Action },
        { "past-best", "Past-Best Line", "Practice", false },
        { "racing-line", "Racing Line", "Practice", false },
        { "death-replay", "Death Replay", "Practice", false },

        { "tilt-meter", "Tilt Meter", "Stats", false },
        { "consistency", "Consistency Score", "Stats", false },
        { "click-stats", "Click Stats", "Stats", false },
        { "session-recap", "Session Recap on Exit", "Stats", false },
        { "warmup-tracker", "Warm-up Tracker", "Stats", false },
        { "metronome", "Click Metronome", "Stats", false },
        { "metronome-bpm", "Metronome BPM", "Stats", false, Kind::Number, 60.f, 300.f, 5.f, 120.f },
        { "input-lag-test", "Input Lag Test", "Stats", false, Kind::Action },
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
    return on("noclip") || (on("speedhack") && num("speed") != 1.f) || on("jump-hack") || on("hitboxes") || on("auto-clicker");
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
    if (auto fmod = FMODAudioEngine::sharedEngine(); fmod && fmod->m_globalChannel) {
        fmod->m_globalChannel->setPitch(on("speedhack") && on("speedhack-audio") ? num("speed") : 1.f);
    }
    if (s_defaultInterval == 0) s_defaultInterval = director->getAnimationInterval();
    if (on("fps-bypass")) director->setAnimationInterval(1.0 / std::max(30.f, num("fps")));
    else director->setAnimationInterval(s_defaultInterval);
}

// ---------------------------------------------------------------------------
// Heart rate from Pulsoid (your watch sends it to Pulsoid, this asks Pulsoid)

static int s_heartRate = 0;
static int s_heartPeak = 0;
static bool s_heartError = false;
static std::chrono::steady_clock::time_point s_heartAsked;
static async::TaskHolder<web::WebResponse> s_heartFetch;

static void pollHeartRate() {
    auto token = Mod::get()->getSettingValue<std::string>("pulsoid-token");
    if (token.empty()) return;
    auto now = std::chrono::steady_clock::now();
    if (now - s_heartAsked < std::chrono::seconds(1)) return;
    s_heartAsked = now;
    s_heartFetch.spawn(web::WebRequest()
        .header("Authorization", "Bearer " + token)
        .get("https://dev.pulsoid.net/api/v1/data/heart_rate/latest"), [](web::WebResponse res) {
            auto json = res.json();
            if (!res.ok() || json.isErr()) { s_heartError = true; return; }
            int bpm = (int)json.unwrap()["data"]["heart_rate"].asInt().unwrapOr(0);
            s_heartError = bpm <= 0;
            if (bpm > 0) { s_heartRate = bpm; s_heartPeak = std::max(s_heartPeak, bpm); }
        });
}

static std::string heartRateLine() {
    if (Mod::get()->getSettingValue<std::string>("pulsoid-token").empty()) return "Heart rate: add your Pulsoid token in settings";
    if (s_heartRate <= 0) return s_heartError ? "Heart rate: no signal" : "Heart rate: connecting";
    return fmt::format("{} BPM   peak {}", s_heartRate, s_heartPeak);
}

// ---------------------------------------------------------------------------
// Input lag test: click as soon as the square lights up

class InputLagTest : public Popup {
protected:
    CCLayerColor* m_square = nullptr;
    CCLabelBMFont* m_info = nullptr;
    std::vector<double> m_times;
    std::chrono::steady_clock::time_point m_litAt;
    bool m_lit = false;
    bool m_done = false;
    float m_wait = 0.f;

    bool init() {
        if (!Popup::init(300.f, 230.f)) return false;
        this->setTitle("Input Lag Test", "goldFont.fnt", .8f, 20.f);
        auto box = m_bgSprite->boundingBox();
        m_square = CCLayerColor::create({ 30, 30, 36, 255 }, 120.f, 90.f);
        m_square->setPosition({ box.getMidX() - 60.f, box.getMidY() - 52.f });
        m_mainLayer->addChild(m_square);
        m_info = CCLabelBMFont::create("Click the moment the square turns white", "chatFont.fnt");
        m_info->setScale(.7f);
        m_info->setAlignment(kCCTextAlignmentCenter);
        m_info->setPosition({ box.getMidX(), box.getMaxY() - 48.f });
        m_mainLayer->addChild(m_info);
        this->arm();
        this->schedule(schedule_selector(InputLagTest::tick));
        return true;
    }

    void arm() {
        m_lit = false;
        m_square->setColor({ 30, 30, 36 });
        m_wait = 1.f + (float)(std::rand() % 2000) / 1000.f;
    }

    void tick(float dt) {
        if (m_done || m_lit) return;
        m_wait -= dt;
        if (m_wait <= 0.f) {
            m_lit = true;
            m_square->setColor({ 255, 255, 255 });
            m_litAt = std::chrono::steady_clock::now();
        }
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent* event) override {
        bool handled = Popup::ccTouchBegan(touch, event);
        if (m_done) return handled;
        if (!m_lit) {
            m_info->setString("Too early. Wait for white");
            this->arm();
            return handled;
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_litAt).count();
        m_times.push_back(ms);
        if (m_times.size() >= 5) {
            m_done = true;
            std::sort(m_times.begin(), m_times.end());
            double sum = 0;
            for (double t : m_times) sum += t;
            m_info->setString(fmt::format("Average {:.0f} ms   best {:.0f} ms\nThis is your reaction plus input lag", sum / m_times.size(), m_times.front()).c_str());
            m_square->setColor({ 30, 30, 36 });
            return handled;
        }
        m_info->setString(fmt::format("{:.0f} ms   ({}/5)", ms, m_times.size()).c_str());
        this->arm();
        return handled;
    }

public:
    static InputLagTest* create() {
        auto ret = new InputLagTest();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};

static void jumpToSection();
static void redrawTools();

// ---------------------------------------------------------------------------
// The menu window

static std::vector<std::string> const DRUMSTICK_MODS = {
    "drumstickgd.mods", "drumstickgd.arena", "drumstickgd.versus", "drumstickgd.live-overlay",
    "drumstickgd.replay-mod", "drumstickgd.ghost-mod", "drumstickgd.death-map", "drumstickgd.death-tracker",
    "drumstickgd.loop-mod", "drumstickgd.emote-mod", "drumstickgd.editor-mod",
};

class DrumstickMenu : public Popup {
protected:
    std::string m_category = "Player";
    int m_page = 0;
    CCNode* m_list = nullptr;
    CCMenu* m_tabs = nullptr;
    std::vector<std::string> m_categories;

    bool init() {
        if (!Popup::init(440.f, 290.f)) return false;
        this->setTitle("Drumstick's Menu", "goldFont.fnt", .8f, 20.f);

        for (auto const& h : hacks()) {
            if (std::find(m_categories.begin(), m_categories.end(), h.category) == m_categories.end()) {
                m_categories.push_back(h.category);
            }
        }
        if (Mod::get()->getSettingValue<bool>("drumstick-tab")) m_categories.push_back("Drumstick");
        m_category = Mod::get()->getSavedValue<std::string>("last-tab", "Player");
        if (std::find(m_categories.begin(), m_categories.end(), m_category) == m_categories.end()) m_category = "Player";

        auto legend = CCLabelBMFont::create("Red counts as cheating", "chatFont.fnt");
        legend->setScale(.5f);
        legend->setColor({ 255, 120, 120 });
        auto box = m_bgSprite->boundingBox();
        legend->setPosition({ box.getMidX(), box.getMaxY() - 38.f });
        m_mainLayer->addChild(legend);

        this->buildTabs();
        this->buildList();
        return true;
    }

    void buildTabs() {
        auto box = m_bgSprite->boundingBox();
        if (m_tabs) m_tabs->removeFromParent();
        m_tabs = CCMenu::create();
        m_tabs->setPosition({ 0.f, 0.f });
        m_mainLayer->addChild(m_tabs);

        // one column of tabs, sized so every tab fits in the window
        float top = box.getMaxY() - 50.f, bottom = box.getMinY() + 14.f;
        float step = std::min(25.f, (top - bottom) / (float)m_categories.size());
        for (size_t i = 0; i < m_categories.size(); i++) {
            auto const& cat = m_categories[i];
            bool selected = cat == m_category;
            auto spr = ButtonSprite::create(cat.c_str(), 84, true, "bigFont.fnt",
                selected ? "GJ_button_02.png" : "GJ_button_04.png", 22.f, .42f);
            spr->setScale(std::min(1.f, (step - 3.f) / spr->getContentSize().height));
            auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DrumstickMenu::onTab));
            btn->setTag((int)i);
            btn->setPosition({ box.getMinX() + 62.f, top - step * (i + .5f) });
            m_tabs->addChild(btn);
        }
    }

    void onTab(CCObject* sender) {
        m_category = m_categories.at(static_cast<CCNode*>(sender)->getTag());
        m_page = 0;
        Mod::get()->setSavedValue("last-tab", m_category);
        this->buildTabs();
        this->buildList();
    }

    CCLabelBMFont* rowLabel(std::string const& text, bool cheat) {
        auto label = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");
        label->setScale(.42f);
        label->setAnchorPoint({ 0.f, .5f });
        if (cheat) label->setColor({ 255, 85, 85 });
        geode::cocos::limitNodeWidth(label, 190.f, .42f, .2f);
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

        float x = box.getMinX() + 132.f;
        const float top = box.getMaxY() - 62.f;
        float y = top;
        const float rowH = 24.f;
        const int perPage = 9;
        const float valueX = box.getMaxX() - 58.f;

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

        std::vector<Hack const*> rows;
        for (auto const& h : hacks()) if (h.category == m_category) rows.push_back(&h);
        int pages = std::max(1, ((int)rows.size() + perPage - 1) / perPage);
        m_page = std::clamp(m_page, 0, pages - 1);
        if (pages > 1) {
            auto pageLabel = CCLabelBMFont::create(fmt::format("{}/{}", m_page + 1, pages).c_str(), "bigFont.fnt");
            pageLabel->setScale(.35f);
            pageLabel->setPosition({ valueX, box.getMinY() + 16.f });
            m_list->addChild(pageLabel);
            for (int dir : { -1, 1 }) {
                auto arrow = CCSprite::createWithSpriteFrameName("edit_leftBtn_001.png");
                arrow->setScale(.6f);
                arrow->setFlipX(dir > 0);
                auto btn = CCMenuItemSpriteExtra::create(arrow, this, menu_selector(DrumstickMenu::onPage));
                btn->setTag(dir);
                btn->setPosition({ valueX + dir * 28.f, box.getMinY() + 16.f });
                menu->addChild(btn);
            }
        }

        for (size_t i = m_page * perPage; i < rows.size() && i < (size_t)(m_page + 1) * perPage; i++) {
            auto const& h = *rows[i];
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
                auto spr = CCSprite::createWithSpriteFrameName("GJ_playBtn2_001.png");
                spr->setScale(20.f / spr->getContentSize().height);
                auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DrumstickMenu::onAction));
                btn->setUserObject(CCString::create(h.id));
                btn->setPosition({ x + 12.f, y });
                menu->addChild(btn);
                label->setPosition({ x + 34.f, y });
            }
            else {
                label->setPosition({ x + 34.f, y });
                auto value = CCLabelBMFont::create(this->formatValue(h).c_str(), "bigFont.fnt");
                value->setScale(.42f);
                value->setPosition({ valueX, y });
                value->setTag(1000);
                value->setUserObject(CCString::create(h.id));
                m_list->addChild(value);
                for (int dir : { -1, 1 }) {
                    auto arrow = CCSprite::createWithSpriteFrameName("edit_leftBtn_001.png");
                    arrow->setScale(.6f);
                    arrow->setFlipX(dir > 0);
                    auto btn = CCMenuItemSpriteExtra::create(arrow, this, menu_selector(DrumstickMenu::onStep));
                    btn->setUserObject(CCString::create(h.id));
                    btn->setTag(dir);
                    btn->setPosition({ valueX + dir * 34.f, y });
                    menu->addChild(btn);
                }
            }
            y -= rowH;
        }
    }

    void onPage(CCObject* sender) {
        m_page += static_cast<CCNode*>(sender)->getTag();
        this->buildList();
    }

    std::string formatValue(Hack const& h) {
        float v = num(h.id);
        static char const* fonts[] = { "Big Font", "Gold Font", "Chat Font", "Pusab" };
        static char const* corners[] = { "Top Left", "Top Right", "Bottom Left", "Bottom Right" };
        if (h.id == "status-font") return fonts[std::clamp((int)v, 0, 3)];
        if (h.id == "status-corner") return corners[std::clamp((int)v, 0, 3)];
        if (h.step < 1.f) return fmt::format("{:.1f}x", v);
        if (h.id == "drill-end" || h.id == "jump-to") return fmt::format("{}%", (int)v);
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
        redrawTools();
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
        else if (id == "input-lag-test") {
            if (auto test = InputLagTest::create()) test->show();
        }
        else if (id == "restart-level") {
            auto pl = PlayLayer::get();
            if (!pl) { Notification::create("Open a level first", NotificationIcon::Info)->show(); return; }
            this->onClose(nullptr);
            pl->resetLevel();
        }
        else if (id == "jump-section") {
            jumpToSection();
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
        if (auto scene = CCDirector::get()->getRunningScene()) {
            for (auto child : CCArrayExt<CCNode*>(scene->getChildren())) {
                if (auto open = typeinfo_cast<DrumstickMenu*>(child)) { open->onClose(nullptr); return; }
            }
        }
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
    // jump hack: the game always thinks you're on the ground, so you can jump in midair
    void update(float dt) {
        if (on("jump-hack") && m_gameLayer && m_gameLayer == PlayLayer::get()) m_isOnGround = true;
        PlayerObject::update(dt);
    }

    bool pushButton(PlayerButton button) {
        if (on("jump-hack") && m_gameLayer && m_gameLayer == PlayLayer::get()) m_isOnGround = true;
        return PlayerObject::pushButton(button);
    }

    void playDeathEffect() {
        if (on("no-death-effect")) return;
        PlayerObject::playDeathEffect();
    }
};

class $modify(MenuTextInput, CCTextInputNode) {
    bool onTextFieldInsertText(CCTextFieldTTF* field, char const* text, int len, enumKeyCodes key) {
        if (on("text-length")) m_maxLabelLength = 99999;
        if (on("char-filter")) {
            std::string all;
            for (int c = 32; c < 127; c++) all += (char)c;
            m_allowedChars = all;
        }
        return CCTextInputNode::onTextFieldInsertText(field, text, len, key);
    }
};

class $modify(MenuCircleWave, CCCircleWave) {
    bool init(float startRadius, float endRadius, float duration, bool fadeIn, bool easeOut) {
        if (!CCCircleWave::init(startRadius, endRadius, duration, fadeIn, easeOut)) return false;
        if (on("no-circles")) this->setVisible(false);
        return true;
    }
};

class $modify(MenuEditLevelLayer, EditLevelLayer) {
    void onShare(CCObject* sender) {
        if (on("verify-hack") && m_level) {
            m_level->m_isVerified = true;
            m_level->m_isVerifiedRaw = true;
        }
        EditLevelLayer::onShare(sender);
    }
};

class $modify(MenuLevelInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        // a password of 1 means anyone can copy the level
        if (on("copy-hack") && level) level->m_password = 1;
        return LevelInfoLayer::init(level, challenge);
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
        bool debugWasOn = false;
        bool forcedTestMode = false;
        bool savedTestMode = false;
        // noclip stats
        int noclipDeaths = 0;
        bool touchingNow = false;
        bool touchedLastFrame = false;
        int frames = 0;
        int deadFrames = 0;
        // practice and stats tools
        std::array<int, 101> deathsAt {};
        std::vector<int> runs;          // death % of each full attempt (from the start, normal mode)
        std::set<int> placedFor;        // hotspots that already got a smart checkpoint
        std::deque<std::pair<float, CCPoint>> trail;  // last 2 seconds of positions
        std::vector<CCPoint> path, bestPath;
        float bestPathX = 0.f;
        float clock = 0.f;
        float beatClock = 0.f;
        bool passedBest = false;
        bool drillQueued = false;
        int attemptClicks = 0, totalClicks = 0, holds = 0;
        double holdMs = 0;
        std::chrono::steady_clock::time_point pressAt;
        CCDrawNode* toolsDraw = nullptr;
        float hue = 0.f;
        bool rainbowWasOn = false;
        float autoClock = 0.f;
        int statusFont = -1;
        float attemptTime = 0.f;
        bool autoHeld = false;
        CCDrawNode* replayDraw = nullptr;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        auto f = m_fields.self();
        f->sessionStart = std::chrono::steady_clock::now();
        f->debugWasOn = m_isDebugDrawEnabled;
        s_heartPeak = s_heartRate;
        clearCheated();

        f->statusFont = -1;
        auto win = CCDirector::get()->getWinSize();
        this->styleStatus();

        f->indicator = CCDrawNode::create();
        f->indicator->setPosition({ win.width - 10.f, win.height - 10.f });
        this->addChild(f->indicator, 1100);

        f->startLabel = CCLabelBMFont::create("", "bigFont.fnt");
        f->startLabel->setScale(.45f);
        f->startLabel->setPosition({ win.width / 2.f, 28.f });
        f->startLabel->setOpacity(0);
        this->addChild(f->startLabel, 1100);

        if (m_objectLayer) {
            f->toolsDraw = CCDrawNode::create();
            m_objectLayer->addChild(f->toolsDraw, 9998);
            f->replayDraw = CCDrawNode::create();
            m_objectLayer->addChild(f->replayDraw, 9999);
        }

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

    // PlayLayer has its own version of this, so the hitbox options have to answer here
    bool shouldDrawDebugHitboxes() {
        if (on("hitboxes")) return true;
        if (on("hitboxes-death") && m_playerDied) return true;
        return PlayLayer::shouldDrawDebugHitboxes();
    }

    void showHitboxes() {
        if (!m_debugDrawNode) return;
        m_isDebugDrawEnabled = true;
        m_debugDrawNode->setVisible(true);
        this->updateDebugDraw();
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (on("noclip") && object != m_anticheatSpike) {
            auto f = m_fields.self();
            f->touchingNow = true;
            markCheated();
            return;
        }
        bool wasDead = m_playerDied;
        PlayLayer::destroyPlayer(player, object);
        if (!wasDead && m_playerDied && object != m_anticheatSpike) this->recordDeath();
        if (on("hitboxes-death") && object != m_anticheatSpike) this->showHitboxes();
    }

    void showNewBest(bool newReward, int orbs, int diamonds, bool demonKey, bool noRetry, bool noTitle) {
        if (on("no-new-best")) return;
        PlayLayer::showNewBest(newReward, orbs, diamonds, demonKey, noRetry, noTitle);
    }

    void spawnCircle() {
        if (on("no-circles")) return;
        PlayLayer::spawnCircle();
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
            this->showHitboxes();
            f->drawingHitboxes = true;
        }
        else if (f->drawingHitboxes && m_debugDrawNode) {
            f->drawingHitboxes = false;
            m_isDebugDrawEnabled = f->debugWasOn;
            m_debugDrawNode->clear();
            if (m_isDebugDrawEnabled) this->updateDebugDraw();
        }

        if (m_player1) m_player1->setVisible(!on("hide-player"));
        if (m_player2 && m_gameState.m_isDualMode) m_player2->setVisible(!on("hide-player"));
        if (m_uiLayer && m_uiLayer->m_pauseBtn) m_uiLayer->m_pauseBtn->setVisible(!on("hide-pause-button"));
        if (m_attemptLabel) m_attemptLabel->setVisible(!on("hide-attempts"));
        if (m_progressBar) m_progressBar->setVisible(!on("hide-progress"));
        if (on("accurate-percent") && m_percentageLabel) {
            m_percentageLabel->setString(fmt::format("{:.2f}%", std::clamp(this->getCurrentPercent(), 0.f, 100.f)).c_str());
        }
        for (auto p : { m_player1, m_player2 }) {
            if (!p) continue;
            if (p->m_regularTrail && on("no-trail")) p->m_regularTrail->setVisible(false);
            if (p->m_waveTrail && on("no-wave-trail")) p->m_waveTrail->setVisible(false);
        }
        this->rainbow(dt);
        this->autoClick(dt);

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
        if (m_player1 && !m_playerDied) f->attemptTime += dt;
        this->updateTools(dt);
        this->updateStatus();
    }

    void styleStatus() {
        auto f = m_fields.self();
        int font = std::clamp((int)num("status-font"), 0, 3);
        if (font != f->statusFont) {
            static char const* files[] = { "bigFont.fnt", "goldFont.fnt", "chatFont.fnt", "gjFont01.fnt" };
            f->statusFont = font;
            if (f->status) f->status->removeFromParent();
            f->status = CCLabelBMFont::create("", files[font]);
            this->addChild(f->status, 1100);
        }
        auto win = CCDirector::get()->getWinSize();
        int corner = std::clamp((int)num("status-corner"), 0, 3);
        bool right = corner % 2 == 1, bottom = corner >= 2;
        f->status->setAnchorPoint({ right ? 1.f : 0.f, bottom ? 0.f : 1.f });
        f->status->setAlignment(right ? kCCTextAlignmentRight : kCCTextAlignmentLeft);
        f->status->setPosition({ right ? win.width - 6.f : 6.f, bottom ? 6.f : win.height - 22.f });
        float scale = num("status-scale") * (font == 2 ? 1.6f : 1.f);
        f->status->setScale(scale);
        f->status->setOpacity((GLubyte)(255 * std::clamp(num("status-opacity"), .1f, 1.f)));
        f->status->setVisible(!on("hide-status"));
    }

    void updateStatus() {
        auto f = m_fields.self();
        this->styleStatus();
        std::vector<std::string> lines;
        if (on("show-message")) {
            auto msg = Mod::get()->getSettingValue<std::string>("status-message");
            if (!msg.empty()) lines.push_back(msg);
        }
        if (on("show-testmode") && m_isTestMode && !f->forcedTestMode) lines.push_back("Testmode");
        auto now = std::chrono::steady_clock::now();
        double t = std::chrono::duration<double>(now.time_since_epoch()).count();
        while (!f->clicks.empty() && t - f->clicks.front() > 1.0) f->clicks.pop_front();

        if (on("show-fps")) lines.push_back(fmt::format("{} FPS", (int)std::round(f->fps)));
        if (on("show-cps")) lines.push_back(fmt::format("{} CPS", f->clicks.size()));
        if (on("show-attempts")) lines.push_back(fmt::format("Attempt {}", m_attempts));
        if (on("show-total-attempts") && m_level) lines.push_back(fmt::format("{} total attempts", m_level->m_attempts.value()));
        if (on("show-jumps") && m_level) lines.push_back(fmt::format("{} total jumps", m_level->m_jumps.value()));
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
        if (on("show-noclip-acc") && on("noclip")) {
            float acc = f->frames ? 100.f * (1.f - (float)f->deadFrames / (float)f->frames) : 100.f;
            lines.push_back(fmt::format("Noclip accuracy {:.2f}%", acc));
        }
        if (on("show-noclip") && on("noclip")) lines.push_back(fmt::format("{} noclip deaths", f->noclipDeaths));
        if (on("show-attempt-jumps")) lines.push_back(fmt::format("{} jumps", f->attemptClicks));
        if (on("show-percent")) lines.push_back(fmt::format("{:.2f}%", std::clamp(this->getCurrentPercent(), 0.f, 100.f)));
        if (on("show-level-time")) {
            int ms = (int)(f->attemptTime * 1000.f);
            lines.push_back(fmt::format("{}:{:02}.{:03}", ms / 60000, ms / 1000 % 60, ms % 1000));
        }
        if (on("show-frame")) lines.push_back(fmt::format("Frame {}", m_gameState.m_currentProgress));
        if (on("show-position") && m_player1) lines.push_back(fmt::format("X {:.1f}  Y {:.1f}", m_player1->getPositionX(), m_player1->getPositionY()));
        if (on("show-velocity") && m_player1) lines.push_back(fmt::format("Velocity {:.2f}", m_player1->getYVelocity()));
        if (on("show-dead")) lines.push_back(m_playerDied ? "Dead" : "Alive");
        if (on("show-heart-rate")) {
            pollHeartRate();
            lines.push_back(heartRateLine());
        }


        this->toolLines(lines);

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
        f->path.clear();
        f->trail.clear();
        f->passedBest = false;
        f->drillQueued = false;
        f->attemptClicks = 0;
        f->attemptTime = 0.f;
        f->beatClock = 0.f;
        this->drawTools();
    }

    void onQuit() {
        if (on("session-recap")) this->queueRecap();
        if (m_fields->forcedTestMode) m_isTestMode = m_fields->savedTestMode;
        clearCheated();
        PlayLayer::onQuit();
    }

    void countClick() {
        auto now = std::chrono::steady_clock::now();
        double t = std::chrono::duration<double>(now.time_since_epoch()).count();
        auto f = m_fields.self();
        f->clicks.push_back(t);
        f->attemptClicks++;
        f->totalClicks++;
        f->pressAt = now;
    }

    void countRelease() {
        auto f = m_fields.self();
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f->pressAt).count();
        if (ms > 0 && ms < 5000) { f->holdMs += ms; f->holds++; }
    }

    void rainbow(float dt) {
        auto f = m_fields.self();
        auto gm = GameManager::get();
        if (!on("rainbow-icon")) {
            if (f->rainbowWasOn) {
                f->rainbowWasOn = false;
                for (auto p : { m_player1, m_player2 }) if (p) {
                    p->setColor(gm->colorForIdx(gm->getPlayerColor()));
                    p->setSecondColor(gm->colorForIdx(gm->getPlayerColor2()));
                }
            }
            return;
        }
        f->rainbowWasOn = true;
        f->hue = std::fmod(f->hue + dt * 120.f, 360.f);
        auto hsv = [](float h) {
            float x = 1.f - std::abs(std::fmod(h / 60.f, 2.f) - 1.f);
            float r = 0, g = 0, b = 0;
            if (h < 60) { r = 1; g = x; } else if (h < 120) { r = x; g = 1; } else if (h < 180) { g = 1; b = x; }
            else if (h < 240) { g = x; b = 1; } else if (h < 300) { r = x; b = 1; } else { r = 1; b = x; }
            return ccColor3B { (GLubyte)(r * 255), (GLubyte)(g * 255), (GLubyte)(b * 255) };
        };
        for (auto p : { m_player1, m_player2 }) if (p) {
            p->setColor(hsv(f->hue));
            p->setSecondColor(hsv(std::fmod(f->hue + 180.f, 360.f)));
        }
    }

    void autoClick(float dt) {
        auto f = m_fields.self();
        if (!on("auto-clicker")) {
            if (f->autoHeld) { this->handleButton(false, 1, true); f->autoHeld = false; }
            return;
        }
        if (!m_player1 || m_player1->m_isDead) return;
        markCheated();
        f->autoClock += dt;
        float half = .5f / std::max(1.f, num("auto-clicker-cps"));
        if (f->autoClock >= half) {
            f->autoClock = 0.f;
            f->autoHeld = !f->autoHeld;
            this->handleButton(f->autoHeld, 1, true);
        }
    }

    // ---- practice and stats tools ----

    float levelLength() { return m_levelLength > 0.f ? m_levelLength : 1.f; }
    bool fromStart() { return !m_isPracticeMode && !m_startPosObject; }

    void recordDeath() {
        auto f = m_fields.self();
        int pct = std::clamp((int)this->getCurrentPercent(), 0, 100);
        f->deathsAt[pct]++;
        if (fromStart()) {
            f->runs.push_back(pct);
            if (m_player1 && m_player1->getPositionX() > f->bestPathX) {
                f->bestPathX = m_player1->getPositionX();
                f->bestPath = f->path;
            }
        }
        // death replay: freeze the last two seconds as a trail
        if (f->replayDraw) {
            f->replayDraw->clear();
            if (on("death-replay") && f->trail.size() > 1) {
                for (size_t i = 1; i < f->trail.size(); i++) {
                    float a = (float)i / (float)f->trail.size();
                    f->replayDraw->drawSegment(f->trail[i - 1].second, f->trail[i].second, 1.6f, { 1.f, 1.f, 1.f, .15f + .75f * a });
                }
                f->replayDraw->drawDot(f->trail.back().second, 5.f, { 1.f, .3f, .3f, .95f });
            }
        }
        this->drawTools();
    }

    void drawTools() {
        auto f = m_fields.self();
        if (!f->toolsDraw) return;
        f->toolsDraw->clear();
        if (on("racing-line") && f->bestPath.size() > 1) {
            for (size_t i = 1; i < f->bestPath.size(); i++) {
                f->toolsDraw->drawSegment(f->bestPath[i - 1], f->bestPath[i], 1.2f, { .35f, .85f, 1.f, .45f });
            }
        }
        if (on("past-best") && m_level) {
            int best = m_level->m_normalPercent.value();
            if (best > 0 && best < 100) {
                float x = levelLength() * best / 100.f;
                f->toolsDraw->drawSegment({ x, -200.f }, { x, 2000.f }, 1.5f, { 1.f, .82f, .2f, .55f });
            }
        }
    }

    void updateTools(float dt) {
        auto f = m_fields.self();
        if (!m_player1 || m_player1->m_isDead || m_playerDied) return;
        f->clock += dt;
        auto pos = m_player1->getPosition();
        int pct = std::clamp((int)this->getCurrentPercent(), 0, 100);

        // trail and path samples
        f->trail.push_back({ f->clock, pos });
        while (!f->trail.empty() && f->clock - f->trail.front().first > 2.f) f->trail.pop_front();
        if (f->path.empty() || std::abs(pos.x - f->path.back().x) > 6.f) f->path.push_back(pos);

        // past best: say when you pass it
        if (on("past-best") && fromStart() && m_level && !f->passedBest) {
            int best = m_level->m_normalPercent.value();
            if (best > 0 && best < 100 && pct > best) {
                f->passedBest = true;
                this->startPosLabel("Past your best");
            }
        }

        // smart checkpoints: drop one just before a spot you keep dying at
        if (on("smart-checkpoints") && m_isPracticeMode && m_player1->m_isOnGround) {
            for (int hot = pct + 1; hot <= std::min(100, pct + 3); hot++) {
                if (f->deathsAt[hot] >= 3 && !f->placedFor.count(hot)) {
                    f->placedFor.insert(hot);
                    this->markCheckpoint();
                    this->startPosLabel("Checkpoint before your trouble spot");
                    break;
                }
            }
        }

        // section drill: go back to your checkpoint when you clear the section
        if (on("section-drill") && m_isPracticeMode && !f->drillQueued && pct >= (int)num("drill-end")) {
            f->drillQueued = true;
            Loader::get()->queueInMainThread([] { if (auto pl = PlayLayer::get()) pl->resetLevel(); });
        }

        // metronome
        if (on("metronome")) {
            float beat = 60.f / std::max(30.f, num("metronome-bpm"));
            f->beatClock += dt;
            if (f->beatClock >= beat) {
                f->beatClock = std::fmod(f->beatClock, beat);
                FMODAudioEngine::sharedEngine()->playEffect("counter003.ogg");
            }
        }
    }

    void toolLines(std::vector<std::string>& lines) {
        auto f = m_fields.self();
        auto const& runs = f->runs;
        if (on("tilt-meter") && runs.size() >= 6) {
            double all = 0, recent = 0;
            for (int r : runs) all += r;
            all /= runs.size();
            for (size_t i = runs.size() - 5; i < runs.size(); i++) recent += runs[i];
            recent /= 5.0;
            char const* mood = recent >= all * .85 ? "Calm" : recent >= all * .6 ? "Shaky" : "Tilted, take a break";
            lines.push_back(fmt::format("Tilt: {}", mood));
        }
        if (on("consistency") && runs.size() >= 5) {
            int best = *std::max_element(runs.begin(), runs.end());
            size_t from = runs.size() > 20 ? runs.size() - 20 : 0;
            int good = 0;
            for (size_t i = from; i < runs.size(); i++) if (runs[i] >= best * .8) good++;
            lines.push_back(fmt::format("Consistency {}/{}", good, runs.size() - from));
        }
        if (on("click-stats")) {
            double avg = f->holds ? f->holdMs / f->holds : 0;
            lines.push_back(fmt::format("Clicks {}   hold {:.0f} ms", f->attemptClicks, avg));
        }
        if (on("warmup-tracker")) {
            int s = (int)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - f->sessionStart).count();
            lines.push_back(s < 600 ? fmt::format("Warming up {}:{:02}", s / 60, s % 60) : std::string("Warmed up"));
        }
    }

    void queueRecap() {
        auto f = m_fields.self();
        if (m_attempts < 3) return;
        int s = (int)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - f->sessionStart).count();
        int worst = 0;
        for (int i = 1; i <= 100; i++) if (f->deathsAt[i] > f->deathsAt[worst]) worst = i;
        int best = f->runs.empty() ? 0 : *std::max_element(f->runs.begin(), f->runs.end());
        std::string body = fmt::format(
            "Played <cy>{}:{:02}</c> over <cy>{}</c> attempts.\nBest run from the start: <cg>{}%</c>\nMost deaths at <cr>{}%</c> ({} times)\n{} clicks",
            s / 60, s % 60, (int)m_attempts, best, worst, f->deathsAt[worst], f->totalClicks);
        if (on("show-heart-rate") && s_heartPeak > 0) body += fmt::format("\nPeak heart rate <cr>{} BPM</c>", s_heartPeak);
        std::string title = m_level ? std::string(m_level->m_levelName) : std::string("Session");

        // show it once the next screen has loaded
        // a detached node keeps the timer alive while the scene changes
        auto node = CCNode::create();
        node->retain();
        CCDirector::get()->getActionManager()->addAction(CCSequence::create(CCDelayTime::create(1.f), CallFuncExt::create([node, title, body] {
            FLAlertLayer::create(title.c_str(), body, "OK")->show();
            node->release();
        }), nullptr), node, false);
    }

    void jumpTo(int target) {
        auto f = m_fields.self();
        if (!m_isPracticeMode) { this->startPosLabel("Turn on practice mode first"); return; }
        StartPosObject* pick = nullptr;
        for (auto sp : f->startPositions) {
            if (sp->getPositionX() / levelLength() * 100.f <= target + .5f) pick = sp;
        }
        if (!pick && !f->startPositions.empty()) pick = f->startPositions.front();
        if (!pick) { this->startPosLabel("This level has no start positions to jump to"); return; }
        this->switchToStartPosObject(pick);
        this->startPosLabel(fmt::format("Jumped to {}%", (int)(pick->getPositionX() / levelLength() * 100.f)));
    }
};

static void switchStartPos(int dir) {
    if (auto pl = PlayLayer::get()) static_cast<MenuPlayLayer*>(pl)->switchStart(dir);
}

static void redrawTools() {
    if (auto pl = PlayLayer::get()) static_cast<MenuPlayLayer*>(pl)->drawTools();
}

static void jumpToSection() {
    auto pl = PlayLayer::get();
    if (!pl) { Notification::create("Open a level first", NotificationIcon::Info)->show(); return; }
    static_cast<MenuPlayLayer*>(pl)->jumpTo((int)num("jump-to"));
}

class $modify(MenuClickCounter, GJBaseGameLayer) {
    void processQueuedButtons(float dt, bool clearInputQueue) {
        auto pl = PlayLayer::get();
        if (pl && static_cast<GJBaseGameLayer*>(pl) == this) {
            for (auto const& cmd : m_queuedButtons) {
                if (cmd.m_button != PlayerButton::Jump) continue;
                if (cmd.m_isPush) static_cast<MenuPlayLayer*>(pl)->countClick();
                else static_cast<MenuPlayLayer*>(pl)->countRelease();
            }
        }
        GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
    }
};

// ---------------------------------------------------------------------------
// Pause menu: confirm exit, and a button to open the menu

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

class $modify(MenuPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = drumstickPauseColumn(this);
        auto spr = CircleButtonSprite::createWithSprite("menu.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(MenuPauseLayer::onDrumstickMenu));
        menu->addChild(btn, 0);
        menu->updateLayout();
    }

    void onDrumstickMenu(CCObject*) {
        DrumstickMenu::toggleOpen();
    }

    // asks first, then calls the original button once you say yes
    template <class F>
    bool confirmFirst(char const* hack, bool& confirmed, char const* title, char const* text, char const* yes, F redo) {
        if (!on(hack) || confirmed) { confirmed = false; return false; }
        createQuickPopup(title, text, "Cancel", yes, [&confirmed, redo](FLAlertLayer*, bool ok) {
            if (!ok) return;
            confirmed = true;
            redo();
        });
        return true;
    }

    void onRestart(CCObject* sender) {
        static bool confirmed = false;
        Ref<PauseLayer> self = this;
        if (this->confirmFirst("confirm-restart", confirmed, "Restart?", "Your attempt starts over.", "Restart",
            [self, sender] { static_cast<MenuPauseLayer*>(self.data())->onRestart(sender); })) return;
        PauseLayer::onRestart(sender);
    }

    void onRestartFull(CCObject* sender) {
        static bool confirmed = false;
        Ref<PauseLayer> self = this;
        if (this->confirmFirst("confirm-restart", confirmed, "Restart?", "Your attempt starts over.", "Restart",
            [self, sender] { static_cast<MenuPauseLayer*>(self.data())->onRestartFull(sender); })) return;
        PauseLayer::onRestartFull(sender);
    }

    void onPracticeMode(CCObject* sender) {
        static bool confirmed = false;
        Ref<PauseLayer> self = this;
        if (this->confirmFirst("confirm-practice", confirmed, "Practice mode?", "Switch to practice mode.", "Switch",
            [self, sender] { static_cast<MenuPauseLayer*>(self.data())->onPracticeMode(sender); })) return;
        PauseLayer::onPracticeMode(sender);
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
