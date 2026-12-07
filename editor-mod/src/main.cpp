#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/Keyboard.hpp>
#include <unordered_set>

#include <chrono>
#include <ctime>
#include <filesystem>

using namespace geode::prelude;
namespace fs = std::filesystem;

static constexpr auto SERVER = "https://drumsticks-arena.up.railway.app";

// ---------------------------------------------------------------------------
// Helpers

static std::string levelKey(GJGameLevel* level) {
    std::string name = level ? std::string(level->m_levelName) : "level";
    std::string safe;
    for (char c : name) safe += std::isalnum((unsigned char)c) ? c : '_';
    if (safe.empty()) safe = "level";
    return safe;
}

static fs::path backupDir(GJGameLevel* level) {
    return fs::path((Mod::get()->getSaveDir() / "backups").string()) / levelKey(level);
}

static std::string stamp() {
    std::time_t t = std::time(nullptr);
    std::tm local {};
    localtime_s(&local, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d_%H-%M-%S", &local);
    return buf;
}

static std::string prettyStamp(std::string const& file) {
    // 2026-12-06_22-41-05 -> Dec 6, 10:41 PM
    std::tm t {};
    if (sscanf(file.c_str(), "%d-%d-%d_%d-%d-%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return file;
    static char const* months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int h = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
    return fmt::format("{} {}, {}:{:02} {}", months[std::clamp(t.tm_mon - 1, 0, 11)], t.tm_mday, h, t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
}

static std::string formatDuration(double seconds) {
    int s = (int)seconds;
    if (s >= 3600) return fmt::format("{}h {:02}m", s / 3600, s / 60 % 60);
    return fmt::format("{}m {:02}s", s / 60, s % 60);
}

// units per second at each speed
static float unitsPerSecond(Speed speed) {
    switch (speed) {
        case Speed::Slow: return 251.16f;
        case Speed::Fast: return 387.42f;
        case Speed::Faster: return 468.f;
        case Speed::Fastest: return 576.f;
        default: return 311.58f;
    }
}

static char const* speedName(Speed speed) {
    switch (speed) {
        case Speed::Slow: return "0.5x";
        case Speed::Fast: return "2x";
        case Speed::Faster: return "3x";
        case Speed::Fastest: return "4x";
        default: return "1x";
    }
}

// Saves the editor's current level as a backup file and trims old ones.
static bool backupLevel(LevelEditorLayer* editor) {
    if (!editor || !editor->m_level) return false;
    std::error_code ec;
    auto dir = backupDir(editor->m_level);
    fs::create_directories(dir, ec);
    auto data = ZipUtils::compressString(editor->getLevelString(), false, 0, 0);
    auto res = utils::file::writeString((dir / (stamp() + ".txt")).string(), data);
    if (res.isErr()) return false;

    std::vector<fs::path> files;
    for (auto const& e : fs::directory_iterator(dir, ec)) if (e.path().extension() == ".txt") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    int keep = (int)Mod::get()->getSettingValue<int64_t>("backups-kept");
    while ((int)files.size() > keep) {
        fs::remove(files.front(), ec);
        files.erase(files.begin());
    }
    return true;
}

// ---------------------------------------------------------------------------
// Playtest deaths, kept per level for this session

static std::map<std::string, std::vector<CCPoint>> s_deaths;

class $modify(EditorDeathPlayer, PlayerObject) {
    void playerDestroyed(bool noEffects) {
        PlayerObject::playerDestroyed(noEffects);
        auto editor = typeinfo_cast<LevelEditorLayer*>(m_gameLayer);
        if (!editor || !Mod::get()->getSettingValue<bool>("death-markers")) return;
        s_deaths[levelKey(editor->m_level)].push_back(this->getPosition());
    }
};

// ---------------------------------------------------------------------------
// Editor UI: HUD, ruler, markers, heatmap, timed backups

class $modify(DrumstickEditorUI, EditorUI) {
    struct Fields {
        CCLabelBMFont* hud = nullptr;
        CCDrawNode* markers = nullptr;
        CCDrawNode* heatmap = nullptr;
        size_t drawnDeaths = (size_t)-1;
        std::chrono::steady_clock::time_point sessionStart;
        double savedSeconds = 0;
        float sinceBackup = 0.f;
        float sinceSave = 0.f;
        std::vector<int> crowd;
        float heatmapEndX = -1.f;
        float endX = 0.f;
        float sinceMeasure = 99.f;
        int freeGroup = 0;
        async::TaskHolder<web::WebResponse> fetch;
    };

    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) return false;
        auto f = m_fields.self();
        f->sessionStart = std::chrono::steady_clock::now();
        f->savedSeconds = Mod::get()->getSavedValue<double>("time-" + levelKey(editorLayer->m_level), 0.0);

        auto win = CCDirector::get()->getWinSize();
        f->hud = CCLabelBMFont::create("", "bigFont.fnt");
        f->hud->setScale(.32f);
        f->hud->setOpacity(190);
        f->hud->setPosition({ win.width / 2.f, win.height - 52.f });
        f->hud->setID("drumstick-hud"_spr);
        this->addChild(f->hud, 100);

        if (editorLayer->m_objectLayer) {
            f->heatmap = CCDrawNode::create();
            editorLayer->m_objectLayer->addChild(f->heatmap, -1);
            f->markers = CCDrawNode::create();
            editorLayer->m_objectLayer->addChild(f->markers, 9999);
        }

        this->schedule(schedule_selector(DrumstickEditorUI::drumstickTick), .25f);
        this->fetchHeatmap();
        return true;
    }

    std::string timeKey() {
        return "time-" + levelKey(m_editorLayer->m_level);
    }

    double totalSeconds() {
        auto f = m_fields.self();
        return f->savedSeconds + std::chrono::duration<double>(std::chrono::steady_clock::now() - f->sessionStart).count();
    }

    void drumstickTick(float dt) {
        auto f = m_fields.self();

        // keep the total editing time saved
        f->sinceSave += dt;
        if (f->sinceSave > 10.f) {
            f->sinceSave = 0.f;
            Mod::get()->setSavedValue(this->timeKey(), this->totalSeconds());
        }

        // timed backups
        int minutes = (int)Mod::get()->getSettingValue<int64_t>("backup-minutes");
        if (minutes > 0) {
            f->sinceBackup += dt;
            if (f->sinceBackup >= minutes * 60.f) {
                f->sinceBackup = 0.f;
                if (backupLevel(m_editorLayer)) log::info("backed up {}", levelKey(m_editorLayer->m_level));
            }
        }

        f->sinceMeasure += dt;
        if (f->sinceMeasure >= 1.f) {
            f->sinceMeasure = 0.f;
            float endX = 0.f;
            if (m_editorLayer->m_objects) for (auto obj : CCArrayExt<GameObject*>(m_editorLayer->m_objects)) endX = std::max(endX, obj->getPositionX());
            f->endX = endX;
            f->freeGroup = m_editorLayer->getNextFreeGroupID({});
        }

        this->drawMarkers();
        this->drawHeatmap();
        this->updateHud();
    }

    void updateHud() {
        auto f = m_fields.self();
        if (!f->hud) return;
        f->hud->setVisible(Mod::get()->getSettingValue<bool>("hud") || Mod::get()->getSettingValue<bool>("ruler"));

        std::string text;
        if (Mod::get()->getSettingValue<bool>("hud")) {
            int session = (int)std::chrono::duration<double>(std::chrono::steady_clock::now() - f->sessionStart).count();
            text = fmt::format("{}   |   Total {}   |   {} objects",
                formatDuration(session), formatDuration(this->totalSeconds()), m_editorLayer->m_objectCount.value());
            Speed start = m_editorLayer->m_levelSettings ? m_editorLayer->m_levelSettings->m_startSpeed : Speed::Normal;
            int len = (int)(f->endX / unitsPerSecond(start));
            if (len > 0) text += fmt::format("   |   about {}:{:02} long", len / 60, len % 60);
            text += fmt::format("   |   next free group {}", f->freeGroup);
            auto deaths = s_deaths.find(levelKey(m_editorLayer->m_level));
            if (deaths != s_deaths.end() && !deaths->second.empty()) text += fmt::format("   |   {} playtest deaths", deaths->second.size());
        }

        if (Mod::get()->getSettingValue<bool>("object-info") && m_selectedObject) {
            auto obj = m_selectedObject;
            std::string groups;
            for (int i = 0; i < obj->m_groupCount && obj->m_groups; i++) {
                groups += (groups.empty() ? "" : ", ") + std::to_string(obj->m_groups->at(i));
            }
            auto info = fmt::format("Object {}   at {:.1f}, {:.1f} blocks   groups: {}", obj->m_objectID,
                obj->getPositionX() / 30.f, (obj->getPositionY() - 90.f) / 30.f, groups.empty() ? "none" : groups);
            text = text.empty() ? info : text + "\n" + info;
        }

        if (Mod::get()->getSettingValue<bool>("ruler")) {
            auto selected = this->getSelectedObjects();
            if (selected && selected->count() == 2) {
                auto a = static_cast<GameObject*>(selected->objectAtIndex(0))->getPosition();
                auto b = static_cast<GameObject*>(selected->objectAtIndex(1))->getPosition();
                float dx = std::abs(b.x - a.x), dy = std::abs(b.y - a.y);
                Speed speed = m_editorLayer->m_levelSettings ? m_editorLayer->m_levelSettings->m_startSpeed : Speed::Normal;
                float secs = dx / unitsPerSecond(speed);
                auto ruler = fmt::format("Ruler: {:.1f} blocks across, {:.1f} up  =  {:.2f}s at {}", dx / 30.f, dy / 30.f, secs, speedName(speed));
                text = text.empty() ? ruler : text + "\n" + ruler;
            }
        }
        f->hud->setString(text.c_str());
    }

    void drawMarkers() {
        auto f = m_fields.self();
        if (!f->markers) return;
        auto& deaths = s_deaths[levelKey(m_editorLayer->m_level)];
        if (!Mod::get()->getSettingValue<bool>("death-markers")) { f->markers->clear(); f->drawnDeaths = (size_t)-1; return; }
        if (deaths.size() == f->drawnDeaths) return;
        f->drawnDeaths = deaths.size();
        f->markers->clear();
        ccColor4F red = { 1.f, .25f, .25f, .9f };
        for (auto const& p : deaths) {
            f->markers->drawSegment(p + CCPoint { -9.f, -9.f }, p + CCPoint { 9.f, 9.f }, 2.2f, red);
            f->markers->drawSegment(p + CCPoint { -9.f, 9.f }, p + CCPoint { 9.f, -9.f }, 2.2f, red);
        }
    }

    void fetchHeatmap() {
        auto level = m_editorLayer->m_level;
        int id = level ? level->m_levelID.value() : 0;
        if (id <= 0 && level) id = level->m_originalLevel.value();
        if (id <= 0) return;
        auto f = m_fields.self();
        f->fetch.spawn(web::WebRequest().get(fmt::format("{}/api/level/{}", SERVER, id)), [this](web::WebResponse res) {
            if (!res.ok()) return;
            auto json = res.json();
            if (json.isErr()) return;
            auto deaths = json.unwrap()["deaths"].asArray();
            if (deaths.isErr()) return;
            std::vector<int> crowd;
            for (auto& d : deaths.unwrap()) crowd.push_back((int)d.asInt().unwrapOr(0));
            m_fields->crowd = crowd;
            m_fields->heatmapEndX = -1.f; // redraw
        });
    }

    void drawHeatmap() {
        auto f = m_fields.self();
        if (!f->heatmap) return;
        if (!Mod::get()->getSettingValue<bool>("heatmap") || f->crowd.empty()) { f->heatmap->clear(); return; }

        // the level's length decides where each percent is
        float endX = 0.f;
        if (m_editorLayer->m_objects) {
            for (auto obj : CCArrayExt<GameObject*>(m_editorLayer->m_objects)) endX = std::max(endX, obj->getPositionX());
        }
        if (endX <= 0.f || std::abs(endX - f->heatmapEndX) < 1.f) return;
        f->heatmapEndX = endX;
        f->heatmap->clear();

        int most = 1;
        for (int i = 0; i < 100 && i < (int)f->crowd.size(); i++) most = std::max(most, f->crowd[i]);
        float w = endX / 100.f;
        for (int i = 0; i < 100 && i < (int)f->crowd.size(); i++) {
            if (!f->crowd[i]) continue;
            float t = (float)f->crowd[i] / (float)most;
            CCPoint col[4] = { { i * w, 90.f }, { (i + 1) * w, 90.f }, { (i + 1) * w, 90.f + 600.f * t }, { i * w, 90.f + 600.f * t } };
            ccColor4F c = { 1.f, .2f, .2f, .08f + .22f * t };
            f->heatmap->drawPolygon(col, 4, c, 0.f, c);
        }
    }
};

// ---------------------------------------------------------------------------
// Backups list

class BackupsPopup : public Popup {
protected:
    Ref<LevelEditorLayer> m_editor;

    bool init(LevelEditorLayer* editor) {
        m_editor = editor;
        if (!Popup::init(340.f, 270.f)) return false;
        this->setTitle("Backups", "goldFont.fnt", .9f, 22.f);
        auto box = m_bgSprite->boundingBox();

        std::vector<fs::path> files;
        std::error_code ec;
        for (auto const& e : fs::directory_iterator(backupDir(editor->m_level), ec)) {
            if (e.path().extension() == ".txt") files.push_back(e.path());
        }
        std::sort(files.rbegin(), files.rend());

        auto menu = CCMenu::create();
        menu->setPosition({ 0.f, 0.f });
        m_mainLayer->addChild(menu);

        float y = box.getMaxY() - 58.f;
        if (files.empty()) {
            auto none = CCLabelBMFont::create("No backups yet", "bigFont.fnt");
            none->setScale(.45f);
            none->setPosition({ box.getMidX(), box.getMidY() });
            m_mainLayer->addChild(none);
        }
        for (size_t i = 0; i < files.size() && i < 7; i++) {
            auto label = CCLabelBMFont::create(prettyStamp(files[i].stem().string()).c_str(), "bigFont.fnt");
            label->setScale(.42f);
            label->setAnchorPoint({ 0.f, .5f });
            label->setPosition({ box.getMinX() + 22.f, y });
            m_mainLayer->addChild(label);

            auto spr = ButtonSprite::create("Restore", 70, true, "goldFont.fnt", "GJ_button_01.png", 24.f, .6f);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(BackupsPopup::onRestore));
            btn->setUserObject(CCString::create(files[i].string()));
            btn->setPosition({ box.getMaxX() - 56.f, y });
            menu->addChild(btn);
            y -= 28.f;
        }

        auto now = ButtonSprite::create("Back up now", 110, true, "goldFont.fnt", "GJ_button_02.png", 28.f, .7f);
        auto nowBtn = CCMenuItemSpriteExtra::create(now, this, menu_selector(BackupsPopup::onBackupNow));
        nowBtn->setPosition({ box.getMidX(), box.getMinY() + 24.f });
        menu->addChild(nowBtn);
        return true;
    }

    void onBackupNow(CCObject*) {
        if (backupLevel(m_editor)) Notification::create("Backed up", NotificationIcon::Success)->show();
        auto editor = m_editor;
        this->onClose(nullptr);
        if (auto again = BackupsPopup::create(editor)) again->show();
    }

    void onRestore(CCObject* sender) {
        auto obj = typeinfo_cast<CCString*>(static_cast<CCNode*>(sender)->getUserObject());
        if (!obj) return;
        std::string path = obj->getCString();
        Ref<LevelEditorLayer> editor = m_editor;
        createQuickPopup("Restore backup?",
            "The editor reloads with this backup. Your current version is backed up first, so you can undo this.",
            "Cancel", "Restore", [editor, path](FLAlertLayer*, bool yes) {
                if (!yes || !editor || !editor->m_level) return;
                auto data = utils::file::readString(path);
                if (data.isErr()) {
                    Notification::create("Couldn't read that backup", NotificationIcon::Error)->show();
                    return;
                }
                backupLevel(editor);
                GJGameLevel* level = editor->m_level;
                level->m_levelString = data.unwrap();
                CCDirector::get()->replaceScene(CCTransitionFade::create(.4f, LevelEditorLayer::scene(level, false)));
            });
    }

public:
    static BackupsPopup* create(LevelEditorLayer* editor) {
        auto ret = new BackupsPopup();
        if (ret->init(editor)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// ---------------------------------------------------------------------------
// Editor pause menu buttons

class $modify(DrumstickEditorPause, EditorPauseLayer) {
    void customSetup() {
        EditorPauseLayer::customSetup();
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("drumstick-editor-menu"_spr);
        menu->ignoreAnchorPointForPosition(false);
        menu->setContentSize({ 120.f, 110.f });
        menu->setAnchorPoint({ 0.f, 0.f });
        menu->setPosition({ 10.f, 10.f });
        menu->setLayout(ColumnLayout::create()->setGap(6.f)->setAxisAlignment(AxisAlignment::Start));
        this->addChild(menu, 10);

        auto add = [&](char const* text, SEL_MenuHandler sel) {
            auto spr = ButtonSprite::create(text, 110, true, "goldFont.fnt", "GJ_button_04.png", 26.f, .55f);
            menu->addChild(CCMenuItemSpriteExtra::create(spr, this, sel));
        };
        add("Clear deaths", menu_selector(DrumstickEditorPause::onClearDeaths));
        add("Backups", menu_selector(DrumstickEditorPause::onBackups));
        menu->updateLayout();
    }

    void onBackups(CCObject*) {
        if (auto popup = BackupsPopup::create(m_editorLayer)) popup->show();
    }

    void onClearDeaths(CCObject*) {
        if (!m_editorLayer) return;
        s_deaths[levelKey(m_editorLayer->m_level)].clear();
        Notification::create("Playtest deaths cleared", NotificationIcon::Success)->show();
    }

    void onSaveAndExit(CCObject* sender) {
        if (m_editorLayer) backupLevel(m_editorLayer);
        EditorPauseLayer::onSaveAndExit(sender);
    }
};

// ---------------------------------------------------------------------------
// Keys: F2 hides the editor UI, F3 selects every object with the same ID

$on_mod(Loaded) {
    KeyboardInputEvent().listen([](KeyboardInputData& data) {
        if (data.action != KeyboardInputData::Action::Press) return ListenerResult::Propagate;
        auto editor = LevelEditorLayer::get();
        if (!editor || !editor->m_editorUI || PlayLayer::get()) return ListenerResult::Propagate;
        auto ui = editor->m_editorUI;
        if (data.key == KEY_F2) {
            ui->setVisible(!ui->isVisible());
            return ListenerResult::Stop;
        }
        if (data.key == KEY_F3) {
            auto selected = ui->getSelectedObjects();
            std::unordered_set<int> ids;
            if (ui->m_selectedObject) ids.insert(ui->m_selectedObject->m_objectID);
            if (selected) for (auto obj : CCArrayExt<GameObject*>(selected)) ids.insert(obj->m_objectID);
            if (ids.empty()) {
                Notification::create("Select an object first", NotificationIcon::Info)->show();
                return ListenerResult::Stop;
            }
            auto pick = CCArray::create();
            for (auto obj : CCArrayExt<GameObject*>(editor->m_objects)) if (ids.count(obj->m_objectID)) pick->addObject(obj);
            ui->deselectAll();
            ui->selectObjects(pick, false);
            ui->updateButtons();
            Notification::create(fmt::format("Selected {} objects", pick->count()), NotificationIcon::Success)->show();
            return ListenerResult::Stop;
        }
        return ListenerResult::Propagate;
    }).leak();
}
