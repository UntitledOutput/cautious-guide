#include "game/ui/layout.hpp"

#include "core/engine.hpp"
#include "formats/bflim.hpp"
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
        constexpr u32 gl_rgba = 0x1908;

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
            static constexpr F table[] = {F::Zero,     F::One,         F::DstColor, F::InvDstColor, F::SrcAlpha,
                                          F::InvSrcAlpha, F::DstAlpha, F::InvDstAlpha, F::SrcColor, F::InvSrcColor};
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
            res->sheets.push_back(r.create_texture(
                {res->font.sheetWidth, res->font.sheetHeight, sheet, gl_rgba, res->font.srgb, false}));
        res->font.sheets.clear();
        res->font.sheets.shrink_to_fit();

        const FontResource* out = res.get();
        cache[key] = std::move(res);
        return out;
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
        return r.create_texture({int(img.width), int(img.height), img.rgba, gl_rgba, img.srgb, false});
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

    graphics::UiDrawState material_state(const LayoutResource& owner, u16 material)
    {
        graphics::UiDrawState state;
        if (material >= owner.layout.materials.size())
            return state;
        const bflyt::Material& mat = owner.layout.materials[material];
        state.black = to_vec4(mat.black);
        state.white = to_vec4(mat.white);
        if (!mat.texMaps.empty() && mat.texMaps[0].texture < owner.textures.size())
        {
            state.texture = owner.textures[mat.texMaps[0].texture];
            state.wrapS = wrap_of(mat.texMaps[0].wrapS);
            state.wrapT = wrap_of(mat.texMaps[0].wrapT);
        }
        if (mat.hasBlend && mat.blend.op != 0)
        {
            state.op = op_of(mat.blend.op);
            state.src = factor_of(mat.blend.src);
            state.dst = factor_of(mat.blend.dst);
        }
        return state;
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

        const LayoutResource& owner = *s.materialOwner;
        const graphics::UiDrawState state = material_state(owner, s.material);
        const bflyt::Material* mat =
            s.material < owner.layout.materials.size() ? &owner.layout.materials[s.material] : nullptr;
            
        std::array<graphics::UiVertex, 4> quad;
        for (int i = 0; i < 4; ++i)
        {
            const math::vec3 pos = math::transform_point(world, local[i]);
            math::vec2 uv = p.texCoords.empty() ? math::vec2{float(i & 1), float(i >> 1)} : p.texCoords[0][i];
            if (mat && !mat->texSrts.empty())
                uv = apply_srt(uv, mat->texSrts[0]);
            math::vec4 color = to_vec4(s.vertexColors[i]);
            color.w *= a;
            quad[i] = {{pos.x, pos.y}, uv, color};
        }
        r.submit_ui_quad(quad, state);
    }

    void LayoutInstance::draw_text(graphics::RenderMgr& r, int index, const math::mat4& world, float a) const
    {
        const bflyt::Pane& p = res->layout.panes[index];
        const PaneState& s = panes[index];
        if (a <= 0.0f || s.text.empty())
            return;

        const LayoutResource& owner = *s.materialOwner;
        graphics::UiDrawState state = material_state(owner, s.material);
        const bflyt::Material* mat =
            s.material < owner.layout.materials.size() ? &owner.layout.materials[s.material] : nullptr;
        if (mat && mat->hasFontShadow)
        {
            state.shade = graphics::UiShade::OutlinedGlyph;
            state.black = to_vec4(mat->fontShadowBlack);
        }

        if (p.textShadow)
        {
            graphics::UiDrawState shadow = state;
            math::vec4 top = to_vec4(p.shadowTop), bottom = to_vec4(p.shadowBottom);
            top.w *= a;
            bottom.w *= a;
            shadow.white = {1, 1, 1, 1};
            shadow.black = {top.x, top.y, top.z, 1};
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
                        quad[i] = {{pos.x, pos.y}, uvs[i], i < 2 ? topColor : bottomColor};
                    }
                    state.texture = fr.sheets[sheet];
                    state.wrapS = state.wrapT = graphics::UiWrap::Clamp;
                    state.shade = (!f.srgb && base.shade == graphics::UiShade::OutlinedGlyph)
                                      ? graphics::UiShade::OutlinedGlyph
                                      : graphics::UiShade::Texture;
                    r.submit_ui_quad(quad, state);
                }
                pen += float(g.widths.charWidth) * sx + p.charSpace;
            }
            lineTop -= lineHeight;
        }
    }
}