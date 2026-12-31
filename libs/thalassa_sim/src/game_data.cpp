#include "thalassa/sim/game_data.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/footprint.hpp"

namespace thalassa::sim {

using core::Scalar;

namespace {

constexpr Scalar kMaxVisionRange = 1000.0;  // meters; keeps vision discs (vision.cpp) bounded

bool ok(Scalar v) { return std::isfinite(v); }
bool in_range(Scalar v, Scalar low, Scalar high) { return ok(v) && v >= low && v <= high; }

bool valid(const UnitDef& u) {
    if (u.id == 0 || u.name.size() > kMaxNameBytes) return false;
    if (u.kind > static_cast<std::uint32_t>(components::UnitKind::RtsUnit)) return false;
    if (!ok(u.max_health) || !ok(u.attack_damage) || !ok(u.attack_range) || !ok(u.attack_cooldown_seconds) ||
        !ok(u.armor) || !ok(u.magic_resist) || !ok(u.radius) || !ok(u.move_speed) || !ok(u.attack_windup_seconds) ||
        !ok(u.attack_backswing_seconds) ||
        !ok(u.projectile_speed)) {
        return false;
    }
    if (!(u.max_health > 0.0) || u.attack_damage < 0.0 || u.attack_range < 0.0 || u.attack_cooldown_seconds < 0.0 ||
        u.radius < 0.0 || u.move_speed < 0.0 || u.attack_windup_seconds < 0.0 || u.attack_backswing_seconds < 0.0 ||
        u.projectile_speed < 0.0) {
        return false;
    }
    if (u.attack_kind < kNoAttackProfile || u.attack_kind > components::AttackProfile::kRanged) return false;
    if (u.bounty_per_level < 0 || u.xp_bounty < 0 || !ok(u.health_per_level) || !ok(u.mana_per_level) ||
        !ok(u.damage_per_level) || !ok(u.armor_per_level) || u.health_per_level < 0.0 || u.mana_per_level < 0.0 ||
        u.damage_per_level < 0.0) {
        return false;
    }
    if (u.bounty_min < 0 || u.bounty_max < u.bounty_min || u.team_bounty < 0) return false;
    if (!ok(u.max_mana) || !ok(u.mana_regen_per_second) || u.max_mana < 0.0) return false;
    if (!ok(u.vision_day) || !ok(u.vision_night) || u.vision_day < 0.0 || u.vision_night < 0.0 ||
        u.vision_day > kMaxVisionRange || u.vision_night > kMaxVisionRange) {
        return false;
    }
    if (!ok(u.acquisition_range) || u.acquisition_range < 0.0 || u.acquisition_range > kMaxVisionRange) return false;
    if ((u.flags & ~kUnitFlagsAll) != 0) return false;
    if (!ok(u.footprint_half_x) || !ok(u.footprint_half_y) || u.footprint_half_x < 0.0 || u.footprint_half_y < 0.0 ||
        u.footprint_half_x > kMaxFootprintHalf || u.footprint_half_y > kMaxFootprintHalf) {
        return false;
    }
    // A footprint makes a building: it never moves, has no ground radius, and only a building can be an ancient.
    const bool building = u.footprint_half_x > 0.0;
    if (u.footprint_half_y > 0.0 && !building) return false;
    if (building && (u.kind != static_cast<std::uint32_t>(components::UnitKind::Building) || u.move_speed != 0.0 ||
                     u.radius != 0.0 || u.abilities[0] != 0 || u.abilities[1] != 0 || u.abilities[2] != 0 ||
                     u.abilities[3] != 0)) {
        return false;
    }
    if ((u.flags & kUnitFlagAncient) != 0 && !building) return false;
    if ((u.flags & kUnitFlagFountain) != 0 && (!building || (u.flags & kUnitFlagAncient) != 0)) return false;
    if ((u.flags & kUnitFlagHeroPool) != 0 && u.kind != static_cast<std::uint32_t>(components::UnitKind::Hero)) return false;
    // A flyer has no ground radius (it never collides or is routed) and is not a building.
    if ((u.flags & kUnitFlagFlying) != 0 && (building || u.radius != 0.0)) return false;
    // Rts fields: costs and times within a match's reach; a worker is a unit that walks, a drop-off a building.
    for (const std::int32_t cost : u.cost) {
        if (cost < 0 || cost > 1000000) return false;
    }
    if (!ok(u.build_seconds) || u.build_seconds < 0.0 || u.build_seconds > 3600.0) return false;
    if (u.supply_cost > 1000 || u.supply_provided > 10000) return false;
    if ((u.flags & kUnitFlagWorker) != 0 && (building || !(u.move_speed > 0.0))) return false;
    if ((u.flags & kUnitFlagDropOff) != 0 && !building) return false;
    // A spellbook belongs to a hero (its loadout is chosen with skill-levelled slots; spellbook.hpp).
    for (const std::uint32_t spell : u.spellbook) {
        if (spell != 0 && u.kind != static_cast<std::uint32_t>(components::UnitKind::Hero)) return false;
    }
    return true;
}

bool valid(const RtsRules& r) {
    for (std::uint32_t kind = 0; kind < components::kResourceKinds; ++kind) {
        if (r.start_resources[kind] < 0 || r.start_resources[kind] > 1000000) return false;
        if (r.gather_amount[kind] < 1 || r.gather_amount[kind] > 1000) return false;
    }
    return r.start_workers <= 50 && r.max_supply >= 1 && r.max_supply <= 10000 && in_range(r.gather_seconds, 0.05, 60.0) &&
           in_range(r.harvest_reach, 0.0, 50.0) && in_range(r.field_search_radius, 0.0, 1000.0) &&
           in_range(r.build_reach, 0.0, 50.0) && in_range(r.build_wait_seconds, 0.0, 60.0) &&
           in_range(r.construction_start_health, 0.01, 1.0) && r.cancel_refund_percent >= 0 &&
           r.cancel_refund_percent <= 100;
}

bool valid(const VisionRules& v) {
    if (!ok(v.cell_size) || !ok(v.day_seconds) || !ok(v.night_seconds) || !ok(v.default_day_range) ||
        !ok(v.default_night_range)) {
        return false;
    }
    // A cell of at least 5 cm keeps the grid of any nav map (4096 cells per side) within reason.
    return v.cell_size >= 0.05 && v.day_seconds >= 0.0 && v.night_seconds >= 0.0 && v.default_day_range >= 0.0 &&
           v.default_night_range >= 0.0 && v.default_day_range <= kMaxVisionRange &&
           v.default_night_range <= kMaxVisionRange;
}

bool valid(const AbilityDef& a) {
    if (a.id == 0 || a.name.size() > kMaxNameBytes) return false;
    if (a.target > static_cast<std::uint32_t>(AbilityTarget::Tree)) return false;
    if ((a.flags & ~kAbilityFlagsAll) != 0) return false;
    // A tree target only cuts the tree: no area, no leap (and it needs a reach).
    if (a.target == static_cast<std::uint32_t>(AbilityTarget::Tree) && (a.radius > 0.0 || !(a.cast_range > 0.0))) {
        return false;
    }
    // Clearing trees needs an area.
    if ((a.flags & kAbilityDestroysTrees) != 0 && !(a.radius > 0.0)) return false;
    if (a.affects > static_cast<std::uint32_t>(AbilityAffects::Any)) return false;
    if (a.damage_type > static_cast<std::uint32_t>(components::DamageType::Pure)) return false;
    if (!ok(a.mana_cost) || !ok(a.cooldown_seconds) || !ok(a.cast_range) || !ok(a.radius) || !ok(a.damage) ||
        !ok(a.heal) || !ok(a.modifier_seconds)) {
        return false;
    }
    if (!ok(a.cast_point_seconds) || a.cast_point_seconds < 0.0 || a.cast_point_seconds > 10.0 || !ok(a.leap_speed) ||
        a.leap_speed < 0.0 || a.leap_speed > 1000.0) {
        return false;
    }
    if (a.modifier_stacks < 1 || a.modifier_stacks > 100 || a.modifier_stacks_per_level > 100) return false;
    // A leap needs a point to land on.
    if (a.leap_speed > 0.0 && (a.target != static_cast<std::uint32_t>(AbilityTarget::Point) || !(a.cast_range > 0.0))) {
        return false;
    }
    if (a.max_level < 1 || a.max_level > 10 || a.unlock_level < 1 || a.level_step > 100 || a.unlock_level > 100) return false;
    if (!ok(a.mana_per_level) || !ok(a.cooldown_reduction_per_level) || !ok(a.damage_per_level) ||
        !ok(a.heal_per_level) || !ok(a.modifier_seconds_per_level) || a.mana_per_level < 0.0 ||
        a.cooldown_reduction_per_level < 0.0 || a.damage_per_level < 0.0 || a.heal_per_level < 0.0 ||
        a.modifier_seconds_per_level < 0.0) {
        return false;
    }
    return a.mana_cost >= 0.0 && a.cooldown_seconds >= 0.0 && a.cast_range >= 0.0 && a.radius >= 0.0 &&
           a.damage >= 0.0 && a.heal >= 0.0 && a.modifier_seconds >= 0.0;
}

bool valid(const ItemDef& i) {
    if (i.id == 0 || i.name.size() > kMaxNameBytes) return false;
    if (i.cost < 0 || i.cost > 1000000 || i.charges > 1000) return false;
    if (i.shops == 0 || (i.shops & ~kShopAll) != 0) return false;
    const Scalar values[] = {i.bonus_damage, i.bonus_armor, i.bonus_magic_resist, i.bonus_health, i.bonus_mana,
                             i.health_regen, i.mana_regen,  i.move_speed_pct,     i.attack_speed_pct};
    for (const Scalar v : values) {
        if (!ok(v)) return false;
    }
    // Max health / mana and regeneration only grow: an item never takes a unit's last hit point away.
    return i.bonus_health >= 0.0 && i.bonus_mana >= 0.0 && i.health_regen >= 0.0 && i.mana_regen >= 0.0;
}

bool valid(const CampDef& c) {
    if (c.id == 0 || c.name.size() > kMaxNameBytes) return false;
    for (const std::uint32_t unit : c.units) {
        if (unit != 0) return true;
    }
    return false;  // an empty camp
}

bool valid(const WaveDef& w) {
    if (w.id == 0 || w.name.size() > kMaxNameBytes) return false;
    for (const std::uint32_t unit : w.units) {
        if (unit != 0) return true;
    }
    return false;  // an empty wave
}

bool valid(const RuneDef& r) {
    if (r.id == 0 || r.name.size() > kMaxNameBytes) return false;
    if (!ok(r.modifier_seconds) || !ok(r.heal) || !ok(r.mana) || !ok(r.team_gold_per_minute)) return false;
    if (r.modifier_seconds < 0.0 || r.heal < 0.0 || r.mana < 0.0 || r.team_gold < 0 || r.team_gold > 100000 ||
        r.team_gold_per_minute < 0.0 || r.team_gold_per_minute > 1000.0) {
        return false;
    }
    return r.modifier != 0 || r.heal > 0.0 || r.mana > 0.0 || r.team_gold > 0;  // it gives something
}

bool valid(const RuneSpawnDef& s) {
    if (s.id == 0 || s.name.size() > kMaxNameBytes || s.spot_kind == 0 || s.spot_kind > kRuneSpotKinds) return false;
    // Within a match's length, not more often than a second.
    if (!in_range(s.first_seconds, 0.0, 1.0e6) || !in_range(s.interval_seconds, 1.0, 1.0e6) ||
        !in_range(s.last_seconds, 0.0, 1.0e6) || (s.last_seconds > 0.0 && s.last_seconds < s.first_seconds)) {
        return false;
    }
    for (const std::uint32_t rune : s.runes) {
        if (rune != 0) return true;
    }
    return false;  // no runes
}

bool valid(const ModifierDef& d) {
    if (d.id == 0 || d.name.size() > kMaxNameBytes || d.max_stacks < 1 || d.max_stacks > 1000) return false;
    if (static_cast<std::uint8_t>(d.stacking) > static_cast<std::uint8_t>(Stacking::Independent)) return false;
    if (static_cast<std::uint8_t>(d.dispel) > static_cast<std::uint8_t>(DispelLevel::Strong)) return false;
    if (static_cast<std::uint32_t>(d.pulse_type) > static_cast<std::uint32_t>(components::DamageType::Pure)) return false;
    if ((d.state_flags & ~(kStateStunned | kStateRooted | kStateSilenced | kStateDisarmed)) != 0) return false;
    if (!ok(d.duration_seconds) || !ok(d.armor_add) || !ok(d.magic_resist_add) || !ok(d.attack_damage_add) ||
        !ok(d.move_speed_pct) || !ok(d.attack_speed_pct) || !ok(d.pulse_interval_seconds) || !ok(d.pulse_damage)) {
        return false;
    }
    if (d.duration_seconds < 0.0 || d.pulse_interval_seconds < 0.0 || d.pulse_damage < 0.0) return false;
    if (!ok(d.attack_damage_pct) || !ok(d.mana_cost_pct) || !ok(d.cooldown_pct) || !ok(d.health_regen_pct) ||
        !ok(d.mana_regen_pct) || d.health_regen_pct < 0.0 || d.mana_regen_pct < 0.0) {
        return false;
    }
    return true;
}

// A spellbook (UnitDef::spellbook, spellbook.hpp): known, distinct spells; the starting loadout is four different spells
// of the book; every spell of the book fits at least one slot. No book: nothing to check.
bool valid_spellbook(const UnitDef& u, const GameData& data) {
    const auto* const book_end = std::end(u.spellbook);
    bool any = false;
    for (const auto* spell = std::begin(u.spellbook); spell != book_end; ++spell) {
        if (*spell == 0) continue;
        any = true;
        if (data.ability(*spell) == nullptr || std::find(spell + 1, book_end, *spell) != book_end) return false;
    }
    if (!any) return true;
    for (std::uint32_t slot = 0; slot < components::kMaxAbilitySlots; ++slot) {
        const std::uint32_t start = u.abilities[slot];
        if (start == 0 || std::find(std::begin(u.spellbook), book_end, start) == book_end) return false;
        for (std::uint32_t other = slot + 1; other < components::kMaxAbilitySlots; ++other) {
            if (u.abilities[other] == start) return false;
        }
    }
    for (const std::uint32_t spell : u.spellbook) {
        const AbilityDef* def = spell != 0 ? data.ability(spell) : nullptr;  // known: checked above
        if (def == nullptr) continue;
        const bool fits = std::any_of(std::begin(u.abilities), std::end(u.abilities), [&](std::uint32_t start) {
            const AbilityDef* slot_start = data.ability(start);
            return slot_start != nullptr && same_level_rules(*def, *slot_start);
        });
        if (!fits) return false;
    }
    return true;
}

bool valid(const EconomyRules& economy) {
    if (economy.start_gold < 0 || economy.income_gold < 0 || !std::isfinite(economy.income_interval_seconds) ||
        !(economy.income_interval_seconds > 0.0)) {
        return false;
    }
    if (!std::isfinite(economy.backpack_swap_seconds) || economy.backpack_swap_seconds < 0.0 ||
        !std::isfinite(economy.full_refund_seconds) || economy.full_refund_seconds < 0.0 || economy.sell_percent < 0 ||
        economy.sell_percent > 100) {
        return false;
    }
    if (!std::isfinite(economy.tree_regrow_seconds) || economy.tree_regrow_seconds < 0.0 ||
        economy.tree_regrow_seconds > 1.0e6) {
        return false;
    }
    // Neutral rules: radii within a map's size, times within a match's length; respawns not more often than a second.
    if (!in_range(economy.neutral_leash_radius, 0.0, 1.0e4) || !in_range(economy.neutral_camp_radius, 0.0, 1.0e4) ||
        !in_range(economy.neutral_first_spawn_seconds, 0.0, 1.0e6) ||
        !in_range(economy.neutral_respawn_seconds, 1.0, 1.0e6)) {
        return false;
    }
    // Lane creep rules: radii within a map's size, times up to a minute (the give-up time at least a tick's worth).
    if (!in_range(economy.lane_creep_aggro_radius, 0.0, 1.0e4) || !in_range(economy.lane_creep_aggro_seconds, 0.0, 60.0) ||
        !in_range(economy.lane_creep_give_up_seconds, 0.1, 60.0) || !in_range(economy.lane_creep_leash_radius, 0.0, 1.0e4)) {
        return false;
    }
    // Lane waves: within a match's length, not more often than a second; the reach within a map's size.
    if (!in_range(economy.lane_first_wave_seconds, 0.0, 1.0e6) || !in_range(economy.lane_wave_interval_seconds, 1.0, 1.0e6) ||
        !in_range(economy.lane_waypoint_reach, 0.0, 1.0e4)) {
        return false;
    }
    if (economy.level_xp.size() > 100 || !std::isfinite(economy.xp_share_radius) || !(economy.xp_share_radius > 0.0) ||
        !std::isfinite(economy.hero_xp_victim_factor) || economy.hero_xp_victim_factor < 0.0) {
        return false;
    }
    // Multi-kill window: at least a tick's worth, at most a minute.
    if (!in_range(economy.multi_kill_window_seconds, 0.1, 60.0)) return false;
    if (!in_range(economy.attack_range_buffer, 0.0, 20.0)) return false;
    if (!in_range(economy.uphill_miss_chance, 0.0, 1.0)) return false;
    // Couriers: a respawn within an hour, a reach within a map's size (checked against the unit below).
    if (!in_range(economy.courier_respawn_seconds, 0.0, 3600.0) || !in_range(economy.courier_reach, 0.1, 1.0e3)) {
        return false;
    }
    if (!in_range(economy.item_reach, 0.1, 50.0)) return false;
    if (!in_range(economy.fountain_radius, 0.0, 100.0) || !in_range(economy.fountain_health_regen_pct, 0.0, 1.0) ||
        !in_range(economy.fountain_mana_regen_pct, 0.0, 1.0)) {
        return false;
    }
    if (economy.buyback_base_cost < 0 || economy.buyback_base_cost > 1'000'000 || economy.buyback_net_worth_divisor < 1 ||
        !in_range(economy.buyback_cooldown_seconds, 0.0, 3600.0)) {
        return false;
    }
    // Respawn times: 1-100 levels' worth, each within an hour.
    if (economy.respawn_seconds.empty() || economy.respawn_seconds.size() > 100) return false;
    for (const Scalar seconds : economy.respawn_seconds) {
        if (!in_range(seconds, 0.0, 3600.0)) return false;
    }
    std::int32_t previous = 0;
    for (const std::int32_t xp : economy.level_xp) {  // strictly increasing, positive
        if (xp <= previous) return false;
        previous = xp;
    }
    return true;
}

// What one row says about others: every id it names exists and is of the right kind.
bool valid_references(const GameData& data) {
    // Cross references: every slot names a known ability, every ability's modifier exists.
    for (const auto& [id, u] : data.units()) {
        for (const std::uint32_t slot : u.abilities) {
            if (slot != 0 && !data.abilities().contains(slot)) return false;
        }
        if (!valid_spellbook(u, data)) return false;
    }
    for (const auto& [id, a] : data.abilities()) {
        const ModifierDef* modifier = a.modifier != 0 ? data.modifiers().find(a.modifier) : nullptr;
        if (a.modifier != 0 && modifier == nullptr) return false;
        // More than one stack only makes sense for a modifier that stacks.
        if ((a.modifier_stacks > 1 || a.modifier_stacks_per_level > 0) &&
            (modifier == nullptr || modifier->stacking != Stacking::Stack)) {
            return false;
        }
    }
    for (const auto& [id, i] : data.items()) {
        if (i.ability == 0) continue;
        const AbilityDef* active = data.ability(i.ability);
        // Item actives are instant (use_item has no cast point or leap).
        if (active == nullptr || active->cast_point_seconds > 0.0 || active->leap_speed > 0.0) return false;
    }
    // A camp spawns neutral creeps only, a wave lane creeps only.
    const auto only_spawns = [&data](const auto& unit_ids, components::UnitKind kind) {
        return std::all_of(std::begin(unit_ids), std::end(unit_ids), [&](std::uint32_t id) {
            const UnitDef* def = id != 0 ? data.unit(id) : nullptr;
            return id == 0 || (def != nullptr && def->kind == static_cast<std::uint32_t>(kind));
        });
    };
    for (const auto& [id, c] : data.camps()) {
        if (!only_spawns(c.units, components::UnitKind::NeutralCreep)) return false;
    }
    for (const auto& [id, w] : data.waves()) {
        if (!only_spawns(w.units, components::UnitKind::LaneCreep)) return false;
    }
    // Runes give known modifiers, the schedule spawns known runes.
    for (const auto& [id, rune] : data.runes()) {
        if (rune.modifier != 0 && data.modifiers().find(rune.modifier) == nullptr) return false;
    }
    for (const auto& [id, spawn] : data.rune_spawns()) {
        for (const std::uint32_t rune : spawn.runes) {
            if (rune != 0 && !data.runes().contains(rune)) return false;
        }
    }
    // Rts: a building trains units that are no buildings, a worker builds buildings, nothing else makes anything.
    const auto is_building = [](const UnitDef& def) { return def.footprint_half_x > 0.0; };
    for (const auto& [id, u] : data.units()) {
        for (const std::uint32_t made : u.produces) {
            if (made == 0) continue;
            const UnitDef* def = data.unit(made);
            if (def == nullptr) return false;
            if (is_building(u) ? is_building(*def) : ((u.flags & kUnitFlagWorker) == 0 || !is_building(*def))) {
                return false;
            }
        }
    }
    // The start of an Rts match: a drop-off building and workers.
    if (data.rts().start_building != 0) {
        const UnitDef* building = data.unit(data.rts().start_building);
        if (building == nullptr || (building->flags & kUnitFlagDropOff) == 0) return false;
    }
    if (data.rts().start_worker != 0) {
        const UnitDef* worker = data.unit(data.rts().start_worker);
        if (worker == nullptr || (worker->flags & kUnitFlagWorker) == 0) return false;
    }
    // The courier every player gets is a Courier unit that can move.
    if (data.economy().courier_unit != 0) {
        const UnitDef* courier = data.unit(data.economy().courier_unit);
        if (courier == nullptr || courier->kind != static_cast<std::uint32_t>(components::UnitKind::Courier) ||
            !(courier->move_speed > 0.0)) {
            return false;
        }
    }
    return true;
}

// The rows by id; false on a bad row or a repeated id.
template <typename Row>
bool index_rows(std::vector<Row>& rows, std::map<std::uint32_t, Row>& by_id) {
    for (Row& row : rows) {
        const std::uint32_t id = row.id;
        if (!valid(row) || !by_id.emplace(id, std::move(row)).second) return false;
    }
    return true;
}

template <typename Row>
std::vector<Row> rows_of(const std::map<std::uint32_t, Row>& by_id) {
    std::vector<Row> rows;
    rows.reserve(by_id.size());
    for (const auto& [id, row] : by_id) rows.push_back(row);
    return rows;
}

}  // namespace

std::shared_ptr<const GameData> GameData::create(GameDataTables tables) {
    if (!valid(tables.vision) || !valid_rule_set(static_cast<std::uint32_t>(tables.rule_set)) || !valid(tables.rts) ||
        !valid(tables.economy)) {
        return nullptr;
    }
    for (const auto& [id, modifier] : tables.modifiers.all()) {
        if (!valid(modifier)) return nullptr;
    }
    auto data = std::shared_ptr<GameData>(new GameData());
    if (!index_rows(tables.units, data->units_) || !index_rows(tables.abilities, data->abilities_) ||
        !index_rows(tables.items, data->items_) || !index_rows(tables.camps, data->camps_) ||
        !index_rows(tables.waves, data->waves_) || !index_rows(tables.runes, data->runes_) ||
        !index_rows(tables.rune_spawns, data->rune_spawns_)) {
        return nullptr;
    }
    data->modifiers_ = std::move(tables.modifiers);
    data->economy_ = std::move(tables.economy);
    data->vision_ = tables.vision;
    data->rule_set_ = tables.rule_set;
    data->rts_ = tables.rts;
    if (!valid_references(*data)) return nullptr;
    data->hash_ = core::serialization::fnv1a(data->serialize());
    return data;
}

std::shared_ptr<const GameData> GameData::create(std::vector<UnitDef> units, ModifierCatalog modifiers,
                                                 std::vector<AbilityDef> abilities) {
    GameDataTables tables;
    tables.units = std::move(units);
    tables.modifiers = std::move(modifiers);
    tables.abilities = std::move(abilities);
    return create(std::move(tables));
}

GameDataTables GameData::tables() const {
    GameDataTables tables;
    tables.rule_set = rule_set_;
    tables.economy = economy_;
    tables.vision = vision_;
    tables.rts = rts_;
    tables.units = rows_of(units_);
    tables.modifiers = modifiers_;
    tables.abilities = rows_of(abilities_);
    tables.items = rows_of(items_);
    tables.camps = rows_of(camps_);
    tables.waves = rows_of(waves_);
    tables.runes = rows_of(runes_);
    tables.rune_spawns = rows_of(rune_spawns_);
    return tables;
}

std::vector<std::uint32_t> hero_pool(const GameData& data) {
    std::vector<std::uint32_t> ids;
    for (const auto& [id, def] : data.units()) {  // ordered map: ascending ids
        if ((def.flags & kUnitFlagHeroPool) != 0) ids.push_back(id);
    }
    return ids;
}

}  // namespace thalassa::sim
