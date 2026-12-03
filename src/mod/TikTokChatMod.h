#pragma once
#include <memory>
#include "Config.h"
#include "tiktok/TikTokClient.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <ll/api/event/Listener.h>
#include <ll/api/mod/NativeMod.h>

namespace ll::event::inline render { class AfterUIRenderEvent; }
namespace levi_tiktok {
class TikTokChatMod {
public:
    static TikTokChatMod& getInstance();
    TikTokChatMod();
    bool load();
    bool enable();
    bool disable();
    ll::mod::NativeMod& getSelf() const { return mSelf; }
private:
    void onRender(ll::event::render::AfterUIRenderEvent& ev);
    void saveConfig();
    ll::mod::NativeMod& mSelf;
    Config mConfig;
    std::unique_ptr<TikTokClient> mClient;
    ll::event::ListenerPtr mRenderListener{};
    std::mutex mQueueMutex;
    std::deque<std::string> mQueue;
};
}
