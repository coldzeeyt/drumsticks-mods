#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <sstream>

using namespace geode::prelude;

struct Frame {
    unsigned tick;
    float x, y, rot, scale;
    int mode;       // IconType
    bool upsideDown;
};

struct Ghost {
    float percent = 0.f;
    std::vector<Frame> frames;
};

static std::string levelFile(GJGameLevel* level) {
    int id = level ? level->m_levelID.value() : 0;
    if (id != 0) return fmt::format("{}.txt", id);
    std::string name = level ? std::string(level->m_levelName) : "unknown";
    std::string safe;
    for (char c : name) safe += std::isalnum((unsigned char)c) ? c : '_';
    return fmt::format("local-{}.txt", safe);
}

static asp::fs::Path ghostPath(std::string const& file) {
    return Mod::get()->getSaveDir() / "ghosts" / file;
}

static void saveGhost(std::string const& file, Ghost const& g) {
    std::ostringstream out;
    out.precision(9);
    out << "percent " << g.percent << "\n";
    for (auto const& f : g.frames) {
        out << f.tick << " " << f.x << " " << f.y << " " << f.rot << " " << f.scale << " "
            << f.mode << " " << (int)f.upsideDown << "\n";
    }
    (void)utils::file::createDirectoryAll(Mod::get()->getSaveDir() / "ghosts");
    if (utils::file::writeString(ghostPath(file), out.str()).isErr()) log::warn("couldn't save ghost");
}

static Ghost loadGhost(std::string const& file) {
    Ghost g;
    auto text = utils::file::readString(ghostPath(file));
    if (text.isErr()) return g;
    std::istringstream in(text.unwrap());
    std::string word;
    if (!(in >> word >> g.percent) || word != "percent") return {};
    Frame f;
    int up = 0;
    while (in >> f.tick >> f.x >> f.y >> f.rot >> f.scale >> f.mode >> up) {
        f.upsideDown = up != 0;
        g.frames.push_back(f);
    }
    return g;
}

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

class $modify(GhostPlayLayer, PlayLayer) {
    struct Fields {
        std::string file;
        Ghost best;
        std::vector<Frame> current;
        SimplePlayer* ghost = nullptr;
        int ghostMode = -1;
        bool savedThisAttempt = false;
    };

    bool recording() {
        return !m_isPracticeMode || Mod::get()->getSettingValue<bool>("record-practice");
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        auto f = m_fields.self();
        f->file = levelFile(level);
        f->best = loadGhost(f->file);

        auto gm = GameManager::get();
        f->ghost = SimplePlayer::create(gm->getPlayerFrame());
        f->ghost->setColors(gm->colorForIdx(gm->getPlayerColor()), gm->colorForIdx(gm->getPlayerColor2()));
        f->ghost->setID("ghost"_spr);
        f->ghost->setCascadeOpacityEnabled(true);
        f->ghost->setVisible(false);
        if (m_objectLayer) m_objectLayer->addChild(f->ghost, 9998);
        return true;
    }

    void keepBest(float percent) {
        auto f = m_fields.self();
        if (f->savedThisAttempt || f->current.empty() || !this->recording()) return;
        f->savedThisAttempt = true;
        if (percent <= f->best.percent) return;
        f->best.percent = percent;
        f->best.frames = f->current;
        saveGhost(f->file, f->best);
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();
        unsigned tick = m_gameState.m_currentProgress;

        // record this attempt
        if (m_player1 && !m_player1->m_isDead && (f->current.empty() || f->current.back().tick < tick)) {
            auto p = m_player1;
            f->current.push_back({ tick, p->getPositionX(), p->getPositionY(), p->getRotation(),
                p->m_vehicleSize, modeOf(p), p->m_isUpsideDown });
        }

        // move the ghost
        if (!f->ghost) return;
        bool show = Mod::get()->getSettingValue<bool>("show-ghost") && !f->best.frames.empty();
        if (!show) { f->ghost->setVisible(false); return; }

        auto const& frames = f->best.frames;
        auto it = std::lower_bound(frames.begin(), frames.end(), tick,
            [](Frame const& fr, unsigned t) { return fr.tick < t; });
        if (it == frames.end()) { f->ghost->setVisible(false); return; }

        auto const& fr = *it;
        if (fr.mode != f->ghostMode) {
            f->ghostMode = fr.mode;
            f->ghost->updatePlayerFrame(iconFor(fr.mode), (IconType)fr.mode);
        }
        f->ghost->setPosition({ fr.x, fr.y });
        f->ghost->setRotation(fr.rot);
        f->ghost->setScaleX(fr.scale);
        f->ghost->setScaleY(fr.upsideDown ? -fr.scale : fr.scale);
        f->ghost->setOpacity((GLubyte)Mod::get()->getSettingValue<int64_t>("opacity"));
        f->ghost->setVisible(true);
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        if (object != m_anticheatSpike && player && player->m_isDead) {
            this->keepBest(this->getCurrentPercent());
        }
    }

    void levelComplete() {
        this->keepBest(100.f);
        PlayLayer::levelComplete();
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        auto f = m_fields.self();
        unsigned now = m_gameState.m_currentProgress;
        if (now == 0) f->current.clear();
        else std::erase_if(f->current, [now](Frame const& fr) { return fr.tick >= now; });
        f->savedThisAttempt = false;
    }
};
