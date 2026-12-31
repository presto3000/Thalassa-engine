#include "thalassa/sim/game_data.hpp"

// The built-in content: rows only. The row types and the ids are in game_data.hpp, what a valid row is in game_data.cpp.

namespace thalassa::sim {

using core::Scalar;

namespace {

// The heroes, creeps, courier and map buildings.
std::vector<UnitDef> builtin_units() {
    std::vector<UnitDef> units;
    UnitDef u;

    u = {};
    u.id = kUnitFootman; u.name = "footman"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
    u.flags = kUnitFlagHeroPool;  // the Beast (docs/beast_abilities.md)
    u.max_health = 140.0; u.attack_damage = 14.0; u.attack_range = 2.5; u.attack_cooldown_seconds = 0.9;
    u.armor = 2.0; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.0;
    u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.25; u.attack_backswing_seconds = 0.5;
    u.bounty_min = u.bounty_max = 125; u.bounty_per_level = 8;  // hero: 125 + 8 x level
    u.xp_bounty = 100;
    u.health_per_level = 90.0; u.damage_per_level = 3.0; u.armor_per_level = 0.3; u.mana_per_level = 30.0;
    u.max_mana = 100.0; u.mana_regen_per_second = 1.0;
    // The Beast's kit (docs/beast_abilities.md): roar, combo, pounce, frenzy.
    u.abilities[0] = kAbilitySavageRoar; u.abilities[1] = kAbilityRendingFury; u.abilities[2] = kAbilityPounce;
    u.abilities[3] = kAbilityPrimalFrenzy;
    units.push_back(u);

    u = {};
    u.id = kUnitArcher; u.name = "archer"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
    u.max_health = 90.0; u.attack_damage = 11.0; u.attack_range = 15.0; u.attack_cooldown_seconds = 1.0;
    u.armor = 0.0; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.0;
    u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.3; u.attack_backswing_seconds = 0.5;
    u.projectile_speed = 30.0;
    u.bounty_min = u.bounty_max = 125; u.bounty_per_level = 8;
    u.xp_bounty = 100;
    u.health_per_level = 60.0; u.damage_per_level = 3.0; u.armor_per_level = 0.2; u.mana_per_level = 40.0;
    u.max_mana = 150.0; u.mana_regen_per_second = 1.5;
    u.abilities[0] = kAbilityFireBolt; u.abilities[1] = kAbilityFrostNova; u.abilities[2] = kAbilityPoisonDart;
    u.abilities[3] = kAbilityMeteor;
    units.push_back(u);

    u = {};
    u.id = kUnitScout; u.name = "scout"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
    u.max_health = 100.0; u.attack_damage = 12.0; u.attack_range = 15.0; u.attack_cooldown_seconds = 0.8;
    u.radius = 0.5; u.move_speed = 8.0;
    units.push_back(u);

    u = {};
    u.id = kUnitMeleeCreep; u.name = "melee creep"; u.kind = static_cast<std::uint32_t>(components::UnitKind::LaneCreep);
    u.max_health = 550.0; u.attack_damage = 21.0; u.attack_range = 2.5; u.attack_cooldown_seconds = 1.0;
    u.radius = 0.5; u.move_speed = 5.5; u.bounty_min = 34; u.bounty_max = 39; u.xp_bounty = 57;
    u.vision_day = u.vision_night = 7.5; u.acquisition_range = 5.0;
    u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.4; u.attack_backswing_seconds = 0.5;
    units.push_back(u);

    u = {};
    u.id = kUnitRangedCreep; u.name = "ranged creep"; u.kind = static_cast<std::uint32_t>(components::UnitKind::LaneCreep);
    u.max_health = 300.0; u.attack_damage = 25.0; u.attack_range = 5.0; u.attack_cooldown_seconds = 1.0;  // Dota 500
    u.radius = 0.5; u.move_speed = 5.5; u.bounty_min = 43; u.bounty_max = 52; u.xp_bounty = 69;
    u.vision_day = u.vision_night = 7.5; u.acquisition_range = 5.0;
    u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.5; u.attack_backswing_seconds = 0.3;
    u.projectile_speed = 30.0;
    units.push_back(u);

    // The Wizard (docs/wizard_abilities.md): a ranged caster with a Dota-scale attack (600 range = 6 m, a slow
    // magic bolt), more mana and less health than the Beast.
    u = {};
    u.id = kUnitWizard; u.name = "wizard"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
    u.flags = kUnitFlagHeroPool;
    u.max_health = 110.0; u.attack_damage = 12.0; u.attack_range = 6.0; u.attack_cooldown_seconds = 1.0;
    u.armor = 1.0; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.0;
    u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.4; u.attack_backswing_seconds = 0.5;
    u.projectile_speed = 12.0;
    u.bounty_min = u.bounty_max = 125; u.bounty_per_level = 8;
    u.xp_bounty = 100;
    u.health_per_level = 65.0; u.damage_per_level = 3.0; u.armor_per_level = 0.2; u.mana_per_level = 45.0;
    u.max_mana = 180.0; u.mana_regen_per_second = 1.6;
    u.abilities[0] = kAbilityLightningStrike; u.abilities[1] = kAbilityGlacialBurst; u.abilities[2] = kAbilityBlink;
    u.abilities[3] = kAbilityArcaneCataclysm;
    units.push_back(u);

    // The Assassin (docs/assassin_abilities.md): a melee agility hero, quick attacks (attack point 0.3 s, 0.85 s
    // between attacks), a little faster on its feet and frailer than the Beast.
    u = {};
    u.id = kUnitAssassin; u.name = "assassin"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
    u.flags = kUnitFlagHeroPool;
    u.max_health = 120.0; u.attack_damage = 15.0; u.attack_range = 2.5; u.attack_cooldown_seconds = 0.85;
    u.armor = 2.5; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.3;
    u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.3; u.attack_backswing_seconds = 0.5;
    u.bounty_min = u.bounty_max = 125; u.bounty_per_level = 8;
    u.xp_bounty = 100;
    u.health_per_level = 75.0; u.damage_per_level = 3.5; u.armor_per_level = 0.35; u.mana_per_level = 25.0;
    u.max_mana = 110.0; u.mana_regen_per_second = 1.1;
    u.abilities[0] = kAbilityShadowLeap; u.abilities[1] = kAbilityVenomFlurry; u.abilities[2] = kAbilitySmokeBomb;
    u.abilities[3] = kAbilityAssassinate;
    units.push_back(u);

    // The Arcanist (docs/arcanist_abilities.md): the stronger caster. The Wizard's attack, the largest mana pool and
    // regeneration of the pool, the least health; a spellbook of eight spells of which four are in its loadout.
    u = {};
    u.id = kUnitArcanist; u.name = "arcanist"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
    u.flags = kUnitFlagHeroPool;
    u.max_health = 105.0; u.attack_damage = 11.0; u.attack_range = 6.0; u.attack_cooldown_seconds = 1.0;
    u.armor = 1.0; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.0;
    u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.4; u.attack_backswing_seconds = 0.5;
    u.projectile_speed = 13.0;
    u.bounty_min = u.bounty_max = 125; u.bounty_per_level = 8;
    u.xp_bounty = 100;
    u.health_per_level = 65.0; u.damage_per_level = 2.5; u.armor_per_level = 0.2; u.mana_per_level = 50.0;
    u.max_mana = 200.0; u.mana_regen_per_second = 1.8;
    u.spellbook[0] = kAbilityArcaneMissile; u.spellbook[1] = kAbilityFrostNovaArc; u.spellbook[2] = kAbilityArcaneSeal;
    u.spellbook[3] = kAbilityArcaneWard; u.spellbook[4] = kAbilityThunderbolt; u.spellbook[5] = kAbilityIcicle;
    u.spellbook[6] = kAbilityBlizzard; u.spellbook[7] = kAbilityStarfall;
    u.abilities[0] = kAbilityArcaneMissile; u.abilities[1] = kAbilityFrostNovaArc; u.abilities[2] = kAbilityArcaneSeal;
    u.abilities[3] = kAbilityStarfall;
    units.push_back(u);

    // The courier (docs/courier.md): every player's, flying (straight over walls and trees), faster than the
    // heroes, no attack, 6 m vision day and night. Killing it pays every player of the killer's team (Dota's courier
    // bounty goes to the team), no experience. Numbers are ours, to be tuned.
    u = {};
    u.id = kUnitCourier; u.name = "courier"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Courier);
    u.flags = kUnitFlagFlying;
    u.max_health = 100.0; u.attack_damage = 0.0; u.attack_range = 0.0; u.move_speed = 8.0;
    u.team_bounty = 50;
    u.vision_day = 6.0; u.vision_night = 6.0; u.acquisition_range = 0.0;
    units.push_back(u);

    // Dota 2 map buildings (docs/dota_map.md), Dota's numbers at 100 units per meter: ranged towers with a 7 m
    // range (700) and a fast shot, 19 / 8 m vision (1900 / 800); the last hitter gets the gold bounty, every player
    // of the team the team bounty; no experience. Buildings are Obstacles: attacks reach their outline.
    const auto tower = [&](std::uint32_t id, const char* name, Scalar health, Scalar armor, Scalar damage,
                           std::int32_t team_bounty) {
        u = {};
        u.id = id; u.name = name; u.kind = static_cast<std::uint32_t>(components::UnitKind::Building);
        u.max_health = health; u.armor = armor; u.attack_damage = damage; u.attack_range = 7.0;
        u.attack_cooldown_seconds = 1.0; u.attack_kind = components::AttackProfile::kRanged;
        u.attack_windup_seconds = 0.3; u.projectile_speed = 35.0;
        u.move_speed = 0.0; u.footprint_half_x = 1.2;
        u.bounty_min = 150; u.bounty_max = 200; u.team_bounty = team_bounty;
        u.vision_day = 19.0; u.vision_night = 8.0; u.acquisition_range = 7.0;
        units.push_back(u);
    };
    tower(kUnitTowerTier1, "tier 1 tower", 1800.0, 12.0, 110.0, 90);
    tower(kUnitTowerTier2, "tier 2 tower", 2500.0, 16.0, 125.0, 110);
    tower(kUnitTowerTier3, "tier 3 tower", 2500.0, 16.0, 140.0, 125);
    tower(kUnitTowerTier4, "tier 4 tower", 2600.0, 21.0, 140.0, 125);

    u = {};
    u.id = kUnitAncient; u.name = "ancient"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Building);
    u.max_health = 4500.0; u.armor = 13.0; u.attack_damage = 0.0; u.attack_range = 0.0;  // no attack
    u.move_speed = 0.0; u.footprint_half_x = 2.5; u.footprint_half_y = 2.5;
    u.vision_day = 18.0; u.vision_night = 8.0; u.flags = kUnitFlagAncient;
    units.push_back(u);

    // The fountain (fountain.hpp): nothing brings it down (its health is only for show), and an enemy hero that walks
    // into its 12 m (Dota 1200) lives for a shot or two; its sight covers its range day and night.
    u = {};
    u.id = kUnitFountain; u.name = "fountain"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Building);
    u.max_health = 1000.0; u.attack_damage = 200.0; u.attack_range = 12.0; u.attack_cooldown_seconds = 0.5;
    u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.1; u.projectile_speed = 50.0;
    u.move_speed = 0.0; u.footprint_half_x = 1.5;
    u.vision_day = 14.0; u.vision_night = 14.0; u.acquisition_range = 12.0; u.flags = kUnitFlagFountain;
    units.push_back(u);

    // Neutral creeps (docs/neutral_creeps.md): Dota-like small / medium camp numbers on this table's scale (melee
    // range 2.5 like the lane creeps), 8 / 4 m vision (Dota 800 / 400); the last hitter gets the gold, the heroes
    // near the death share the XP whatever their team.
    u = {};
    u.id = kUnitWasp; u.name = "wasp"; u.kind = static_cast<std::uint32_t>(components::UnitKind::NeutralCreep);
    u.max_health = 300.0; u.attack_damage = 18.0; u.attack_range = 2.5; u.attack_cooldown_seconds = 0.9;
    u.armor = 1.0; u.radius = 0.4; u.move_speed = 5.0; u.bounty_min = 18; u.bounty_max = 22; u.xp_bounty = 40;
    u.vision_day = 8.0; u.vision_night = 4.0; u.acquisition_range = 5.0;
    u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.35; u.attack_backswing_seconds = 0.4;
    units.push_back(u);

    u = {};
    u.id = kUnitSmallDinosaur; u.name = "small dinosaur";
    u.kind = static_cast<std::uint32_t>(components::UnitKind::NeutralCreep);
    u.max_health = 650.0; u.attack_damage = 28.0; u.attack_range = 2.5; u.attack_cooldown_seconds = 1.2;
    u.armor = 2.0; u.radius = 0.6; u.move_speed = 5.0; u.bounty_min = 30; u.bounty_max = 36; u.xp_bounty = 62;
    u.vision_day = 8.0; u.vision_night = 4.0; u.acquisition_range = 5.0;
    u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.4; u.attack_backswing_seconds = 0.5;
    units.push_back(u);
    return units;
}

// The heroes' kits and the item actives.
std::vector<AbilityDef> builtin_abilities() {
    std::vector<AbilityDef> abilities;
    AbilityDef a;
    const auto u32 = [](auto e) { return static_cast<std::uint32_t>(e); };

    a = {};
    a.id = kAbilityFireBolt; a.name = "fire bolt"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 25.0; a.cooldown_seconds = 4.0; a.cast_range = 12.0; a.damage = 60.0;
    a.damage_per_level = 30.0; a.mana_per_level = 5.0;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityFrostNova; a.name = "frost nova"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 40.0; a.cooldown_seconds = 8.0; a.cast_range = 12.0; a.radius = 6.0; a.damage = 40.0;
    a.damage_per_level = 20.0; a.cooldown_reduction_per_level = 0.5;
    a.modifier = kModSlow; a.modifier_seconds = 4.0; a.modifier_seconds_per_level = 0.5;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityWarCry; a.name = "war cry"; a.target = u32(AbilityTarget::None);
    a.affects = u32(AbilityAffects::Allies);
    a.mana_cost = 50.0; a.cooldown_seconds = 20.0; a.radius = 8.0;
    a.modifier = kModHaste; a.modifier_seconds = 6.0; a.modifier_seconds_per_level = 1.0;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityPoisonDart; a.name = "poison dart"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 30.0; a.cooldown_seconds = 6.0; a.cast_range = 14.0;
    a.modifier = kModPoison; a.modifier_seconds = 8.0; a.modifier_seconds_per_level = 2.0;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityHammer; a.name = "hammer"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 60.0; a.cooldown_seconds = 12.0; a.cast_range = 6.0; a.damage = 50.0;
    a.damage_type = u32(components::DamageType::Physical);
    a.damage_per_level = 25.0; a.cooldown_reduction_per_level = 1.0;
    a.modifier = kModStun; a.modifier_seconds = 2.0; a.modifier_seconds_per_level = 0.25;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityMeteor; a.name = "meteor"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 150.0; a.cooldown_seconds = 60.0; a.cast_range = 15.0; a.radius = 8.0; a.damage = 150.0;
    a.damage_per_level = 100.0; a.mana_per_level = 50.0;
    a.max_level = 3; a.unlock_level = 6; a.level_step = 6;
    a.flags = kAbilityDestroysTrees;
    abilities.push_back(a);

    // The Beast (UnitDef 101). Dota-style levels: basics at hero levels 1 / 3 / 5 / 7, the ultimate at 6 / 12 / 18.
    // Cast points are the moments its animations hit (the presentation plays each clip so they line up).
    a = {};
    a.id = kAbilitySavageRoar; a.name = "savage roar"; a.target = u32(AbilityTarget::None);
    a.mana_cost = 40.0; a.mana_per_level = 5.0; a.cooldown_seconds = 14.0; a.cooldown_reduction_per_level = 1.0;
    a.radius = 6.0; a.damage = 40.0; a.damage_per_level = 25.0; a.cast_point_seconds = 0.4;
    a.modifier = kModSlow; a.modifier_seconds = 2.0; a.modifier_seconds_per_level = 0.5;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityRendingFury; a.name = "rending fury"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 50.0; a.mana_per_level = 10.0; a.cooldown_seconds = 16.0; a.cooldown_reduction_per_level = 2.0;
    a.cast_range = 3.0; a.damage = 60.0; a.damage_per_level = 40.0; a.cast_point_seconds = 0.6;
    a.damage_type = u32(components::DamageType::Physical);
    a.modifier = kModStun; a.modifier_seconds = 1.0; a.modifier_seconds_per_level = 0.25;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityPounce; a.name = "pounce"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 40.0; a.cooldown_seconds = 16.0; a.cooldown_reduction_per_level = 1.5;
    a.cast_range = 8.0; a.radius = 3.0; a.damage = 40.0; a.damage_per_level = 30.0;
    a.damage_type = u32(components::DamageType::Physical); a.cast_point_seconds = 0.2; a.leap_speed = 16.0;
    a.modifier = kModRoot; a.modifier_seconds = 0.75; a.modifier_seconds_per_level = 0.25;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityPrimalFrenzy; a.name = "primal frenzy"; a.target = u32(AbilityTarget::None);
    a.affects = u32(AbilityAffects::Allies);
    a.mana_cost = 75.0; a.mana_per_level = 25.0; a.cooldown_seconds = 70.0; a.cooldown_reduction_per_level = 10.0;
    a.cast_point_seconds = 0.3; a.modifier = kModFrenzy; a.modifier_seconds = 10.0;
    a.modifier_stacks = 1; a.modifier_stacks_per_level = 1;  // 1 / 2 / 3 stacks
    a.max_level = 3; a.unlock_level = 6; a.level_step = 6;
    abilities.push_back(a);

    // The Wizard (UnitDef 106). Data only: every effect is an existing mechanic (blink = a leap without a radius).
    // Cast points match the impacts of its (retargeted) animations, played so they land on the cast.
    a = {};
    a.id = kAbilityLightningStrike; a.name = "lightning strike"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 50.0; a.mana_per_level = 10.0; a.cooldown_seconds = 8.0; a.cooldown_reduction_per_level = 1.0;
    a.cast_range = 8.0; a.damage = 75.0; a.damage_per_level = 40.0; a.cast_point_seconds = 0.3;
    a.modifier = kModStun; a.modifier_seconds = 0.25;  // a mini-stun, like Dota's interrupts
    abilities.push_back(a);

    a = {};
    a.id = kAbilityGlacialBurst; a.name = "glacial burst"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 70.0; a.mana_per_level = 10.0; a.cooldown_seconds = 12.0; a.cooldown_reduction_per_level = 1.0;
    a.cast_range = 9.0; a.radius = 3.5; a.damage = 50.0; a.damage_per_level = 30.0; a.cast_point_seconds = 0.45;
    a.modifier = kModSlow; a.modifier_seconds = 2.0; a.modifier_seconds_per_level = 0.5;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityBlink; a.name = "blink"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 50.0; a.cooldown_seconds = 14.0; a.cooldown_reduction_per_level = 1.5;
    a.cast_range = 10.0; a.cast_point_seconds = 0.1; a.leap_speed = 500.0;  // 10 m in 2 ticks
    abilities.push_back(a);

    a = {};
    a.id = kAbilityArcaneCataclysm; a.name = "arcane cataclysm"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 150.0; a.mana_per_level = 50.0; a.cooldown_seconds = 80.0; a.cooldown_reduction_per_level = 15.0;
    a.cast_range = 10.0; a.radius = 4.5; a.damage = 150.0; a.damage_per_level = 100.0; a.cast_point_seconds = 0.75;
    a.modifier = kModStun; a.modifier_seconds = 1.0; a.modifier_seconds_per_level = 0.25;
    a.max_level = 3; a.unlock_level = 6; a.level_step = 6;
    a.flags = kAbilityDestroysTrees;
    abilities.push_back(a);

    // The Assassin (UnitDef 107). Data only: a leap, a melee nuke with poison, an area silence, a pure-damage ultimate.
    // Cast points match the impacts of its animations (each clip is played so its impact lands on the cast).
    a = {};
    a.id = kAbilityShadowLeap; a.name = "shadow leap"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 45.0; a.cooldown_seconds = 12.0; a.cooldown_reduction_per_level = 1.5;
    a.cast_range = 7.0; a.radius = 2.0; a.damage = 50.0; a.damage_per_level = 30.0;
    a.damage_type = u32(components::DamageType::Physical); a.cast_point_seconds = 0.3; a.leap_speed = 20.0;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityVenomFlurry; a.name = "venom flurry"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 55.0; a.mana_per_level = 10.0; a.cooldown_seconds = 10.0; a.cooldown_reduction_per_level = 1.0;
    a.cast_range = 2.5; a.damage = 60.0; a.damage_per_level = 40.0; a.cast_point_seconds = 0.5;
    a.damage_type = u32(components::DamageType::Physical);
    a.modifier = kModPoison; a.modifier_seconds = 4.0; a.modifier_seconds_per_level = 1.0;
    abilities.push_back(a);

    a = {};
    a.id = kAbilitySmokeBomb; a.name = "smoke bomb"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 60.0; a.cooldown_seconds = 16.0; a.cooldown_reduction_per_level = 1.0;
    a.cast_range = 7.0; a.radius = 3.0; a.damage = 25.0; a.damage_per_level = 15.0; a.cast_point_seconds = 0.5;
    a.modifier = kModSilence; a.modifier_seconds = 2.0; a.modifier_seconds_per_level = 0.5;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityAssassinate; a.name = "assassinate"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 100.0; a.mana_per_level = 50.0; a.cooldown_seconds = 70.0; a.cooldown_reduction_per_level = 15.0;
    a.cast_range = 2.5; a.damage = 200.0; a.damage_per_level = 125.0; a.cast_point_seconds = 0.45;
    a.damage_type = u32(components::DamageType::Pure);
    a.max_level = 3; a.unlock_level = 6; a.level_step = 6;
    abilities.push_back(a);

    // The Arcanist's spellbook (UnitDef 108, docs/arcanist_abilities.md). Data only. Six basics (levels 1 / 3 / 5 / 7)
    // for the Q / W / E slots and two ultimates (6 / 12 / 18) for R. Cast points are the Wizard's (same clips).
    a = {};
    a.id = kAbilityArcaneMissile; a.name = "arcane missile"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 45.0; a.mana_per_level = 10.0; a.cooldown_seconds = 7.0; a.cooldown_reduction_per_level = 0.75;
    a.cast_range = 9.0; a.damage = 70.0; a.damage_per_level = 40.0; a.cast_point_seconds = 0.3;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityFrostNovaArc; a.name = "ice nova"; a.target = u32(AbilityTarget::None);
    a.mana_cost = 80.0; a.mana_per_level = 10.0; a.cooldown_seconds = 13.0; a.cooldown_reduction_per_level = 1.0;
    a.radius = 4.0; a.damage = 60.0; a.damage_per_level = 30.0; a.cast_point_seconds = 0.45;
    a.modifier = kModSlow; a.modifier_seconds = 2.0; a.modifier_seconds_per_level = 0.5;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityArcaneSeal; a.name = "arcane seal"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 70.0; a.mana_per_level = 5.0; a.cooldown_seconds = 14.0; a.cooldown_reduction_per_level = 1.0;
    a.cast_range = 9.0; a.radius = 2.5; a.damage = 40.0; a.damage_per_level = 25.0; a.cast_point_seconds = 0.4;
    a.modifier = kModSilence; a.modifier_seconds = 2.0; a.modifier_seconds_per_level = 0.5;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityArcaneWard; a.name = "arcane ward"; a.target = u32(AbilityTarget::None);
    a.affects = u32(AbilityAffects::Allies);
    a.mana_cost = 60.0; a.mana_per_level = 5.0; a.cooldown_seconds = 18.0; a.cooldown_reduction_per_level = 1.5;
    a.heal = 40.0; a.heal_per_level = 30.0; a.cast_point_seconds = 0.1;
    a.modifier = kModArcaneWard; a.modifier_seconds = 4.0; a.modifier_seconds_per_level = 1.0;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityThunderbolt; a.name = "thunderbolt"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 90.0; a.mana_per_level = 10.0; a.cooldown_seconds = 15.0; a.cooldown_reduction_per_level = 1.0;
    a.cast_range = 7.0; a.damage = 60.0; a.damage_per_level = 30.0; a.cast_point_seconds = 0.3;
    a.modifier = kModStun; a.modifier_seconds = 0.8; a.modifier_seconds_per_level = 0.2;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityIcicle; a.name = "icicle"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 75.0; a.mana_per_level = 10.0; a.cooldown_seconds = 12.0; a.cooldown_reduction_per_level = 1.0;
    a.cast_range = 10.0; a.radius = 1.5; a.damage = 80.0; a.damage_per_level = 40.0; a.cast_point_seconds = 0.45;
    a.modifier = kModRoot; a.modifier_seconds = 1.0; a.modifier_seconds_per_level = 0.25;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityBlizzard; a.name = "blizzard"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 150.0; a.mana_per_level = 50.0; a.cooldown_seconds = 70.0; a.cooldown_reduction_per_level = 10.0;
    a.cast_range = 10.0; a.radius = 5.5; a.damage = 120.0; a.damage_per_level = 80.0; a.cast_point_seconds = 0.75;
    a.modifier = kModSlow; a.modifier_seconds = 4.0; a.modifier_seconds_per_level = 1.0;
    a.max_level = 3; a.unlock_level = 6; a.level_step = 6;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityStarfall; a.name = "starfall"; a.target = u32(AbilityTarget::Point);
    a.mana_cost = 175.0; a.mana_per_level = 50.0; a.cooldown_seconds = 90.0; a.cooldown_reduction_per_level = 15.0;
    a.cast_range = 10.0; a.radius = 4.0; a.damage = 180.0; a.damage_per_level = 110.0; a.cast_point_seconds = 0.75;
    a.modifier = kModStun; a.modifier_seconds = 1.25; a.modifier_seconds_per_level = 0.25;
    a.max_level = 3; a.unlock_level = 6; a.level_step = 6;
    a.flags = kAbilityDestroysTrees;
    abilities.push_back(a);

    // Item actives (an item uses its ability's level 1 numbers).
    a = {};
    a.id = kAbilityHasteCharm; a.name = "haste charm"; a.target = u32(AbilityTarget::None);
    a.affects = u32(AbilityAffects::Allies); a.cooldown_seconds = 30.0; a.max_level = 1;
    a.modifier = kModHaste; a.modifier_seconds = 6.0;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityStunRod; a.name = "stun rod"; a.target = u32(AbilityTarget::Unit);
    a.mana_cost = 50.0; a.cooldown_seconds = 18.0; a.cast_range = 6.0; a.max_level = 1;
    a.modifier = kModStun; a.modifier_seconds = 1.5;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityHealingDraft; a.name = "healing draft"; a.target = u32(AbilityTarget::None);
    a.affects = u32(AbilityAffects::Allies); a.heal = 250.0; a.max_level = 1;
    abilities.push_back(a);

    a = {};
    a.id = kAbilityChopTree; a.name = "chop tree"; a.target = u32(AbilityTarget::Tree);
    a.cooldown_seconds = 4.0; a.cast_range = 3.5; a.max_level = 1;  // Dota's Quelling Blade: 350 range, 4 s
    abilities.push_back(a);
    return abilities;
}

// Generic items every hero can buy (prices and bonuses after Dota's basic items, names our own).
std::vector<ItemDef> builtin_items() {
    std::vector<ItemDef> items;
    ItemDef i;

    i = {};
    i.id = kItemHealingPotion; i.name = "healing potion"; i.cost = 110; i.shops = kShopAll;
    i.ability = kAbilityHealingDraft; i.charges = 1;
    items.push_back(i);

    i = {};
    i.id = kItemShortBlade; i.name = "short blade"; i.cost = 450; i.bonus_damage = 10.0;
    items.push_back(i);

    i = {};
    i.id = kItemChainVest; i.name = "chain vest"; i.cost = 550; i.bonus_armor = 4.0;
    items.push_back(i);

    i = {};
    i.id = kItemSpellCloak; i.name = "spell cloak"; i.cost = 500; i.bonus_magic_resist = 0.15;
    items.push_back(i);

    i = {};
    i.id = kItemVitalityGem; i.name = "vitality gem"; i.cost = 1000; i.bonus_health = 250.0;
    items.push_back(i);

    i = {};
    i.id = kItemEnergyGem; i.name = "energy gem"; i.cost = 800; i.bonus_mana = 250.0;
    items.push_back(i);

    i = {};
    i.id = kItemRegenRing; i.name = "regen ring"; i.cost = 175; i.health_regen = 2.0; i.shops = kShopAll;
    items.push_back(i);

    i = {};
    i.id = kItemQuickGloves; i.name = "quick gloves"; i.cost = 450; i.attack_speed_pct = 0.2;
    items.push_back(i);

    i = {};
    i.id = kItemSwiftBoots; i.name = "swift boots"; i.cost = 500; i.move_speed_pct = 0.15;
    items.push_back(i);

    i = {};
    i.id = kItemHasteCharm; i.name = "haste charm"; i.cost = 1200; i.shops = kShopNpc;
    i.ability = kAbilityHasteCharm;
    items.push_back(i);

    i = {};
    i.id = kItemStunRod; i.name = "stun rod"; i.cost = 2000; i.shops = kShopNpc; i.bonus_damage = 6.0;
    i.ability = kAbilityStunRod;
    items.push_back(i);

    i = {};
    i.id = kItemQuellingBlade; i.name = "quelling blade"; i.cost = 100; i.shops = kShopAll;
    i.ability = kAbilityChopTree;
    items.push_back(i);
    return items;
}

// Neutral camps (docs/neutral_creeps.md): what each camp type spawns.
std::vector<CampDef> builtin_camps() {
    std::vector<CampDef> camps;
    CampDef c;
    c = {};
    c.id = kCampWasps; c.name = "wasp camp";
    c.units[0] = c.units[1] = c.units[2] = kUnitWasp;
    camps.push_back(c);
    c = {};
    c.id = kCampSmallDinosaurs; c.name = "small dinosaur camp";
    c.units[0] = c.units[1] = kUnitSmallDinosaur;
    camps.push_back(c);
    return camps;
}

// Lane waves (docs/lane_creeps.md): Dota's early wave, three melee creeps and a ranged one.
std::vector<WaveDef> builtin_waves() {
    std::vector<WaveDef> waves;
    WaveDef wave;
    wave.id = kWaveLane; wave.name = "lane wave";
    wave.units[0] = wave.units[1] = wave.units[2] = kUnitMeleeCreep;
    wave.units[3] = kUnitRangedCreep;
    waves.push_back(wave);
    return waves;
}

// Runes (docs/runes.md): Dota's effects and times.
std::vector<RuneDef> builtin_runes() {
    std::vector<RuneDef> runes;
    const auto power_rune = [&runes](std::uint32_t id, const char* name, std::uint32_t modifier) {
        RuneDef rune;
        rune.id = id; rune.name = name; rune.modifier = modifier;
        runes.push_back(rune);
    };
    power_rune(kRuneHaste, "haste", kModRuneHaste);
    power_rune(kRuneDoubleDamage, "double damage", kModRuneDoubleDamage);
    power_rune(kRuneRegeneration, "regeneration", kModRuneRegeneration);
    power_rune(kRuneArcane, "arcane", kModRuneArcane);
    RuneDef bounty;
    bounty.id = kRuneBounty; bounty.name = "bounty"; bounty.team_gold = 36; bounty.team_gold_per_minute = 1.8;
    runes.push_back(bounty);
    RuneDef water;
    water.id = kRuneWater; water.name = "water"; water.heal = 40.0; water.mana = 80.0;
    runes.push_back(water);
    return runes;
}

// When and where the runes appear (docs/runes.md).
std::vector<RuneSpawnDef> builtin_rune_spawns() {
    std::vector<RuneSpawnDef> rune_spawns;
    RuneSpawnDef spawn;
    spawn.id = kRuneSpawnBounty; spawn.name = "bounty runes"; spawn.spot_kind = kRuneSpotBounty;
    spawn.first_seconds = 0.0; spawn.interval_seconds = 240.0;
    spawn.runes[0] = kRuneBounty;
    rune_spawns.push_back(spawn);
    spawn = {};
    spawn.id = kRuneSpawnWater; spawn.name = "water runes"; spawn.spot_kind = kRuneSpotRiver;
    spawn.first_seconds = 120.0; spawn.interval_seconds = 120.0; spawn.last_seconds = 240.0;
    spawn.runes[0] = kRuneWater;
    rune_spawns.push_back(spawn);
    spawn = {};
    spawn.id = kRuneSpawnPower; spawn.name = "power runes"; spawn.spot_kind = kRuneSpotRiver; spawn.spots = 1;
    spawn.first_seconds = 360.0; spawn.interval_seconds = 120.0;
    spawn.runes[0] = kRuneHaste; spawn.runes[1] = kRuneDoubleDamage; spawn.runes[2] = kRuneRegeneration;
    spawn.runes[3] = kRuneArcane;
    rune_spawns.push_back(spawn);
    return rune_spawns;
}

// StarCraft 2 style numbers ("faster" game speed in real seconds, its distances as meters), original names.
std::vector<UnitDef> builtin_rts_units() {
    const auto rts_unit = static_cast<std::uint32_t>(components::UnitKind::RtsUnit);
    const auto building = static_cast<std::uint32_t>(components::UnitKind::Building);
    std::vector<UnitDef> units;
    UnitDef u;

    u = {};
    u.id = kRtsWorker; u.name = "worker"; u.kind = rts_unit; u.flags = kUnitFlagWorker;
    u.max_health = 45.0; u.attack_damage = 5.0; u.attack_range = 1.2; u.attack_cooldown_seconds = 1.07;
    u.radius = 0.375; u.move_speed = 3.94;
    u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.15; u.attack_backswing_seconds = 0.2;
    u.vision_day = u.vision_night = 8.0; u.acquisition_range = 5.0;
    u.cost[0] = 50; u.build_seconds = 12.0; u.supply_cost = 1;
    u.produces[0] = kRtsHeadquarters; u.produces[1] = kRtsHabitat; u.produces[2] = kRtsBarracks;
    units.push_back(u);

    u = {};
    u.id = kRtsTrooper; u.name = "trooper"; u.kind = rts_unit;
    u.max_health = 45.0; u.attack_damage = 6.0; u.attack_range = 5.0; u.attack_cooldown_seconds = 0.61;
    u.radius = 0.375; u.move_speed = 3.15;
    u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.05; u.attack_backswing_seconds = 0.1;
    u.projectile_speed = 40.0;
    u.vision_day = u.vision_night = 9.0; u.acquisition_range = 7.0;
    u.cost[0] = 50; u.build_seconds = 18.0; u.supply_cost = 1;
    units.push_back(u);

    u = {};
    u.id = kRtsBrute; u.name = "brute"; u.kind = rts_unit;
    u.max_health = 125.0; u.armor = 1.0; u.attack_damage = 16.0; u.attack_range = 1.5; u.attack_cooldown_seconds = 1.2;
    u.radius = 0.5; u.move_speed = 3.15;
    u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.2; u.attack_backswing_seconds = 0.3;
    u.vision_day = u.vision_night = 9.0; u.acquisition_range = 6.0;
    u.cost[0] = 100; u.build_seconds = 21.0; u.supply_cost = 2;
    units.push_back(u);

    u = {};
    u.id = kRtsHeadquarters; u.name = "headquarters"; u.kind = building; u.flags = kUnitFlagDropOff;
    u.max_health = 1500.0; u.armor = 1.0; u.attack_damage = 0.0; u.move_speed = 0.0;
    u.footprint_half_x = u.footprint_half_y = 2.5;
    u.vision_day = u.vision_night = 11.0;
    u.cost[0] = 400; u.build_seconds = 71.0; u.supply_provided = 15;
    u.produces[0] = kRtsWorker;
    units.push_back(u);

    u = {};
    u.id = kRtsHabitat; u.name = "habitat"; u.kind = building;
    u.max_health = 400.0; u.armor = 1.0; u.attack_damage = 0.0; u.move_speed = 0.0;
    u.footprint_half_x = u.footprint_half_y = 1.0;
    u.vision_day = u.vision_night = 9.0;
    u.cost[0] = 100; u.build_seconds = 21.0; u.supply_provided = 8;
    units.push_back(u);

    u = {};
    u.id = kRtsBarracks; u.name = "barracks"; u.kind = building;
    u.max_health = 1000.0; u.armor = 1.0; u.attack_damage = 0.0; u.move_speed = 0.0;
    u.footprint_half_x = u.footprint_half_y = 1.5;
    u.vision_day = u.vision_night = 9.0;
    u.cost[0] = 150; u.build_seconds = 46.0;
    u.produces[0] = kRtsTrooper; u.produces[1] = kRtsBrute;
    units.push_back(u);
    return units;
}

}  // namespace

const std::shared_ptr<const GameData>& GameData::builtin() {
    static const std::shared_ptr<const GameData> data = [] {
        GameDataTables tables;
        tables.units = builtin_units();
        tables.modifiers = builtin_catalog();
        tables.abilities = builtin_abilities();
        tables.items = builtin_items();
        tables.camps = builtin_camps();
        tables.waves = builtin_waves();
        tables.runes = builtin_runes();
        tables.rune_spawns = builtin_rune_spawns();
        tables.economy.courier_unit = kUnitCourier;  // every player gets the courier
        return create(std::move(tables));
    }();
    return data;
}

const std::shared_ptr<const GameData>& GameData::builtin_rts() {
    static const std::shared_ptr<const GameData> data = [] {
        GameDataTables tables;
        tables.rule_set = RuleSet::Rts;
        tables.units = builtin_rts_units();
        tables.modifiers = builtin_catalog();
        tables.rts.start_building = kRtsHeadquarters;
        tables.rts.start_worker = kRtsWorker;
        tables.vision.night_seconds = 0.0;  // no day / night cycle
        return create(std::move(tables));
    }();
    return data;
}

}  // namespace thalassa::sim
