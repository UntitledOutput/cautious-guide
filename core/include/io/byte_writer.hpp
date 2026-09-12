#pragma once
#include "core/types.hpp"
#include "io/byte_reader.hpp"
#include "math/matrix.hpp"
#include "math/quaternion.hpp"
#include "math/vector.hpp"

#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace filesys
{
    class ByteWriter
    {
    public:
        explicit ByteWriter(bool bigEndian = false) : bigEndian(bigEndian) {}

        template <typename T>
        void write(T v)
        {
            static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "write scalars, not structs");
            const size_t at = data.size();
            data.resize(at + sizeof(T));
            store(at, v);
        }

        template <typename T>
        void write_at(size_t at, T v)
        {
            static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "write scalars, not structs");
            if (at > data.size() || data.size() - at < sizeof(T))
                throw std::runtime_error("write past end of data");
            store(at, v);
        }

        template <typename T>
        size_t reserve()
        {
            const size_t at = data.size();
            write(T{});
            return at;
        }

        template <typename Range>
        void write_list(const Range& values)
        {
            for (const auto& v : values)
                write(v);
        }

        void write_bytes(std::span<const byte> bytes) { data.insert(data.end(), bytes.begin(), bytes.end()); }

        void write_zeros(size_t count) { data.resize(data.size() + count, byte{0}); }

        void align(size_t alignment)
        {
            if (alignment > 1 && data.size() % alignment)
                write_zeros(alignment - data.size() % alignment);
        }

        template <typename Len = u16>
        void write_string(std::string_view s)
        {
            static_assert(std::is_unsigned_v<Len>, "string length prefix must be unsigned");
            if (s.size() > std::numeric_limits<Len>::max())
                throw std::runtime_error("string too long for length prefix");
            write(Len(s.size()));
            write_bytes({reinterpret_cast<const byte*>(s.data()), s.size()});
        }

        void write_cstring(std::string_view s)
        {
            write_bytes({reinterpret_cast<const byte*>(s.data()), s.size()});
            write<u8>(0);
        }

        void write_vec2(const math::vec2& v)
        {
            write(v.x);
            write(v.y);
        }

        void write_vec3(const math::vec3& v)
        {
            write(v.x);
            write(v.y);
            write(v.z);
        }

        void write_vec4(const math::vec4& v)
        {
            write(v.x);
            write(v.y);
            write(v.z);
            write(v.w);
        }

        void write_quat(const math::quat& q)
        {
            write(q.x);
            write(q.y);
            write(q.z);
            write(q.w);
        }

        void write_mat4(const math::mat4& m)
        {
            for (int i = 0; i < 4; ++i)
                write_vec4(m[i]);
        }

        void write_mat3(const math::mat4& m)
        {
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 4; ++col)
                    write(m[col][row]);
        }

        void magic(const char (&m)[5]) { write_bytes({reinterpret_cast<const byte*>(m), 4}); }

        std::span<const byte> span() const { return data; }

        const byte* bytes() const { return data.data(); }

        size_t position() const { return data.size(); }

        size_t size() const { return data.size(); }

        void reserve_capacity(size_t n) { data.reserve(n); }

        void clear() { data.clear(); }

        std::vector<byte> take() { return std::exchange(data, {}); }

        bool bigEndian;

    private:
        template <typename T>
        void store(size_t at, T v)
        {
            if (bigEndian && sizeof(T) > 1)
                v = swap_bytes(v);
            std::memcpy(data.data() + at, &v, sizeof(T));
        }

        std::vector<byte> data;
    };
}
