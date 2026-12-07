#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;

static std::string levelKey(GJGameLevel* level) {
    int id = level ? level->m_levelID.value() : 0;
    if (id != 0) return fmt::format("deaths-{}", id);
    // local / editor levels have no ID, so fall back to the name
    return fmt::format("deaths-local-{}", level ? std::string(level->m_levelName) : "unknown");
}

static std::vector<int> loadDeaths(std::string const& key) {
    std::vector<int> out(100, 0);
    auto text = Mod::get()->getSavedValue<std::string>(key, "");
    size_t i = 0;
    for (auto part : utils::string::split(text, ",")) {
        if (i >= out.size()) break;
        out[i++] = utils::numFromString<int>(part).unwrapOr(0);
    }
    return out;
}

static void saveDeaths(std::string const& key, std::vector<int> const& deaths) {
    std::string text;
    for (size_t i = 0; i < deaths.size(); i++) {
        if (i) text += ",";
        text += std::to_string(deaths[i]);
    }
    Mod::get()->setSavedValue(key, text);
}

class $modify(DeathMapPlayLayer, PlayLayer) {
    struct Fields {
        std::string key;
        std::vector<int> deaths;
        CCDrawNode* map = nullptr;
        bool countedThisAttempt = false;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        m_fields->key = levelKey(level);
        m_fields->deaths = loadDeaths(m_fields->key);
        this->drawMap();
        return true;
    }

    void drawMap() {
        auto f = m_fields.self();
        if (!f->map) {
            f->map = CCDrawNode::create();
            f->map->setID("death-map"_spr);
            this->addChild(f->map, 1000);
        }
        f->map->clear();

        bool show = Mod::get()->getSettingValue<bool>("show-map");
        if (show && Mod::get()->getSettingValue<bool>("practice-only")) show = m_isPracticeMode;
        f->map->setVisible(show);
        if (!show) return;

        int most = *std::max_element(f->deaths.begin(), f->deaths.end());
        auto win = CCDirector::get()->getWinSize();
        const float width = 210.f, height = 14.f;
        float x0 = win.width / 2.f - width / 2.f;
        float y0 = win.height - 30.f;

        CCPoint strip[4] = { { x0, y0 }, { x0 + width, y0 }, { x0 + width, y0 + height }, { x0, y0 + height } };
        f->map->drawPolygon(strip, 4, { 0.f, 0.f, 0.f, .35f }, 0.f, { 0.f, 0.f, 0.f, 0.f });
        if (most == 0) return;

        float barW = width / 100.f;
        for (int i = 0; i < 100; i++) {
            int n = f->deaths[i];
            if (n == 0) continue;
            float t = (float)n / (float)most;
            float h = std::max(1.5f, height * t);
            CCPoint bar[4] = {
                { x0 + i * barW, y0 }, { x0 + (i + 1) * barW, y0 },
                { x0 + (i + 1) * barW, y0 + h }, { x0 + i * barW, y0 + h },
            };
            // light orange for a few deaths, deep red for the worst spots
            ccColor4F col = { 1.f, .75f - .6f * t, .25f - .2f * t, .55f + .45f * t };
            f->map->drawPolygon(bar, 4, col, 0.f, col);
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto f = m_fields.self();
        bool real = object != m_anticheatSpike && !f->countedThisAttempt;
        bool count = !m_isPracticeMode || Mod::get()->getSettingValue<bool>("count-practice");
        PlayLayer::destroyPlayer(player, object);
        // noclip and similar mods call this without actually killing you
        if (real && count && player && player->m_isDead) {
            f->countedThisAttempt = true;
            int pct = std::clamp((int)this->getCurrentPercent(), 0, 99);
            f->deaths[pct]++;
            saveDeaths(f->key, f->deaths);
            this->drawMap();
        }
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->countedThisAttempt = false;
        this->drawMap();
    }

    void togglePracticeMode(bool practice) {
        PlayLayer::togglePracticeMode(practice);
        this->drawMap();
    }
};
