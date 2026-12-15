#pragma once

#include "core/types.hpp"
#include "io/byte_blob.hpp"
#include "io/mapped_file.hpp"

#include <array>
#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#define SERIAL_FIELDS(Type, ...)                                                                                       \
    template <>                                                                                                        \
    struct serial::Fields<Type>                                                                                        \
    {                                                                                                                  \
        static constexpr bool present = true;                                                                          \
        template <class Archive, class Value>                                                                          \
        static void visit(Archive& a, Value& v)                                                                        \
        {                                                                                                              \
            a(__VA_ARGS__);                                                                                            \
        }                                                                                                              \
    };

namespace serial
{
    constexpr size_t blob_alignment = 16;

    template <class T>
    struct Fields
    {
        static constexpr bool present = false;
    };

    template <class T>
    struct IsSpan : std::false_type
    {
    };
    template <class T>
    struct IsSpan<std::span<T>> : std::true_type
    {
    };

    template <class T>
    constexpr bool is_plain = std::is_trivially_copyable_v<T> && !Fields<T>::present && !IsSpan<T>::value &&
                              !std::is_pointer_v<T>;

    class Writer
    {
    public:
        std::vector<byte> out;

        template <class... Ts>
        void operator()(const Ts&... values)
        {
            (write(values), ...);
        }

        void align(size_t to) { out.resize((out.size() + to - 1) / to * to); }

        void raw(const void* data, size_t size)
        {
            const byte* p = static_cast<const byte*>(data);
            out.insert(out.end(), p, p + size);
        }

        void write(const std::string& s)
        {
            write(u32(s.size()));
            raw(s.data(), s.size());
        }

        void write(const std::u16string& s)
        {
            write(u32(s.size()));
            raw(s.data(), s.size() * sizeof(char16_t));
        }

        void write(std::span<const byte> bytes)
        {
            write(u64(bytes.size()));
            align(blob_alignment);
            raw(bytes.data(), bytes.size());
        }

        void write(const filesys::ByteBlob& blob) { write(std::span<const byte>(blob)); }

        void write(const std::vector<bool>& v)
        {
            write(u64(v.size()));
            for (bool b : v)
                out.push_back(b ? 1 : 0);
        }

        template <class T>
        void write(const std::vector<T>& v)
        {
            write(u64(v.size()));
            if constexpr (is_plain<T>)
            {
                align(blob_alignment);
                raw(v.data(), v.size() * sizeof(T));
            }
            else
                for (const T& item : v)
                    write(item);
        }

        template <class T, size_t N>
            requires(!is_plain<std::array<T, N>>)
        void write(const std::array<T, N>& v)
        {
            for (const T& item : v)
                write(item);
        }

        template <class K, class V, class H, class E, class A>
        void write(const std::unordered_map<K, V, H, E, A>& map)
        {
            write(u64(map.size()));
            for (const auto& [key, value] : map)
            {
                write(key);
                write(value);
            }
        }

        template <class... Ts>
        void write(const std::variant<Ts...>& v)
        {
            write(u32(v.index()));
            std::visit([this](const auto& item) { write(item); }, v);
        }

        template <class T>
            requires(is_plain<T> || Fields<T>::present)
        void write(const T& value)
        {
            if constexpr (Fields<T>::present)
                Fields<T>::visit(*this, value);
            else
                raw(&value, sizeof(T));
        }
    };

    class Reader
    {
    public:
        explicit Reader(std::span<const byte> _bytes, std::shared_ptr<const void> _owner = {})
            : bytes(_bytes)
            , owner(std::move(_owner))
        {
        }

        template <class... Ts>
        void operator()(Ts&... values)
        {
            (read(values), ...);
        }

        void align(size_t to) { at = (at + to - 1) / to * to; }

        std::span<const byte> take(size_t size)
        {
            if (at > bytes.size() || size > bytes.size() - at)
                throw std::runtime_error("asset pack: entry is truncated");
            const auto part = bytes.subspan(at, size);
            at += size;
            return part;
        }

        void raw(void* dst, size_t size)
        {
            const auto part = take(size);
            if (size > 0)
                std::memcpy(dst, part.data(), size);
        }

        void read(std::string& s)
        {
            const auto part = take(get<u32>());
            s.assign(reinterpret_cast<const char*>(part.data()), part.size());
        }

        void read(std::u16string& s)
        {
            const u32 count = get<u32>();
            const auto part = take(size_t(count) * sizeof(char16_t));
            s.resize(count);
            if (count > 0)
                std::memcpy(s.data(), part.data(), part.size());
        }

        void read(std::span<const byte>& view)
        {
            const u64 size = get<u64>();
            align(blob_alignment);
            view = take(size_t(size));
        }

        void read(filesys::ByteBlob& blob)
        {
            std::span<const byte> view;
            read(view);
            if (owner)
            {
                filesys::prefault(view);
                blob = {view, owner};
            }
            else
                blob = std::vector<byte>(view.begin(), view.end());
        }

        void read(std::vector<bool>& v)
        {
            const auto part = take(size_t(get<u64>()));
            v.assign(part.size(), false);
            for (size_t i = 0; i < part.size(); ++i)
                v[i] = part[i] != 0;
        }

        template <class T>
        void read(std::vector<T>& v)
        {
            const u64 count = get<u64>();
            if (count > bytes.size())
                throw std::runtime_error("asset pack: bad element count");
            v.resize(size_t(count));
            if constexpr (is_plain<T>)
            {
                align(blob_alignment);
                raw(v.data(), size_t(count) * sizeof(T));
            }
            else
                for (T& item : v)
                    read(item);
        }

        template <class T, size_t N>
            requires(!is_plain<std::array<T, N>>)
        void read(std::array<T, N>& v)
        {
            for (T& item : v)
                read(item);
        }

        template <class K, class V, class H, class E, class A>
        void read(std::unordered_map<K, V, H, E, A>& map)
        {
            const u64 count = get<u64>();
            if (count > bytes.size())
                throw std::runtime_error("asset pack: bad element count");
            map.clear();
            map.reserve(size_t(count));
            for (u64 i = 0; i < count; ++i)
            {
                K key{};
                V value{};
                read(key);
                read(value);
                map.emplace(std::move(key), std::move(value));
            }
        }

        template <class... Ts>
        void read(std::variant<Ts...>& v)
        {
            const u32 index = get<u32>();
            u32 i = 0;
            const bool known = ((i++ == index ? (read(v.template emplace<Ts>()), true) : false) || ...);
            if (!known)
                throw std::runtime_error("asset pack: bad variant");
        }

        template <class T>
            requires(is_plain<T> || Fields<T>::present)
        void read(T& value)
        {
            if constexpr (Fields<T>::present)
                Fields<T>::visit(*this, value);
            else
                raw(&value, sizeof(T));
        }

        template <class T>
        T get()
        {
            T value{};
            read(value);
            return value;
        }

    private:
        std::span<const byte> bytes;
        std::shared_ptr<const void> owner;
        size_t at = 0;
    };

    class LayoutHash
    {
    public:
        u32 value = 2166136261u;

        template <class... Ts>
        void operator()(const Ts&... values)
        {
            (add(values), ...);
        }

        template <class T>
        void add(const T&)
        {
            add_type<T>();
        }

        template <class T>
        void add_type()
        {
            const size_t id = typeid(T).hash_code();
            for (size_t s : seen)
                if (s == id)
                    return mix(1);
            if constexpr (Fields<T>::present)
            {
                seen.push_back(id);
                const T value{};
                mix(2);
                Fields<T>::visit(*this, value);
                mix(3);
            }
            else
                expand(static_cast<const T*>(nullptr));
        }

    private:
        std::vector<size_t> seen;

        void mix(u32 v) { value = (value ^ v) * 16777619u; }

        template <class T>
        void expand(const T*)
        {
            mix(is_plain<T> ? u32(sizeof(T)) * 8 + 4 : 5);
        }

        template <class T>
        void expand(const std::vector<T>*)
        {
            mix(6);
            add_type<T>();
        }

        template <class T, size_t N>
        void expand(const std::array<T, N>*)
        {
            mix(7 + u32(N) * 16);
            add_type<T>();
        }

        template <class K, class V, class H, class E, class A>
        void expand(const std::unordered_map<K, V, H, E, A>*)
        {
            mix(8);
            add_type<K>();
            add_type<V>();
        }

        template <class... Ts>
        void expand(const std::variant<Ts...>*)
        {
            mix(9);
            (add_type<Ts>(), ...);
        }
    };

    template <class T>
    u32 layout_hash()
    {
        static const u32 hash = []
        {
            LayoutHash h;
            h.add_type<T>();
            return h.value;
        }();
        return hash;
    }
}
