#include <Geode/Geode.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/LoadingSpinner.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/Keyboard.hpp>

#include <random>
#include <array>

using namespace geode::prelude;

static constexpr auto SERVER = "https://drumsticks-arena.up.railway.app";

// ---------------------------------------------------------------------------
// Server access

static std::string installToken() {
    auto token = Mod::get()->getSavedValue<std::string>("token", "");
    if (token.size() >= 16) return token;
    // same player as Drumstick's Arena if that was set up first
    if (auto arena = Loader::get()->getLoadedMod("drumstickgd.arena")) {
        auto shared = arena->getSavedValue<std::string>("token", "");
        if (shared.size() >= 16) {
            Mod::get()->setSavedValue("token", shared);
            return shared;
        }
    }
    std::random_device rd;
    std::mt19937_64 gen(((uint64_t)rd() << 32) ^ rd());
    token = fmt::format("{:016x}{:016x}", gen(), gen());
    Mod::get()->setSavedValue("token", token);
    return token;
}

static bool loggedIn() {
    return GJAccountManager::get()->m_accountID > 0;
}

static web::WebFuture post(std::string const& path, matjson::Value body = matjson::Value()) {
    auto acc = GJAccountManager::get();
    if (!body.isObject()) body = matjson::Value::object();
    body["accountID"] = acc->m_accountID;
    body["username"] = std::string(acc->m_username);
    return web::WebRequest()
        .header("x-drumstick-token", installToken())
        .bodyJSON(body)
        .post(fmt::format("{}{}", SERVER, path));
}

// Parses a response into JSON, or an error message to show.
static Result<matjson::Value, std::string> parse(web::WebResponse& res) {
    auto json = res.json();
    if (json.isErr()) {
        return Err(res.code() == 0 ? std::string("Can't reach the Versus server") : fmt::format("Server error ({})", res.code()));
    }
    auto value = json.unwrap();
    if (value.contains("error")) return Err(value["error"].asString().unwrapOr("Something went wrong"));
    return Ok(value);
}


// Drumstick's Menu marks attempts where a cheat was used
static bool attemptCheated() {
    auto menu = Loader::get()->getLoadedMod("drumstickgd.menu");
    return menu && menu->getSavedValue<bool>("attempt-cheated", false);
}

// ---------------------------------------------------------------------------
// Match state

struct PlayerInfo {
    std::string name, tier;
    int rating = 1000, wins = 0, losses = 0, draws = 0;
};

static PlayerInfo readPlayer(matjson::Value const& v) {
    PlayerInfo p;
    p.name = v["name"].asString().unwrapOr("");
    p.tier = v["tier"].asString().unwrapOr("Bronze");
    p.rating = (int)v["rating"].asInt().unwrapOr(1000);
    p.wins = (int)v["wins"].asInt().unwrapOr(0);
    p.losses = (int)v["losses"].asInt().unwrapOr(0);
    p.draws = (int)v["draws"].asInt().unwrapOr(0);
    return p;
}

struct Match {
    std::string id;
    int levelID = 0;
    std::string levelName;
    PlayerInfo opponent;
    int opponentBest = 0;
    int myBest = 0;
    int timeLeftMs = 0;
    int startsInMs = 0;
    bool finished = false;
    std::string result;     // win / loss / draw
    int ratingChange = 0;
    bool practice = false;   // vs DrumBot, doesn't change your rank
    PlayerInfo me;
};

static std::optional<Match> s_match;
static bool s_resultShown = false;

static Match readMatch(matjson::Value const& v) {
    Match m;
    m.id = v["matchId"].asString().unwrapOr("");
    m.levelID = (int)v["levelID"].asInt().unwrapOr(0);
    m.levelName = v["levelName"].asString().unwrapOr("");
    m.opponent = readPlayer(v["opponent"]);
    m.opponentBest = (int)v["opponent"]["best"].asInt().unwrapOr(0);
    m.myBest = (int)v["myBest"].asInt().unwrapOr(0);
    m.timeLeftMs = (int)v["timeLeft"].asInt().unwrapOr(0);
    m.startsInMs = (int)v["startsIn"].asInt().unwrapOr(0);
    m.finished = v["finished"].asBool().unwrapOr(false);
    m.result = v["result"].asString().unwrapOr("");
    m.ratingChange = (int)v["ratingChange"].asInt().unwrapOr(0);
    m.practice = v["practice"].asBool().unwrapOr(false);
    m.me = readPlayer(v["me"]);
    return m;
}

static void showResult(Match const& m) {
    if (s_resultShown) return;
    s_resultShown = true;
    std::string title = m.result == "win" ? "You won!" : m.result == "draw" ? "Draw" : "You lost";
    std::string body;
    if (m.practice) {
        body = fmt::format("vs <cy>{}</c>\nPractice match, your rank didn't change", m.opponent.name);
    }
    else {
        std::string change = m.ratingChange >= 0 ? fmt::format("<cg>+{}</c>", m.ratingChange) : fmt::format("<cr>{}</c>", m.ratingChange);
        body = fmt::format("vs <cy>{}</c>\n{}  ->  {} {}", m.opponent.name, change, m.me.tier, m.me.rating);
    }
    FLAlertLayer::create(title.c_str(), body, "OK")->show();
}

static void openMatchLevel(Match const& m) {
    auto glm = GameLevelManager::get();
    GJGameLevel* level = glm->getSavedLevel(m.levelID);
    if (!level) {
        level = GJGameLevel::create();
        level->m_levelID = m.levelID;
        level->m_levelName = m.levelName;
    }
    auto scene = LevelInfoLayer::scene(level, false);
    CCDirector::get()->pushScene(CCTransitionFade::create(.5f, scene));
}

static std::string clock(int ms) {
    int s = std::max(0, ms / 1000);
    return fmt::format("{}:{:02}", s / 60, s % 60);
}

// ---------------------------------------------------------------------------
// The Versus popup

class VersusPopup : public Popup {
protected:
    async::TaskHolder<web::WebResponse> m_task;
    CCLabelBMFont* m_tier = nullptr;
    CCLabelBMFont* m_stats = nullptr;
    CCLabelBMFont* m_status = nullptr;
    LoadingSpinner* m_spinner = nullptr;
    CCMenu* m_actions = nullptr;
    std::string m_ticket;
    float m_searchTime = 0.f;
    float m_pollTimer = 0.f;
    bool m_busy = false;

    enum class State { Loading, Idle, Searching, InMatch, Error } m_state = State::Loading;

    bool init() {
        if (!Popup::init(320.f, 220.f)) return false;
        this->setTitle("Versus", "goldFont.fnt", 1.f, 24.f);

        auto box = m_bgSprite->boundingBox();
        float cx = box.getMidX();

        m_tier = CCLabelBMFont::create("", "bigFont.fnt");
        m_tier->setScale(.7f);
        m_tier->setPosition({ cx, box.getMaxY() - 64.f });
        m_mainLayer->addChild(m_tier);

        m_stats = CCLabelBMFont::create("", "goldFont.fnt");
        m_stats->setScale(.5f);
        m_stats->setPosition({ cx, box.getMaxY() - 88.f });
        m_mainLayer->addChild(m_stats);

        m_status = CCLabelBMFont::create("", "chatFont.fnt");
        m_status->setScale(.75f);
        m_status->setPosition({ cx, box.getMinY() + 92.f });
        m_mainLayer->addChild(m_status);

        m_spinner = LoadingSpinner::create(28.f);
        m_spinner->setPosition({ cx, box.getMinY() + 92.f });
        m_mainLayer->addChild(m_spinner);

        m_actions = CCMenu::create();
        m_actions->ignoreAnchorPointForPosition(false);
        m_actions->setContentSize({ 280.f, 40.f });
        m_actions->setPosition({ cx, box.getMinY() + 40.f });
        m_actions->setLayout(RowLayout::create()->setGap(10.f));
        m_mainLayer->addChild(m_actions);

        if (!loggedIn()) {
            this->setError("Log in to your GD account to play Versus");
            return true;
        }

        this->schedule(schedule_selector(VersusPopup::tick), 0.f);
        this->refresh();
        return true;
    }

    void setButtons(std::vector<std::pair<char const*, SEL_MenuHandler>> buttons) {
        m_actions->removeAllChildren();
        for (auto& [text, sel] : buttons) {
            auto spr = ButtonSprite::create(text, "goldFont.fnt", "GJ_button_01.png", .8f);
            m_actions->addChild(CCMenuItemSpriteExtra::create(spr, this, sel));
        }
        m_actions->updateLayout();
    }

    void setError(std::string const& msg) {
        m_state = State::Error;
        m_spinner->setVisible(false);
        m_status->setString(msg.c_str());
        m_status->setColor({ 255, 120, 120 });
        this->setButtons({ { "Retry", menu_selector(VersusPopup::onRetry) } });
    }

    void showMe(PlayerInfo const& me) {
        m_tier->setString(fmt::format("{} {}", me.tier, me.rating).c_str());
        m_tier->setColor(this->tierColor(me.tier));
        m_stats->setString(fmt::format("{}W  {}L  {}D", me.wins, me.losses, me.draws).c_str());
    }

    ccColor3B tierColor(std::string const& tier) {
        if (tier == "Silver") return { 200, 215, 230 };
        if (tier == "Gold") return { 255, 210, 60 };
        if (tier == "Platinum") return { 90, 230, 210 };
        if (tier == "Diamond") return { 120, 170, 255 };
        if (tier == "Champion") return { 255, 90, 200 };
        return { 225, 150, 90 }; // Bronze
    }

    void showIdle() {
        m_state = State::Idle;
        m_spinner->setVisible(false);
        m_status->setColor({ 255, 255, 255 });
        m_status->setString("Same level, unlimited attempts. First to beat it wins.");
        this->setButtons({
            { "Find Match", menu_selector(VersusPopup::onFind) },
            { "Race Bot", menu_selector(VersusPopup::onBot) },
        });
    }

    void showMatch(Match const& m) {
        s_match = m;
        m_state = State::InMatch;
        m_spinner->setVisible(false);
        m_status->setColor({ 255, 255, 255 });
        if (m.finished) {
            showResult(m);
            this->showIdle();
            return;
        }
        m_status->setString(fmt::format("vs {} ({} {}){}  -  {} left",
            m.opponent.name, m.opponent.tier, m.opponent.rating, m.practice ? ", practice" : "", clock(m.timeLeftMs)).c_str());
        this->setButtons({
            { "Play", menu_selector(VersusPopup::onPlay) },
            { "Forfeit", menu_selector(VersusPopup::onForfeit) },
        });
    }

    void refresh() {
        m_busy = true;
        m_spinner->setVisible(true);
        m_task.spawn(post("/me"), [this](web::WebResponse res) {
            m_busy = false;
            auto value = parse(res);
            if (value.isErr()) { this->setError(value.unwrapErr()); return; }
            auto v = value.unwrap();
            this->showMe(readPlayer(v["me"]));
            if (v["match"].isObject()) {
                s_resultShown = false;
                this->showMatch(readMatch(v["match"]));
            }
            else {
                // a match that ended while we were away still gets its result shown
                if (s_match && !s_resultShown) {
                    s_match->finished = true;
                }
                s_match.reset();
                this->showIdle();
            }
        });
    }

    void tick(float dt) {
        if (m_state != State::Searching) return;
        m_searchTime += dt;
        m_status->setString(fmt::format("Searching...  {}", clock((int)(m_searchTime * 1000))).c_str());
        m_pollTimer += dt;
        if (m_pollTimer < 2.f || m_busy) return;
        m_pollTimer = 0.f;
        m_busy = true;
        auto body = matjson::Value::object();
        body["ticket"] = m_ticket;
        m_task.spawn(post("/queue/status", body), [this](web::WebResponse res) {
            m_busy = false;
            if (m_state != State::Searching) return;
            auto value = parse(res);
            if (value.isErr()) { this->setError(value.unwrapErr()); return; }
            auto v = value.unwrap();
            if (!v["matched"].asBool().unwrapOr(false)) return;
            this->onMatched(readMatch(v["match"]));
        });
    }

    void onMatched(Match const& m) {
        s_resultShown = false;
        this->showMatch(m);
        this->onClose(nullptr);
        openMatchLevel(m);
    }

    void onFind(CCObject*) {
        if (m_busy) return;
        m_busy = true;
        m_spinner->setVisible(true);
        m_task.spawn(post("/queue"), [this](web::WebResponse res) {
            m_busy = false;
            auto value = parse(res);
            if (value.isErr()) { this->setError(value.unwrapErr()); return; }
            auto v = value.unwrap();
            if (v["matched"].asBool().unwrapOr(false)) { this->onMatched(readMatch(v["match"])); return; }
            m_ticket = v["ticket"].asString().unwrapOr("");
            m_state = State::Searching;
            m_searchTime = 0.f;
            m_pollTimer = 0.f;
            m_status->setColor({ 255, 255, 255 });
            this->setButtons({
                { "Cancel", menu_selector(VersusPopup::onCancel) },
                { "Race Bot", menu_selector(VersusPopup::onBot) },
            });
        });
    }

    void onBot(CCObject*) {
        if (m_busy) return;
        if (m_state == State::Searching) {
            auto cancel = matjson::Value::object();
            cancel["ticket"] = m_ticket;
            async::spawn(post("/queue/cancel", cancel), [](web::WebResponse) {});
        }
        m_state = State::Loading;
        m_busy = true;
        m_spinner->setVisible(true);
        m_status->setString("");
        m_task.spawn(post("/queue/bot"), [this](web::WebResponse res) {
            m_busy = false;
            auto value = parse(res);
            if (value.isErr()) { this->setError(value.unwrapErr()); return; }
            this->onMatched(readMatch(value.unwrap()["match"]));
        });
    }

    void onCancel(CCObject*) {
        auto body = matjson::Value::object();
        body["ticket"] = m_ticket;
        async::spawn(post("/queue/cancel", body), [](web::WebResponse) {});
        m_state = State::Idle;
        this->showIdle();
    }

    void onPlay(CCObject*) {
        if (!s_match) return;
        auto m = *s_match;
        this->onClose(nullptr);
        openMatchLevel(m);
    }

    void onForfeit(CCObject*) {
        if (!s_match) return;
        Ref<VersusPopup> self = this;
        createQuickPopup("Forfeit", "Give up this match? It counts as a loss.", "Keep playing", "Forfeit",
            [self](FLAlertLayer*, bool yes) {
                if (!yes || !s_match) return;
                auto body = matjson::Value::object();
                body["matchId"] = s_match->id;
                self->m_task.spawn(post("/match/forfeit", body), [self](web::WebResponse res) {
                    auto value = parse(res);
                    if (value.isErr()) { self->setError(value.unwrapErr()); return; }
                    auto m = readMatch(value.unwrap()["match"]);
                    s_resultShown = false;
                    showResult(m);
                    s_match.reset();
                    self->showMe(m.me);
                    self->showIdle();
                });
            });
    }

    void onRetry(CCObject*) {
        if (!loggedIn()) return;
        m_status->setColor({ 255, 255, 255 });
        m_status->setString("");
        this->refresh();
    }

public:
    static VersusPopup* create() {
        auto ret = new VersusPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// ---------------------------------------------------------------------------
// Light up the Versus button and make it open the popup

static void brighten(CCNode* node) {
    if (auto rgba = typeinfo_cast<CCRGBAProtocol*>(node)) rgba->setColor(ccColor3B { 255, 255, 255 });
    if (auto children = node->getChildren()) {
        for (auto child : CCArrayExt<CCNode*>(children)) brighten(child);
    }
}

static CCMenuItemSpriteExtra* findButton(CCNode* node, SEL_MenuHandler sel) {
    if (auto item = typeinfo_cast<CCMenuItemSpriteExtra*>(node)) {
        if (item->m_pfnSelector == sel) return item;
    }
    if (auto children = node->getChildren()) {
        for (auto child : CCArrayExt<CCNode*>(children)) {
            if (auto found = findButton(child, sel)) return found;
        }
    }
    return nullptr;
}

class $modify(VersusCreatorLayer, CreatorLayer) {
    bool init() {
        if (!CreatorLayer::init()) return false;
        if (auto btn = findButton(this, menu_selector(CreatorLayer::onMultiplayer))) {
            btn->setEnabled(true);
            // GD draws Versus from its own grey image, so cover it with a green one
            if (auto normal = btn->getNormalImage()) {
                auto size = normal->getContentSize();
                auto panel = CCSprite::create("versus-button.png"_spr);
                if (panel) {
                    panel->setScale(size.width / panel->getContentSize().width);
                    panel->setPosition(size / 2.f);
                    panel->setID("versus-panel"_spr);
                    normal->addChild(panel, 10);

                    auto label = CCLabelBMFont::create("Versus", "bigFont.fnt");
                    label->setScale(std::min(1.f, size.width * .78f / label->getContentSize().width));
                    label->setPosition({ size.width / 2.f, size.height * .17f });
                    normal->addChild(label, 11);
                }
                else {
                    brighten(btn);
                }
            }
        }
        else {
            log::warn("couldn't find the Versus button");
        }
        return true;
    }

    void onMultiplayer(CCObject*) {
        if (auto popup = VersusPopup::create()) popup->show();
    }
};

// ---------------------------------------------------------------------------
// In the match level: live ghost, callouts, quick chat, progress reporting

static async::TaskHolder<web::WebResponse> s_levelTask;
static bool s_levelBusy = false;
static int s_pendingChat = -1;

static int modeOf(PlayerObject* p) {
    if (p->m_isShip) return (int)IconType::Ship;
    if (p->m_isBird) return (int)IconType::Ufo;
    if (p->m_isBall) return (int)IconType::Ball;
    if (p->m_isDart) return (int)IconType::Wave;
    if (p->m_isRobot) return (int)IconType::Robot;
    if (p->m_isSpider) return (int)IconType::Spider;
    if (p->m_isSwing) return (int)IconType::Swing;
    return (int)IconType::Cube;
}

static int iconFor(int mode) {
    auto gm = GameManager::get();
    switch ((IconType)mode) {
        case IconType::Ship: return gm->getPlayerShip();
        case IconType::Ufo: return gm->getPlayerBird();
        case IconType::Ball: return gm->getPlayerBall();
        case IconType::Wave: return gm->getPlayerDart();
        case IconType::Robot: return gm->getPlayerRobot();
        case IconType::Spider: return gm->getPlayerSpider();
        case IconType::Swing: return gm->getPlayerSwing();
        default: return gm->getPlayerFrame();
    }
}

class $modify(VersusPlayLayer, PlayLayer) {
    struct Fields {
        bool inMatch = false;
        int best = 0;
        float timer = 0.f;
        int lastOppBest = 0;
        double lastChatAt = 0;
        int lastCountdown = -1;
        bool saidGo = false;

        CCLabelBMFont* bar = nullptr;
        CCLabelBMFont* callout = nullptr;
        CCLabelBMFont* countdown = nullptr;

        SimplePlayer* ghost = nullptr;
        CCLabelBMFont* ghostName = nullptr;
        CCLabelBMFont* ghostChat = nullptr;
        int ghostMode = -1;
        bool hasTarget = false;
        CCPoint target;
        float targetRot = 0.f;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        auto f = m_fields.self();
        f->inMatch = s_match && !s_match->finished && level && level->m_levelID.value() == s_match->levelID;
        if (!f->inMatch) return true;

        auto win = CCDirector::get()->getWinSize();
        f->best = s_match->myBest;
        f->lastOppBest = s_match->opponentBest;

        f->bar = CCLabelBMFont::create("", "goldFont.fnt");
        f->bar->setAnchorPoint({ 0.f, 1.f });
        f->bar->setScale(.5f);
        f->bar->setPosition({ 6.f, win.height - 6.f });
        f->bar->setID("versus-bar"_spr);
        f->bar->setVisible(Mod::get()->getSettingValue<bool>("show-overlay"));
        this->addChild(f->bar, 1000);

        f->callout = CCLabelBMFont::create("", "bigFont.fnt");
        f->callout->setScale(.55f);
        f->callout->setPosition({ win.width / 2.f, win.height * .72f });
        f->callout->setOpacity(0);
        this->addChild(f->callout, 1000);

        f->countdown = CCLabelBMFont::create("", "bigFont.fnt");
        f->countdown->setPosition({ win.width / 2.f, win.height / 2.f });
        f->countdown->setOpacity(0);
        this->addChild(f->countdown, 1001);

        // opponent ghost (not for DrumBot, it has no body)
        if (!s_match->practice && m_objectLayer) {
            auto gm = GameManager::get();
            f->ghost = SimplePlayer::create(gm->getPlayerFrame());
            f->ghost->setColors({ 255, 80, 80 }, { 255, 255, 255 });
            f->ghost->setCascadeOpacityEnabled(true);
            f->ghost->setOpacity(150);
            f->ghost->setVisible(false);
            m_objectLayer->addChild(f->ghost, 9998);

            f->ghostName = CCLabelBMFont::create(s_match->opponent.name.c_str(), "goldFont.fnt");
            f->ghostName->setScale(.45f);
            f->ghostName->setVisible(false);
            m_objectLayer->addChild(f->ghostName, 9999);

            f->ghostChat = CCLabelBMFont::create("", "chatFont.fnt");
            f->ghostChat->setScale(.8f);
            f->ghostChat->setOpacity(0);
            m_objectLayer->addChild(f->ghostChat, 9999);
        }

        this->showIntro();
        this->updateBar();
        return true;
    }

    void showIntro() {
        auto win = CCDirector::get()->getWinSize();
        auto const& m = *s_match;
        auto intro = CCNodeRGBA::create();
        intro->setPosition({ win.width / 2.f, win.height * .62f });
        intro->setCascadeOpacityEnabled(true);
        this->addChild(intro, 1002);

        auto names = CCLabelBMFont::create(fmt::format("{}  vs  {}", m.me.name, m.opponent.name).c_str(), "bigFont.fnt");
        names->setScale(std::min(.8f, win.width * .8f / names->getContentSize().width));
        intro->addChild(names);

        auto ranks = CCLabelBMFont::create(fmt::format("{} {}   -   {} {}{}", m.me.tier, m.me.rating,
            m.opponent.tier, m.opponent.rating, m.practice ? "   (practice)" : "").c_str(), "goldFont.fnt");
        ranks->setScale(.6f);
        ranks->setPositionY(-28.f);
        intro->addChild(ranks);

        auto level = CCLabelBMFont::create(m.levelName.c_str(), "chatFont.fnt");
        level->setScale(.8f);
        level->setPositionY(-50.f);
        intro->addChild(level);

        intro->setScale(.6f);
        intro->runAction(CCSequence::create(
            CCEaseBackOut::create(CCScaleTo::create(.35f, 1.f)),
            CCDelayTime::create(2.2f),
            CCFadeOut::create(.4f),
            CCRemoveSelf::create(),
            nullptr
        ));
    }

    void callout(std::string const& text, ccColor3B color) {
        auto f = m_fields.self();
        if (!f->callout) return;
        f->callout->setString(text.c_str());
        f->callout->setColor(color);
        f->callout->stopAllActions();
        f->callout->setOpacity(255);
        f->callout->setScale(.7f);
        f->callout->runAction(CCSequence::create(
            CCEaseBackOut::create(CCScaleTo::create(.2f, .55f)),
            CCDelayTime::create(1.6f),
            CCFadeOut::create(.4f),
            nullptr
        ));
    }

    void bigText(std::string const& text, ccColor3B color) {
        auto f = m_fields.self();
        f->countdown->setString(text.c_str());
        f->countdown->setColor(color);
        f->countdown->stopAllActions();
        f->countdown->setOpacity(255);
        f->countdown->setScale(1.6f);
        f->countdown->runAction(CCSpawn::create(
            CCEaseOut::create(CCScaleTo::create(.8f, 1.f), 2.f),
            CCSequence::create(CCDelayTime::create(.5f), CCFadeOut::create(.3f), nullptr),
            nullptr
        ));
    }

    void updateBar() {
        auto f = m_fields.self();
        if (!f->bar || !s_match) return;
        auto const& m = *s_match;
        if (m.startsInMs > 0) {
            f->bar->setString(fmt::format("vs {}  -  starts in {}", m.opponent.name, clock(m.startsInMs)).c_str());
            f->bar->setColor({ 255, 255, 255 });
            return;
        }
        int mine = std::max(f->best, m.myBest);
        f->bar->setString(fmt::format("vs {} {}%   You {}%   {}", m.opponent.name, m.opponentBest, mine, clock(m.timeLeftMs)).c_str());
        f->bar->setColor(mine > m.opponentBest ? ccColor3B { 120, 255, 120 }
            : mine < m.opponentBest ? ccColor3B { 255, 120, 120 } : ccColor3B { 255, 255, 255 });
    }

    void onServerMatch(Match const& m, matjson::Value const& raw) {
        auto f = m_fields.self();
        int prevOpp = f->lastOppBest;
        s_match = m;

        // callouts when the opponent pushes their best
        if (m.opponentBest > prevOpp && m.opponentBest >= prevOpp + 5) {
            this->callout(fmt::format("{} hit {}%!", m.opponent.name, m.opponentBest), { 255, 140, 140 });
        }
        f->lastOppBest = std::max(prevOpp, m.opponentBest);

        // chat
        if (auto chat = raw["chat"].asArray(); chat.isOk()) {
            for (auto& c : chat.unwrap()) {
                double at = c["at"].asDouble().unwrapOr(0.0);
                if (at <= f->lastChatAt) continue;
                f->lastChatAt = at;
                auto text = c["text"].asString().unwrapOr("");
                bool mine = c["mine"].asBool().unwrapOr(false);
                if (mine) {
                    this->callout(fmt::format("You: {}", text), { 255, 255, 255 });
                }
                else {
                    this->callout(fmt::format("{}: {}", m.opponent.name, text), { 255, 220, 80 });
                    if (f->ghostChat) {
                        f->ghostChat->setString(text.c_str());
                        f->ghostChat->stopAllActions();
                        f->ghostChat->setOpacity(255);
                        f->ghostChat->runAction(CCSequence::create(CCDelayTime::create(2.5f), CCFadeOut::create(.4f), nullptr));
                    }
                }
            }
        }

        // where the opponent is right now
        auto pos = raw["opponent"]["pos"];
        if (f->ghost && pos.isObject() && !pos["dead"].asBool().unwrapOr(false)) {
            CCPoint p = { (float)pos["x"].asDouble().unwrapOr(0.0), (float)pos["y"].asDouble().unwrapOr(0.0) };
            if (!f->hasTarget || ccpDistance(p, f->target) > 400.f) f->ghost->setPosition(p);
            f->target = p;
            f->targetRot = (float)pos["rot"].asDouble().unwrapOr(0.0);
            f->hasTarget = true;
            int mode = (int)pos["mode"].asInt().unwrapOr(0);
            if (mode != f->ghostMode) {
                f->ghostMode = mode;
                f->ghost->updatePlayerFrame(iconFor(mode), (IconType)mode);
            }
            f->ghost->setScaleY(pos["upside"].asBool().unwrapOr(false) ? -1.f : 1.f);
            f->ghost->setVisible(true);
        }
        else if (f->ghost) {
            f->hasTarget = false;
            f->ghost->setVisible(false);
        }

        this->updateBar();
        if (m.finished) {
            if (m.result == "win") this->bigText("YOU WIN", { 120, 255, 120 });
            else if (m.result == "loss") this->bigText(fmt::format("{} WINS", m.opponent.name), { 255, 110, 110 });
            else this->bigText("DRAW", { 255, 255, 255 });
            showResult(m);
            s_match.reset();
            f->inMatch = false;
            if (f->ghost) f->ghost->setVisible(false);
        }
    }

    void report(bool completed) {
        auto f = m_fields.self();
        if (!f->inMatch || !s_match || (s_levelBusy && !completed)) return;
        s_levelBusy = true;
        auto body = matjson::Value::object();
        body["matchId"] = s_match->id;
        body["percent"] = (int)f->best;
        body["completed"] = (bool)completed;
        if (m_player1) {
            auto pos = matjson::Value::object();
            pos["x"] = (double)m_player1->getPositionX();
            pos["y"] = (double)m_player1->getPositionY();
            pos["rot"] = (double)m_player1->getRotation();
            pos["mode"] = modeOf(m_player1);
            pos["upside"] = (bool)m_player1->m_isUpsideDown;
            pos["dead"] = (bool)(m_player1->m_isDead || m_isPracticeMode);
            body["pos"] = pos;
        }
        if (s_pendingChat >= 0) {
            body["chat"] = s_pendingChat;
            s_pendingChat = -1;
        }
        Ref<PlayLayer> self = this;
        s_levelTask.spawn(post("/match/progress", body), [self](web::WebResponse res) {
            s_levelBusy = false;
            auto value = parse(res);
            if (value.isErr()) return;
            auto raw = value.unwrap()["match"];
            auto m = readMatch(raw);
            if (PlayLayer::get() == self) {
                static_cast<VersusPlayLayer*>(static_cast<PlayLayer*>(self))->onServerMatch(m, raw);
            }
            else {
                s_match = m;
                if (m.finished) { showResult(m); s_match.reset(); }
            }
        });
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();
        if (!f->inMatch || !s_match) return;

        // only normal-mode progress without cheats counts
        if (!m_isPracticeMode && !attemptCheated() && m_player1 && !m_player1->m_isDead) {
            f->best = std::max(f->best, (int)this->getCurrentPercent());
        }

        if (s_match->startsInMs > 0) {
            s_match->startsInMs = std::max(0, s_match->startsInMs - (int)(dt * 1000));
            int secs = (s_match->startsInMs + 999) / 1000;
            if (secs <= 3 && secs > 0 && secs != f->lastCountdown) {
                f->lastCountdown = secs;
                this->bigText(std::to_string(secs), { 255, 255, 255 });
            }
        }
        else {
            s_match->timeLeftMs = std::max(0, s_match->timeLeftMs - (int)(dt * 1000));
            if (!f->saidGo) {
                f->saidGo = true;
                this->bigText("GO!", { 120, 255, 120 });
            }
        }

        // glide the ghost toward the last known position
        if (f->ghost && f->hasTarget) {
            auto cur = f->ghost->getPosition();
            float k = std::min(1.f, dt * 8.f);
            auto next = cur + (f->target - cur) * k;
            f->ghost->setPosition(next);
            f->ghost->setRotation(f->targetRot);
            if (f->ghostName) {
                f->ghostName->setPosition(next + CCPoint { 0.f, 24.f });
                f->ghostName->setVisible(true);
            }
            if (f->ghostChat) f->ghostChat->setPosition(next + CCPoint { 0.f, 38.f });
        }
        else if (f->ghostName) {
            f->ghostName->setVisible(false);
        }

        f->timer += dt;
        if (f->timer >= .4f) {
            f->timer = 0.f;
            this->report(false);
        }
        this->updateBar();
    }

    void levelComplete() {
        auto f = m_fields.self();
        if (f->inMatch && !m_isPracticeMode && !attemptCheated()) {
            f->best = 100;
            s_levelBusy = false;
            this->report(true);
        }
        PlayLayer::levelComplete();
    }
};

$on_mod(Loaded) {
    // F1-F4: quick chat during a match
    KeyboardInputEvent().listen([](KeyboardInputData& data) {
        if (data.action != KeyboardInputData::Action::Press) return ListenerResult::Propagate;
        int idx = -1;
        if (data.key == KEY_F1) idx = 0;
        else if (data.key == KEY_F2) idx = 1;
        else if (data.key == KEY_F3) idx = 2;
        else if (data.key == KEY_F4) idx = 3;
        if (idx < 0 || !s_match || !PlayLayer::get()) return ListenerResult::Propagate;
        s_pendingChat = idx;
        return ListenerResult::Propagate;
    }).leak();
}
