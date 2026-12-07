#include <Geode/Geode.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/utils/Keyboard.hpp>

#include <filesystem>
#include <algorithm>
#include <cctype>

using namespace geode::prelude;

static asp::fs::Path soundsDir() {
    return Mod::get()->getConfigDir() / "sounds";
}

static int numberFor(enumKeyCodes key) {
    if (key >= KEY_One && key <= KEY_Nine) return key - KEY_One + 1;
    if (key >= KEY_NumPad1 && key <= KEY_NumPad9) return key - KEY_NumPad1 + 1;
    return 0;
}

// Finds the clip for a number: any audio file whose name starts with that number,
// so "1.mp3", "1 scream.mp3" and Windows' hidden "1.mp3.mp3" all work.
static std::optional<std::filesystem::path> findClip(int n) {
    std::error_code ec;
    std::filesystem::path dir(soundsDir().string());
    auto prefix = std::to_string(n);
    for (auto const& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        auto name = entry.path().filename().string();
        if (!name.starts_with(prefix)) continue;
        if (name.size() > prefix.size() && std::isdigit((unsigned char)name[prefix.size()])) continue;
        auto ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
        if (ext == ".mp3" || ext == ".ogg" || ext == ".wav") return entry.path();
    }
    return std::nullopt;
}

static void playEmote(int n) {
    auto clip = findClip(n);
    if (!clip) {
        Notification::create(fmt::format("No sound for {} yet. Add one in the pause menu's emote folder", n),
            NotificationIcon::Info, 1.5f)->show();
        return;
    }
    log::info("playing emote {}: {}", n, clip->string());
    FMODAudioEngine::sharedEngine()->playEffect(clip->string());
}

$on_mod(Loaded) {
    (void)utils::file::createDirectoryAll(soundsDir());

    KeyboardInputEvent().listen([](KeyboardInputData& data) {
        if (data.action != KeyboardInputData::Action::Press) return ListenerResult::Propagate;
        int n = numberFor(data.key);
        if (n == 0) return ListenerResult::Propagate;
        if (Mod::get()->getSettingValue<bool>("levels-only") && !PlayLayer::get()) return ListenerResult::Propagate;
        playEmote(n);
        return ListenerResult::Propagate;
    }).leak();
}

// Pause menu button that opens the sounds folder, so clips are easy to add.
class $modify(EmotePauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto win = CCDirector::get()->getWinSize();

        auto menu = CCMenu::create();
        menu->setID("emote-menu"_spr);
        menu->setPosition({ win.width - 32.f, 76.f });
        this->addChild(menu, 10);

        auto spr = CircleButtonSprite::createWithSprite("emote.png"_spr, 1.f, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(EmotePauseLayer::onDrumstickEmoteFolder));
        btn->setID("emote-folder-button"_spr);
        menu->addChild(btn);
    }

    void onDrumstickEmoteFolder(CCObject*) {
        (void)utils::file::createDirectoryAll(soundsDir());
        utils::file::openFolder(soundsDir());
    }
};
