#pragma once

#include <ll/api/event/Listener.h>
#include <ll/api/mod/NativeMod.h>

#include "Config.h"
#include "lyrics/Lyrics.h"
#include "player/PlayerApi.h"

namespace ll::event::inline render {
class AfterUIRenderEvent;
}

namespace levi_music::ui {

class LyricsHud {
public:
    bool enable(std::shared_ptr<ll::mod::NativeMod> const& self, Config& config,
                player::PlayerApi& player, lyrics::Service& lyrics);
    void disable();

private:
    void onRender(ll::event::render::AfterUIRenderEvent& ev) noexcept;

    Config* mConfig = nullptr;
    player::PlayerApi* mPlayer = nullptr;
    lyrics::Service* mLyrics = nullptr;
    ll::event::ListenerPtr mRenderListener{};
};

} // namespace levi_music::ui
