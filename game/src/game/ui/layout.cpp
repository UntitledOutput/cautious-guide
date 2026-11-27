#include "game/ui/layout.hpp"

#include "core/engine.hpp"
#include "formats/bflim.hpp"
#include "formats/msbt.hpp"
#include "formats/sarc.hpp"
#include "graphics/render.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>

namespace ui
{
    namespace
    {
        constexpr graphics::PixelFormat rgba = graphics::PixelFormat::RGBA8;

        math::vec4 to_vec4(const bflyt::Color& c)
        {
            return {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f};
        }

        math::mat4 pane_matrix(const PaneState& p, math::vec2 offset)
        {
            constexpr float deg = std::numbers::pi_v<float> / 180.0f;
            math::mat4 m = math::translate({p.translate.x + offset.x, p.translate.y + offset.y, p.translate.z});
            if (p.rotate.z != 0.0f)
                m = m * math::rotate({0, 0, 1}, p.rotate.z * deg);
            if (p.rotate.y != 0.0f)
                m = m * math::rotate({0, 1, 0}, p.rotate.y * deg);
            if (p.rotate.x != 0.0f)
                m = m * math::rotate({1, 0, 0}, p.rotate.x * deg);
            return m * math::scale(math::vec3{p.scale.x, p.scale.y, 1.0f});
        }

        float rect_left(int originX, float width)
        {
            return originX == 1 ? 0.0f : originX == 2 ? -width : -width * 0.5f;
        }

        float rect_top(int originY, float height)
        {
            return originY == 1 ? 0.0f : originY == 2 ? height : height * 0.5f;
        }

        math::vec2 anchor(const bflyt::Pane& child, const bflyt::Pane& parent, const PaneState& parentState)
        {
            const int px = child.parent_origin_x(), py = child.parent_origin_y();
            if (px == 0 && py == 0)
                return {0, 0};
            const float w = parentState.size.x, h = parentState.size.y;
            const float left = rect_left(parent.origin_x(), w), top = rect_top(parent.origin_y(), h);
            const float x = px == 1 ? left : px == 2 ? left + w : left + w * 0.5f;
            const float y = py == 1 ? top : py == 2 ? top - h : top - h * 0.5f;
            return {x, y};
        }

        graphics::UiWrap wrap_of(u8 w)
        {
            return w == 1 ? graphics::UiWrap::Repeat : w == 2 ? graphics::UiWrap::Mirror : graphics::UiWrap::Clamp;
        }

        graphics::BlendFactor factor_of(u8 f)
        {
            using F = graphics::BlendFactor;
            static constexpr F table[] = {F::Zero,        F::One,         F::DstColor,    F::InvDstColor,
                                          F::SrcAlpha,    F::InvSrcAlpha, F::DstAlpha,    F::InvDstAlpha,
                                          F::SrcColor,    F::InvSrcColor};
            return f < std::size(table) ? table[f] : F::One;
        }

        graphics::BlendOp op_of(u8 o)
        {
            using O = graphics::BlendOp;
            switch (o)
            {
                case 2: return O::Subtract;
                case 3: return O::ReverseSubtract;
                case 4: return O::Min;
                case 5: return O::Max;
                default: return O::Add;
            }
        }

        graphics::UiCombine combine_of(u8 mode)
        {
            switch (mode)
            {
                case 0: return graphics::UiCombine::Replace;
                case 1: return graphics::UiCombine::Modulate;
                case 2: return graphics::UiCombine::Add;
                case 5: return graphics::UiCombine::Subtract;
                case 9:
                case 10:
                case 11: return graphics::UiCombine::Keep;
                default: return graphics::UiCombine::Modulate;
            }
        }

        MaterialState default_material(const LayoutResource& owner, u16 index)
        {
            MaterialState m;
            if (index >= owner.layout.materials.size())
                return m;
            const bflyt::Material& src = owner.layout.materials[index];
            m.black = to_vec4(src.black);
            m.white = to_vec4(src.white);
            m.alphaRef = src.alphaRef;
            m.texSrts = src.texSrts;
            for (size_t i = 0; i < src.texMaps.size() && i < m.textures.size(); ++i)
                if (src.texMaps[i].texture < owner.textures.size())
                    m.textures[i] = owner.textures[src.texMaps[i].texture];
            return m;
        }

        bool has_placeholder_script(const std::u16string& text)
        {
            for (char16_t c : text)
                if ((c >= 0x3000 && c <= 0x9FFF) || (c >= 0xFF00 && c <= 0xFFEF))
                    return true;
            return false;
        }

        std::string without_index(const std::string& label)
        {
            std::string out;
            size_t start = 0;
            while (start <= label.size())
            {
                size_t end = label.find('-', start);
                const bool last = end == std::string::npos;
                if (last)
                    end = label.size();
                std::string segment = label.substr(start, end - start);
                if (!last)
                    while (!segment.empty() && segment.back() >= '0' && segment.back() <= '9')
                        segment.pop_back();
                out += segment;
                if (last)
                    break;
                out += '-';
                start = end + 1;
            }
            return out;
        }

        const std::u16string* sibling_message(const msbt::File& root, const std::string& label)
        {
            if (label.find('-') == std::string::npos)
                return nullptr;
            const std::string wanted = without_index(label);
            const std::u16string* best = nullptr;
            std::string bestLabel;
            for (const auto& [key, text] : root.messages)
                if (without_index(key) == wanted && (!best || key < bestLabel))
                {
                    best = &text;
                    bestLabel = key;
                }
            return best;
        }

        bool g_clipped = false;
        math::vec4 g_clip{0, 0, 0, 0};
        TeamPalette g_palette;
        bool g_mapped = false;
        math::vec4 g_mapBlack{0, 0, 0, 0};
        math::vec4 g_mapWhite{1, 1, 1, 1};

        bool g_alphaOnly = false;
        constexpr float blur_radius = 2.5f;
        constexpr int max_capture_tiles = 8;

        math::vec4 remap(math::vec4 c)
        {
            if (g_alphaOnly)
                c = {1.0f, 1.0f, 1.0f, c.w};
            return {g_mapBlack.x + (g_mapWhite.x - g_mapBlack.x) * c.x,
                    g_mapBlack.y + (g_mapWhite.y - g_mapBlack.y) * c.y,
                    g_mapBlack.z + (g_mapWhite.z - g_mapBlack.z) * c.z,
                    g_mapBlack.w + (g_mapWhite.w - g_mapBlack.w) * c.w};
        }

        math::vec4 remapped_color(const math::vec4& c) { return g_mapped ? remap(c) : c; }

        graphics::UiDrawState remapped(graphics::UiDrawState st)
        {
            if (g_mapped)
            {
                st.black = remap(st.black);
                st.white = remap(st.white);
            }
            return st;
        }
        int g_captureDepth = 0;

        std::array<math::vec2, 4> flipped(std::array<math::vec2, 4> uv, u8 flip)
        {
            for (math::vec2& t : uv)
            {
                const math::vec2 o = t;
                switch (flip)
                {
                    case 1: t = {1.0f - o.x, o.y}; break;
                    case 2: t = {o.x, 1.0f - o.y}; break;
                    case 3: t = {o.y, 1.0f - o.x}; break;
                    case 4: t = {1.0f - o.x, 1.0f - o.y}; break;
                    case 5: t = {1.0f - o.y, o.x}; break;
                    default: break;
                }
            }
            return uv;
        }

        std::array<math::vec2, 4> uv_rect(float u0, float v0, float u1, float v1)
        {
            return {math::vec2{u0, v0}, math::vec2{u1, v0}, math::vec2{u0, v1}, math::vec2{u1, v1}};
        }

        math::vec2 apply_srt(math::vec2 uv, const bflyt::TexSrt& t)
        {
            constexpr float deg = std::numbers::pi_v<float> / 180.0f;
            const float c = std::cos(t.rotate * deg), s = std::sin(t.rotate * deg);
            const float x = (uv.x - 0.5f) * t.scale.x, y = (uv.y - 0.5f) * t.scale.y;
            return {x * c - y * s + 0.5f + t.translate.x, x * s + y * c + 0.5f + t.translate.y};
        }
    }

    FontLibrary::FontLibrary(Engine& e, std::string path) : engine(e)
    {
        archive = static_cast<const SarcArchive*>(engine.filesystem().read_file_auto(std::move(path)));
    }

    const FontResource* FontLibrary::get(std::string_view name)
    {
        const std::string key(name);
        if (auto it = cache.find(key); it != cache.end())
            return it->second.get();

        auto res = std::make_unique<FontResource>();
        const SarcFile* f = archive ? archive->find(key) : nullptr;
        if (!f || !bffnt::parse(f->data, res->font))
        {
            std::cout << "ui: missing font " << key << "\n";
            cache[key] = nullptr;
            return nullptr;
        }

        auto& r = engine.renderer();
        for (const auto& sheet : res->font.sheets)
        {
            res->sheets.push_back(r.create_texture(
                {res->font.sheetWidth, res->font.sheetHeight, sheet, rgba, res->font.srgb, false}));
            owned.push_back(res->sheets.back());
        }
        res->font.sheets.clear();
        res->font.sheets.shrink_to_fit();

        const FontResource* out = res.get();
        cache[key] = std::move(res);
        return out;
    }

    FontLibrary::~FontLibrary()
    {
        for (graphics::TextureHandle t : owned)
            engine.renderer().destroy_texture(t);
    }

    void set_team_palette(const TeamPalette& palette) { g_palette = palette; }

    const TeamPalette& team_palette() { return g_palette; }

    MessageLibrary::MessageLibrary(Engine& engine, std::string path)
    {
        const auto* archive = static_cast<const SarcArchive*>(engine.filesystem().read_file_auto(std::move(path)));
        if (!archive)
        {
            std::cout << "ui: no message archive\n";
            return;
        }
        for (const SarcFile& f : archive->files)
        {
            if (!f.name.ends_with(".msbt"))
                continue;
            const size_t slash = f.name.find_last_of('/');
            std::string stem = f.name.substr(slash == std::string::npos ? 0 : slash + 1);
            stem.resize(stem.size() - 5);
            msbt::File file;
            if (msbt::parse(f.data, file))
                files[stem] = std::move(file);
        }
    }

    const msbt::File* MessageLibrary::find(std::string_view layout) const
    {
        const auto it = files.find(std::string(layout));
        return it != files.end() ? &it->second : nullptr;
    }

    LayoutLibrary::LayoutLibrary(Engine& e) : engine(e), fonts(e)
    {
        pack = static_cast<const SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Layout.pack"));
    }

    const SarcArchive* LayoutLibrary::archive_of(std::string_view name) const
    {
        if (!pack)
            return nullptr;
        const SarcFile* szs = pack->find("Layout/" + std::string(name) + ".szs");
        if (!szs)
            return nullptr;
        const SarcArchive* outer = szs->get_archive();
        if (!outer || outer->files.empty())
            return nullptr;
        return outer->files.front().get_archive();
    }

    graphics::TextureHandle LayoutLibrary::load_texture(const SarcArchive& arc, const std::string& file)
    {
        auto& r = engine.renderer();
        const SarcFile* f = arc.find("timg/" + file);
        bflim::Image img;
        if (!f || !bflim::decode(f->data, img))
        {
            std::cout << "ui: missing texture " << file << "\n";
            return r.white_texture();
        }
        owned.push_back(r.create_texture({int(img.width), int(img.height), img.rgba, rgba, img.srgb, false}));
        return owned.back();
    }

    LayoutLibrary::~LayoutLibrary()
    {
        for (graphics::TextureHandle t : owned)
            engine.renderer().destroy_texture(t);
    }

    const LayoutResource* LayoutLibrary::get(std::string_view name)
    {
        const std::string key(name);
        if (auto it = cache.find(key); it != cache.end())
            return it->second.get();

        const SarcArchive* arc = archive_of(name);
        if (!arc)
        {
            std::cout << "ui: no layout " << key << "\n";
            cache[key] = nullptr;
            return nullptr;
        }

        auto res = std::make_unique<LayoutResource>();
        const SarcFile* blyt = arc->find("blyt/" + key + ".bflyt");
        if (!blyt || !bflyt::parse(blyt->data, res->layout))
        {
            std::cout << "ui: bad layout " << key << "\n";
            cache[key] = nullptr;
            return nullptr;
        }

        for (const std::string& t : res->layout.textures)
            res->textures.push_back(load_texture(*arc, t));
        for (const std::string& f : res->layout.fonts)
            res->fonts.push_back(fonts.get(f));

        const std::string prefix = "anim/" + key + "_";
        for (const SarcFile& f : arc->files)
        {
            if (!f.name.starts_with(prefix) || !f.name.ends_with(".bflan"))
                continue;
            AnimationResource anim;
            if (!bflan::parse(f.data, anim.anim))
                continue;
            for (const std::string& t : anim.anim.textures)
            {
                const auto it = std::find(res->layout.textures.begin(), res->layout.textures.end(), t);
                anim.textures.push_back(it != res->layout.textures.end()
                                            ? res->textures[size_t(it - res->layout.textures.begin())]
                                            : load_texture(*arc, t));
            }
            const std::string animName = f.name.substr(prefix.size(), f.name.size() - prefix.size() - 6);
            res->animations[animName] = std::move(anim);
        }

        LayoutResource* out = res.get();
        cache[key] = std::move(res);

        out->parts.assign(out->layout.panes.size(), nullptr);
        for (size_t i = 0; i < out->layout.panes.size(); ++i)
        {
            const bflyt::Pane& p = out->layout.panes[i];
            if (p.kind == bflyt::PaneKind::Part && !p.partLayout.empty() && p.partLayout != key)
                out->parts[i] = get(p.partLayout);
        }
        return out;
    }

    LayoutInstance::LayoutInstance(const LayoutResource& resource) : res(&resource)
    {
        const auto& src = res->layout.panes;
        panes.resize(src.size());
        parts.resize(src.size());
        for (size_t i = 0; i < src.size(); ++i)
        {
            const bflyt::Pane& p = src[i];
            PaneState& s = panes[i];
            s.translate = p.translate;
            s.rotate = p.rotate;
            s.scale = p.scale;
            s.size = p.size;
            s.alpha = p.alpha / 255.0f;
            s.visible = p.visible();
            s.vertexColors = p.vertexColors;
            s.text = p.text;
            s.material = p.material;
            s.materialOwner = res;
        }
        for (size_t i = 0; i < res->layout.materials.size(); ++i)
            materials.push_back(default_material(*res, u16(i)));
        captureSource.assign(src.size(), false);
        captureUse.assign(src.size(), -1);
        for (size_t i = 0; i < src.size(); ++i)
        {
            if (src[i].user("CaptureOn"))
                captureSource[i] = true;
            if (const bflyt::UserData* use = src[i].user("CaptureUseName"))
                captureUse[i] = res->layout.find_pane(use->text);
        }
        teamBindings.assign(src.size(), {});
        for (size_t i = 0; i < src.size(); ++i)
        {
            const bflyt::UserData* use = src[i].user("TeamColorUse");
            if (!use)
                continue;
            TeamBinding& b = teamBindings[i];
            b.team = use->text == "MyTeam"     ? 0
                     : use->text == "RivalTeam" ? 1
                     : use->text == "FesTeamA"  ? 2
                     : use->text == "FesTeamB"  ? 3
                                                : 4;
            const auto shade = [&](std::string_view key)
            {
                const bflyt::UserData* u = src[i].user(key);
                return u && !u->ints.empty() ? u->ints[0] : -1;
            };
            b.white = shade("TeamColorWhite");
            b.black = shade("TeamColorBlack");
            b.vertexTop = shade("TeamColorVtxT");
            b.vertexBottom = shade("TeamColorVtxB");
            hasTeamBindings = true;
        }
        for (size_t i = 0; i < src.size(); ++i)
        {
            if (!res->parts[i])
                continue;
            parts[i] = std::make_unique<LayoutInstance>(*res->parts[i]);
            for (const bflyt::PartOverride& o : src[i].partOverrides)
                if (o.replacement >= 0)
                    parts[i]->apply_override(res->layout.overridePanes[o.replacement], *res);
        }
    }

    void LayoutInstance::apply_override(const bflyt::Pane& replacement, const LayoutResource& owner)
    {
        const int i = res->layout.find_pane(replacement.name);
        if (i < 0)
            return;
        PaneState& s = panes[i];
        const bflyt::Pane& original = res->layout.panes[i];
        if (replacement.kind != original.kind)
            return;
        if (replacement.material != 0xFFFF)
        {
            s.material = replacement.material;
            s.materialOwner = &owner;
        }
        if (replacement.kind == bflyt::PaneKind::Text)
            s.text = replacement.text;
        if (replacement.kind == bflyt::PaneKind::Picture)
            s.vertexColors = replacement.vertexColors;
    }

    PaneState* LayoutInstance::pane(std::string_view name)
    {
        const int i = res->layout.find_pane(name);
        return i < 0 ? nullptr : &panes[i];
    }

    void LayoutInstance::set_material_white(std::string_view name, const math::vec3& color)
    {
        const PaneState* s = pane(name);
        if (!s || s->materialOwner != res || s->material >= materials.size())
            return;
        for (auto& o : whiteOverrides)
            if (o.first == s->material)
            {
                o.second = color;
                return;
            }
        whiteOverrides.emplace_back(s->material, color);
    }

    LayoutInstance* LayoutInstance::part(std::string_view name)
    {
        const int i = res->layout.find_pane(name);
        return i < 0 ? nullptr : parts[i].get();
    }

    void LayoutInstance::set_text(std::string_view name, std::u16string_view text)
    {
        if (PaneState* p = pane(name))
            p->text = text;
    }

    void LayoutInstance::apply_messages(const MessageLibrary& messages)
    {
        apply_messages(messages, messages.find(res->layout.name), "");
    }

    void LayoutInstance::apply_messages(const MessageLibrary& messages, const msbt::File* root,
                                        const std::string& prefix)
    {
        const msbt::File* own = messages.find(res->layout.name);
        for (size_t i = 0; i < panes.size(); ++i)
        {
            const bflyt::Pane& p = res->layout.panes[i];
            if (p.kind == bflyt::PaneKind::Text)
            {
                const std::u16string* text = own ? own->find(p.name) : nullptr;
                if (root && !prefix.empty())
                {
                    if (const std::u16string* scoped = root->find(prefix + p.name))
                        text = scoped;
                    else if (!text)
                        text = sibling_message(*root, prefix + p.name);
                }
                if (text)
                    panes[i].text = *text;
                else if (has_placeholder_script(panes[i].text))
                    panes[i].text.clear();
            }
            if (parts[i])
                parts[i]->apply_messages(messages, root, prefix + p.name + "-");
        }
    }

    bool LayoutInstance::has_animation(std::string_view animation) const
    {
        return res->animations.contains(std::string(animation));
    }

    bool LayoutInstance::play(std::string_view animation, bool restart)
    {
        const auto it = res->animations.find(std::string(animation));
        if (it == res->animations.end())
            return false;
        Player& p = players[it->first];
        if (!restart && p.playing)
            return true;
        p.anim = &it->second;
        p.frame = 0.0f;
        p.playing = true;
        p.loop = it->second.anim.loop;
        apply_animation(*p.anim, 0.0f);
        return true;
    }

    void LayoutInstance::stop(std::string_view animation)
    {
        if (const auto it = players.find(std::string(animation)); it != players.end())
            it->second.playing = false;
    }

    void LayoutInstance::set_frame(std::string_view animation, float frame)
    {
        const auto it = res->animations.find(std::string(animation));
        if (it == res->animations.end())
            return;
        Player& p = players[it->first];
        p.anim = &it->second;
        p.frame = frame;
        p.playing = false;
        apply_animation(*p.anim, frame);
    }

    bool LayoutInstance::is_playing(std::string_view animation) const
    {
        const auto it = players.find(std::string(animation));
        return it != players.end() && it->second.playing;
    }

    float LayoutInstance::frame_count(std::string_view animation) const
    {
        const auto it = res->animations.find(std::string(animation));
        return it != res->animations.end() ? float(it->second.anim.frames) : 0.0f;
    }

    void LayoutInstance::update(float seconds)
    {
        const float step = seconds * 60.0f;
        for (auto& [name, p] : players)
        {
            if (!p.playing || !p.anim)
                continue;
            const float length = float(p.anim->anim.frames);
            p.frame += step;
            if (p.frame >= length)
            {
                if (p.loop && length > 0.0f)
                    p.frame = std::fmod(p.frame, length);
                else
                {
                    p.frame = length;
                    p.playing = false;
                }
            }
            apply_animation(*p.anim, p.frame);
        }
        for (auto& part : parts)
            if (part)
                part->update(seconds);
        apply_team_colors();
    }

    void LayoutInstance::set_palette(const TeamPalette& p)
    {
        palette = p;
        hasPalette = true;
        for (auto& part : parts)
            if (part)
                part->set_palette(p);
        apply_team_colors();
    }

    void LayoutInstance::apply_team_colors()
    {
        if (!hasTeamBindings)
            return;
        const TeamPalette& pal = hasPalette ? palette : team_palette();
        if (!pal.valid)
            return;
        const auto base = [&](int team)
        {
            switch (team)
            {
                case 0: return pal.mine;
                case 1: return pal.rival;
                case 2: return pal.festA;
                case 3: return pal.festB;
                default: return pal.neutral;
            }
        };
        const auto shaded = [](math::vec4 c, int k)
        {
            switch (k)
            {
                case 0: return math::vec3{c.x * 0.55f, c.y * 0.55f, c.z * 0.55f};
                case 2: return math::vec3{c.x * 0.3f, c.y * 0.3f, c.z * 0.3f};
                case 3: return math::vec3{c.x + (1.0f - c.x) * 0.45f, c.y + (1.0f - c.y) * 0.45f, c.z + (1.0f - c.z) * 0.45f};
                default: return math::vec3{c.x, c.y, c.z};
            }
        };
        const auto to_byte = [](float v) { return u8(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
        for (size_t i = 0; i < teamBindings.size(); ++i)
        {
            const TeamBinding& b = teamBindings[i];
            if (b.team < 0)
                continue;
            const math::vec4 c = base(b.team);
            PaneState& s = panes[i];
            const auto paint_vertex = [&](int k, int first)
            {
                const math::vec3 v = shaded(c, k);
                for (int n = first; n < first + 2; ++n)
                {
                    s.vertexColors[size_t(n)][0] = to_byte(v.x);
                    s.vertexColors[size_t(n)][1] = to_byte(v.y);
                    s.vertexColors[size_t(n)][2] = to_byte(v.z);
                }
            };
            if (b.vertexTop >= 0)
                paint_vertex(b.vertexTop, 0);
            if (b.vertexBottom >= 0)
                paint_vertex(b.vertexBottom, 2);
            if (s.materialOwner != res || s.material >= materials.size())
                continue;
            MaterialState& m = materials[s.material];
            if (b.white >= 0)
            {
                const math::vec3 v = shaded(c, b.white);
                m.white = {v.x, v.y, v.z, m.white.w};
            }
            if (b.black >= 0)
            {
                const math::vec3 v = shaded(c, b.black);
                m.black = {v.x, v.y, v.z, m.black.w};
            }
        }
    }

    void LayoutInstance::apply_animation(const AnimationResource& anim, float frame)
    {
        for (const bflan::Entry& e : anim.anim.entries)
        {
            if (e.kind == bflan::EntryKind::Pane)
            {
                const int i = res->layout.find_pane(e.name);
                if (i < 0)
                    continue;
                PaneState& s = panes[i];
                for (const bflan::Tag& t : e.tags)
                    for (const bflan::Curve& c : t.curves)
                    {
                        const float v = c.sample(frame);
                        if (t.kind == bflan::TagKind::PaneSrt)
                        {
                            switch (c.target)
                            {
                                case 0: s.translate.x = v; break;
                                case 1: s.translate.y = v; break;
                                case 2: s.translate.z = v; break;
                                case 3: s.rotate.x = v; break;
                                case 4: s.rotate.y = v; break;
                                case 5: s.rotate.z = v; break;
                                case 6: s.scale.x = v; break;
                                case 7: s.scale.y = v; break;
                                case 8: s.size.x = v; break;
                                case 9: s.size.y = v; break;
                                default: break;
                            }
                        }
                        else if (t.kind == bflan::TagKind::Visibility)
                            s.visible = v != 0.0f;
                        else if (t.kind == bflan::TagKind::VertexColor)
                        {
                            const u8 byteValue = u8(std::clamp(v, 0.0f, 255.0f) + 0.5f);
                            if (c.target < 16)
                                s.vertexColors[c.target / 4][c.target % 4] = byteValue;
                            else if (c.target == 16)
                                s.alpha = std::clamp(v, 0.0f, 255.0f) / 255.0f;
                        }
                    }
            }
            else if (e.kind == bflan::EntryKind::Material)
            {
                for (size_t m = 0; m < materials.size(); ++m)
                {
                    if (res->layout.materials[m].name != e.name)
                        continue;
                    MaterialState& ms = materials[m];
                    for (const bflan::Tag& t : e.tags)
                        for (const bflan::Curve& c : t.curves)
                        {
                            const float v = c.sample(frame);
                            if (t.kind == bflan::TagKind::MaterialColor)
                            {
                                const float n = std::clamp(v, 0.0f, 255.0f) / 255.0f;
                                if (c.target < 4)
                                    ms.black[c.target] = n;
                                else if (c.target < 8)
                                    ms.white[c.target - 4] = n;
                            }
                            else if (t.kind == bflan::TagKind::AlphaCompare && c.target == 0)
                                ms.alphaRef = v;
                            else if (t.kind == bflan::TagKind::TextureSrt && c.index < ms.texSrts.size())
                            {
                                bflyt::TexSrt& srt = ms.texSrts[c.index];
                                switch (c.target)
                                {
                                    case 0: srt.translate.x = v; break;
                                    case 1: srt.translate.y = v; break;
                                    case 2: srt.rotate = v; break;
                                    case 3: srt.scale.x = v; break;
                                    case 4: srt.scale.y = v; break;
                                    default: break;
                                }
                            }
                            else if (t.kind == bflan::TagKind::TexturePattern && c.index < ms.textures.size())
                            {
                                const size_t tex = size_t(v);
                                if (tex < anim.textures.size())
                                    ms.textures[c.index] = anim.textures[tex];
                            }
                        }
                }
            }
        }
    }

    void LayoutInstance::draw(graphics::RenderMgr& r) const
    {
        if (panes.empty())
            return;
        const math::mat4 root =
            math::translate({position.x, position.y, 0.0f}) * math::scale(math::vec3{scale.x, scale.y, 1.0f});
        draw_pane(r, 0, root, -1, alpha);
    }

    void LayoutInstance::draw_children(graphics::RenderMgr& r, int index, const math::mat4& world, float a) const
    {
        for (int c : res->layout.panes[index].children)
            draw_pane(r, c, world, index, a);
    }

    void LayoutInstance::draw_pane(graphics::RenderMgr& r, int index, const math::mat4& parentWorld,
                                   int parentIndex, float inheritedAlpha) const
    {
        const bflyt::Pane& p = res->layout.panes[index];
        const PaneState& s = panes[index];
        if (!s.visible)
            return;
        if (captureSource[index])
            return;

        const math::vec2 offset =
            parentIndex >= 0 ? anchor(p, res->layout.panes[parentIndex], panes[parentIndex]) : math::vec2{0, 0};
        const math::mat4 world = parentWorld * pane_matrix(s, offset);
        const float own = inheritedAlpha * s.alpha;
        const float passed = (p.flags & bflyt::InfluencedAlpha) ? own : inheritedAlpha;

        switch (p.kind)
        {
            case bflyt::PaneKind::Picture:
                draw_picture(r, index, world, own);
                break;
            case bflyt::PaneKind::Text:
                draw_text(r, index, world, own);
                break;
            case bflyt::PaneKind::Window:
                draw_window(r, index, world, own);
                break;
            case bflyt::PaneKind::Part:
                if (const LayoutInstance* part = parts[index].get(); part && !part->panes.empty())
                {
                    const math::mat4 inner =
                        world * math::scale(math::vec3{p.partMagnify.x, p.partMagnify.y, 1.0f});
                    part->draw_children(r, 0, inner, passed * part->alpha);
                }
                break;
            default:
                break;
        }

        draw_children(r, index, world, passed);
    }

    graphics::UiDrawState LayoutInstance::material_state(const PaneState& s) const
    {
        return material_state(s.material, *s.materialOwner);
    }

    graphics::UiDrawState LayoutInstance::material_state(u16 material, const LayoutResource& owner) const
    {
        graphics::UiDrawState state;
        state.clipped = g_clipped;
        state.clip = g_clip;
        if (material >= owner.layout.materials.size())
            return state;
        const bflyt::Material& mat = owner.layout.materials[material];
        const MaterialState animated = &owner == res ? materials[material] : default_material(owner, material);

        state.black = animated.black;
        state.white = animated.white;
        if (&owner == res)
            for (const auto& o : whiteOverrides)
                if (o.first == material)
                    state.white = {o.second.x, o.second.y, o.second.z, state.white.w};
        if (mat.hasAlphaCompare)
        {
            state.alphaFunc = mat.alphaFunc;
            state.alphaRef = animated.alphaRef;
        }
        state.textureCount = u8(std::min<size_t>(mat.texMaps.size(), graphics::ui_max_textures));
        for (u8 i = 0; i < state.textureCount; ++i)
        {
            state.textures[i] = animated.textures[i];
            state.wrapS[i] = wrap_of(mat.texMaps[i].wrapS);
            state.wrapT[i] = wrap_of(mat.texMaps[i].wrapT);
        }
        for (size_t i = 0; i + 1 < state.textureCount && i < mat.tevStages.size(); ++i)
        {
            const bflyt::TevStage& stage = mat.tevStages[i];
            const bool indirect = stage.colorMode >= 9 && stage.colorMode <= 11;
            state.colorCombine[i] = indirect ? graphics::UiCombine::Keep : combine_of(stage.colorMode);
            state.alphaCombine[i] = indirect ? graphics::UiCombine::Keep : combine_of(stage.alphaMode);
        }
        for (size_t i = mat.tevStages.size(); i + 1 < state.textureCount; ++i)
        {
            state.colorCombine[i] = graphics::UiCombine::Modulate;
            state.alphaCombine[i] = graphics::UiCombine::Modulate;
        }
        if (mat.hasBlend && mat.blend.op != 0)
        {
            state.op = op_of(mat.blend.op);
            state.src = factor_of(mat.blend.src);
            state.dst = factor_of(mat.blend.dst);
        }
        return remapped(state);
    }

    void LayoutInstance::draw_picture(graphics::RenderMgr& r, int index, const math::mat4& world, float a) const
    {
        const bflyt::Pane& p = res->layout.panes[index];
        const PaneState& s = panes[index];
        if (a <= 0.0f || s.size.x == 0.0f || s.size.y == 0.0f)
            return;

        const float left = rect_left(p.origin_x(), s.size.x);
        const float top = rect_top(p.origin_y(), s.size.y);
        const math::vec3 local[4] = {{left, top, 0},
                                     {left + s.size.x, top, 0},
                                     {left, top - s.size.y, 0},
                                     {left + s.size.x, top - s.size.y, 0}};

        if (captureUse[index] >= 0)
        {
            draw_capture(r, index, world, a);
            return;
        }

        const graphics::UiDrawState state = material_state(s);
        const LayoutResource& owner = *s.materialOwner;
        const bflyt::Material* mat =
            s.material < owner.layout.materials.size() ? &owner.layout.materials[s.material] : nullptr;
        const std::vector<bflyt::TexSrt>* srts =
            mat ? (&owner == res ? &materials[s.material].texSrts : &mat->texSrts) : nullptr;

        std::array<graphics::UiVertex, 4> quad;
        for (int i = 0; i < 4; ++i)
        {
            graphics::UiVertex& v = quad[i];
            const math::vec3 pos = math::transform_point(world, local[i]);
            v.position = {pos.x, pos.y};
            for (int t = 0; t < graphics::ui_max_textures; ++t)
            {
                const u8 source = mat && size_t(t) < mat->texGenSources.size() ? mat->texGenSources[t] : 0;
                const size_t set = source < p.texCoords.size() ? source : 0;
                math::vec2 uv = p.texCoords.empty() || source >= 3 ? math::vec2{float(i & 1), float(i >> 1)}
                                                                    : p.texCoords[set][i];
                if (srts && size_t(t) < srts->size())
                    uv = apply_srt(uv, (*srts)[t]);
                v.uv[t] = uv;
            }
            v.color = to_vec4(s.vertexColors[i]);
            v.color.w *= a;
        }
        r.submit_ui_quad(quad, state);
    }

    void LayoutInstance::submit_rect(graphics::RenderMgr& r, const math::mat4& world, math::vec2 tl, math::vec2 br,
                                     const std::array<math::vec2, 4>& uv, u16 material, const LayoutResource& owner,
                                     const math::vec4& rect, const std::array<bflyt::Color, 4>& colors, float a) const
    {
        if (br.x <= tl.x || tl.y <= br.y || rect.z <= 0.0f || rect.w <= 0.0f)
            return;
        const bflyt::Material* mat =
            material < owner.layout.materials.size() ? &owner.layout.materials[material] : nullptr;
        const std::vector<bflyt::TexSrt>* srts =
            mat ? (&owner == res ? &materials[material].texSrts : &mat->texSrts) : nullptr;
        const graphics::UiDrawState state = material_state(material, owner);

        const math::vec2 corner[4] = {{tl.x, tl.y}, {br.x, tl.y}, {tl.x, br.y}, {br.x, br.y}};
        std::array<graphics::UiVertex, 4> quad;
        for (int i = 0; i < 4; ++i)
        {
            const math::vec3 pos = math::transform_point(world, {corner[i].x, corner[i].y, 0.0f});
            quad[i].position = {pos.x, pos.y};
            const math::vec2 projected{(corner[i].x - rect.x) / rect.z, (rect.y - corner[i].y) / rect.w};
            for (int t = 0; t < graphics::ui_max_textures; ++t)
            {
                const u8 source = mat && size_t(t) < mat->texGenSources.size() ? mat->texGenSources[t] : 0;
                math::vec2 tuv = source >= 3 ? projected : uv[i];
                if (srts && size_t(t) < srts->size())
                    tuv = apply_srt(tuv, (*srts)[t]);
                quad[i].uv[t] = tuv;
            }
            quad[i].color = to_vec4(colors[i]);
            quad[i].color.w *= a;
        }
        r.submit_ui_quad(quad, state);
    }

    void LayoutInstance::draw_window(graphics::RenderMgr& r, int index, const math::mat4& world, float a) const
    {
        const bflyt::Pane& p = res->layout.panes[index];
        const PaneState& s = panes[index];
        if (a <= 0.0f || s.size.x == 0.0f || s.size.y == 0.0f)
            return;

        const LayoutResource& owner = *s.materialOwner;
        const float left = rect_left(p.origin_x(), s.size.x);
        const float top = rect_top(p.origin_y(), s.size.y);
        const float right = left + s.size.x, bottom = top - s.size.y;
        const math::vec4 rect{left, top, s.size.x, s.size.y};
        const float fl = std::min(p.windowFrameSize[0], s.size.x), fr = std::min(p.windowFrameSize[1], s.size.x);
        const float ft = std::min(p.windowFrameSize[2], s.size.y), fb = std::min(p.windowFrameSize[3], s.size.y);
        const bflyt::WindowKind kind = p.window_kind();
        const std::array<bflyt::Color, 4> white{bflyt::Color{255, 255, 255, 255}, bflyt::Color{255, 255, 255, 255},
                                                bflyt::Color{255, 255, 255, 255}, bflyt::Color{255, 255, 255, 255}};
        const std::array<bflyt::Color, 4>& frameColors = (p.windowFlags & 2) ? s.vertexColors : white;

        const bool drawContent = kind != bflyt::WindowKind::HorizontalNoContent && !(p.windowFlags & 16);
        if (drawContent)
        {
            math::vec2 tl{left + fl - p.windowInflation[0], top - ft + p.windowInflation[2]};
            math::vec2 br{right - fr + p.windowInflation[1], bottom + fb - p.windowInflation[3]};
            if (kind != bflyt::WindowKind::Around)
            {
                tl.y = top;
                br.y = bottom;
            }
            const std::array<math::vec2, 4> uv =
                p.texCoords.empty() ? uv_rect(0, 0, 1, 1)
                                    : std::array<math::vec2, 4>{p.texCoords[0][0], p.texCoords[0][1],
                                                                p.texCoords[0][2], p.texCoords[0][3]};
            submit_rect(r, world, tl, br, uv, s.material, owner, rect, s.vertexColors, a);
        }

        if (p.windowFrames.empty())
            return;
        const size_t count = p.windowFrames.size();
        const auto piece = [&](size_t frameIndex, math::vec2 tl, math::vec2 br, std::array<math::vec2, 4> uv)
        {
            const bflyt::WindowFrame& f = p.windowFrames[frameIndex % count];
            submit_rect(r, world, tl, br, flipped(uv, f.flip), f.material, owner, rect, frameColors, a);
        };

        if (kind != bflyt::WindowKind::Around)
        {
            const bool mirrored = count < 2;
            piece(0, {left, top}, {left + fl, bottom}, uv_rect(0, 0, 1, 1));
            if (!drawContent)
                piece(0, {left + fl, top}, {right - fr, bottom}, uv_rect(1, 0, 1, 1));
            piece(mirrored ? 0 : 1, {right - fr, top}, {right, bottom},
                  mirrored ? uv_rect(1, 0, 0, 1) : uv_rect(0, 0, 1, 1));
            return;
        }

        if (count >= 8)
        {
            piece(0, {left, top}, {left + fl, top - ft}, uv_rect(0, 0, 1, 1));
            piece(1, {right - fr, top}, {right, top - ft}, uv_rect(0, 0, 1, 1));
            piece(2, {left, bottom + fb}, {left + fl, bottom}, uv_rect(0, 0, 1, 1));
            piece(3, {right - fr, bottom + fb}, {right, bottom}, uv_rect(0, 0, 1, 1));
            piece(4, {left + fl, top}, {right - fr, top - ft}, uv_rect(0, 0, 1, 1));
            piece(5, {left + fl, bottom + fb}, {right - fr, bottom}, uv_rect(0, 0, 1, 1));
            piece(6, {left, top - ft}, {left + fl, bottom + fb}, uv_rect(0, 0, 1, 1));
            piece(7, {right - fr, top - ft}, {right, bottom + fb}, uv_rect(0, 0, 1, 1));
            return;
        }

        if (count >= 4)
        {
            piece(0, {left, top}, {left + fl, top - ft}, uv_rect(0, 0, 1, 1));
            piece(0, {left + fl, top}, {right - fr, top - ft}, uv_rect(1, 0, 1, 1));
            piece(1, {right - fr, top}, {right, top - ft}, uv_rect(0, 0, 1, 1));
            piece(1, {right - fr, top - ft}, {right, bottom + fb}, uv_rect(0, 1, 1, 1));
            piece(3, {right - fr, bottom + fb}, {right, bottom}, uv_rect(0, 0, 1, 1));
            piece(3, {left + fl, bottom + fb}, {right - fr, bottom}, uv_rect(0, 0, 0, 1));
            piece(2, {left, bottom + fb}, {left + fl, bottom}, uv_rect(0, 0, 1, 1));
            piece(2, {left, top - ft}, {left + fl, bottom + fb}, uv_rect(0, 0, 1, 0));
            return;
        }

        piece(0, {left, top}, {left + fl, top - ft}, uv_rect(0, 0, 1, 1));
        piece(0, {right - fr, top}, {right, top - ft}, uv_rect(1, 0, 0, 1));
        piece(0, {left, bottom + fb}, {left + fl, bottom}, uv_rect(0, 1, 1, 0));
        piece(0, {right - fr, bottom + fb}, {right, bottom}, uv_rect(1, 1, 0, 0));
        piece(0, {left + fl, top}, {right - fr, top - ft}, uv_rect(1, 0, 1, 1));
        piece(0, {left + fl, bottom + fb}, {right - fr, bottom}, uv_rect(1, 1, 1, 0));
        piece(0, {left, top - ft}, {left + fl, bottom + fb}, uv_rect(0, 1, 1, 1));
        piece(0, {right - fr, top - ft}, {right, bottom + fb}, uv_rect(1, 1, 0, 1));
    }

    void LayoutInstance::draw_capture(graphics::RenderMgr& r, int index, const math::mat4& world, float a) const
    {
        const bflyt::Pane& p = res->layout.panes[index];
        const PaneState& s = panes[index];
        const int source = captureUse[index];
        if (a <= 0.0f || source < 0 || s.size.x == 0.0f || s.size.y == 0.0f || g_captureDepth > 2)
            return;
        const bflyt::Pane& sp = res->layout.panes[size_t(source)];
        const PaneState& ss = panes[size_t(source)];
        if (ss.size.x == 0.0f || ss.size.y == 0.0f)
            return;

        const LayoutResource& owner = *s.materialOwner;
        const bflyt::Material* mat =
            s.material < owner.layout.materials.size() ? &owner.layout.materials[s.material] : nullptr;
        const std::vector<bflyt::TexSrt>* srts =
            mat ? (&owner == res ? &materials[s.material].texSrts : &mat->texSrts) : nullptr;
        math::vec2 uv0 = p.texCoords.empty() ? math::vec2{0, 0} : p.texCoords[0][0];
        math::vec2 uv1 = p.texCoords.empty() ? math::vec2{1, 1} : p.texCoords[0][3];
        if (srts && !srts->empty())
        {
            uv0 = apply_srt(uv0, (*srts)[0]);
            uv1 = apply_srt(uv1, (*srts)[0]);
        }
        if (std::abs(uv1.x - uv0.x) < 1e-4f || std::abs(uv1.y - uv0.y) < 1e-4f)
            return;

        const float left = rect_left(p.origin_x(), s.size.x), top = rect_top(p.origin_y(), s.size.y);
        const float sLeft = rect_left(sp.origin_x(), ss.size.x), sTop = rect_top(sp.origin_y(), ss.size.y);
        const float j = s.size.x / (uv1.x - uv0.x), k = s.size.y / (uv1.y - uv0.y);
        const float ax = j / ss.size.x, ay = k / ss.size.y;
        const float bx = left - sLeft * ax - uv0.x * j;
        const float by = top - sTop * ay + uv0.y * k;

        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const math::vec3 c : {math::vec3{left, top, 0}, math::vec3{left + s.size.x, top, 0},
                                   math::vec3{left, top - s.size.y, 0}, math::vec3{left + s.size.x, top - s.size.y, 0}})
        {
            const math::vec3 w = math::transform_point(world, c);
            x0 = std::min(x0, w.x);
            y0 = std::min(y0, w.y);
            x1 = std::max(x1, w.x);
            y1 = std::max(y1, w.y);
        }

        float tint = 0.0f;
        for (const bflyt::Color& c : s.vertexColors)
            tint += c[3] / 255.0f;
        tint *= 0.25f;
        const MaterialState maskState = mat ? (&owner == res ? materials[s.material] : default_material(owner, s.material))
                                            : MaterialState{};
        const bool wasClipped = g_clipped;
        const math::vec4 wasClip = g_clip;
        math::vec4 clip{x0, y0, x1, y1};
        if (wasClipped)
            clip = {std::max(clip.x, wasClip.x), std::max(clip.y, wasClip.y), std::min(clip.z, wasClip.z),
                    std::min(clip.w, wasClip.w)};
        const bool wasMapped = g_mapped;
        const math::vec4 wasBlack = g_mapBlack, wasWhite = g_mapWhite;
        const math::vec4 mapBlack = remap(maskState.black), mapWhite = remap(maskState.white);
        g_clipped = true;
        g_clip = clip;
        g_mapped = true;
        g_mapBlack = mapBlack;
        g_mapWhite = mapWhite;
        const bflyt::UserData* format = sp.user("CaptureOn");
        const bool alphaOnly = format && format->text == "BC4A";
        const bflyt::UserData* filter = sp.user("MultiFilterFile");
        const bflyt::UserData* scaleData = sp.user("CaptureScale");
        const float captureScale = scaleData && !scaleData->floats.empty() ? scaleData->floats[0] : 1.0f;
        const bool wasAlphaOnly = g_alphaOnly;
        g_alphaOnly = wasAlphaOnly || alphaOnly;
        ++g_captureDepth;
        const float uMin = std::min(uv0.x, uv1.x), uMax = std::max(uv0.x, uv1.x);
        const float vMin = std::min(uv0.y, uv1.y), vMax = std::max(uv0.y, uv1.y);
        const int tx0 = int(std::floor(uMin)), tx1 = std::min(tx0 + max_capture_tiles, int(std::ceil(uMax)));
        const int ty0 = int(std::floor(vMin)), ty1 = std::min(ty0 + max_capture_tiles, int(std::ceil(vMax)));
        const auto draw_tiles = [&](math::vec2 nudge, float alpha)
        {
            for (int ty = ty0; ty < std::max(ty1, ty0 + 1); ++ty)
                for (int tx = tx0; tx < std::max(tx1, tx0 + 1); ++tx)
                {
                    const math::vec3 shift{nudge.x + float(tx) * j, nudge.y - float(ty) * k, 0.0f};
                    const math::mat4 tile = world * math::translate(shift) * math::translate({bx, by, 0.0f}) *
                                            math::scale(math::vec3{ax, ay, 1.0f});
                    draw_children(r, source, tile, alpha);
                }
        };
        if (filter)
        {
            const float radius = blur_radius / std::max(0.25f, captureScale);
            constexpr int taps = 8;
            const float tapAlpha = a * tint * 0.3f;
            for (int t = 0; t < taps; ++t)
            {
                const float angle = 6.2831853f * float(t) / float(taps);
                draw_tiles({std::cos(angle) * radius, std::sin(angle) * radius}, tapAlpha);
            }
            draw_tiles({0.0f, 0.0f}, tapAlpha);
        }
        else
            draw_tiles({0.0f, 0.0f}, a * tint);
        --g_captureDepth;
        g_alphaOnly = wasAlphaOnly;
        g_clipped = wasClipped;
        g_clip = wasClip;
        g_mapped = wasMapped;
        g_mapBlack = wasBlack;
        g_mapWhite = wasWhite;
    }

    void LayoutInstance::draw_text(graphics::RenderMgr& r, int index, const math::mat4& world, float a) const
    {
        const bflyt::Pane& p = res->layout.panes[index];
        const PaneState& s = panes[index];
        if (a <= 0.0f || s.text.empty())
            return;

        graphics::UiDrawState state = material_state(s);

        if (p.textShadow)
        {
            graphics::UiDrawState shadow = state;
            math::vec4 top = to_vec4(p.shadowTop), bottom = to_vec4(p.shadowBottom);
            top.w *= a;
            bottom.w *= a;
            shadow.white = remapped_color({1, 1, 1, 1});
            shadow.black = remapped_color({top.x, top.y, top.z, 0});
            submit_text(r, index, world, p.shadowOffset, shadow, top, bottom);
        }

        math::vec4 top = to_vec4(p.textTop), bottom = to_vec4(p.textBottom);
        top.w *= a;
        bottom.w *= a;
        submit_text(r, index, world, {0, 0}, state, top, bottom);
    }

    void LayoutInstance::submit_text(graphics::RenderMgr& r, int index, const math::mat4& world, math::vec2 offset,
                                     const graphics::UiDrawState& base, math::vec4 topColor,
                                     math::vec4 bottomColor) const
    {
        const bflyt::Pane& p = res->layout.panes[index];
        const PaneState& s = panes[index];
        if (p.font >= res->fonts.size() || !res->fonts[p.font])
            return;
        const FontResource& fr = *res->fonts[p.font];
        const bffnt::Font& f = fr.font;
        if (f.width <= 0 || f.height <= 0 || fr.sheets.empty())
            return;

        struct Glyph
        {
            u16 index;
            bffnt::CharWidths widths;
        };
        std::vector<std::vector<Glyph>> lines(1);
        for (size_t i = 0; i < s.text.size(); ++i)
        {
            const char16_t c = s.text[i];
            if (c == 0)
                break;
            if (c == u'\n')
            {
                lines.emplace_back();
                continue;
            }
            if (c == 0x0E)
            {
                if (i + 3 < s.text.size())
                    i += 3 + s.text[i + 3] / 2;
                continue;
            }
            if (c < 0x20)
                continue;
            const u16 g = f.glyph_index(c);
            lines.back().push_back({g, f.char_widths(g)});
        }

        const float sx = p.fontSize.x / float(f.width);
        const float sy = p.fontSize.y / float(f.height);
        const float glyphHeight = float(f.cellHeight) * sy;
        const float lineHeight = float(f.lineFeed) * sy + p.lineSpace;

        std::vector<float> widths;
        float blockWidth = 0.0f;
        for (const auto& line : lines)
        {
            float w = 0.0f;
            for (const Glyph& g : line)
                w += float(g.widths.charWidth) * sx + p.charSpace;
            if (!line.empty())
                w -= p.charSpace;
            widths.push_back(w);
            blockWidth = std::max(blockWidth, w);
        }
        const float blockHeight = float(lines.size() - 1) * lineHeight + glyphHeight;

        const float left = rect_left(p.origin_x(), s.size.x) + offset.x;
        const float top = rect_top(p.origin_y(), s.size.y) + offset.y;
        const int hx = p.text_origin_x(), vy = p.text_origin_y();
        const float blockLeft = hx == 1   ? left
                                : hx == 2 ? left + s.size.x - blockWidth
                                          : left + (s.size.x - blockWidth) * 0.5f;
        const float blockTop = vy == 1   ? top
                               : vy == 2 ? top - s.size.y + blockHeight
                                         : top - (s.size.y - blockHeight) * 0.5f;
        const int align = p.textAlign == 0 ? hx : p.textAlign == 1 ? 1 : p.textAlign == 3 ? 2 : 0;

        graphics::UiDrawState state = base;
        const float sheetW = float(f.sheetWidth), sheetH = float(f.sheetHeight);
        const int perSheet = f.glyphs_per_sheet();
        float lineTop = blockTop;
        for (size_t l = 0; l < lines.size(); ++l)
        {
            float pen = align == 1   ? blockLeft
                        : align == 2 ? blockLeft + blockWidth - widths[l]
                                     : blockLeft + (blockWidth - widths[l]) * 0.5f;
            for (const Glyph& g : lines[l])
            {
                const int sheet = g.index / perSheet, cell = g.index % perSheet;
                if (sheet < int(fr.sheets.size()) && g.widths.glyphWidth > 0)
                {
                    const float cx = float((cell % f.cellsPerRow) * (f.cellWidth + 1) + 1);
                    const float cy = float((cell / f.cellsPerRow) * (f.cellHeight + 1) + 1);
                    const float x0 = pen + float(g.widths.left) * sx, x1 = x0 + float(g.widths.glyphWidth) * sx;
                    const float y0 = lineTop, y1 = lineTop - glyphHeight;
                    const float u0 = cx / sheetW, u1 = (cx + float(g.widths.glyphWidth)) / sheetW;
                    const float v0 = cy / sheetH, v1 = (cy + float(f.cellHeight)) / sheetH;
                    const float slant = p.italicRatio * glyphHeight;

                    const math::vec3 corners[4] = {
                        {x0 + slant, y0, 0}, {x1 + slant, y0, 0}, {x0, y1, 0}, {x1, y1, 0}};
                    const math::vec2 uvs[4] = {{u0, v0}, {u1, v0}, {u0, v1}, {u1, v1}};
                    std::array<graphics::UiVertex, 4> quad;
                    for (int i = 0; i < 4; ++i)
                    {
                        const math::vec3 pos = math::transform_point(world, corners[i]);
                        quad[i].position = {pos.x, pos.y};
                        quad[i].uv[0] = quad[i].uv[1] = quad[i].uv[2] = uvs[i];
                        quad[i].color = i < 2 ? topColor : bottomColor;
                    }
                    state.textures = {fr.sheets[sheet], graphics::invalid_handle, graphics::invalid_handle};
                    state.textureCount = 1;
                    state.wrapS = state.wrapT = {graphics::UiWrap::Clamp, graphics::UiWrap::Clamp, graphics::UiWrap::Clamp};
                    state.shade = fr.font.alphaOnly ? graphics::UiShade::OutlinedGlyph : graphics::UiShade::Texture;
                    r.submit_ui_quad(quad, state);
                }
                pen += float(g.widths.charWidth) * sx + p.charSpace;
            }
            lineTop -= lineHeight;
        }
    }
}