/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "ConfigValueCache.h"
#include "Log.h"
#include "ScriptMgr.h"

enum class PlayerbotsPvpConfig
{
    ENABLED,

    NUM_CONFIGS,
};

class PlayerbotsPvpConfigData : public ConfigValueCache<PlayerbotsPvpConfig>
{
public:
    PlayerbotsPvpConfigData() : ConfigValueCache(PlayerbotsPvpConfig::NUM_CONFIGS) { }

    void BuildConfigCache() override
    {
        SetConfigValue<bool>(PlayerbotsPvpConfig::ENABLED, "PlayerbotsPvp.Enable", true);
    }
};

static PlayerbotsPvpConfigData sPlayerbotsPvpConfig;

class PlayerbotsPvpWorldScript : public WorldScript
{
public:
    PlayerbotsPvpWorldScript() : WorldScript("PlayerbotsPvpWorldScript", {
        WORLDHOOK_ON_BEFORE_CONFIG_LOAD,
        WORLDHOOK_ON_STARTUP
    }) { }

    void OnBeforeConfigLoad(bool reload) override
    {
        sPlayerbotsPvpConfig.Initialize(reload);
    }

    // Runs after mod-playerbots has built its shared AI contexts (OnBeforeWorldInitialized) and before
    // random bots log in: the place to register strategy/action/trigger overrides (see docs/PLAN.md).
    void OnStartup() override
    {
        if (!sPlayerbotsPvpConfig.GetConfigValue<bool>(PlayerbotsPvpConfig::ENABLED))
        {
            LOG_INFO("server.loading", "mod-playerbots-pvp: disabled by config.");
            return;
        }

        LOG_INFO("server.loading", "mod-playerbots-pvp: loaded (no overrides registered yet).");
    }
};

void AddPlayerbotsPvpScripts()
{
    new PlayerbotsPvpWorldScript();
}
