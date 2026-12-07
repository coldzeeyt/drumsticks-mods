#include <Geode/Geode.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/LoadingSpinner.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>

#include <random>

using namespace geode::prelude;

static constexpr auto SERVER = "https://versus-production-fcf6a981.up.railway.app";

// ---------------------------------------------------------------------------
// Server access

static std::string installToken() {
    auto token = Mod::get()->getSavedValue<std::string>("token", "");
    if (token.size() >= 16) return token;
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
// In the match level: report progress and show the opponent

static async::TaskHolder<web::WebResponse> s_levelTask;
static bool s_levelBusy = false;

class $modify(VersusPlayLayer, PlayLayer) {
    struct Fields {
        bool inMatch = false;
        int best = 0;
        CCLabelBMFont* bar = nullptr;
        float timer = 0.f;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        auto f = m_fields.self();
        f->inMatch = s_match && !s_match->finished && level && level->m_levelID.value() == s_match->levelID;
        if (!f->inMatch) return true;

        f->best = s_match->myBest;
        f->bar = CCLabelBMFont::create("", "goldFont.fnt");
        f->bar->setAnchorPoint({ 0.f, 1.f });
        f->bar->setScale(.5f);
        f->bar->setPosition({ 6.f, CCDirector::get()->getWinSize().height - 6.f });
        f->bar->setID("versus-bar"_spr);
        f->bar->setVisible(Mod::get()->getSettingValue<bool>("show-overlay"));
        this->addChild(f->bar, 1000);
        this->updateBar();
        return true;
    }

    void updateBar() {
        auto f = m_fields.self();
        if (!f->bar || !s_match) return;
        auto const& m = *s_match;
        if (m.startsInMs > 0) {
            f->bar->setString(fmt::format("vs {}  -  starts in {}", m.opponent.name, clock(m.startsInMs)).c_str());
            return;
        }
        f->bar->setString(fmt::format("vs {} {}%   You {}%   {}", m.opponent.name, m.opponentBest,
            std::max(f->best, m.myBest), clock(m.timeLeftMs)).c_str());
    }

    void report(bool completed) {
        auto f = m_fields.self();
        if (!f->inMatch || !s_match || (s_levelBusy && !completed)) return;
        s_levelBusy = true;
        auto body = matjson::Value::object();
        body["matchId"] = s_match->id;
        body["percent"] = f->best;
        body["completed"] = completed;
        Ref<PlayLayer> self = this;
        s_levelTask.spawn(post("/match/progress", body), [self](web::WebResponse res) {
            s_levelBusy = false;
            auto value = parse(res);
            if (value.isErr()) return;
            auto m = readMatch(value.unwrap()["match"]);
            s_match = m;
            if (PlayLayer::get() == self) static_cast<VersusPlayLayer*>(static_cast<PlayLayer*>(self))->updateBar();
            if (m.finished) {
                showResult(m);
                s_match.reset();
                if (PlayLayer::get() == self) static_cast<VersusPlayLayer*>(static_cast<PlayLayer*>(self))->m_fields->inMatch = false;
            }
        });
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();
        if (!f->inMatch) return;

        // only normal-mode progress counts
        if (!m_isPracticeMode && m_player1 && !m_player1->m_isDead) {
            f->best = std::max(f->best, (int)this->getCurrentPercent());
        }

        f->timer += dt;
        if (s_match) {
            if (s_match->startsInMs > 0) s_match->startsInMs = std::max(0, s_match->startsInMs - (int)(dt * 1000));
            else s_match->timeLeftMs = std::max(0, s_match->timeLeftMs - (int)(dt * 1000));
        }
        if (f->timer >= 2.f) {
            f->timer = 0.f;
            this->report(false);
        }
        this->updateBar();
    }

    void levelComplete() {
        auto f = m_fields.self();
        if (f->inMatch && !m_isPracticeMode) {
            f->best = 100;
            s_levelBusy = false;
            this->report(true);
        }
        PlayLayer::levelComplete();
    }
};
