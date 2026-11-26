#pragma once
#include "core/types.hpp"

#include <span>
#include <string>
#include <vector>

namespace bflan
{
    enum class TagKind : u8
    {
        PaneSrt,
        Visibility,
        VertexColor,
        MaterialColor,
        TextureSrt,
        TexturePattern,
        FontShadow,
        AlphaCompare,
        Other
    };

    enum class EntryKind : u8
    {
        Pane = 0,
        Material = 1
    };

    struct Key
    {
        float frame = 0.0f;
        float value = 0.0f;
        float slope = 0.0f;
    };

    struct Curve
    {
        u8 index = 0;
        u8 target = 0;
        bool step = false;
        std::vector<Key> keys;

        float sample(float frame) const;
    };

    struct Tag
    {
        TagKind kind = TagKind::Other;
        std::vector<Curve> curves;
    };

    struct Entry
    {
        std::string name;
        EntryKind kind = EntryKind::Pane;
        std::vector<Tag> tags;
    };

    struct Animation
    {
        std::string name;
        std::vector<std::string> groups;
        u16 frames = 0;
        bool loop = false;
        std::vector<std::string> textures;
        std::vector<Entry> entries;
    };

    bool parse(std::span<const byte> data, Animation& out);
}