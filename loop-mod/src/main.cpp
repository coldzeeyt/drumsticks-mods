#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/Keyboard.hpp>

using namespace geode::prelude;

class $modify(LoopPlayLayer, PlayLayer) {
    struct Fields {
        bool hasStart = false;
        bool active = false;
        bool resetQueued = false;
        float startX = 0.f;
        float endX = 0.f;
        int streak = 0;
        CCLabelBMFont* label = nullptr;
    };

    int target() {
        return (int)Mod::get()->getSettingValue<int64_t>("clears-needed");
    }

    void updateLabel() {
        auto f = m_fields.self();
        if (!f->label) {
            f->label = CCLabelBMFont::create("", "goldFont.fnt");
            f->label->setScale(.55f);
            f->label->setID("loop-label"_spr);
            auto win = CCDirector::get()->getWinSize();
            f->label->setPosition({ win.width / 2.f, win.height - 48.f });
            this->addChild(f->label, 1000);
        }
        if (f->active) {
            f->label->setString(fmt::format("Loop {}/{}", f->streak, this->target()).c_str());
        }
        else if (f->hasStart) {
            f->label->setString("Loop start set, press ] at the end");
        }
        f->label->setVisible(f->active || f->hasStart);
    }

    void onLoopKey(enumKeyCodes key) {
        auto f = m_fields.self();
        if (key == KEY_OEM5) { // backslash: clear
            f->hasStart = f->active = false;
            f->streak = 0;
            this->updateLabel();
            Notification::create("Loop cleared", NotificationIcon::Info)->show();
            return;
        }
        if (!m_isPracticeMode) {
            Notification::create("Turn on practice mode to set a loop", NotificationIcon::Info)->show();
            return;
        }
        if (!m_player1 || m_player1->m_isDead) return;

        if (key == KEY_OEM4) { // [ : start here, as a practice checkpoint
            this->markCheckpoint();
            f->startX = m_player1->getPositionX();
            f->hasStart = true;
            f->active = false;
            f->streak = 0;
        }
        else if (key == KEY_OEM6) { // ] : end here
            if (!f->hasStart) {
                Notification::create("Press [ at the start of the section first", NotificationIcon::Info)->show();
                return;
            }
            float x = m_player1->getPositionX();
            if (x <= f->startX + 30.f) {
                Notification::create("The end has to be after the start", NotificationIcon::Info)->show();
                return;
            }
            f->endX = x;
            f->active = true;
            f->streak = 0;
            f->resetQueued = true;
            Loader::get()->queueInMainThread([self = Ref(this)] {
                if (PlayLayer::get() == self) self->resetLevel();
            });
        }
        this->updateLabel();
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f = m_fields.self();
        if (!f->active || f->resetQueued || !m_player1 || m_player1->m_isDead) return;
        if (m_player1->getPositionX() < f->endX) return;

        f->streak++;
        if (f->streak >= this->target()) {
            Notification::create(fmt::format("Cleared it {} times in a row", f->streak), NotificationIcon::Success)->show();
            f->streak = 0;
        }
        this->updateLabel();
        f->resetQueued = true;
        Loader::get()->queueInMainThread([self = Ref(this)] {
            if (PlayLayer::get() == self) self->resetLevel();
        });
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        auto f = m_fields.self();
        if (f->active && object != m_anticheatSpike && player && player->m_isDead && f->streak > 0) {
            f->streak = 0;
            this->updateLabel();
        }
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->resetQueued = false;
    }

    void togglePracticeMode(bool practice) {
        PlayLayer::togglePracticeMode(practice);
        if (!practice) {
            auto f = m_fields.self();
            f->hasStart = f->active = false;
            f->streak = 0;
            this->updateLabel();
        }
    }
};

$on_mod(Loaded) {
    KeyboardInputEvent().listen([](KeyboardInputData& data) {
        if (data.action != KeyboardInputData::Action::Press) return ListenerResult::Propagate;
        if (data.key != KEY_OEM4 && data.key != KEY_OEM6 && data.key != KEY_OEM5) return ListenerResult::Propagate;
        auto pl = PlayLayer::get();
        if (!pl || pl->m_isPaused) return ListenerResult::Propagate;
        static_cast<LoopPlayLayer*>(pl)->onLoopKey(data.key);
        return ListenerResult::Propagate;
    }).leak();
}
