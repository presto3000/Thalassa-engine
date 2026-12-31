#include "thalassa/sim/game_data.hpp"

#include <cmath>
#include <cstring>

#include "thalassa/core/serialization/byte_stream.hpp"

namespace thalassa::sim {

using core::Scalar;

namespace {

constexpr std::uint32_t kDataMagic = 0x44474854u;  // "THGD"
constexpr std::uint32_t kDataFormat = 5;
constexpr std::size_t kMaxNameBytes = 256;
constexpr std::uint64_t kMaxEntries = 100000;

bool ok(Scalar v) { return std::isfinite(v); }

bool valid(const UnitDef& u) {
    if (u.id == 0 || u.name.size() > kMaxNameBytes) return false;
    if (u.kind > static_cast<std::uint32_t>(components::UnitKind::Summon)) return false;
    if (!ok(u.max_health) || !ok(u.attack_damage) || !ok(u.attack_range) || !ok(u.attack_cooldown_seconds) ||
        !ok(u.armor) || !ok(u.magic_resist) || !ok(u.radius) || !ok(u.move_speed) || !ok(u.attack_windup_seconds) ||
        !ok(u.projectile_speed)) {
        return false;
    }
    if (!(u.max_health > 0.0) || u.attack_damage < 0.0 || u.attack_range < 0.0 || u.attack_cooldown_seconds < 0.0 ||
        u.radius < 0.0 || u.move_speed < 0.0 || u.attack_windup_seconds < 0.0 || u.projectile_speed < 0.0) {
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
    return true;
}

bool valid(const AbilityDef& a) {
    if (a.id == 0 || a.name.size() > kMaxNameBytes) return false;
    if (a.target > static_cast<std::uint32_t>(AbilityTarget::Point)) return false;
    if (a.affects > static_cast<std::uint32_t>(AbilityAffects::Any)) return false;
    if (a.damage_type > static_cast<std::uint32_t>(components::DamageType::Pure)) return false;
    if (!ok(a.mana_cost) || !ok(a.cooldown_seconds) || !ok(a.cast_range) || !ok(a.radius) || !ok(a.damage) ||
        !ok(a.heal) || !ok(a.modifier_seconds)) {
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
    return true;
}

void write_string(core::serialization::ByteWriter& w, const std::string& s) {
    w.write_u32(static_cast<std::uint32_t>(s.size()));
    if (!s.empty()) w.write_bytes(s.data(), s.size());
}

// Bounds-checked reader over untrusted bytes: any short read flips `good` and returns zeros.
struct SafeReader {
    explicit SafeReader(std::span<const std::byte> b) : bytes(b) {}
    bool take(void* out, std::size_t n) {
        if (!good || n > bytes.size() - offset) {
            good = false;
            return false;
        }
        if (n != 0) std::memcpy(out, bytes.data() + offset, n);
        offset += n;
        return true;
    }
    template <typename T>
    T pod() {
        T v{};
        (void)take(&v, sizeof(T));
        return v;
    }
    std::string str() {
        const std::uint32_t n = pod<std::uint32_t>();
        if (!good || n > kMaxNameBytes) {
            good = false;
            return {};
        }
        std::string s(n, '\0');
        if (n != 0) (void)take(s.data(), n);
        return s;
    }
    std::span<const std::byte> bytes;
    std::size_t offset = 0;
    bool good = true;
};

std::uint64_t fnv1a(std::span<const std::byte> data) {
    std::uint64_t h = 14695981039346656037ull;
    for (const std::byte b : data) {
        h ^= static_cast<std::uint64_t>(b);
        h *= 1099511628211ull;
    }
    return h;
}

}  // namespace

std::shared_ptr<const GameData> GameData::create(std::vector<UnitDef> units, ModifierCatalog modifiers,
                                                 std::vector<AbilityDef> abilities, EconomyRules economy) {
    auto data = std::shared_ptr<GameData>(new GameData());
    if (economy.start_gold < 0 || economy.income_gold < 0 || !std::isfinite(economy.income_interval_seconds) ||
        !(economy.income_interval_seconds > 0.0)) {
        return nullptr;
    }
    if (economy.level_xp.size() > 100 || !std::isfinite(economy.xp_share_radius) || !(economy.xp_share_radius > 0.0) ||
        !std::isfinite(economy.hero_xp_victim_factor) || economy.hero_xp_victim_factor < 0.0) {
        return nullptr;
    }
    std::int32_t previous = 0;
    for (const std::int32_t xp : economy.level_xp) {  // strictly increasing, positive
        if (xp <= previous) return nullptr;
        previous = xp;
    }
    data->economy_ = economy;
    for (AbilityDef& a : abilities) {
        if (!valid(a)) return nullptr;
        if (!data->abilities_.emplace(a.id, std::move(a)).second) return nullptr;
    }
    for (UnitDef& u : units) {
        if (!valid(u)) return nullptr;
        if (!data->units_.emplace(u.id, std::move(u)).second) return nullptr;  // duplicate id
    }
    for (const auto& [id, d] : modifiers.all()) {
        if (id != d.id || !valid(d)) return nullptr;
    }
    data->modifiers_ = std::move(modifiers);
    // Cross references: every slot names a known ability, every ability's modifier exists.
    for (const auto& [id, u] : data->units_) {
        for (const std::uint32_t slot : u.abilities) {
            if (slot != 0 && !data->abilities_.contains(slot)) return nullptr;
        }
    }
    for (const auto& [id, a] : data->abilities_) {
        if (a.modifier != 0 && data->modifiers_.find(a.modifier) == nullptr) return nullptr;
    }
    const std::vector<std::byte> blob = data->serialize();
    data->hash_ = fnv1a(blob);
    return data;
}

std::vector<std::byte> GameData::serialize() const {
    core::serialization::ByteWriter w;
    w.write_u32(kDataMagic);
    w.write_u32(kDataFormat);
    w.write_pod(economy_.start_gold);
    w.write_pod(economy_.income_gold);
    w.write_pod(economy_.income_interval_seconds);
    w.write_pod(economy_.xp_share_radius);
    w.write_pod(economy_.hero_xp_victim_factor);
    w.write_u64(economy_.level_xp.size());
    for (const std::int32_t xp : economy_.level_xp) w.write_pod(xp);
    w.write_u64(units_.size());
    for (const auto& [id, u] : units_) {
        w.write_u32(u.id);
        w.write_u32(u.kind);
        write_string(w, u.name);
        w.write_pod(u.max_health);
        w.write_pod(u.attack_damage);
        w.write_pod(u.attack_range);
        w.write_pod(u.attack_cooldown_seconds);
        w.write_pod(u.armor);
        w.write_pod(u.magic_resist);
        w.write_pod(u.radius);
        w.write_pod(u.move_speed);
        w.write_pod(u.attack_kind);
        w.write_pod(u.attack_windup_seconds);
        w.write_pod(u.projectile_speed);
        w.write_pod(u.bounty_min);
        w.write_pod(u.bounty_max);
        w.write_pod(u.team_bounty);
        w.write_pod(u.bounty_per_level);
        w.write_pod(u.xp_bounty);
        w.write_pod(u.health_per_level);
        w.write_pod(u.mana_per_level);
        w.write_pod(u.damage_per_level);
        w.write_pod(u.armor_per_level);
        w.write_pod(u.max_mana);
        w.write_pod(u.mana_regen_per_second);
        for (const std::uint32_t a : u.abilities) w.write_u32(a);
    }
    w.write_u64(abilities_.size());
    for (const auto& [id, a] : abilities_) {
        w.write_u32(a.id);
        write_string(w, a.name);
        w.write_u32(a.target);
        w.write_u32(a.affects);
        w.write_pod(a.mana_cost);
        w.write_pod(a.cooldown_seconds);
        w.write_pod(a.cast_range);
        w.write_pod(a.radius);
        w.write_pod(a.damage);
        w.write_u32(a.damage_type);
        w.write_pod(a.heal);
        w.write_u32(a.modifier);
        w.write_pod(a.modifier_seconds);
        w.write_u32(a.max_level);
        w.write_u32(a.unlock_level);
        w.write_u32(a.level_step);
        w.write_pod(a.mana_per_level);
        w.write_pod(a.cooldown_reduction_per_level);
        w.write_pod(a.damage_per_level);
        w.write_pod(a.heal_per_level);
        w.write_pod(a.modifier_seconds_per_level);
    }
    w.write_u64(modifiers_.all().size());
    for (const auto& [id, d] : modifiers_.all()) {
        w.write_u32(d.id);
        write_string(w, d.name);
        w.write_pod(d.duration_seconds);
        w.write_u32(static_cast<std::uint32_t>(d.stacking));
        w.write_pod(d.max_stacks);
        w.write_u32(d.debuff ? 1u : 0u);
        w.write_u32(static_cast<std::uint32_t>(d.dispel));
        w.write_pod(d.armor_add);
        w.write_pod(d.magic_resist_add);
        w.write_pod(d.attack_damage_add);
        w.write_pod(d.move_speed_pct);
        w.write_pod(d.attack_speed_pct);
        w.write_u32(d.state_flags);
        w.write_pod(d.pulse_interval_seconds);
        w.write_pod(d.pulse_damage);
        w.write_u32(static_cast<std::uint32_t>(d.pulse_type));
    }
    return std::vector<std::byte>(w.bytes().begin(), w.bytes().end());
}

std::shared_ptr<const GameData> GameData::deserialize(std::span<const std::byte> bytes) {
    SafeReader r(bytes);
    if (r.pod<std::uint32_t>() != kDataMagic || r.pod<std::uint32_t>() != kDataFormat) return nullptr;
    EconomyRules economy;
    economy.start_gold = r.pod<std::int32_t>();
    economy.income_gold = r.pod<std::int32_t>();
    economy.income_interval_seconds = r.pod<Scalar>();
    economy.xp_share_radius = r.pod<Scalar>();
    economy.hero_xp_victim_factor = r.pod<Scalar>();
    const std::uint64_t level_count = r.pod<std::uint64_t>();
    if (!r.good || level_count > 100) return nullptr;
    economy.level_xp.clear();
    for (std::uint64_t i = 0; i < level_count && r.good; ++i) economy.level_xp.push_back(r.pod<std::int32_t>());
    std::vector<UnitDef> units;
    const std::uint64_t unit_count = r.pod<std::uint64_t>();
    if (!r.good || unit_count > kMaxEntries) return nullptr;
    for (std::uint64_t i = 0; i < unit_count && r.good; ++i) {
        UnitDef u;
        u.id = r.pod<std::uint32_t>();
        u.kind = r.pod<std::uint32_t>();
        u.name = r.str();
        u.max_health = r.pod<Scalar>();
        u.attack_damage = r.pod<Scalar>();
        u.attack_range = r.pod<Scalar>();
        u.attack_cooldown_seconds = r.pod<Scalar>();
        u.armor = r.pod<Scalar>();
        u.magic_resist = r.pod<Scalar>();
        u.radius = r.pod<Scalar>();
        u.move_speed = r.pod<Scalar>();
        u.attack_kind = r.pod<std::int32_t>();
        u.attack_windup_seconds = r.pod<Scalar>();
        u.projectile_speed = r.pod<Scalar>();
        u.bounty_min = r.pod<std::int32_t>();
        u.bounty_max = r.pod<std::int32_t>();
        u.team_bounty = r.pod<std::int32_t>();
        u.bounty_per_level = r.pod<std::int32_t>();
        u.xp_bounty = r.pod<std::int32_t>();
        u.health_per_level = r.pod<Scalar>();
        u.mana_per_level = r.pod<Scalar>();
        u.damage_per_level = r.pod<Scalar>();
        u.armor_per_level = r.pod<Scalar>();
        u.max_mana = r.pod<Scalar>();
        u.mana_regen_per_second = r.pod<Scalar>();
        for (std::uint32_t& a : u.abilities) a = r.pod<std::uint32_t>();
        units.push_back(std::move(u));
    }
    std::vector<AbilityDef> abilities;
    const std::uint64_t ability_count = r.pod<std::uint64_t>();
    if (!r.good || ability_count > kMaxEntries) return nullptr;
    for (std::uint64_t i = 0; i < ability_count && r.good; ++i) {
        AbilityDef a;
        a.id = r.pod<std::uint32_t>();
        a.name = r.str();
        a.target = r.pod<std::uint32_t>();
        a.affects = r.pod<std::uint32_t>();
        a.mana_cost = r.pod<Scalar>();
        a.cooldown_seconds = r.pod<Scalar>();
        a.cast_range = r.pod<Scalar>();
        a.radius = r.pod<Scalar>();
        a.damage = r.pod<Scalar>();
        a.damage_type = r.pod<std::uint32_t>();
        a.heal = r.pod<Scalar>();
        a.modifier = r.pod<std::uint32_t>();
        a.modifier_seconds = r.pod<Scalar>();
        a.max_level = r.pod<std::uint32_t>();
        a.unlock_level = r.pod<std::uint32_t>();
        a.level_step = r.pod<std::uint32_t>();
        a.mana_per_level = r.pod<Scalar>();
        a.cooldown_reduction_per_level = r.pod<Scalar>();
        a.damage_per_level = r.pod<Scalar>();
        a.heal_per_level = r.pod<Scalar>();
        a.modifier_seconds_per_level = r.pod<Scalar>();
        abilities.push_back(std::move(a));
    }
    ModifierCatalog catalog;
    const std::uint64_t mod_count = r.pod<std::uint64_t>();
    if (!r.good || mod_count > kMaxEntries) return nullptr;
    for (std::uint64_t i = 0; i < mod_count && r.good; ++i) {
        ModifierDef d;
        d.id = r.pod<std::uint32_t>();
        d.name = r.str();
        d.duration_seconds = r.pod<Scalar>();
        const std::uint32_t stacking = r.pod<std::uint32_t>();
        d.max_stacks = r.pod<std::int32_t>();
        d.debuff = r.pod<std::uint32_t>() != 0;
        const std::uint32_t dispel = r.pod<std::uint32_t>();
        d.armor_add = r.pod<Scalar>();
        d.magic_resist_add = r.pod<Scalar>();
        d.attack_damage_add = r.pod<Scalar>();
        d.move_speed_pct = r.pod<Scalar>();
        d.attack_speed_pct = r.pod<Scalar>();
        d.state_flags = r.pod<std::uint32_t>();
        d.pulse_interval_seconds = r.pod<Scalar>();
        d.pulse_damage = r.pod<Scalar>();
        const std::uint32_t pulse_type = r.pod<std::uint32_t>();
        if (stacking > static_cast<std::uint32_t>(Stacking::Independent) ||
            dispel > static_cast<std::uint32_t>(DispelLevel::Strong) ||
            pulse_type > static_cast<std::uint32_t>(components::DamageType::Pure)) {
            return nullptr;
        }
        d.stacking = static_cast<Stacking>(stacking);
        d.dispel = static_cast<DispelLevel>(dispel);
        d.pulse_type = static_cast<components::DamageType>(pulse_type);
        catalog.add(d);
    }
    if (!r.good || r.offset != bytes.size()) return nullptr;  // short, or trailing garbage
    return create(std::move(units), std::move(catalog), std::move(abilities), economy);
}

const std::shared_ptr<const GameData>& GameData::builtin() {
    static const std::shared_ptr<const GameData> data = [] {
        std::vector<UnitDef> units;
        UnitDef u;

        u = {};
        u.id = kUnitFootman; u.name = "footman"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
        u.max_health = 140.0; u.attack_damage = 14.0; u.attack_range = 2.5; u.attack_cooldown_seconds = 0.9;
        u.armor = 2.0; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.0;
        u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.25;
        u.bounty_min = u.bounty_max = 125; u.bounty_per_level = 8;  // hero: 125 + 8 x level
        u.xp_bounty = 100;
        u.health_per_level = 90.0; u.damage_per_level = 3.0; u.armor_per_level = 0.3; u.mana_per_level = 30.0;
        u.max_mana = 100.0; u.mana_regen_per_second = 1.0; u.abilities[0] = kAbilityWarCry; u.abilities[1] = kAbilityHammer;
        units.push_back(u);

        u = {};
        u.id = kUnitArcher; u.name = "archer"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
        u.max_health = 90.0; u.attack_damage = 11.0; u.attack_range = 15.0; u.attack_cooldown_seconds = 1.0;
        u.armor = 0.0; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.0;
        u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.3; u.projectile_speed = 30.0;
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
        u.attack_kind = components::AttackProfile::kMelee; u.attack_windup_seconds = 0.4;
        units.push_back(u);

        u = {};
        u.id = kUnitRangedCreep; u.name = "ranged creep"; u.kind = static_cast<std::uint32_t>(components::UnitKind::LaneCreep);
        u.max_health = 300.0; u.attack_damage = 25.0; u.attack_range = 15.0; u.attack_cooldown_seconds = 1.0;
        u.radius = 0.5; u.move_speed = 5.5; u.bounty_min = 43; u.bounty_max = 52; u.xp_bounty = 69;
        u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.5; u.projectile_speed = 30.0;
        units.push_back(u);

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
        abilities.push_back(a);

        return GameData::create(std::move(units), builtin_catalog(), std::move(abilities), EconomyRules{});
    }();
    return data;
}

}  // namespace thalassa::sim
