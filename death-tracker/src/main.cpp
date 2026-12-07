#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/EndLevelLayer.hpp>

using namespace geode::prelude;

// ---------------------------------------------------------------------------
// Per-level data, kept in this mod's saved values

static std::string levelKey(GJGameLevel* level) {
    int id = level ? level->m_levelID.value() : 0;
    if (id != 0) return std::to_string(id);
    return "local-" + (level ? std::string(level->m_levelName) : std::string("unknown"));
}

struct LevelData {
    std::vector<int> deaths = std::vector<int>(101, 0);
    double seconds = 0;
};

static LevelData load(std::string const& key) {
    LevelData d;
    auto text = Mod::get()->getSavedValue<std::string>("deaths-" + key, "");
    size_t i = 0;
    for (auto part : utils::string::split(text, ",")) {
        if (i >= d.deaths.size()) break;
        d.deaths[i++] = utils::numFromString<int>(part).unwrapOr(0);
    }
    d.seconds = Mod::get()->getSavedValue<double>("time-" + key, 0.0);
    return d;
}

static void save(std::string const& key, LevelData const& d) {
    std::string text;
    for (size_t i = 0; i < d.deaths.size(); i++) {
        if (i) text += ",";
        text += std::to_string(d.deaths[i]);
    }
    Mod::get()->setSavedValue("deaths-" + key, text);
    Mod::get()->setSavedValue("time-" + key, d.seconds);
}

static std::string formatTime(double seconds) {
    int s = (int)seconds;
    if (s >= 3600) return fmt::format("{}h {}m", s / 3600, (s % 3600) / 60);
    if (s >= 60) return fmt::format("{}m {}s", s / 60, s % 60);
    return fmt::format("{}s", s);
}

static std::string withCommas(int n) {
    auto s = std::to_string(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ",");
    return s;
}

// ---------------------------------------------------------------------------
// The panel

class DrumstickDeathStats : public Popup {
protected:
    bool init(std::string const& levelName, LevelData const& d, int attempts, int session) {
        if (!Popup::init(400.f, 270.f)) return false;
        this->setTitle("Death Tracker", "goldFont.fnt", .85f, 22.f);

        auto box = m_bgSprite->boundingBox();
        float cx = box.getMidX();

        auto name = CCLabelBMFont::create(levelName.c_str(), "bigFont.fnt");
        name->setScale(std::min(.5f, 330.f / name->getContentSize().width));
        name->setPosition({ cx, box.getMaxY() - 52.f });
        m_mainLayer->addChild(name);

        // stat row
        int totalDeaths = 0;
        for (int n : d.deaths) totalDeaths += n;
        struct Stat { std::string value, label; };
        std::vector<Stat> stats = {
            { withCommas(attempts), "Attempts" },
            { withCommas(session), "This session" },
            { withCommas(totalDeaths), "Deaths" },
            { formatTime(d.seconds), "Time" },
        };
        float colW = 340.f / stats.size();
        for (size_t i = 0; i < stats.size(); i++) {
            float x = cx - 170.f + colW * (i + .5f);
            auto v = CCLabelBMFont::create(stats[i].value.c_str(), "bigFont.fnt");
            v->setScale(std::min(.55f, (colW - 8.f) / v->getContentSize().width));
            v->setPosition({ x, box.getMaxY() - 84.f });
            m_mainLayer->addChild(v);
            auto k = CCLabelBMFont::create(stats[i].label.c_str(), "goldFont.fnt");
            k->setScale(.45f);
            k->setPosition({ x, box.getMaxY() - 104.f });
            m_mainLayer->addChild(k);
        }

        // death map
        const float mapW = 340.f, mapH = 80.f;
        float x0 = cx - mapW / 2.f, y0 = box.getMinY() + 52.f;
        auto draw = CCDrawNode::create();
        m_mainLayer->addChild(draw);
        CCPoint bg[4] = { { x0 - 6, y0 - 4 }, { x0 + mapW + 6, y0 - 4 }, { x0 + mapW + 6, y0 + mapH + 6 }, { x0 - 6, y0 + mapH + 6 } };
        draw->drawPolygon(bg, 4, { 0.f, 0.f, 0.f, .3f }, 0.f, { 0.f, 0.f, 0.f, 0.f });

        int most = 0, mostAt = 0;
        for (int i = 0; i < 100; i++) if (d.deaths[i] > most) { most = d.deaths[i]; mostAt = i; }
        float barW = mapW / 100.f;
        for (int i = 0; i < 100; i++) {
            if (!d.deaths[i] || !most) continue;
            float t = (float)d.deaths[i] / (float)most;
            float h = std::max(2.f, mapH * t);
            CCPoint bar[4] = {
                { x0 + i * barW + .3f, y0 }, { x0 + (i + 1) * barW - .3f, y0 },
                { x0 + (i + 1) * barW - .3f, y0 + h }, { x0 + i * barW + .3f, y0 + h },
            };
            ccColor4F col = { 1.f, .78f - .55f * t, .3f - .25f * t, 1.f };
            draw->drawPolygon(bar, 4, col, 0.f, col);
        }

        for (int p : { 0, 25, 50, 75, 100 }) {
            auto l = CCLabelBMFont::create(fmt::format("{}%", p).c_str(), "chatFont.fnt");
            l->setScale(.5f);
            l->setOpacity(160);
            l->setPosition({ x0 + mapW * p / 100.f, y0 - 12.f });
            m_mainLayer->addChild(l);
        }

        std::string caption = most
            ? fmt::format("Deadliest spot: {}% ({} deaths)", mostAt, withCommas(most))
            : std::string("No deaths tracked yet on this level");
        auto deadliest = CCLabelBMFont::create(caption.c_str(), "chatFont.fnt");
        deadliest->setScale(.7f);
        deadliest->setPosition({ cx, y0 + mapH + 20.f });
        m_mainLayer->addChild(deadliest);
        return true;
    }

public:
    static DrumstickDeathStats* create(std::string const& levelName, LevelData const& d, int attempts, int session) {
        auto ret = new DrumstickDeathStats();
        if (ret->init(levelName, d, attempts, session)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// ---------------------------------------------------------------------------
// Tracking

class $modify(TrackerPlayLayer, PlayLayer) {
    struct Fields {
        std::string key;
        LevelData data;
        bool counted = false;
        float unsaved = 0.f;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        m_fields->key = levelKey(level);
        m_fields->data = load(m_fields->key);
        return true;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();
        if (m_isPaused || !m_player1 || m_player1->m_isDead) return;
        f->data.seconds += dt;
        f->unsaved += dt;
        if (f->unsaved > 15.f) {
            f->unsaved = 0.f;
            save(f->key, f->data);
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        auto f = m_fields.self();
        if (object == m_anticheatSpike || !player || !player->m_isDead || f->counted) return;
        if (m_isPracticeMode && !Mod::get()->getSettingValue<bool>("count-practice")) return;
        f->counted = true;
        f->data.deaths[std::clamp((int)this->getCurrentPercent(), 0, 100)]++;
        save(f->key, f->data);
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->counted = false;
    }

    void onQuit() {
        save(m_fields->key, m_fields->data);
        PlayLayer::onQuit();
    }

    void showTracker() {
        auto f = m_fields.self();
        save(f->key, f->data);
        if (auto popup = DrumstickDeathStats::create(
                m_level ? std::string(m_level->m_levelName) : std::string("Level"),
                f->data, m_level ? (int)m_level->m_attempts.value() : 0, m_attempts)) {
            popup->show();
        }
    }
};

// ---------------------------------------------------------------------------
// Level complete screen

class $modify(TrackerEndLevelLayer, EndLevelLayer) {
    void customSetup() {
        EndLevelLayer::customSetup();
        if (!m_mainLayer) return;

        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("death-tracker-menu"_spr);
        menu->setPosition({ win.width / 2.f - 200.f, win.height / 2.f - 112.f });
        m_mainLayer->addChild(menu, 10);

        auto spr = CircleButtonSprite::createWithSprite("death-tracker.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(TrackerEndLevelLayer::onDeathTracker));
        btn->setID("death-tracker-button"_spr);
        menu->addChild(btn);
    }

    void showLayer(bool instant) {
        EndLevelLayer::showLayer(instant);
        if (!Mod::get()->getSettingValue<bool>("auto-open")) return;
        // let the screen slide in first
        this->runAction(CCSequence::create(
            CCDelayTime::create(instant ? .1f : .9f),
            CCCallFunc::create(this, callfunc_selector(TrackerEndLevelLayer::openTracker)),
            nullptr
        ));
    }

    void openTracker() {
        if (auto pl = PlayLayer::get()) static_cast<TrackerPlayLayer*>(pl)->showTracker();
    }

    void onDeathTracker(CCObject*) {
        this->openTracker();
    }
};
