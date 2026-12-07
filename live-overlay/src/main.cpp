#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include "server.hpp"
#include "overlay_html.hpp"

#include <chrono>
#include <deque>
#include <map>

using namespace geode::prelude;

static bool s_serverUp = false;

static std::string jsonEscape(std::string const& in) {
    std::string out;
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': case '\t': out += ' '; break;
            default:
                if (c < 0x20) out += ' ';
                else out += (char)c;
        }
    }
    return out;
}

static int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

$on_mod(Loaded) {
    int port = (int)Mod::get()->getSettingValue<int64_t>("port");
    s_serverUp = overlay::start(port, OVERLAY_HTML);
    if (s_serverUp) log::info("Live overlay at http://localhost:{}", port);
    else log::error("Couldn't start the live overlay on port {} (something else is using it?)", port);
}

class $modify(LiveOverlayPlayLayer, PlayLayer) {
    struct Fields {
        std::chrono::steady_clock::time_point start;
        float timer = 0.f;
        std::vector<int> deaths;
        int bestAtStart = 0;
        int64_t newBestAt = 0;
        bool counted = false;
        int runStart = 0;                 // percent this attempt started at
        bool started = false;
        std::map<int, int> bestFrom;      // startpos percent -> furthest reached this session
        std::deque<std::pair<int, int>> runs; // recent runs from the current startpos
    };

    bool onStartpos() {
        return m_isTestMode && m_fields->runStart > 0;
    }

    void recordRun(int reached) {
        auto f = m_fields.self();
        if (!this->onStartpos() || reached <= f->runStart) return;
        auto& best = f->bestFrom[f->runStart];
        best = std::max(best, reached);
        f->runs.push_front({ f->runStart, reached });
        while (f->runs.size() > 6) f->runs.pop_back();
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        auto f = m_fields.self();
        f->start = std::chrono::steady_clock::now();
        f->bestAtStart = level ? level->m_normalPercent.value() : 0;
        if (!s_serverUp) {
            Notification::create("Live overlay couldn't start. Change its port in the settings", NotificationIcon::Error)->show();
        }
        return true;
    }

    void publish() {
        auto f = m_fields.self();
        if (!m_level) return;
        std::string deaths;
        for (size_t i = 0; i < f->deaths.size(); i++) {
            if (i) deaths += ",";
            deaths += std::to_string(f->deaths[i]);
        }
        auto session = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - f->start).count();
        std::string runs;
        for (auto const& [a, b] : f->runs) {
            if (a != f->runStart) continue;
            if (!runs.empty()) runs += ",";
            runs += fmt::format("[{},{}]", a, b);
        }
        int runBest = f->bestFrom.contains(f->runStart) ? f->bestFrom[f->runStart] : f->runStart;
        overlay::setState(fmt::format(
            "{{\"alpha\":{},\"bg\":{},\"inLevel\":true,\"level\":\"{}\",\"creator\":\"{}\",\"practice\":{},\"percent\":{:.1f},\"best\":{},"
            "\"attempts\":{},\"totalAttempts\":{},\"session\":{},\"deaths\":[{}],\"newBestAt\":{},"
            "\"startpos\":{},\"startPct\":{},\"runBest\":{},\"runs\":[{}]}}",
            Mod::get()->getSettingValue<int64_t>("overlay-opacity"), Mod::get()->getSettingValue<int64_t>("background-opacity"),
            jsonEscape(m_level->m_levelName), jsonEscape(m_level->m_creatorName), m_isPracticeMode ? "true" : "false",
            this->getCurrentPercent(), (int)m_level->m_normalPercent.value(),
            m_attempts, (int)m_level->m_attempts.value(), session, deaths, f->newBestAt,
            this->onStartpos() ? "true" : "false", f->runStart, runBest, runs
        ));
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();
        if (!f->started) {
            // the first attempt doesn't go through resetLevel, so catch its start here
            f->started = true;
            f->runStart = std::clamp((int)this->getCurrentPercent(), 0, 100);
        }
        f->timer += dt;
        if (f->timer < .1f) return;
        f->timer = 0.f;
        this->publish();
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        auto f = m_fields.self();
        if (object == m_anticheatSpike || !player || !player->m_isDead || f->counted) return;
        f->counted = true;
        int pct = std::clamp((int)this->getCurrentPercent(), 0, 100);
        if (f->deaths.size() < 2000) f->deaths.push_back(pct);
        this->recordRun(pct);
        if (!m_isPracticeMode && pct > f->bestAtStart) {
            f->bestAtStart = pct;
            f->newBestAt = nowMs();
        }
        this->publish();
    }

    void levelComplete() {
        auto f = m_fields.self();
        if (!m_isPracticeMode && f->bestAtStart < 100) {
            f->bestAtStart = 100;
            f->newBestAt = nowMs();
        }
        this->recordRun(100);
        PlayLayer::levelComplete();
        this->publish();
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        auto f = m_fields.self();
        f->counted = false;
        int start = std::clamp((int)this->getCurrentPercent(), 0, 100);
        if (start != f->runStart) f->runs.clear();
        f->runStart = start;
    }

    void onQuit() {
        overlay::setState("{\"inLevel\":false}");
        PlayLayer::onQuit();
    }
};
