#include <concepts>
#include <type_traits>
#include <utility>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/game_data.hpp"

// The byte format of GameData (hashed, embedded in replays, compared in the handshake). fields() below lists the fields of
// every row type once, in wire order; Writer and Reader both walk that list, so writing and reading cannot disagree. A new
// field: add it to its row's list and bump kDataFormat (docs/PROJECT_STATE.md, the table of formats, has the history).

namespace thalassa::sim {

using core::Scalar;

namespace {

constexpr std::uint32_t kDataMagic = 0x44474854u;  // "THGD"
constexpr std::uint32_t kDataFormat = 22;
constexpr std::uint64_t kMaxRows = 100000;  // per table
constexpr std::uint64_t kMaxLevels = 100;   // per level table (EconomyRules)

// The highest value of every enum in the format: a byte pattern above it is refused, never cast.
constexpr std::uint32_t max_value(Stacking) { return static_cast<std::uint32_t>(Stacking::Independent); }
constexpr std::uint32_t max_value(DispelLevel) { return static_cast<std::uint32_t>(DispelLevel::Strong); }
constexpr std::uint32_t max_value(components::DamageType) { return static_cast<std::uint32_t>(components::DamageType::Pure); }
constexpr std::uint32_t max_value(RuleSet) { return kRuleSetCount - 1; }

// `Row` is T for the reader, const T for the writer.
template <typename Row, typename T>
concept RowOf = std::same_as<std::remove_const_t<Row>, T>;

template <typename Ar, RowOf<EconomyRules> Row>
void fields(Ar& ar, Row& row) {
    ar(row.start_gold, row.income_gold, row.income_interval_seconds, row.xp_share_radius, row.hero_xp_victim_factor,
       row.backpack_swap_seconds, row.sell_percent, row.full_refund_seconds, row.tree_regrow_seconds,
       row.neutral_leash_radius, row.neutral_camp_radius, row.neutral_first_spawn_seconds,
       row.neutral_respawn_seconds, row.lane_creep_aggro_radius, row.lane_creep_aggro_seconds,
       row.lane_creep_give_up_seconds, row.lane_creep_leash_radius, row.lane_first_wave_seconds,
       row.lane_wave_interval_seconds, row.lane_waypoint_reach, row.level_xp, row.respawn_seconds,
       row.multi_kill_window_seconds, row.attack_range_buffer, row.uphill_miss_chance, row.courier_unit,
       row.courier_respawn_seconds, row.courier_reach, row.item_reach, row.fountain_radius,
       row.fountain_health_regen_pct, row.fountain_mana_regen_pct, row.buyback_base_cost,
       row.buyback_net_worth_divisor, row.buyback_cooldown_seconds);
}

template <typename Ar, RowOf<RtsRules> Row>
void fields(Ar& ar, Row& row) {
    ar(row.start_resources, row.start_building, row.start_worker, row.start_workers, row.max_supply,
       row.gather_amount, row.gather_seconds, row.harvest_reach, row.field_search_radius, row.build_reach,
       row.build_wait_seconds, row.construction_start_health, row.cancel_refund_percent);
}

template <typename Ar, RowOf<VisionRules> Row>
void fields(Ar& ar, Row& row) {
    ar(row.enabled, row.cell_size, row.day_seconds, row.night_seconds, row.default_day_range,
       row.default_night_range, row.trees_block_sight, row.high_ground_blocks_sight);
}

template <typename Ar, RowOf<UnitDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.kind, row.name, row.max_health, row.attack_damage, row.attack_range, row.attack_cooldown_seconds,
       row.armor, row.magic_resist, row.radius, row.move_speed, row.attack_kind, row.attack_windup_seconds,
       row.attack_backswing_seconds, row.projectile_speed, row.bounty_min, row.bounty_max, row.team_bounty,
       row.bounty_per_level, row.xp_bounty, row.health_per_level, row.mana_per_level, row.damage_per_level,
       row.armor_per_level, row.max_mana, row.mana_regen_per_second, row.abilities, row.vision_day,
       row.vision_night, row.acquisition_range, row.footprint_half_x, row.footprint_half_y, row.flags, row.cost,
       row.build_seconds, row.supply_cost, row.supply_provided, row.produces, row.spellbook);
}

template <typename Ar, RowOf<AbilityDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.name, row.target, row.affects, row.mana_cost, row.cooldown_seconds, row.cast_range, row.radius,
       row.damage, row.damage_type, row.heal, row.modifier, row.modifier_seconds, row.max_level, row.unlock_level,
       row.level_step, row.mana_per_level, row.cooldown_reduction_per_level, row.damage_per_level,
       row.heal_per_level, row.modifier_seconds_per_level, row.modifier_stacks, row.modifier_stacks_per_level,
       row.cast_point_seconds, row.leap_speed, row.flags);
}

template <typename Ar, RowOf<ModifierDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.name, row.duration_seconds, row.stacking, row.max_stacks, row.debuff, row.dispel, row.armor_add,
       row.magic_resist_add, row.attack_damage_add, row.move_speed_pct, row.attack_speed_pct, row.state_flags,
       row.pulse_interval_seconds, row.pulse_damage, row.pulse_type, row.attack_damage_pct, row.mana_cost_pct,
       row.cooldown_pct, row.health_regen_pct, row.mana_regen_pct, row.breaks_on_damage);
}

template <typename Ar, RowOf<ItemDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.name, row.cost, row.shops, row.bonus_damage, row.bonus_armor, row.bonus_magic_resist,
       row.bonus_health, row.bonus_mana, row.health_regen, row.mana_regen, row.move_speed_pct, row.attack_speed_pct,
       row.ability, row.charges);
}

template <typename Ar, RowOf<CampDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.name, row.units);
}

template <typename Ar, RowOf<WaveDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.name, row.units);
}

template <typename Ar, RowOf<RuneDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.name, row.modifier, row.modifier_seconds, row.heal, row.mana, row.team_gold,
       row.team_gold_per_minute);
}

template <typename Ar, RowOf<RuneSpawnDef> Row>
void fields(Ar& ar, Row& row) {
    ar(row.id, row.name, row.spot_kind, row.spots, row.first_seconds, row.interval_seconds, row.last_seconds,
       row.runes);
}

class Writer {
public:
    template <typename... Fields>
    void operator()(const Fields&... values) {
        (write(values), ...);
    }
    template <typename T>
    void rows(const std::vector<T>& table) {
        bytes_.write_u64(table.size());
        for (const T& row : table) fields(*this, row);
    }
    void rows(const ModifierCatalog& catalog) {
        bytes_.write_u64(catalog.size());
        for (const auto& [id, row] : catalog.all()) fields(*this, row);
    }
    [[nodiscard]] const std::vector<std::byte>& bytes() const noexcept { return bytes_.bytes(); }

private:
    template <typename T>
        requires std::is_arithmetic_v<T>
    void write(const T& value) {
        bytes_.write_pod(value);
    }
    void write(const bool& value) { bytes_.write_u32(value ? 1u : 0u); }
    template <typename T>
        requires std::is_enum_v<T>
    void write(const T& value) {
        bytes_.write_u32(static_cast<std::uint32_t>(value));
    }
    void write(const std::string& value) {
        bytes_.write_u32(static_cast<std::uint32_t>(value.size()));
        if (!value.empty()) bytes_.write_bytes(value.data(), value.size());
    }
    template <typename T, std::size_t N>
    void write(const T (&values)[N]) {
        for (const T& value : values) write(value);
    }
    template <typename T>
    void write(const std::vector<T>& values) {
        bytes_.write_u64(values.size());
        for (const T& value : values) write(value);
    }

    core::serialization::ByteWriter bytes_;
};

// Safe on untrusted bytes: after the first bad value every read gives zeros and good() stays false.
class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) : bytes_(bytes) {}

    template <typename... Fields>
    void operator()(Fields&... values) {
        (read(values), ...);
    }
    template <typename T>
    void rows(std::vector<T>& table) {
        each_row<T>([&table](T&& row) { table.push_back(std::move(row)); });
    }
    void rows(ModifierCatalog& catalog) {
        each_row<ModifierDef>([&catalog](ModifierDef&& row) { catalog.add(row); });
    }
    [[nodiscard]] bool good() const noexcept { return ok_ && bytes_.good(); }
    [[nodiscard]] bool at_end() const noexcept { return bytes_.at_end(); }

private:
    template <typename T, typename Add>
    void each_row(const Add& add) {
        const std::uint64_t count = read_count(kMaxRows);
        for (std::uint64_t i = 0; i < count && good(); ++i) {
            T row;
            fields(*this, row);
            add(std::move(row));
        }
    }
    std::uint64_t read_count(std::uint64_t max) {
        const auto count = bytes_.read_pod<std::uint64_t>();
        ok_ = ok_ && count <= max;
        return good() ? count : 0;
    }

    template <typename T>
        requires std::is_arithmetic_v<T>
    void read(T& value) {
        value = bytes_.read_pod<T>();
    }
    void read(bool& value) {
        const auto raw = bytes_.read_pod<std::uint32_t>();
        ok_ = ok_ && raw <= 1u;
        value = raw != 0;
    }
    template <typename T>
        requires std::is_enum_v<T>
    void read(T& value) {
        const auto raw = bytes_.read_pod<std::uint32_t>();
        ok_ = ok_ && raw <= max_value(T{});
        if (good()) value = static_cast<T>(raw);
    }
    void read(std::string& value) { value = bytes_.read_string(kMaxNameBytes); }
    template <typename T, std::size_t N>
    void read(T (&values)[N]) {
        for (T& value : values) read(value);
    }
    template <typename T>
    void read(std::vector<T>& values) {
        const std::uint64_t count = read_count(kMaxLevels);
        values.assign(static_cast<std::size_t>(count), T{});
        for (T& value : values) read(value);
    }

    core::serialization::SafeByteReader bytes_;
    bool ok_ = true;
};

// The whole format after the header.
template <typename Ar, RowOf<GameDataTables> Tables>
void all_tables(Ar& ar, Tables& tables) {
    fields(ar, tables.economy);
    ar(tables.rule_set);
    fields(ar, tables.rts);
    fields(ar, tables.vision);
    ar.rows(tables.units);
    ar.rows(tables.abilities);
    ar.rows(tables.modifiers);
    ar.rows(tables.items);
    ar.rows(tables.camps);
    ar.rows(tables.waves);
    ar.rows(tables.runes);
    ar.rows(tables.rune_spawns);
}

}  // namespace

std::vector<std::byte> GameData::serialize() const {
    Writer writer;
    writer(kDataMagic, kDataFormat);
    const GameDataTables all = tables();
    all_tables(writer, all);
    return writer.bytes();
}

std::shared_ptr<const GameData> GameData::deserialize(std::span<const std::byte> bytes) {
    Reader reader(bytes);
    std::uint32_t magic = 0;
    std::uint32_t format = 0;
    reader(magic, format);
    if (magic != kDataMagic || format != kDataFormat) return nullptr;
    GameDataTables all;
    all_tables(reader, all);
    if (!reader.good() || !reader.at_end()) return nullptr;  // malformed, short, or trailing garbage
    return create(std::move(all));
}

}  // namespace thalassa::sim
