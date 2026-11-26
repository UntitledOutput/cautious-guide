#pragma once
#include "core/types.hpp"
#include "math/vector.hpp"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bflyt
{
    using Color = std::array<u8, 4>;

    enum class PaneKind : u8
    {
        Null,
        Picture,
        Text,
        Window,
        Part,
        Bounding,
        Capture
    };

    enum PaneFlags : u8
    {
        Visible = 1 << 0,
        InfluencedAlpha = 1 << 1,
        LocationAdjust = 1 << 2
    };

    struct TexMap
    {
        u16 texture = 0;
        u8 wrapS = 0, wrapT = 0;
        u8 filterMin = 1, filterMag = 1;
    };

    struct TexSrt
    {
        math::vec2 translate{0, 0};
        float rotate = 0.0f;
        math::vec2 scale{1, 1};
    };

    struct TevStage
    {
        u8 colorMode = 1, alphaMode = 1;
    };

    struct BlendMode
    {
        u8 op = 1, src = 4, dst = 5, logic = 0;
    };

    struct Material
    {
        std::string name;
        Color black{0, 0, 0, 0};
        Color white{255, 255, 255, 255};
        std::vector<TexMap> texMaps;
        std::vector<TexSrt> texSrts;
        std::vector<u8> texGenSources;
        std::vector<TevStage> tevStages;
        bool textureOnly = false;
        bool hasAlphaCompare = false;
        u8 alphaFunc = 7;
        float alphaRef = 0.0f;
        bool hasBlend = false;
        BlendMode blend;
        bool hasAlphaBlend = false;
        BlendMode alphaBlend;
        bool hasFontShadow = false;
        Color fontShadowBlack{0, 0, 0, 255};
        Color fontShadowWhite{255, 255, 255, 255};
    };

    struct UserData
    {
        std::string name;
        std::string text;
        std::vector<int> ints;
        std::vector<float> floats;
    };

    struct WindowFrame
    {
        u16 material = 0xFFFF;
        u8 flip = 0;
    };

    enum class WindowKind : u8
    {
        Around,
        Horizontal,
        HorizontalNoContent
    };

    struct PartOverride
    {
        std::string pane;
        int replacement = -1;
    };

    struct Pane
    {
        PaneKind kind = PaneKind::Null;
        std::string name;
        u8 flags = Visible;
        u8 origin = 0;
        u8 alpha = 255;
        math::vec3 translate{0, 0, 0};
        math::vec3 rotate{0, 0, 0};
        math::vec2 scale{1, 1};
        math::vec2 size{0, 0};

        std::array<Color, 4> vertexColors{Color{255, 255, 255, 255}, Color{255, 255, 255, 255},
                                          Color{255, 255, 255, 255}, Color{255, 255, 255, 255}};
        u16 material = 0xFFFF;
        std::vector<std::array<math::vec2, 4>> texCoords;

        u16 font = 0;
        u8 textPosition = 0;
        u8 textAlign = 0;
        u8 textFlags = 0;
        float italicRatio = 0.0f;
        Color textTop{255, 255, 255, 255};
        Color textBottom{255, 255, 255, 255};
        math::vec2 fontSize{0, 0};
        float charSpace = 0.0f;
        float lineSpace = 0.0f;
        bool textShadow = false;
        math::vec2 shadowOffset{0, 0};
        math::vec2 shadowScale{1, 1};
        Color shadowTop{0, 0, 0, 255};
        Color shadowBottom{0, 0, 0, 255};
        std::u16string text;
        std::string textId;

        std::string partLayout;
        math::vec2 partMagnify{1, 1};
        std::vector<PartOverride> partOverrides;

        std::array<float, 4> windowInflation{0, 0, 0, 0};
        std::array<float, 4> windowFrameSize{0, 0, 0, 0};
        u8 windowFlags = 0;
        std::vector<WindowFrame> windowFrames;

        std::vector<UserData> userData;

        int parent = -1;
        std::vector<int> children;

        const UserData* user(std::string_view key) const
        {
            for (const UserData& u : userData)
                if (u.name == key)
                    return &u;
            return nullptr;
        }

        WindowKind window_kind() const { return WindowKind((windowFlags >> 2) & 3); }
        bool window_one_material() const { return (windowFlags & 1) != 0; }

        bool visible() const { return (flags & Visible) != 0; }
        int origin_x() const { return origin & 3; }
        int origin_y() const { return (origin >> 2) & 3; }
        int parent_origin_x() const { return (origin >> 4) & 3; }
        int parent_origin_y() const { return (origin >> 6) & 3; }
        int text_origin_x() const { return textPosition & 3; }
        int text_origin_y() const { return (textPosition >> 2) & 3; }
    };

    struct Group
    {
        std::string name;
        std::vector<std::string> panes;
        int parent = -1;
    };

    struct Layout
    {
        std::string name;
        math::vec2 screenSize{1280, 720};
        bool centered = true;
        std::vector<std::string> textures;
        std::vector<std::string> fonts;
        std::vector<Material> materials;
        std::vector<Pane> panes;
        std::vector<Pane> overridePanes;
        std::vector<Group> groups;

        int find_pane(std::string_view name) const;
        int find_group(std::string_view name) const;
    };

    bool parse(std::span<const byte> file, Layout& out);
}