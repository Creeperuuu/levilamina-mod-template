#include "mod/TikTokChatMod.h"
#include <ll/api/Config.h>
#include <ll/api/event/EventBus.h>
#include <ll/api/event/render/UIRenderEvent.h>
#include <ll/api/mod/RegisterHelper.h>
#include <ll/api/service/TargetedBedrock.h>
#include <mc/client/game/ClientInstance.h>
#include <mc/client/gui/GuiData.h>
#include <algorithm>

namespace levi_tiktok {
TikTokChatMod& TikTokChatMod::getInstance(){static TikTokChatMod i;return i;}
TikTokChatMod::TikTokChatMod():mSelf(*ll::mod::NativeMod::current()){}
void TikTokChatMod::saveConfig(){auto p=getSelf().getConfigDir()/"config.json";if(!ll::config::saveConfig(mConfig,p))getSelf().getLogger().error("Failed to save config");}
bool TikTokChatMod::load(){auto p=getSelf().getConfigDir()/"config.json";if(!ll::config::loadConfig(mConfig,p)){getSelf().getLogger().warn("Writing default config to {}",p.string());ll::config::saveConfig(mConfig,p);}std::replace(mConfig.username.begin(),mConfig.username.end(),'@',' ');mConfig.username.erase(std::remove(mConfig.username.begin(),mConfig.username.end(),' '),mConfig.username.end());return true;}
bool TikTokChatMod::enable(){
    auto& bus=ll::event::EventBus::getInstance();
    mRenderListener=bus.emplaceListener<ll::event::render::AfterUIRenderEvent>([this](auto& ev){onRender(ev);},ll::event::EventPriority::Low,ll::mod::NativeMod::current());
    if(mConfig.autoConnect&&!mConfig.username.empty()){
        mClient=std::make_unique<TikTokClient>([this](std::string line){std::lock_guard<std::mutex> l(mQueueMutex);if(mQueue.size()<200)mQueue.push_back(std::move(line));});
        mClient->start(mConfig.username);
        getSelf().getLogger().info("TikTok chat connecting to @{}",mConfig.username);
    } else getSelf().getLogger().info("Set username in config.json and restart to connect to TikTok LIVE.");
    return true;
}
void TikTokChatMod::onRender(ll::event::render::AfterUIRenderEvent&){
    auto ref=ll::service::getClientInstance();if(!ref.has_value())return;
    std::deque<std::string> lines;{std::lock_guard<std::mutex> l(mQueueMutex);lines.swap(mQueue);}
    auto gui=ref.value().getGuiData();
    for(auto const& line:lines)gui->displayClientMessage(line,std::nullopt,false);
}
bool TikTokChatMod::disable(){
    if(mClient){mClient->stop();mClient.reset();}
    if(mRenderListener){ll::event::EventBus::getInstance().removeListener(mRenderListener);mRenderListener.reset();}
    std::lock_guard<std::mutex> l(mQueueMutex);mQueue.clear();return true;
}
}
LL_REGISTER_MOD(levi_tiktok::TikTokChatMod,levi_tiktok::TikTokChatMod::getInstance());
