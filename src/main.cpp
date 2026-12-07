#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/LoadingSpinner.hpp>
#include <Geode/ui/ScrollLayer.hpp>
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
    std::string icon;
    std::string version;   // latest released version, from GitHub
    std::string download;
    bool comingSoon = false;
    bool hidden = false;
};

static char const* iconSprite(std::string const& icon) {
    if (icon == "click-tracker") return "click-tracker.png"_spr;
    if (icon == "emote") return "emote.png"_spr;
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
            auto url = fmt::format("https://api.github.com/repos/coldzeeyt/{}/releases/latest", e.repo);
            async::spawn(
                web::WebRequest().header("Accept", "application/vnd.github+json").userAgent("drumstick-mods").get(url),
                [i](web::WebResponse res) {
                    if (res.ok()) {
                        if (auto json = res.json(); json.isOk()) {
                            auto tag = json.unwrap()["tag_name"].asString().unwrapOr("");
                            auto& e = s_catalog.entries[i];
                            if (!tag.empty()) {
                                e.version = tag.starts_with("v") ? tag.substr(1) : tag;
                                e.download = fmt::format(
                                    "https://github.com/coldzeeyt/{}/releases/download/{}/{}.geode", e.repo, tag, e.id
                                );
                            }
                        }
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
    ScrollLayer* m_list = nullptr;
    std::vector<ModEntry> m_entries;
    bool m_downloading = false;

    bool init() {
        if (!Popup::init(380.f, 250.f)) return false;
        this->setTitle("Drumstick's Mods", "goldFont.fnt", .9f, 22.f);

        m_spinner = LoadingSpinner::create(36.f);
        m_mainLayer->addChildAtPosition(m_spinner, Anchor::Center, ccp(0, -12));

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
        if (m_list) m_list->removeFromParent();

        auto popupSize = m_mainLayer->getContentSize();
        CCSize listSize = { 340.f, 180.f };
        m_list = ScrollLayer::create(listSize);
        m_list->setPosition({ (popupSize.width - listSize.width) / 2.f, 18.f });
        m_list->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout(6.f));
        m_mainLayer->addChild(m_list);

        for (size_t i = 0; i < m_entries.size(); i++) {
            m_list->m_contentLayer->addChild(this->createRow(i, listSize.width));
        }
        m_list->m_contentLayer->updateLayout();
        m_list->scrollToTop();
    }

    static CCLabelBMFont* leftLabel(std::string const& text, char const* font, float scale, CCPoint pos) {
        auto label = CCLabelBMFont::create(text.c_str(), font);
        label->setAnchorPoint({ 0.f, .5f });
        label->setScale(scale);
        label->setPosition(pos);
        return label;
    }

    CCNode* createRow(size_t index, float width) {
        auto const& e = m_entries[index];
        const float height = 56.f;

        auto row = CCNode::create();
        row->setContentSize({ width, height });
        row->setAnchorPoint({ 0.f, 0.f });

        auto bg = CCScale9Sprite::create("square02b_001.png", { 0, 0, 80, 80 });
        bg->setColor({ 0, 0, 0 });
        bg->setOpacity(70);
        bg->setContentSize({ width, height });
        bg->setAnchorPoint({ 0.f, 0.f });
        bg->setPosition({ 0.f, 0.f });
        row->addChild(bg);

        auto icon = CircleButtonSprite::createWithSprite(iconSprite(e.icon), 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        icon->setScale(.8f);
        icon->setPosition({ 26.f, height / 2.f });
        row->addChild(icon);

        const float textX = 52.f;
        const float textMax = width - textX - 110.f;

        auto name = leftLabel(e.name, "bigFont.fnt", .45f, { textX, height / 2.f + 14.f });
        geode::cocos::limitNodeWidth(name, textMax, .45f, .2f);
        row->addChild(name);

        auto desc = leftLabel(e.description, "chatFont.fnt", .6f, { textX, height / 2.f - 1.f });
        desc->setColor({ 235, 210, 170 });
        geode::cocos::limitNodeWidth(desc, textMax, .6f, .3f);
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
        auto statusLabel = leftLabel(status, "goldFont.fnt", .42f, { textX, height / 2.f - 16.f });
        statusLabel->setColor(statusColor);
        geode::cocos::limitNodeWidth(statusLabel, textMax, .42f, .2f);
        row->addChild(statusLabel);

        auto menu = CCMenu::create();
        menu->ignoreAnchorPointForPosition(false);
        menu->setContentSize({ 110.f, height });
        menu->setAnchorPoint({ 1.f, .5f });
        menu->setPosition({ width - 8.f, height / 2.f });
        menu->setLayout(RowLayout::create()->setGap(5.f)->setAxisAlignment(AxisAlignment::End));
        row->addChild(menu);

        if (!e.comingSoon && !pending) {
            if (installed && Loader::get()->getLoadedMod(e.id)) {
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
