#pragma once

#include <cstddef>
#include <type_traits>

// ComponentList<Ts...>: a compile-time, ordered list of component types.
//
// thalassa_core stays gameplay-agnostic, so it does not know which components a game uses. A gameplay module
// declares that once as a ComponentList (thalassa/sim/snapshot_components.hpp) and generic code walks it in list
// order: snapshots (save / load), the world checksum built on them, network deltas. One list replaces hand-written
// per-type call sequences that had to be kept in the same order in several places.
//
// The order is part of whatever format is written from the list: walking it never reorders, so a list that only
// grows at its end keeps every existing byte where it was.

namespace thalassa::core::ecs {

// Passed to ComponentList::for_each's callback: `typename decltype(tag)::type` is the component type.
template <typename T>
struct ComponentTag {
    using type = T;
};

namespace detail {

template <typename T, typename... Ts>
inline constexpr bool kListContains = (std::is_same_v<T, Ts> || ...);

template <typename... Ts>
struct AllDistinct : std::true_type {};

template <typename T, typename... Ts>
struct AllDistinct<T, Ts...> : std::bool_constant<!kListContains<T, Ts...> && AllDistinct<Ts...>::value> {};

}  // namespace detail

template <typename... Ts>
struct ComponentList {
    static_assert(detail::AllDistinct<Ts...>::value, "ComponentList: a component type is listed twice");
    static_assert((std::is_trivially_copyable_v<Ts> && ...),
                  "ComponentList: components are stored and serialized as raw bytes (ComponentPool)");

    static constexpr std::size_t size = sizeof...(Ts);

    template <typename T>
    static constexpr bool contains = detail::kListContains<T, Ts...>;

    // Calls fn(ComponentTag<T>{}) once for every listed T, in list order.
    template <typename Fn>
    static constexpr void for_each(Fn&& fn) {
        (fn(ComponentTag<Ts>{}), ...);
    }
};

}  // namespace thalassa::core::ecs
