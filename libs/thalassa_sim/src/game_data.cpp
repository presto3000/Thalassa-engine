#include "thalassa/sim/game_data.hpp"

#include <cmath>
#include <cstring>

#include "thalassa/core/serialization/byte_stream.hpp"

namespace thalassa::sim {

using core::Scalar;

namespace {

constexpr std::uint32_t kDataMagic = 0x44474854u;  // "THGD"
constexpr std::uint32_t kDataFormat = 1;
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
    return true;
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

std::shared_ptr<const GameData> GameData::create(std::vector<UnitDef> units, ModifierCatalog modifiers) {
    auto data = std::shared_ptr<GameData>(new GameData());
    for (UnitDef& u : units) {
        if (!valid(u)) return nullptr;
        if (!data->units_.emplace(u.id, std::move(u)).second) return nullptr;  // duplicate id
    }
    for (const auto& [id, d] : modifiers.all()) {
        if (id != d.id || !valid(d)) return nullptr;
    }
    data->modifiers_ = std::move(modifiers);
    const std::vector<std::byte> blob = data->serialize();
    data->hash_ = fnv1a(blob);
    return data;
}

std::vector<std::byte> GameData::serialize() const {
    core::serialization::ByteWriter w;
    w.write_u32(kDataMagic);
    w.write_u32(kDataFormat);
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
        units.push_back(std::move(u));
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
    return create(std::move(units), std::move(catalog));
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
        units.push_back(u);

        u = {};
        u.id = kUnitArcher; u.name = "archer"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
        u.max_health = 90.0; u.attack_damage = 11.0; u.attack_range = 15.0; u.attack_cooldown_seconds = 1.0;
        u.armor = 0.0; u.magic_resist = 0.25; u.radius = 0.5; u.move_speed = 6.0;
        u.attack_kind = components::AttackProfile::kRanged; u.attack_windup_seconds = 0.3; u.projectile_speed = 30.0;
        units.push_back(u);

        u = {};
        u.id = kUnitScout; u.name = "scout"; u.kind = static_cast<std::uint32_t>(components::UnitKind::Hero);
        u.max_health = 100.0; u.attack_damage = 12.0; u.attack_range = 15.0; u.attack_cooldown_seconds = 0.8;
        u.radius = 0.5; u.move_speed = 8.0;
        units.push_back(u);

        return GameData::create(std::move(units), builtin_catalog());
    }();
    return data;
}

}  // namespace thalassa::sim
