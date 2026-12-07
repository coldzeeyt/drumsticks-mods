#include <Geode/Geode.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/utils/Keyboard.hpp>

#include <filesystem>

using namespace geode::prelude;

static asp::fs::Path soundsDir() {
    return Mod::get()->getConfigDir() / "sounds";
}

static int numberFor(enumKeyCodes key) {
    if (key >= KEY_One && key <= KEY_Nine) return key - KEY_One + 1;
    if (key >= KEY_NumPad1 && key <= KEY_NumPad9) return key - KEY_NumPad1 + 1;
    return 0;
}

static void playEmote(int n) {
    for (auto ext : { "mp3", "ogg", "wav" }) {
        auto path = soundsDir() / fmt::format("{}.{}", n, ext);
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::path(path.string()), ec)) {
            float volume = (float)Mod::get()->getSettingValue<double>("volume");
            FMODAudioEngine::sharedEngine()->playEffect(path.string(), 1.f, 0.f, volume);
            return;
        }
    }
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
