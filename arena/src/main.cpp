#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>

#include <chrono>
#include <random>

using namespace geode::prelude;

static constexpr auto SERVER = "https://drumsticks-arena.up.railway.app";

// ---------------------------------------------------------------------------
// Account: shares its install token with Drumstick's Versus, so both mods are
// the same player on the server.

static std::string installToken() {
    auto own = Mod::get()->getSavedValue<std::string>("token", "");
    if (own.size() >= 16) return own;
    if (auto versus = Loader::get()->getLoadedMod("drumstickgd.versus")) {
        auto shared = versus->getSavedValue<std::string>("token", "");
        if (shared.size() >= 16) {
            Mod::get()->setSavedValue("token", shared);
            return shared;
        }
    }
    std::random_device rd;
    std::mt19937_64 gen(((uint64_t)rd() << 32) ^ rd());
    own = fmt::format("{:016x}{:016x}", gen(), gen());
    Mod::get()->setSavedValue("token", own);
    return own;
}

static bool loggedIn() {
    return GJAccountManager::get()->m_accountID > 0;
}

static void send(std::string const& path, matjson::Value body) {
    if (!loggedIn()) return;
    auto acc = GJAccountManager::get();
    body["accountID"] = acc->m_accountID;
    body["username"] = std::string(acc->m_username);
    auto req = web::WebRequest().header("x-drumstick-token", installToken()).bodyJSON(body).post(fmt::format("{}{}", SERVER, path));
    async::spawn(std::move(req), [path](web::WebResponse res) {
        if (!res.ok()) log::warn("arena {} failed ({}): {}", path, res.code(), res.string().unwrapOr(""));
    });
}

static std::string playerUrl() {
    return fmt::format("{}/p/{}", SERVER, std::string(GJAccountManager::get()->m_username));
}

static int modeOf(PlayerObject* p) {
    if (p->m_isShip) return 1;
    if (p->m_isBall) return 2;
    if (p->m_isBird) return 3;
    if (p->m_isDart) return 4;
    if (p->m_isRobot) return 5;
    if (p->m_isSpider) return 6;
    if (p->m_isSwing) return 7;
    return 0;
}


// Drumstick's Menu marks attempts where a cheat was used
static bool attemptCheated() {
    auto menu = Loader::get()->getLoadedMod("drumstickgd.menu");
    return menu && menu->getSavedValue<bool>("attempt-cheated", false);
}

// ---------------------------------------------------------------------------
// Tracking

class $modify(ArenaPlayLayer, PlayLayer) {
    struct Fields {
        int levelID = 0;
        int runStart = 0;
        int best = 0;               // best normal-mode percent, to know when to upload a run
        bool counted = false;
        bool started = false;
        float liveTimer = 0.f;
        float frameTimer = 0.f;
        std::chrono::steady_clock::time_point attemptStart;
        std::vector<std::array<float, 3>> frames;
    };

    matjson::Value levelInfo() {
        auto body = matjson::Value::object();
        body["levelID"] = m_fields->levelID;
        body["levelName"] = std::string(m_level->m_levelName);
        body["creator"] = std::string(m_level->m_creatorName);
        body["stars"] = (int)m_level->m_stars.value();
        return body;
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        auto f = m_fields.self();
        f->levelID = level ? level->m_levelID.value() : 0; // 0 = local level, not tracked
        f->best = level ? level->m_normalPercent.value() : 0;
        f->attemptStart = std::chrono::steady_clock::now();
        return true;
    }

    bool tracking() {
        return m_fields->levelID > 0 && loggedIn() && Mod::get()->getSettingValue<bool>("share");
    }

    bool onStartpos() {
        return m_isTestMode && m_fields->runStart > 0;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();
        if (!this->tracking()) return;
        if (!f->started) {
            f->started = true;
            f->runStart = std::clamp((int)this->getCurrentPercent(), 0, 100);
        }

        // path of this attempt, 15 times a second, for playback on the site
        f->frameTimer += dt;
        if (f->frameTimer >= 1.f / 15.f && m_player1 && !m_player1->m_isDead && f->frames.size() < 20000) {
            f->frameTimer = 0.f;
            f->frames.push_back({ m_player1->getPositionX(), m_player1->getPositionY(), (float)modeOf(m_player1) });
        }

        f->liveTimer += dt;
        if (f->liveTimer >= 3.f) {
            f->liveTimer = 0.f;
            auto body = this->levelInfo();
            body["percent"] = (double)this->getCurrentPercent();
            body["attempt"] = m_attempts;
            body["practice"] = (bool)m_isPracticeMode;
            body["startpos"] = this->onStartpos();
            send("/arena/live", body);
        }
    }

    void reportAttempt(int end, bool completed) {
        auto f = m_fields.self();
        if (!this->tracking() || f->counted) return;
        f->counted = true;
        if (attemptCheated()) return; // cheated attempts never reach the site

        auto seconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - f->attemptStart).count() / 1000.0;
        auto body = this->levelInfo();
        body["start"] = f->runStart;
        body["end"] = end;
        body["completed"] = completed;
        body["practice"] = (bool)m_isPracticeMode;
        body["seconds"] = seconds;
        send("/arena/attempt", body);

        // a new best from the start in normal mode: upload the path so the site can play it back
        bool fromStart = f->runStart == 0 && !m_isPracticeMode && !m_isTestMode;
        if (fromStart && (end > f->best || completed) && !f->frames.empty()) {
            f->best = std::max(f->best, end);
            auto run = this->levelInfo();
            run["percent"] = completed ? 100 : end;
            run["completed"] = completed;
            auto frames = matjson::Value::array();
            for (auto const& fr : f->frames) {
                auto item = matjson::Value::array();
                item.push((double)fr[0]);
                item.push((double)fr[1]);
                item.push((int)fr[2]);
                frames.push(item);
            }
            run["frames"] = frames;
            send("/arena/run", run);
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        if (object == m_anticheatSpike || !player || !player->m_isDead) return;
        this->reportAttempt(std::clamp((int)this->getCurrentPercent(), 0, 100), false);
    }

    void levelComplete() {
        this->reportAttempt(100, true);
        PlayLayer::levelComplete();
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        auto f = m_fields.self();
        f->counted = false;
        f->frames.clear();
        f->frameTimer = 0.f;
        f->attemptStart = std::chrono::steady_clock::now();
        f->runStart = std::clamp((int)this->getCurrentPercent(), 0, 100);
    }

    void onQuit() {
        if (this->tracking()) send("/arena/live", matjson::Value::object());
        PlayLayer::onQuit();
    }
};

// ---------------------------------------------------------------------------
// Pause menu: Arena panel. Buttons for other Drumstick mods only show when
// those mods are installed.

class ArenaPanel : public Popup {
protected:
    int m_levelID = 0;

    bool init(int levelID) {
        m_levelID = levelID;
        if (!Popup::init(300.f, 230.f)) return false;
        this->setTitle("Drumstick's Arena", "goldFont.fnt", .8f, 22.f);

        auto box = m_bgSprite->boundingBox();
        auto menu = CCMenu::create();
        menu->ignoreAnchorPointForPosition(false);
        menu->setContentSize({ 260.f, 160.f });
        menu->setPosition({ box.getMidX(), box.getMidY() - 14.f });
        menu->setLayout(ColumnLayout::create()->setGap(8.f)->setAxisReverse(true));
        m_mainLayer->addChild(menu);

        auto add = [&](char const* text, SEL_MenuHandler sel) {
            auto spr = ButtonSprite::create(text, 220, true, "goldFont.fnt", "GJ_button_01.png", 30.f, .7f);
            menu->addChild(CCMenuItemSpriteExtra::create(spr, this, sel));
        };
        add("My page", menu_selector(ArenaPanel::onMyPage));
        if (m_levelID > 0) add("This level", menu_selector(ArenaPanel::onLevel));
        if (Loader::get()->getLoadedMod("drumstickgd.ghost-mod")) add(this->toggleText("Ghost", "drumstickgd.ghost-mod", "show-ghost").c_str(), menu_selector(ArenaPanel::onGhost));
        if (Loader::get()->getLoadedMod("drumstickgd.death-map")) add(this->toggleText("Death map", "drumstickgd.death-map", "show-map").c_str(), menu_selector(ArenaPanel::onDeathMap));
        menu->updateLayout();

        if (!loggedIn()) {
            auto warn = CCLabelBMFont::create("Log in to your GD account to show up on the site", "chatFont.fnt");
            warn->setScale(.6f);
            warn->setColor({ 255, 140, 140 });
            warn->setPosition({ box.getMidX(), box.getMinY() + 16.f });
            m_mainLayer->addChild(warn);
        }
        return true;
    }

    std::string toggleText(char const* label, char const* modID, char const* key) {
        auto mod = Loader::get()->getLoadedMod(modID);
        bool on = mod && mod->getSettingValue<bool>(key);
        return fmt::format("{}: {}", label, on ? "On" : "Off");
    }

    void flip(char const* modID, char const* key) {
        auto mod = Loader::get()->getLoadedMod(modID);
        if (!mod) return;
        mod->setSettingValue<bool>(key, !mod->getSettingValue<bool>(key));
        auto level = m_levelID;
        this->onClose(nullptr);
        if (auto again = ArenaPanel::create(level)) again->show();
    }

    void onMyPage(CCObject*) { utils::web::openLinkInBrowser(playerUrl()); }
    void onLevel(CCObject*) { utils::web::openLinkInBrowser(fmt::format("{}/l/{}", SERVER, m_levelID)); }
    void onGhost(CCObject*) { this->flip("drumstickgd.ghost-mod", "show-ghost"); }
    void onDeathMap(CCObject*) { this->flip("drumstickgd.death-map", "show-map"); }

public:
    static ArenaPanel* create(int levelID) {
        auto ret = new ArenaPanel();
        if (ret->init(levelID)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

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

class $modify(ArenaPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = drumstickPauseColumn(this);
        auto spr = CircleButtonSprite::createWithSprite("arena.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ArenaPauseLayer::onDrumstickArena));
        btn->setID("arena-button"_spr);
        menu->addChild(btn, 1);
        menu->updateLayout();
    }

    void onDrumstickArena(CCObject*) {
        auto pl = PlayLayer::get();
        int id = pl && pl->m_level ? pl->m_level->m_levelID.value() : 0;
        if (auto panel = ArenaPanel::create(id)) panel->show();
    }
};
