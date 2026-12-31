#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "thalassa/core/ecs/entity.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"

// SimEvent: "something visible just happened" notifications for the
// presentation layer (Unreal animations, VFX, sounds, floating damage
// numbers). Events are OUTPUT ONLY: the simulation never reads them, they
// are not part of snapshots/checksums, and a replay regenerates exactly the
// same events because they come from the same deterministic systems. So
// presentation can never influence gameplay.
//
// Collection is OFF by default (headless servers and tests pay nothing); a
// presentation host turns it on with SimWorld::set_events_enabled(true) and
// drains it every frame with SimWorld::drain_events(). Several ticks may run
// between two frames; events from all of them arrive in order, each stamped
// with the tick it happened on.

namespace thalassa::sim {

struct SimEvent {
    enum class Type : std::uint8_t {
        AttackStarted,       // windup began: play the attack animation. source=attacker, target=locked target,
                             //   value=windup seconds (release moment), value2=attack_cooldown seconds (whole swing)
        AttackCancelled,     // windup interrupted (target died / left range / went into the fog). source=attacker
        MeleeHit,            // melee release: damage applied this tick. source=attacker, target, value=damage
        ProjectileLaunched,  // ranged release: source=attacker, target, projectile=new entity, value=damage
        ProjectileHit,       // projectile reached an enemy. target, projectile, value=damage
        UnitDied,            // target=entity that is about to be removed (position = where it died);
                             //   source=who landed the killing blow (invalid if nobody), value=1 if it was a deny
        BuildingPlaced,      // a PlaceBuilding was accepted. target=new entity, position=center, value=Obstacle::kind
        BuildingRejected,    // a PlaceBuilding was refused. position=requested center, value=PlacementResult code
        AbilityCast,         // a cast happened (cost paid, effects applied; a leap takes off). source=caster,
                             //   target (if any), position=aim point (a leap: where it will land), value=ability id
        GoldEarned,          // gold paid out. position=where the victim died, value=amount, value2=player id;
                             //   source=the killer (invalid for a team share), target=invalid
        AbilityLearned,      // source=hero, value=ability id, value2=its new level
        XpGained,            // target=hero, value=amount (after sharing)
        LevelUp,             // target=hero, value=new level
        AbilityFailed,       // a cast was refused or interrupted. source=caster, value=CastResult code, value2=slot
        ItemBought,          // source=hero, value=item id, value2=slot it went to (items.hpp)
        ItemSold,            // source=hero, value=item id, value2=gold paid back
        ItemUsed,            // source=hero, target (unit-target items), position=aim center, value=item id, value2=slot
        ItemFailed,          // an item command was refused. source=hero, value=ItemResult code,
                             //   value2=item id (purchase) or slot (sell / move / use)
        CastStarted,         // a cast point began: play the cast animation so its impact lands value2 seconds from now.
                             //   source=caster, target (unit-target), position=aim point, value=ability id,
                             //   value2=cast point seconds; AbilityCast follows at the impact (or AbilityFailed)
        AbilityImpact,       // a delayed effect landed (a leap's landing). source=caster, position, value=ability id
        TreeCut,             // a tree was cut (trees.hpp). target=the tree, position=where it stood
        TreeRegrown,         // a cut tree grew back. target=the tree, position
        MatchEnded,          // a team's ancient fell (buildings.hpp). value=winner team (-1: none), value2=loser team
        HeroDied,            // a hero left the map until it respawns (respawn.hpp; after its UnitDied). target=hero,
                             //   source=its last attacker (credited killer; invalid if none), position=where it died,
                             //   value=seconds until it respawns, value2=1 if it was a deny
        HeroRespawned,       // a dead hero came back. target=hero, position=where it stands now (its home)
        // Kill streaks (kill_streaks.hpp; Dota's announcer), in this order for one kill, after its UnitDied:
        FirstBlood,          // the match's first hero kill by an enemy player. source=killer, target=hero, position
        HeroKilled,          // an enemy player's last hit on a hero. source=killer, target=hero, position,
                             //   value=the killer player's kill streak (counting this kill), value2=its multi-kill
                             //   count (1 = a single kill, 2 = a double kill ...)
        StreakEnded,         // a hero on a kill streak died (any death: heroes, creeps, towers, denies). source=killer,
                             //   target=hero, position, value=the streak that ended
        // Couriers (courier.hpp):
        ItemsDelivered,      // a courier handed items to its hero. source=courier, target=hero, position=the hero,
                             //   value=items handed over (0: the hero had no room)
        CourierFailed,       // a courier order was refused. source=courier, value=CourierResult code, value2=the order
        CourierDied,         // a courier left the map until it respawns (after its UnitDied). target=courier,
                             //   source=its credited killer (invalid if none), position=where it died,
                             //   value=seconds until it respawns
        CourierRespawned,    // a dead courier came back. target=courier, position=its home
        // Item orders (item_orders.hpp):
        ItemDropped,         // source=hero, target=the item on the ground, position=where, value=item id
        ItemGiven,           // source=hero, target=the receiver (a hero / courier), position=the hero, value=item id
        ItemPickedUp,        // source=hero, position=where the item lay, value=item id, value2=the slot it went to
        // The Rts rule set (rts/rts.hpp, docs/rts.md).
        ResourcesDelivered,     // a worker delivered its load. source=worker, target=drop-off, position=the worker,
                                // value=amount, value2=resource kind
        ResourceDepleted,       // a resource field ran out and is gone. target=the field, position
        UnitTrained,            // a building finished a unit. source=building, target=the new unit, position=where it
                                // stands, value=UnitDef id
        ConstructionStarted,    // a worker started a building. source=worker, target=building, position, value=UnitDef id
        ConstructionCompleted,  // a building was finished. target=building, position, value=UnitDef id
        ConstructionCancelled,  // a building under construction was cancelled (it is gone). target, position, value=UnitDef
        RtsOrderFailed,         // an Rts command was refused or its order failed. source=unit / building, position,
                                // value=rts::RtsResult code, value2=the UnitDef id or queue slot it was about
        AttackMissed,           // an attack missed (an uphill miss, systems/combat.hpp): no damage. source=attacker,
                                // target, projectile (a ranged miss: the shot that arrived; it also sends ProjectileHit
                                // with value 0), position=the target
        // Spellbooks (spellbook.hpp, docs/arcanist_abilities.md):
        LoadoutChanged,         // a spellbook hero's slots took a new loadout. source=hero, value=the packed loadout
        LoadoutQueued,          // a loadout chosen away from the base waits for it. source=hero, value=packed loadout
        LoadoutFailed,          // a loadout was refused. source=hero, value=LoadoutResult code, value2=packed loadout
        // Runes (runes.hpp, docs/runes.md):
        RuneSpawned,            // target=the rune, position, value=RuneDef id
        RuneTaken,              // source=the hero, position=where the rune lay, value=RuneDef id, value2=gold each
                                // player of its team got (a GoldEarned per player follows)
        // Buyback (respawn.hpp, docs/respawn.md):
        HeroBoughtBack,         // a dead hero paid to come back now (its HeroRespawned comes first). target=hero,
                                // position=its home, value=gold paid
        BuybackFailed,          // a buyback was refused. source=hero, value=BuybackResult code, value2=its cost
    };

    Type type = Type::AttackStarted;
    std::uint64_t tick = 0;
    core::ecs::Entity source{};
    core::ecs::Entity target{};
    core::ecs::Entity projectile{};
    core::math::Vec3 position{0.0, 0.0, 0.0};  // where it happened (attacker / impact / death)
    core::Scalar value = 0.0;
    core::Scalar value2 = 0.0;  // AttackStarted only: total attack time (cooldown), see above
};

class EventBuffer {
public:
    void set_enabled(bool enabled) noexcept { enabled_ = enabled; }
    [[nodiscard]] bool enabled() const noexcept { return enabled_; }

    void set_current_tick(std::uint64_t tick) noexcept { tick_ = tick; }

    void emit(SimEvent event) {
        if (!enabled_) return;
        if (events_.size() >= kMaxBuffered) { ++dropped_; return; }  // nobody is draining
        event.tick = tick_;
        events_.push_back(event);
    }

    // Returns everything collected since the last drain and empties the buffer.
    [[nodiscard]] std::vector<SimEvent> drain() { return std::exchange(events_, {}); }
    void clear() noexcept { events_.clear(); }

    [[nodiscard]] std::size_t size() const noexcept { return events_.size(); }
    [[nodiscard]] std::uint64_t dropped() const noexcept { return dropped_; }

    static constexpr std::size_t kMaxBuffered = 1u << 16;

private:
    bool enabled_ = false;
    std::uint64_t tick_ = 0;
    std::uint64_t dropped_ = 0;
    std::vector<SimEvent> events_;
};

// For systems whose events are optional: does nothing without a buffer.
inline void emit(EventBuffer* events, const SimEvent& event) {
    if (events != nullptr) events->emit(event);
}
inline void emit(EventBuffer* events, SimEvent::Type type, core::ecs::Entity source, core::ecs::Entity target,
                 const core::math::Vec3& position, core::Scalar value = 0.0, core::Scalar value2 = 0.0) {
    emit(events, SimEvent{type, 0, source, target, core::ecs::Entity{}, position, value, value2});
}

}  // namespace thalassa::sim
