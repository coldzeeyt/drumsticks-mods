#include <Geode/Geode.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/EditLevelLayer.hpp>

#include <Windows.h>
#include <cstdlib>
#include <filesystem>

using namespace geode::prelude;

// ---------------------------------------------------------------------------
// Level facts

static int difficultyIndex(GJGameLevel* level) {
    if (level->m_autoLevel) return -1;
    if (level->m_demon.value() > 0) {
        switch (level->m_demonDifficulty) {
            case 3: return 7;   // easy demon
            case 4: return 8;   // medium demon
            case 5: return 9;   // insane demon
            case 6: return 10;  // extreme demon
            default: return 6;  // hard demon
        }
    }
    return level->m_ratings > 0 ? std::clamp(level->m_ratingsSum / level->m_ratings, 0, 5) : 0;
}

static char const* difficultyName(int index) {
    switch (index) {
        case -1: return "Auto";
        case 1: return "Easy";
        case 2: return "Normal";
        case 3: return "Hard";
        case 4: return "Harder";
        case 5: return "Insane";
        case 6: return "Hard Demon";
        case 7: return "Easy Demon";
        case 8: return "Medium Demon";
        case 9: return "Insane Demon";
        case 10: return "Extreme Demon";
        default: return "Unrated";
    }
}

static int featureState(GJGameLevel* level) {
    // 0 none, 1 featured, 2 epic, 3 legendary, 4 mythic
    if (level->m_isEpic >= 1 && level->m_isEpic <= 3) return level->m_isEpic + 1;
    return level->m_featured > 0 ? 1 : 0;
}

static char const* lengthName(GJGameLevel* level) {
    switch (level->m_levelLength) {
        case 0: return "Tiny";
        case 1: return "Short";
        case 2: return "Medium";
        case 3: return "Long";
        case 4: return "XL";
        case 5: return "Platformer";
        default: return "?";
    }
}

static std::string songName(GJGameLevel* level) {
    if (level->m_songID > 0) {
        if (auto info = MusicDownloadManager::sharedState()->getSongInfoObject(level->m_songID)) {
            if (!info->m_artistName.empty()) return info->m_songName + " by " + info->m_artistName;
            return info->m_songName;
        }
        return fmt::format("Song {}", level->m_songID);
    }
    return LevelTools::getAudioTitle(level->m_audioTrack);
}

static std::string creatorName(GJGameLevel* level) {
    std::string name = level->m_creatorName;
    if (name.empty()) name = GameManager::get()->m_playerName;
    return name;
}

static std::string shortNumber(int n) {
    if (n >= 1000000) return fmt::format("{:.1f}M", n / 1000000.0);
    if (n >= 10000) return fmt::format("{:.0f}K", n / 1000.0);
    if (n >= 1000) return fmt::format("{:.1f}K", n / 1000.0);
    return std::to_string(n);
}

// ---------------------------------------------------------------------------
// The card. Built from scratch each time so the same node can be shown or rendered to a picture.

static constexpr float CARD_W = 340.f;
static constexpr float CARD_H = 176.f;

static CCLabelBMFont* label(std::string const& text, char const* font, float scale, CCPoint pos, CCPoint anchor = { 0.f, .5f }) {
    auto l = CCLabelBMFont::create(text.c_str(), font);
    l->setScale(scale);
    l->setAnchorPoint(anchor);
    l->setPosition(pos);
    return l;
}

static CCNode* stat(char const* frame, std::string const& text, CCPoint pos) {
    auto node = CCNode::create();
    node->setPosition(pos);
    auto icon = CCSprite::createWithSpriteFrameName(frame);
    if (icon) {
        icon->setScale(14.f / std::max(icon->getContentSize().width, icon->getContentSize().height));
        icon->setPosition({ 7.f, 0.f });
        node->addChild(icon);
    }
    auto l = label(text, "bigFont.fnt", .36f, { 19.f, 0.f });
    geode::cocos::limitNodeWidth(l, 120.f, .36f, .15f);
    node->addChild(l);
    return node;
}

static CCNode* buildCard(GJGameLevel* level) {
    auto card = CCNode::create();
    card->setContentSize({ CARD_W, CARD_H });

    // solid background so a pasted picture has no see-through corners
    card->addChild(CCLayerColor::create({ 18, 22, 46, 255 }, CARD_W, CARD_H));
    auto panel = CCScale9Sprite::create("square02_001.png", { 0, 0, 80, 80 });
    panel->setContentSize({ CARD_W - 12.f, CARD_H - 12.f });
    panel->setPosition({ CARD_W / 2.f, CARD_H / 2.f });
    panel->setOpacity(110);
    card->addChild(panel);

    // difficulty face with its featured / epic / legendary / mythic glow
    int diff = difficultyIndex(level);
    auto face = GJDifficultySprite::create(diff, GJDifficultyName::Long);
    face->updateFeatureState((GJFeatureState)featureState(level));
    face->setScale(1.05f);
    face->setPosition({ 52.f, CARD_H - 62.f });
    card->addChild(face);

    int stars = level->m_stars.value();
    auto diffText = stars > 0 ? fmt::format("{}  ·  {} {}", difficultyName(diff), stars, level->m_levelLength == 5 ? "moons" : "stars")
                              : std::string(difficultyName(diff));
    auto diffLabel = label(diffText, "goldFont.fnt", .5f, { 52.f, CARD_H - 112.f }, { .5f, .5f });
    geode::cocos::limitNodeWidth(diffLabel, 90.f, .5f, .2f);
    card->addChild(diffLabel);

    // name and creator
    float x = 104.f;
    auto name = label(std::string(level->m_levelName), "bigFont.fnt", .8f, { x, CARD_H - 34.f });
    geode::cocos::limitNodeWidth(name, CARD_W - x - 16.f, .8f, .3f);
    card->addChild(name);
    auto by = label("by " + creatorName(level), "goldFont.fnt", .62f, { x, CARD_H - 58.f });
    geode::cocos::limitNodeWidth(by, CARD_W - x - 16.f, .62f, .25f);
    card->addChild(by);

    // stats, two columns
    float row = CARD_H - 84.f;
    float col2 = x + 118.f;
    bool online = level->m_levelID.value() > 0;
    card->addChild(stat("GJ_timeIcon_001.png", lengthName(level), { x, row }));
    if (online) card->addChild(stat("GJ_downloadsIcon_001.png", shortNumber(level->m_downloads), { col2, row }));
    else card->addChild(stat("GJ_sStarsIcon_001.png", fmt::format("{} objects", shortNumber(level->m_objectCount.value())), { col2, row }));
    row -= 20.f;
    if (online) {
        card->addChild(stat("GJ_likesIcon_001.png", shortNumber(level->m_likes - level->m_dislikes), { x, row }));
        card->addChild(stat("GJ_infoIcon_001.png", fmt::format("ID {}", level->m_levelID.value()), { col2, row }));
        row -= 20.f;
    }
    auto song = stat("GJ_musicIcon_001.png", songName(level), { x, row });
    if (auto l = song->getChildren() ? static_cast<CCNode*>(song->getChildren()->lastObject()) : nullptr) {
        if (auto bm = typeinfo_cast<CCLabelBMFont*>(l)) geode::cocos::limitNodeWidth(bm, CARD_W - x - 36.f, .36f, .15f);
    }
    card->addChild(song);

    // your progress
    if (Mod::get()->getSettingValue<bool>("show-progress")) {
        int normal = level->m_normalPercent.value();
        int practice = level->m_practicePercent;
        std::string progress = normal >= 100 ? "Completed" : fmt::format("Best {}%   ·   Practice {}%", normal, practice);
        auto p = label(progress, "goldFont.fnt", .5f, { x, 22.f });
        geode::cocos::limitNodeWidth(p, CARD_W - x - 16.f, .5f, .2f);
        card->addChild(p);
    }
    return card;
}

// ---------------------------------------------------------------------------
// Turning the card into a picture

static CCImage* renderCard(GJGameLevel* level) {
    constexpr float scale = 3.f;
    auto card = buildCard(level);
    card->setScale(scale);
    card->setAnchorPoint({ 0.f, 0.f });
    card->setPosition({ 0.f, 0.f });
    auto rt = CCRenderTexture::create((int)(CARD_W * scale), (int)(CARD_H * scale), kCCTexture2DPixelFormat_RGBA8888);
    if (!rt) return nullptr;
    rt->begin();
    card->visit();
    rt->end();
    return rt->newCCImage(true);
}

static bool copyToClipboard(CCImage* img) {
    int w = img->getWidth(), h = img->getHeight();
    int bpp = img->hasAlpha() ? 4 : 3;
    auto src = img->getData();
    size_t size = sizeof(BITMAPINFOHEADER) + (size_t)w * h * 4;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!mem) return false;
    auto out = static_cast<uint8_t*>(GlobalLock(mem));
    auto info = reinterpret_cast<BITMAPINFOHEADER*>(out);
    *info = {};
    info->biSize = sizeof(BITMAPINFOHEADER);
    info->biWidth = w;
    info->biHeight = h;  // bottom-up rows
    info->biPlanes = 1;
    info->biBitCount = 32;
    info->biCompression = BI_RGB;
    auto px = out + sizeof(BITMAPINFOHEADER);
    for (int y = 0; y < h; y++) {
        auto row = src + (size_t)(h - 1 - y) * w * bpp;
        auto dst = px + (size_t)y * w * 4;
        for (int x = 0; x < w; x++) {
            dst[x * 4 + 0] = row[x * bpp + 2];
            dst[x * 4 + 1] = row[x * bpp + 1];
            dst[x * 4 + 2] = row[x * bpp + 0];
            dst[x * 4 + 3] = 255;
        }
    }
    GlobalUnlock(mem);
    if (!OpenClipboard(nullptr)) { GlobalFree(mem); return false; }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_DIB, mem) != nullptr;
    CloseClipboard();
    if (!ok) GlobalFree(mem);
    return ok;
}

static std::filesystem::path picturesFolder() {
    char const* profile = std::getenv("USERPROFILE");
    std::filesystem::path base = profile ? std::filesystem::path(profile) / "Pictures" : std::filesystem::path(Mod::get()->getSaveDir().string());
    return base / "Drumstick's Level Showcase";
}

static std::string safeFileName(std::string const& s) {
    std::string out;
    for (char c : s) out += (std::isalnum((unsigned char)c) || c == ' ' || c == '-') ? c : '_';
    return out.empty() ? "level" : out;
}

// ---------------------------------------------------------------------------
// Popup with the card and its buttons

class ShowcasePopup : public Popup {
protected:
    Ref<GJGameLevel> m_level;

    bool init(GJGameLevel* level) {
        m_level = level;
        if (!Popup::init(CARD_W + 30.f, CARD_H + 76.f)) return false;
        auto box = m_bgSprite->boundingBox();

        auto card = buildCard(level);
        card->setAnchorPoint({ .5f, .5f });
        card->ignoreAnchorPointForPosition(false);
        card->setPosition({ box.getMidX(), box.getMaxY() - 14.f - CARD_H / 2.f });
        m_mainLayer->addChild(card);

        auto menu = CCMenu::create();
        menu->setPosition({ 0.f, 0.f });
        m_mainLayer->addChild(menu);
        auto add = [&](char const* text, char const* bg, SEL_MenuHandler sel, float dx) {
            auto spr = ButtonSprite::create(text, 80, true, "goldFont.fnt", bg, 30.f, .7f);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, sel);
            btn->setPosition({ box.getMidX() + dx, box.getMinY() + 28.f });
            menu->addChild(btn);
        };
        add("Copy", "GJ_button_01.png", menu_selector(ShowcasePopup::onCopy), -50.f);
        add("Save", "GJ_button_02.png", menu_selector(ShowcasePopup::onSave), 50.f);
        return true;
    }

    void onCopy(CCObject*) {
        auto img = renderCard(m_level);
        if (!img) return Notification::create("Couldn't make the picture", NotificationIcon::Error)->show();
        bool ok = copyToClipboard(img);
        img->release();
        Notification::create(ok ? "Copied the picture" : "Couldn't copy the picture", ok ? NotificationIcon::Success : NotificationIcon::Error)->show();
    }

    void onSave(CCObject*) {
        auto img = renderCard(m_level);
        if (!img) return Notification::create("Couldn't make the picture", NotificationIcon::Error)->show();
        std::error_code ec;
        auto dir = picturesFolder();
        std::filesystem::create_directories(dir, ec);
        auto file = dir / fmt::format("{} {}.png", safeFileName(std::string(m_level->m_levelName)), m_level->m_levelID.value());
        bool ok = img->saveToFile(file.string().c_str(), false);
        img->release();
        if (!ok) return Notification::create("Couldn't save the picture", NotificationIcon::Error)->show();
        Notification::create("Saved to Pictures", NotificationIcon::Success)->show();
        ShellExecuteW(nullptr, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

public:
    static ShowcasePopup* create(GJGameLevel* level) {
        auto ret = new ShowcasePopup();
        if (ret->init(level)) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};

static CCMenuItemSpriteExtra* showcaseButton(CCObject* target, SEL_MenuHandler sel) {
    auto spr = CircleButtonSprite::createWithSprite("showcase.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::Medium);
    auto btn = CCMenuItemSpriteExtra::create(spr, target, sel);
    btn->setID("showcase-button"_spr);
    return btn;
}

// adds the button to a side menu if the page has one, otherwise to a menu of its own
static void placeButton(CCLayer* layer, CCMenuItemSpriteExtra* btn, std::initializer_list<char const*> menuIDs) {
    for (auto id : menuIDs) {
        if (auto menu = typeinfo_cast<CCMenu*>(layer->getChildByID(id))) {
            btn->setScale(.8f);
            btn->m_baseScale = .8f;
            menu->addChild(btn);
            menu->updateLayout();
            return;
        }
    }
    auto win = CCDirector::get()->getWinSize();
    auto menu = CCMenu::create();
    menu->setPosition({ 30.f, win.height / 2.f - 60.f });
    btn->setScale(.8f);
    btn->m_baseScale = .8f;
    menu->addChild(btn);
    layer->addChild(menu, 10);
}

class $modify(ShowcaseLevelInfo, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        placeButton(this, showcaseButton(this, menu_selector(ShowcaseLevelInfo::onDrumstickShowcase)), { "left-side-menu" });
        return true;
    }

    void onDrumstickShowcase(CCObject*) {
        if (auto popup = ShowcasePopup::create(m_level)) popup->show();
    }
};

class $modify(ShowcaseEditLevel, EditLevelLayer) {
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level)) return false;
        placeButton(this, showcaseButton(this, menu_selector(ShowcaseEditLevel::onDrumstickShowcase)), { "level-actions-menu" });
        return true;
    }

    void onDrumstickShowcase(CCObject*) {
        if (auto popup = ShowcasePopup::create(m_level)) popup->show();
    }
};
