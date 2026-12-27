#pragma once

#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Contracts/ComponentView.hpp>
#include <Alpha/Engine/detail/MaterialClass.hpp>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace Alpha::Engine::detail {

template<class T> consteval std::size_t vectorWidth() {
    if constexpr (std::same_as<T, Vec3>) return 3;
    else if constexpr (requires { typename T::value_type; std::tuple_size<T>::value; }) {
        using Element = typename T::value_type;
        if constexpr (std::floating_point<Element>) {
            constexpr auto n = std::tuple_size_v<T>;
            if constexpr (n >= 2 && n <= 4 && std::same_as<T, std::array<Element, n>>) return n;
        }
    }
    return 0;
}

template<class T> inline constexpr bool uniformList = false;
template<class T, std::size_t N> inline constexpr bool uniformList<std::array<T, N>> = true;
template<class T, class A> inline constexpr bool uniformList<std::vector<T, A>> = true;

template<class T> consteval bool uniformBlock() {
    if constexpr (uniformList<T>) return uniformBlock<typename T::value_type>();
    else return std::is_arithmetic_v<T> || std::same_as<T, Vec3>;
}

template<class T> bool packBlock(const T& source, FieldBlock& block, std::size_t& row) noexcept {
    if constexpr (std::same_as<T, Vec3>) {
        return block.columns == 3 && packBlock(std::array{source.x, source.y, source.z}, block, row);
    } else if constexpr (std::is_arithmetic_v<typename T::value_type>) {
        using Item = typename T::value_type;
        if (block.columns > 1 && source.size() != block.columns) return false;
        if (row >= block.rows || source.size() > (block.rows - row) * block.columns) return false;
        std::size_t column{};
        for (const Item value : source) {
            auto& word = block.words[row * 4 + column];
            if constexpr (std::floating_point<Item>) {
                if (block.scalar != FieldKind::Float || !std::isfinite(static_cast<float>(value))) return false;
                word = std::bit_cast<std::uint32_t>(static_cast<float>(value));
            } else if constexpr (std::same_as<Item, bool>) {
                if (block.scalar != FieldKind::Bool) return false;
                word = value;
            } else {
                if (block.scalar != FieldKind::Int || static_cast<long double>(value) < INT32_MIN ||
                    static_cast<long double>(value) > INT32_MAX) return false;
                word = static_cast<std::uint32_t>(value);
            }
            if (++column == block.columns) { column = 0; ++row; }
        }
    } else {
        for (const auto& item : source) if (!packBlock(item, block, row)) return false;
    }
    return true;
}

template<class T> consteval auto componentFields() {
    using namespace std::meta;
    static constexpr auto members = std::define_static_array(
        nonstatic_data_members_of(^^T, access_context::unprivileged()));
    struct Table {
        std::array<ComponentField, members.size() + MaterialClass<T>> entries{};
        std::size_t used{};
    } table;
    if constexpr (MaterialClass<T>) {
        table.entries[table.used++] = {"", FieldKind::Material,
            [](const void*, FieldValue& out) noexcept {
                out.material = &classMaterial<T>();
                return true;
            }};
    }
    template for (constexpr auto member : members) {
        using Field = [:type_of(member):];
        using U = std::remove_cv_t<Field>;
        if constexpr (has_identifier(member) && !is_bit_field(member) && !std::is_volatile_v<Field> &&
                      !std::is_reference_v<Field>) {
            constexpr auto width = vectorWidth<U>();
            constexpr auto name = std::define_static_string(identifier_of(member));
            if constexpr (std::same_as<U, std::string> || std::same_as<U, AssetRef<Texture>>) {
                table.entries[table.used++] = {name, FieldKind::Texture,
                    [](const void* p, FieldValue& out) noexcept {
                        const auto& field = static_cast<const T*>(p)->[:member:];
                        if constexpr (std::same_as<U, std::string>) {
                            out.text = field.data();
                            out.length = field.size();
                        } else {
                            out.text = field.path.data();
                            out.length = field.path.size();
                        }
                        return true;
                    }};
            } else if constexpr (requires(const U& value, FieldBlock& block) {
                { value.writeUniformBlock(block) } noexcept -> std::same_as<bool>;
            }) {
                table.entries[table.used++] = {name, FieldKind::Block,
                    [](const void* p, FieldValue& out) noexcept {
                        return out.block && (static_cast<const T*>(p)->[:member:]).writeUniformBlock(*out.block);
                    }};
            } else if constexpr (uniformList<U> && !width && uniformBlock<U>()) {
                table.entries[table.used++] = {name, FieldKind::Block,
                    [](const void* p, FieldValue& out) noexcept {
                        std::size_t row{};
                        return out.block && out.block->words && packBlock(static_cast<const T*>(p)->[:member:], *out.block, row) &&
                               row == out.block->rows;
                    }};
            } else if constexpr (std::integral<U> && sizeof(U) <= 8) {
                table.entries[table.used++] = {name, std::same_as<U, bool> ? FieldKind::Bool : FieldKind::Int,
                    [](const void* p, FieldValue& out) noexcept {
                        const auto value = static_cast<const T*>(p)->[:member:];
                        if constexpr (std::is_signed_v<U>) {
                            if (value < INT32_MIN || value > INT32_MAX) return false;
                        } else if (value > static_cast<std::uint32_t>(INT32_MAX)) return false;
                        out.integer = static_cast<std::int32_t>(value);
                        return true;
                    }};
            } else if constexpr (std::floating_point<U> || width) {
                constexpr auto kind = width == 2 ? FieldKind::Vec2 : width == 3 ? FieldKind::Vec3 :
                                      width == 4 ? FieldKind::Vec4 : FieldKind::Float;
                table.entries[table.used++] = {name, kind,
                    [](const void* p, FieldValue& out) noexcept {
                        const auto& value = static_cast<const T*>(p)->[:member:];
                        if constexpr (std::same_as<U, Vec3>) {
                            out.numbers[0] = value.x;
                            out.numbers[1] = value.y;
                            out.numbers[2] = value.z;
                        } else if constexpr (width) {
                            for (std::size_t i = 0; i < width; ++i)
                                out.numbers[i] = static_cast<float>(value[i]);
                        } else out.numbers[0] = static_cast<float>(value);
                        for (float f : out.numbers) if (!std::isfinite(f)) return false;
                        return true;
                    }};
            }
        }
    }
    return table;
}

template<class T> ComponentReader reflectedReader(const T& instance) {
    static constexpr auto fields = componentFields<T>();
    return {&instance, [](const void* context, const char* name) noexcept -> ComponentView {
        if (!name || std::string_view(name) != componentType<T>) return {};
        return {context, fields.entries.data(), fields.used, &fields};
    }, 1, [](const void*, std::size_t index, const char** alias) noexcept -> const char* {
        if (alias) *alias = nullptr;
        return index == 0 ? componentType<T> : nullptr;
    }};
}
}
