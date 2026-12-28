/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_PVP_REGISTRY_H
#define MOD_PLAYERBOTS_PVP_REGISTRY_H

namespace PlayerbotsPvp
{
    // Adds the module's strategies, triggers and actions to the AI registries of all 10 classes. Call it once, after
    // mod-playerbots has built them and before any bot logs in: map threads read them without a lock.
    void RegisterOverrides();
}

#endif  // MOD_PLAYERBOTS_PVP_REGISTRY_H
