#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/LoadingSpinner.hpp>
#include <Geode/ui/NineSlice.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/loader/Dirs.hpp>

using namespace geode::prelude;

static constexpr auto MANIFEST_URL =
    "https://raw.githubusercontent.com/coldzeeyt/drumsticks-mods/main/mods.json";

struct ModEntry {
    std::string id;
    std::string name;
    std::string description;
    std::string repo;
    std::string tagPrefix; // mods sharing a repo publish releases as "<prefix>-vX.Y.Z"
    std::string icon;
    std::string version;   // latest released version, from GitHub
    std::string download;
    bool comingSoon = false;
    bool hidden = false;
};

static char const* iconSprite(std::string const& icon) {
    if (icon == "replay") return "replay.png"_spr;
    if (icon == "emote") return "emote.png"_spr;
    if (icon == "death-map") return "death-map.png"_spr;
    if (icon == "loop") return "loop.png"_spr;
    if (icon == "ghost") return "ghost.png"_spr;
    if (icon == "versus") return "versus.png"_spr;
    if (icon == "live") return "live.png"_spr;
    if (icon == "arena") return "arena.png"_spr;
    if (icon == "death-tracker") return "death-tracker.png"_spr;
    if (icon == "menu") return "menu.png"_spr;
    if (icon == "editor") return "editor.png"_spr;
    if (icon == "warm-up") return "warm-up.png"_spr;
    return "drumsticks.png"_spr;
}

// mods downloaded this session; they load after a restart
static std::unordered_set<std::string> s_pendingRestart;

static std::optional<VersionInfo> parseVersion(std::string const& str) {
    auto res = VersionInfo::parse(str);
    if (res.isOk()) return res.unwrap();
    return std::nullopt;
}

// The mod list plus the newest release of each mod, loaded once per session.
struct Catalog {
    bool loading = false;
    bool loaded = false;
    std::string error;
    std::vector<ModEntry> entries;
    int pending = 0;
    std::vector<std::function<void()>> waiters;
};
static Catalog s_catalog;

static void finishCatalog() {
    s_catalog.loading = false;
    s_catalog.loaded = true;
    auto waiters = std::move(s_catalog.waiters);
    s_catalog.waiters.clear();
    for (auto& w : waiters) w();
}

static void loadCatalog(std::function<void()> done) {
    if (s_catalog.loaded) { done(); return; }
    s_catalog.waiters.push_back(std::move(done));
    if (s_catalog.loading) return;
    s_catalog.loading = true;

    async::spawn(web::WebRequest().get(MANIFEST_URL), [](web::WebResponse res) {
        if (!res.ok()) {
            s_catalog.error = fmt::format("Couldn't load the mod list ({})", res.code());
            finishCatalog();
            return;
        }
        auto json = res.json();
        if (json.isErr()) {
            s_catalog.error = "The mod list is broken";
            finishCatalog();
            return;
        }
        auto value = json.unwrap();
        auto mods = value["mods"].asArray();
        if (mods.isErr()) {
            s_catalog.error = "The mod list is broken";
            finishCatalog();
            return;
        }
        for (auto& m : mods.unwrap()) {
            ModEntry e;
            e.id = m["id"].asString().unwrapOr("");
            e.name = m["name"].asString().unwrapOr(e.id);
            e.description = m["description"].asString().unwrapOr("");
            e.repo = m["repo"].asString().unwrapOr("");
            e.tagPrefix = m["tag-prefix"].asString().unwrapOr("");
            e.icon = m["icon"].asString().unwrapOr("");
            e.comingSoon = m["coming-soon"].asBool().unwrapOr(false);
            e.hidden = m["hidden"].asBool().unwrapOr(false);
            if (!e.id.empty()) s_catalog.entries.push_back(std::move(e));
        }

        s_catalog.pending = 0;
        for (auto const& e : s_catalog.entries) if (!e.repo.empty() && !e.comingSoon) s_catalog.pending++;
        if (s_catalog.pending == 0) { finishCatalog(); return; }

        for (size_t i = 0; i < s_catalog.entries.size(); i++) {
            auto const& e = s_catalog.entries[i];
            if (e.repo.empty() || e.comingSoon) continue;
            // without a prefix the repo's latest release is the mod; with one, find the newest matching tag
            auto url = e.tagPrefix.empty()
                ? fmt::format("https://api.github.com/repos/coldzeeyt/{}/releases/latest", e.repo)
                : fmt::format("https://api.github.com/repos/coldzeeyt/{}/releases?per_page=50", e.repo);
            async::spawn(
                web::WebRequest().header("Accept", "application/vnd.github+json").userAgent("drumstick-mods").get(url),
                [i](web::WebResponse res) {
                    auto& e = s_catalog.entries[i];
                    std::string tag;
                    if (res.ok()) {
                        if (auto json = res.json(); json.isOk()) {
                            auto value = json.unwrap();
                            if (e.tagPrefix.empty()) {
                                tag = value["tag_name"].asString().unwrapOr("");
                            }
                            else if (auto list = value.asArray(); list.isOk()) {
                                auto prefix = e.tagPrefix + "-v";
                                for (auto& rel : list.unwrap()) {
                                    auto name = rel["tag_name"].asString().unwrapOr("");
                                    if (name.starts_with(prefix)) { tag = name; break; }
                                }
                            }
                        }
                    }
                    if (!tag.empty()) {
                        auto version = e.tagPrefix.empty() ? tag : tag.substr(e.tagPrefix.size() + 1);
                        e.version = version.starts_with("v") ? version.substr(1) : version;
                        e.download = fmt::format(
                            "https://github.com/coldzeeyt/{}/releases/download/{}/{}.geode", e.repo, tag, e.id
                        );
                    }
                    if (--s_catalog.pending == 0) finishCatalog();
                }
            );
        }
    });
}

static bool hasUpdate(ModEntry const& e) {
    auto installed = Loader::get()->getInstalledMod(e.id);
    auto latest = parseVersion(e.version);
    return installed && latest && installed->getVersion() < *latest;
}

// Downloads one mod into the mods folder. `done` gets whether it worked.
static void downloadMod(ModEntry const& e, std::function<void(bool)> done) {
    std::string id = e.id;
    async::spawn(web::WebRequest().get(e.download), [id, done = std::move(done)](web::WebResponse res) {
        if (!res.ok()) { done(false); return; }
        auto path = dirs::getModsDir() / (id + ".geode");
        if (res.into(path).isErr()) { done(false); return; }
        s_pendingRestart.insert(id);
        done(true);
    });
}

static void promptRestart(std::string const& message) {
    createQuickPopup("Drumstick's Mods", message, "Later", "Restart", [](FLAlertLayer*, bool restart) {
        if (restart) utils::game::restart(true);
    });
}

// Updates every installed Drumstick mod that has a newer release, one at a time.
static void autoUpdate() {
    loadCatalog([] {
        auto queue = std::make_shared<std::vector<ModEntry>>();
        for (auto const& e : s_catalog.entries) {
            if (!e.download.empty() && hasUpdate(e) && !s_pendingRestart.contains(e.id)) queue->push_back(e);
        }
        if (queue->empty()) return;

        auto names = std::make_shared<std::vector<std::string>>();
        auto step = std::make_shared<std::function<void()>>();
        *step = [queue, names, step] {
            if (queue->empty()) {
                if (!names->empty()) {
                    std::string list;
                    for (auto const& n : *names) list += (list.empty() ? "" : ", ") + n;
                    promptRestart(fmt::format("Updated <cg>{}</c>. Restart to use the new version.", list));
                }
                *step = nullptr; // break the self-reference
                return;
            }
            auto e = queue->back();
            queue->pop_back();
            downloadMod(e, [e, names, step](bool ok) {
                if (ok) names->push_back(e.name);
                else log::warn("auto-update of {} failed", e.id);
                if (*step) (*step)();
            });
        };
        (*step)();
    });
}

class DrumstickPopup : public Popup {
protected:
    LoadingSpinner* m_spinner = nullptr;
    std::vector<CCNode*> m_rows;
    size_t m_page = 0;
    CCMenu* m_arrows = nullptr;
    CCMenuItemSpriteExtra* m_prev = nullptr;
    CCMenuItemSpriteExtra* m_next = nullptr;
    std::vector<ModEntry> m_entries;
    bool m_downloading = false;

    bool init() {
        if (!Popup::init(400.f, 320.f)) return false;
        this->setTitle("Drumstick's Mods", "goldFont.fnt", .9f, 22.f);

        m_spinner = LoadingSpinner::create(36.f);
        m_mainLayer->addChildAtPosition(m_spinner, Anchor::Center, ccp(0, -12));

        // the hub's own settings (auto-update), top right of the frame
        auto box = m_bgSprite->boundingBox();
        auto gearMenu = CCMenu::create();
        gearMenu->setPosition({ box.getMaxX() - 24.f, box.getMaxY() - 24.f });
        m_mainLayer->addChild(gearMenu, 10);
        auto gear = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
        gear->setScale(.5f);
        gearMenu->addChild(CCMenuItemSpriteExtra::create(gear, this, menu_selector(DrumstickPopup::onHubSettings)));

        Ref<DrumstickPopup> self = this;
        loadCatalog([self] { self->onCatalog(); });
        return true;
    }

    void showMessage(std::string const& text) {
        if (m_spinner) m_spinner->setVisible(false);
        auto label = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");
        label->setScale(.4f);
        m_mainLayer->addChildAtPosition(label, Anchor::Center, ccp(0, -10));
    }

    void onCatalog() {
        if (!s_catalog.error.empty()) {
            this->showMessage(s_catalog.error);
            return;
        }
        m_entries.clear();
        for (auto const& e : s_catalog.entries) if (!e.hidden) m_entries.push_back(e);
        if (m_spinner) m_spinner->setVisible(false);
        this->buildList();
    }

    void buildList() {
        for (auto row : m_rows) row->removeFromParent();
        m_rows.clear();

        // place rows from the popup's visible frame, top down, 4 per page
        auto box = m_bgSprite->boundingBox();
        const float rowW = 340.f, rowH = 56.f, gap = 6.f;
        const size_t perPage = 4;
        size_t pages = std::max<size_t>(1, (m_entries.size() + perPage - 1) / perPage);
        m_page = std::min(m_page, pages - 1);

        float x = box.getMidX() - rowW / 2.f;
        float y = box.getMaxY() - 50.f;
        for (size_t i = m_page * perPage; i < m_entries.size() && i < (m_page + 1) * perPage; i++) {
            y -= rowH;
            auto row = this->createRow(i, rowW, rowH);
            row->setPosition({ x, y });
            m_mainLayer->addChild(row, 5);
            m_rows.push_back(row);
            y -= gap;
        }

        if (!m_arrows) {
            m_arrows = CCMenu::create();
            m_arrows->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(m_arrows, 10);
            auto left = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            left->setScale(.6f);
            m_prev = CCMenuItemSpriteExtra::create(left, this, menu_selector(DrumstickPopup::onPrevPage));
            m_prev->setPosition({ box.getMinX() - 4.f, box.getMidY() });
            m_arrows->addChild(m_prev);
            auto right = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            right->setScale(.6f);
            right->setFlipX(true);
            m_next = CCMenuItemSpriteExtra::create(right, this, menu_selector(DrumstickPopup::onNextPage));
            m_next->setPosition({ box.getMaxX() + 4.f, box.getMidY() });
            m_arrows->addChild(m_next);
        }
        m_prev->setVisible(m_page > 0);
        m_next->setVisible(m_page + 1 < pages);
    }

    void onPrevPage(CCObject*) {
        if (m_page > 0) m_page--;
        this->buildList();
    }

    void onNextPage(CCObject*) {
        m_page++;
        this->buildList();
    }

    static CCLabelBMFont* leftLabel(std::string const& text, char const* font, float scale, CCPoint pos) {
        auto label = CCLabelBMFont::create(text.c_str(), font);
        label->setAnchorPoint({ 0.f, .5f });
        label->setScale(scale);
        label->setPosition(pos);
        return label;
    }

    CCNode* createRow(size_t index, float width, float height) {
        auto const& e = m_entries[index];
        float k = height / 56.f; // shrink everything a little when rows are shorter

        auto row = CCNode::create();
        row->setContentSize({ width, height });
        row->setAnchorPoint({ 0.f, 0.f });

        auto bg = NineSlice::create("square02b_001.png");
        bg->setColor({ 0, 0, 0 });
        bg->setOpacity(70);
        bg->setContentSize({ width, height });
        bg->setAnchorPoint({ 0.f, 0.f });
        bg->setPosition({ 0.f, 0.f });
        row->addChild(bg);

        auto icon = CircleButtonSprite::createWithSprite(iconSprite(e.icon), 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        icon->setScale(.8f * k);
        icon->setPosition({ 26.f, height / 2.f });
        row->addChild(icon);

        const float textX = 52.f;
        const float textMax = width - textX - 110.f;

        auto name = leftLabel(e.name, "bigFont.fnt", .45f * k, { textX, height / 2.f + 14.f * k });
        geode::cocos::limitNodeWidth(name, textMax, .45f * k, .2f);
        row->addChild(name);

        auto desc = leftLabel(e.description, "chatFont.fnt", .6f * k, { textX, height / 2.f - 1.f });
        desc->setColor({ 235, 210, 170 });
        geode::cocos::limitNodeWidth(desc, textMax, .6f * k, .3f);
        row->addChild(desc);

        auto installed = Loader::get()->getInstalledMod(e.id);
        bool pending = s_pendingRestart.contains(e.id);
        bool updateReady = hasUpdate(e);

        std::string status;
        ccColor3B statusColor = { 200, 200, 200 };
        if (e.comingSoon) {
            status = "Coming soon";
        }
        else if (pending) {
            status = "Restart to load";
            statusColor = { 255, 210, 80 };
        }
        else if (installed) {
            status = fmt::format("Installed {}", installed->getVersion().toVString());
            statusColor = { 120, 255, 120 };
            if (updateReady) {
                status += fmt::format(" (v{} out)", e.version);
                statusColor = { 255, 210, 80 };
            }
        }
        else {
            status = e.version.empty() ? "Not installed" : fmt::format("Not installed (v{})", e.version);
        }
        auto statusLabel = leftLabel(status, "goldFont.fnt", .42f * k, { textX, height / 2.f - 16.f * k });
        statusLabel->setColor(statusColor);
        geode::cocos::limitNodeWidth(statusLabel, textMax, .42f * k, .2f);
        row->addChild(statusLabel);

        auto menu = CCMenu::create();
        menu->ignoreAnchorPointForPosition(false);
        menu->setContentSize({ 110.f, height });
        menu->setAnchorPoint({ 1.f, .5f });
        menu->setPosition({ width - 8.f, height / 2.f });
        menu->setLayout(RowLayout::create()->setGap(5.f)->setAxisAlignment(AxisAlignment::End));
        row->addChild(menu);

        if (!e.comingSoon && !pending) {
            auto loaded = Loader::get()->getLoadedMod(e.id);
            if (installed && loaded && loaded->hasSettings()) {
                auto gear = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
                gear->setScale(.55f);
                auto btn = CCMenuItemSpriteExtra::create(gear, this, menu_selector(DrumstickPopup::onSettings));
                btn->setTag((int)index);
                menu->addChild(btn);
            }
            if (!e.download.empty() && (!installed || updateReady)) {
                auto spr = ButtonSprite::create(installed ? "Update" : "Install", "goldFont.fnt", "GJ_button_01.png", .7f);
                auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DrumstickPopup::onInstall));
                btn->setTag((int)index);
                menu->addChild(btn);
            }
        }
        menu->updateLayout();
        return row;
    }

    void onHubSettings(CCObject*) {
        openSettingsPopup(Mod::get());
    }

    void onSettings(CCObject* sender) {
        auto const& e = m_entries.at(static_cast<CCNode*>(sender)->getTag());
        if (auto mod = Loader::get()->getLoadedMod(e.id)) {
            openSettingsPopup(mod);
        }
    }

    void onInstall(CCObject* sender) {
        if (m_downloading) return;
        auto e = m_entries.at(static_cast<CCNode*>(sender)->getTag());
        m_downloading = true;
        Notification::create(fmt::format("Downloading {}...", e.name), NotificationIcon::Loading)->show();
        Ref<DrumstickPopup> self = this;
        downloadMod(e, [self, e](bool ok) {
            self->m_downloading = false;
            if (!ok) {
                Notification::create(fmt::format("Couldn't download {}", e.name), NotificationIcon::Error)->show();
                return;
            }
            self->buildList();
            promptRestart(fmt::format("<cg>{}</c> is downloaded. Restart the game to load it.", e.name));
        });
    }

public:
    static DrumstickPopup* create() {
        auto ret = new DrumstickPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

class $modify(DrumstickMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        auto bottomMenu = this->getChildByID("bottom-menu");
        if (!bottomMenu) return true;

        auto spr = CircleButtonSprite::createWithSprite("drumsticks.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::MediumAlt);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DrumstickMenuLayer::onDrumstick));
        btn->setID("drumstick-button"_spr);
        bottomMenu->addChild(btn);
        bottomMenu->updateLayout();

        static bool checkedForUpdates = false;
        if (!checkedForUpdates && Mod::get()->getSettingValue<bool>("auto-update")) {
            checkedForUpdates = true;
            autoUpdate();
        }
        return true;
    }

    void onDrumstick(CCObject*) {
        if (auto popup = DrumstickPopup::create()) popup->show();
    }
};
