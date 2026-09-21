#pragma once

#include "core/types.hpp"

#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace filesys
{
    class ByteBlob
    {
    public:
        ByteBlob() = default;

        ByteBlob(std::vector<byte> bytes)
        {
            auto held = std::make_shared<const std::vector<byte>>(std::move(bytes));
            view = *held;
            owner = std::move(held);
        }

        ByteBlob(std::span<const byte> bytes, std::shared_ptr<const void> keepAlive)
            : owner(std::move(keepAlive))
            , view(bytes)
        {
        }

        const byte* data() const { return view.data(); }
        size_t size() const { return view.size(); }
        bool empty() const { return view.empty(); }
        const byte* begin() const { return view.data(); }
        const byte* end() const { return view.data() + view.size(); }
        const byte& operator[](size_t i) const { return view[i]; }
        operator std::span<const byte>() const { return view; }

    private:
        std::shared_ptr<const void> owner;
        std::span<const byte> view;
    };
}
