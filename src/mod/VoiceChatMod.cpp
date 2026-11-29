#include "mod/VoiceChatMod.h"

#include "ll/api/mod/RegisterHelper.h"

namespace levi_voicechat {

VoiceChatMod& VoiceChatMod::getInstance() {
    static VoiceChatMod instance;
    return instance;
}

bool VoiceChatMod::load() {
    getSelf().getLogger().debug("Loading...");
    // Code for loading the mod goes here.
    return true;
}

bool VoiceChatMod::enable() {
    getSelf().getLogger().debug("Enabling...");
    // Code for enabling the mod goes here.
    return true;
}

bool VoiceChatMod::disable() {
    getSelf().getLogger().debug("Disabling...");
    // Code for disabling the mod goes here.
    return true;
}

} // namespace levi_voicechat

LL_REGISTER_MOD(levi_voicechat::VoiceChatMod, levi_voicechat::VoiceChatMod::getInstance());
