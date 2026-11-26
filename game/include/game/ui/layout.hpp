#pragma once
#include "formats/bffnt.hpp"
#include "formats/bflan.hpp"
#include "formats/bflyt.hpp"
#include "formats/msbt.hpp"
#include "graphics/render_types.hpp"
#include "math/matrix.hpp"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Engine;
struct SarcArchive;

namespace graphics
{
    class RenderMgr;
}

namespace ui
{
    struct FontResource
    {
        bffnt::Font font;
        std::vector<graphics::TextureHandle> sheets;
    };

    class FontLibrary
    {
    public:
        explicit FontLibrary(Engine& engine, std::string archive = "G:/Font/BmpFont_US.szs");
        ~FontLibrary();
        FontLibrary(const FontLibrary&) = delete;
        FontLibrary& operator=(const FontLibrary&) = delete;

        const FontResource* get(std::string_view name);

    private:
        Engine& engine;
        std::vector<graphics::TextureHandle> owned;
        const SarcArchive* archive = nullptr;
        std::unordered_map<std::string, std::unique_ptr<FontResource>> cache;
    };

    class MessageLibrary
    {
    public:
        explicit MessageLibrary(Engine& engine, std::string archive = "G:/Message/LayoutMsg_USen.szs");

        const msbt::File* find(std::string_view layout) const;

    private:
        std::unordered_map<std::string, msbt::File> files;
    };

    struct AnimationResource
    {
        bflan::Animation anim;
        std::vector<graphics::TextureHandle> textures;
    };

    struct LayoutResource
    {
        bflyt::Layout layout;
        std::vector<graphics::TextureHandle> textures;
        std::vector<const FontResource*> fonts;
        std::vector<const LayoutResource*> parts;
        std::unordered_map<std::string, AnimationResource> animations;
    };

    class LayoutLibrary
    {
    public:
        explicit LayoutLibrary(Engine& engine);
        ~LayoutLibrary();
        LayoutLibrary(const LayoutLibrary&) = delete;
        LayoutLibrary& operator=(const LayoutLibrary&) = delete;

        const LayoutResource* get(std::string_view name);

    private:
        const SarcArchive* archive_of(std::string_view name) const;
        graphics::TextureHandle load_texture(const SarcArchive& arc, const std::string& file);

        Engine& engine;
        std::vector<graphics::TextureHandle> owned;
        FontLibrary fonts;
        const SarcArchive* pack = nullptr;
        std::unordered_map<std::string, std::unique_ptr<LayoutResource>> cache;
    };

    struct PaneState
    {
        math::vec3 translate{0, 0, 0};
        math::vec3 rotate{0, 0, 0};
        math::vec2 scale{1, 1};
        math::vec2 size{0, 0};
        float alpha = 1.0f;
        bool visible = true;
        std::array<bflyt::Color, 4> vertexColors{};
        std::u16string text;
        u16 material = 0xFFFF;
        const LayoutResource* materialOwner = nullptr;
    };

    struct MaterialState
    {
        math::vec4 black{0, 0, 0, 0};
        math::vec4 white{1, 1, 1, 1};
        float alphaRef = 0.0f;
        std::vector<bflyt::TexSrt> texSrts;
        std::array<graphics::TextureHandle, graphics::ui_max_textures> textures{
            graphics::invalid_handle, graphics::invalid_handle, graphics::invalid_handle};
    };

    struct TeamPalette
    {
        math::vec4 mine{1, 1, 1, 1};
        math::vec4 rival{1, 1, 1, 1};
        math::vec4 festA{1, 1, 1, 1};
        math::vec4 festB{1, 1, 1, 1};
        math::vec4 neutral{1, 1, 1, 1};
        bool valid = false;
    };

    void set_team_palette(const TeamPalette& palette);
    const TeamPalette& team_palette();

    struct TeamBinding
    {
        int team = -1;
        int white = -1;
        int black = -1;
        int vertexTop = -1;
        int vertexBottom = -1;
    };

    class LayoutInstance
    {
    public:
        explicit LayoutInstance(const LayoutResource& resource);

        PaneState* pane(std::string_view name);
        LayoutInstance* part(std::string_view name);
        void set_text(std::string_view pane, std::u16string_view text);
        void set_material_white(std::string_view pane, const math::vec3& color);
        void set_palette(const TeamPalette& palette);
        void apply_team_colors();
        void apply_messages(const MessageLibrary& messages);
        const LayoutResource& resource() const { return *res; }

        bool has_animation(std::string_view animation) const;
        bool play(std::string_view animation, bool restart = true);
        void stop(std::string_view animation);
        void set_frame(std::string_view animation, float frame);
        bool is_playing(std::string_view animation) const;
        float frame_count(std::string_view animation) const;
        void update(float seconds);

        void draw(graphics::RenderMgr& r) const;

        math::vec2 position{0, 0};
        math::vec2 scale{1, 1};
        float alpha = 1.0f;

    private:
        struct Player
        {
            const AnimationResource* anim = nullptr;
            float frame = 0.0f;
            bool playing = false;
            bool loop = false;
        };

        void apply_messages(const MessageLibrary& messages, const msbt::File* root, const std::string& prefix);
        void apply_override(const bflyt::Pane& replacement, const LayoutResource& owner);
        void apply_animation(const AnimationResource& anim, float frame);
        graphics::UiDrawState material_state(const PaneState& s) const;
        graphics::UiDrawState material_state(u16 material, const LayoutResource& owner) const;
        void draw_window(graphics::RenderMgr& r, int index, const math::mat4& world, float alpha) const;
        void draw_capture(graphics::RenderMgr& r, int index, const math::mat4& world, float alpha) const;
        void submit_rect(graphics::RenderMgr& r, const math::mat4& world, math::vec2 topLeft, math::vec2 bottomRight,
                         const std::array<math::vec2, 4>& uv, u16 material, const LayoutResource& owner,
                         const math::vec4& paneRect, const std::array<bflyt::Color, 4>& colors, float alpha) const;

        void draw_children(graphics::RenderMgr& r, int index, const math::mat4& world, float alpha) const;
        void draw_pane(graphics::RenderMgr& r, int index, const math::mat4& parentWorld, int parentIndex,
                       float inheritedAlpha) const;
        void draw_picture(graphics::RenderMgr& r, int index, const math::mat4& world, float alpha) const;
        void draw_text(graphics::RenderMgr& r, int index, const math::mat4& world, float alpha) const;
        void submit_text(graphics::RenderMgr& r, int index, const math::mat4& world, math::vec2 offset,
                         const graphics::UiDrawState& state, math::vec4 top, math::vec4 bottom) const;

        const LayoutResource* res;
        std::vector<PaneState> panes;
        std::vector<MaterialState> materials;
        std::vector<std::pair<u16, math::vec3>> whiteOverrides;
        std::vector<TeamBinding> teamBindings;
        bool hasTeamBindings = false;
        bool hasPalette = false;
        TeamPalette palette;
        std::vector<std::unique_ptr<LayoutInstance>> parts;
        std::unordered_map<std::string, Player> players;
        std::vector<bool> captureSource;
        std::vector<int> captureUse;
    };
}