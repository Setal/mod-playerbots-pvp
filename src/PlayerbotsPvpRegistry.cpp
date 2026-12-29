/*
 * This file is part of the mod-playerbots-pvp module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "PlayerbotsPvpRegistry.h"
#include "DKAiObjectContext.h"
#include "DruidAiObjectContext.h"
#include "HunterAiObjectContext.h"
#include "Log.h"
#include "MageAiObjectContext.h"
#include "PaladinAiObjectContext.h"
#include "PlayerbotsPvpBreak.h"
#include "PlayerbotsPvpCast.h"
#include "PlayerbotsPvpGuard.h"
#include "PlayerbotsPvpOpening.h"
#include "PlayerbotsPvpStrategy.h"
#include "PlayerbotsPvpTarget.h"
#include "PriestAiObjectContext.h"
#include "RogueAiObjectContext.h"
#include "ShamanAiObjectContext.h"
#include "WarlockAiObjectContext.h"
#include "WarriorAiObjectContext.h"
#include <array>

namespace PlayerbotsPvp
{
    namespace
    {
        // Built-in names the module overrides or relies on. Add a name here whenever a rule starts to use it.
        constexpr std::array<char const*, 1> REQUIRED_STRATEGIES = {"arena"};
        constexpr std::array<char const*, 1> REQUIRED_TRIGGERS = {"no possible targets"};
        constexpr std::array<char const*, 6> REQUIRED_ACTIONS = {
            "arena tactics", "drop target", "every man for himself", "melee", "use trinket", "will of the forsaken"};
        constexpr std::array<char const*, 4> REQUIRED_VALUES = {
            "current target", "prioritized targets", "rti", "spell id"};

        class PvpStrategyContext : public NamedObjectContext<Strategy>
        {
        public:
            PvpStrategyContext()
            {
                creators["arena"] = [](PlayerbotAI* botAI) -> Strategy* { return new PvpArenaStrategy(botAI); };
            }
        };

        class PvpTriggerContext : public NamedObjectContext<Trigger>
        {
        public:
            PvpTriggerContext()
            {
                creators["pvp match sample"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpMatchSampleTrigger(botAI); };
                creators["pvp target controlled"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpTargetControlledTrigger(botAI); };
                creators["pvp break control"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpBreakControlTrigger(botAI); };
                creators["pvp block control"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpBlockControlTrigger(botAI); };
                creators["pvp cast control"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpCastControlTrigger(botAI); };
                creators["pvp wrong target"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpWrongTargetTrigger(botAI); };
                creators["pvp stuck in pipe"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpStuckInPipeTrigger(botAI); };
                creators["pvp stealth opening"] = [](PlayerbotAI* botAI) -> Trigger*
                { return new PvpStealthOpeningTrigger(botAI); };
            }
        };

        class PvpActionContext : public NamedObjectContext<Action>
        {
        public:
            PvpActionContext()
            {
                creators["pvp break control"] = [](PlayerbotAI* botAI) -> Action*
                { return new PvpBreakControlAction(botAI); };
                creators["pvp block control"] = [](PlayerbotAI* botAI) -> Action*
                { return new PvpBlockControlAction(botAI); };
                creators["pvp cast control"] = [](PlayerbotAI* botAI) -> Action*
                { return new PvpCastControlAction(botAI); };
                creators["pvp attack planned target"] = [](PlayerbotAI* botAI) -> Action*
                { return new PvpAttackPlannedTargetAction(botAI); };
                creators["pvp leave pipe"] = [](PlayerbotAI* botAI) -> Action*
                { return new PvpLeavePipeAction(botAI); };
                creators["pvp stealth opening"] = [](PlayerbotAI* botAI) -> Action*
                { return new PvpStealthOpeningAction(botAI); };
                creators["use trinket"] = [](PlayerbotAI* botAI) -> Action* { return new PvpUseTrinketAction(botAI); };
            }
        };

        template <class Registry, class Names>
        uint32 CountMissing(Registry const& registry, Names const& names, char const* kind, char const* className)
        {
            uint32 missing = 0;
            for (char const* name : names)
            {
                if (registry.creators.contains(name))
                    continue;

                ++missing;
                LOG_ERROR("server.loading", "mod-playerbots-pvp: {} \"{}\" no longer exists for {} bots.", kind, name,
                          className);
            }

            return missing;
        }

        // Returns the number of missing built-in names.
        template <class ClassContext>
        uint32 RegisterForClass(char const* className)
        {
            // Check first: afterwards our own names would hide missing ones.
            uint32 const missing =
                CountMissing(ClassContext::sharedStrategyContexts, REQUIRED_STRATEGIES, "strategy", className) +
                CountMissing(ClassContext::sharedTriggerContexts, REQUIRED_TRIGGERS, "trigger", className) +
                CountMissing(ClassContext::sharedActionContexts, REQUIRED_ACTIONS, "action", className) +
                CountMissing(ClassContext::sharedValueContexts, REQUIRED_VALUES, "value", className);

            // The registries take ownership. The last registration of a name wins.
            ClassContext::sharedStrategyContexts.Add(new PvpStrategyContext());
            ClassContext::sharedTriggerContexts.Add(new PvpTriggerContext());
            ClassContext::sharedActionContexts.Add(new PvpActionContext());
            return missing;
        }
    }

    void RegisterOverrides()
    {
        if (PriestAiObjectContext::sharedStrategyContexts.creators.empty())
        {
            LOG_WARN("server.loading",
                     "mod-playerbots-pvp: mod-playerbots has no AI registries (is it disabled?), nothing registered.");
            return;
        }

        uint32 missing = 0;
        missing += RegisterForClass<WarriorAiObjectContext>("Warrior");
        missing += RegisterForClass<PaladinAiObjectContext>("Paladin");
        missing += RegisterForClass<HunterAiObjectContext>("Hunter");
        missing += RegisterForClass<RogueAiObjectContext>("Rogue");
        missing += RegisterForClass<PriestAiObjectContext>("Priest");
        missing += RegisterForClass<DKAiObjectContext>("Death Knight");
        missing += RegisterForClass<ShamanAiObjectContext>("Shaman");
        missing += RegisterForClass<MageAiObjectContext>("Mage");
        missing += RegisterForClass<WarlockAiObjectContext>("Warlock");
        missing += RegisterForClass<DruidAiObjectContext>("Druid");

        if (missing)
            LOG_ERROR("server.loading",
                      "mod-playerbots-pvp: {} built-in names are missing. mod-playerbots has probably renamed them, "
                      "so parts of this module will not work.",
                      missing);
        else
            LOG_INFO("server.loading", "mod-playerbots-pvp: arena overrides registered for all 10 classes.");
    }
}
