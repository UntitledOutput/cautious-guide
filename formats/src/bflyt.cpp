#include "formats/bflyt.hpp"

#include "formats/byte_reader.hpp"

#include <cstdint>

namespace bflyt
{
    namespace
    {
        constexpr size_t pane_name_size = 24;
        constexpr size_t pane_body_size = 76;
        constexpr size_t material_name_size = 28;
        constexpr size_t group_name_size = 34;
        constexpr size_t part_property_size = 40;

        std::string fixed_string(const filesys::ByteReader& r, size_t at, size_t size)
        {
            std::string s = r.string_at(at);
            if (s.size() > size)
                s.resize(size);
            return s;
        }

        Color read_color(filesys::ByteReader& r)
        {
            Color c;
            for (auto& v : c)
                v = r.read<u8>();
            return c;
        }

        std::vector<std::string> read_name_table(filesys::ByteReader& r, size_t body)
        {
            r.seek(body);
            const u16 count = r.read<u16>();
            r.skip(2);
            std::vector<std::string> out(count);
            for (u16 i = 0; i < count; ++i)
            {
                r.seek(body + 4 + size_t(i) * 4);
                out[i] = r.string_at(body + 4 + r.read<u32>());
            }
            return out;
        }

        Material read_material(filesys::ByteReader& r, size_t at)
        {
            Material m;
            m.name = fixed_string(r, at, material_name_size);
            r.seek(at + material_name_size);
            m.black = read_color(r);
            m.white = read_color(r);
            const u32 flags = r.read<u32>();

            const u32 texMaps = flags & 3;
            const u32 texSrts = (flags >> 2) & 3;
            const u32 texGens = (flags >> 4) & 3;
            const u32 tevStages = (flags >> 6) & 7;
            m.textureOnly = (flags >> 11) & 1;

            for (u32 i = 0; i < texMaps; ++i)
            {
                TexMap t;
                t.texture = r.read<u16>();
                const u8 s = r.read<u8>(), tt = r.read<u8>();
                t.wrapS = s & 3;
                t.filterMin = (s >> 2) & 3;
                t.wrapT = tt & 3;
                t.filterMag = (tt >> 2) & 3;
                m.texMaps.push_back(t);
            }
            for (u32 i = 0; i < texSrts; ++i)
            {
                TexSrt t;
                t.translate = r.read_vec2();
                t.rotate = r.read<float>();
                t.scale = r.read_vec2();
                m.texSrts.push_back(t);
            }
            for (u32 i = 0; i < texGens; ++i)
            {
                r.skip(1);
                m.texGenSources.push_back(r.read<u8>());
                r.skip(6);
            }
            for (u32 i = 0; i < tevStages; ++i)
            {
                TevStage t;
                t.colorMode = r.read<u8>();
                t.alphaMode = r.read<u8>();
                r.skip(2);
                m.tevStages.push_back(t);
            }
            if ((flags >> 9) & 1)
            {
                m.hasAlphaCompare = true;
                m.alphaFunc = r.read<u8>();
                r.skip(3);
                m.alphaRef = r.read<float>();
            }
            const auto read_blend = [&]()
            {
                BlendMode b;
                b.op = r.read<u8>();
                b.src = r.read<u8>();
                b.dst = r.read<u8>();
                b.logic = r.read<u8>();
                return b;
            };
            if ((flags >> 10) & 1)
            {
                m.hasBlend = true;
                m.blend = read_blend();
            }
            if ((flags >> 12) & 1)
            {
                m.hasAlphaBlend = true;
                m.alphaBlend = read_blend();
            }
            if ((flags >> 14) & 1)
                r.skip(12);
            r.skip(size_t((flags >> 15) & 3) * 20);
            if ((flags >> 17) & 1)
            {
                m.hasFontShadow = true;
                m.fontShadowBlack[0] = r.read<u8>();
                m.fontShadowBlack[1] = r.read<u8>();
                m.fontShadowBlack[2] = r.read<u8>();
                m.fontShadowBlack[3] = 255;
                m.fontShadowWhite = read_color(r);
                r.skip(1);
            }
            return m;
        }

        void read_pane(filesys::ByteReader& r, size_t body, Pane& p)
        {
            r.seek(body);
            p.flags = r.read<u8>();
            p.origin = r.read<u8>();
            p.alpha = r.read<u8>();
            r.skip(1);
            p.name = fixed_string(r, body + 4, pane_name_size);
            r.seek(body + 4 + pane_name_size + 8);
            p.translate = r.read_vec3();
            p.rotate = r.read_vec3();
            p.scale = r.read_vec2();
            p.size = r.read_vec2();
        }

        void read_picture(filesys::ByteReader& r, Pane& p)
        {
            for (auto& c : p.vertexColors)
                c = read_color(r);
            p.material = r.read<u16>();
            const u8 coords = r.read<u8>();
            r.skip(1);
            p.texCoords.resize(coords);
            for (auto& set : p.texCoords)
                for (auto& uv : set)
                    uv = r.read_vec2();
        }

        void read_window(filesys::ByteReader& r, size_t section, Pane& p)
        {
            for (float& v : p.windowInflation)
                v = float(r.read<std::int16_t>());
            for (float& v : p.windowFrameSize)
                v = float(r.read<u16>());
            const u8 frameCount = r.read<u8>();
            p.windowFlags = r.read<u8>();
            r.skip(2);
            const u32 contentOffset = r.read<u32>();
            const u32 frameTable = r.read<u32>();

            r.seek(section + contentOffset);
            read_picture(r, p);

            for (u8 i = 0; i < frameCount; ++i)
            {
                r.seek(section + frameTable + size_t(i) * 4);
                r.seek(section + r.read<u32>());
                WindowFrame f;
                f.material = r.read<u16>();
                f.flip = r.read<u8>();
                p.windowFrames.push_back(f);
            }
        }

        std::vector<UserData> read_user_data(filesys::ByteReader& r, size_t body)
        {
            r.seek(body);
            const u16 count = r.read<u16>();
            std::vector<UserData> out;
            for (u16 i = 0; i < count; ++i)
            {
                const size_t entry = body + 4 + size_t(i) * 12;
                r.seek(entry);
                const u32 nameOffset = r.read<u32>();
                const u32 dataOffset = r.read<u32>();
                const u16 n = r.read<u16>();
                const u8 type = r.read<u8>();
                UserData u;
                u.name = r.string_at(entry + nameOffset);
                if (type == 0)
                {
                    u.text = r.string_at(entry + dataOffset);
                    if (u.text.size() > n)
                        u.text.resize(n);
                }
                else
                {
                    r.seek(entry + dataOffset);
                    for (u16 k = 0; k < n; ++k)
                    {
                        if (type == 1)
                            u.ints.push_back(r.read<std::int32_t>());
                        else
                            u.floats.push_back(r.read<float>());
                    }
                }
                out.push_back(std::move(u));
            }
            return out;
        }

        void read_text(filesys::ByteReader& r, size_t section, Pane& p)
        {
            r.skip(2);
            const u16 textBytes = r.read<u16>();
            p.material = r.read<u16>();
            p.font = r.read<u16>();
            p.textPosition = r.read<u8>();
            p.textAlign = r.read<u8>();
            p.textFlags = r.read<u8>();
            r.skip(1);
            p.italicRatio = r.read<float>();
            const u32 textOffset = r.read<u32>();
            p.textTop = read_color(r);
            p.textBottom = read_color(r);
            p.fontSize = r.read_vec2();
            p.charSpace = r.read<float>();
            p.lineSpace = r.read<float>();
            const u32 textIdOffset = r.read<u32>();
            p.shadowOffset = r.read_vec2();
            p.shadowScale = r.read_vec2();
            p.shadowTop = read_color(r);
            p.shadowBottom = read_color(r);
            p.textShadow = (p.textFlags & 1) != 0;

            if (textOffset && textBytes)
            {
                r.seek(section + textOffset);
                for (u16 i = 0; i + 1 < textBytes; i += 2)
                {
                    const char16_t ch = char16_t(r.read<u16>());
                    if (ch == 0)
                        break;
                    p.text.push_back(ch);
                }
            }
            if (textIdOffset)
                p.textId = r.string_at(section + textIdOffset);
        }

        bool read_pane_section(filesys::ByteReader& r, size_t at, Pane& p);

        void read_part(filesys::ByteReader& r, size_t section, Pane& p, std::vector<Pane>& overrides)
        {
            const u32 count = r.read<u32>();
            p.partMagnify = r.read_vec2();
            const size_t props = r.position();
            p.partLayout = r.string_at(props + size_t(count) * part_property_size);
            for (u32 i = 0; i < count; ++i)
            {
                const size_t at = props + size_t(i) * part_property_size;
                PartOverride o;
                o.pane = fixed_string(r, at, pane_name_size);
                r.seek(at + pane_name_size + 4);
                const u32 paneOffset = r.read<u32>();
                Pane replacement;
                if (paneOffset && read_pane_section(r, section + paneOffset, replacement))
                {
                    o.replacement = int(overrides.size());
                    overrides.push_back(std::move(replacement));
                }
                if (!o.pane.empty())
                    p.partOverrides.push_back(std::move(o));
            }
        }

        bool read_pane_section(filesys::ByteReader& r, size_t at, Pane& p)
        {
            const std::string magic = fixed_string(r, at, 4);
            const size_t body = at + 8;
            if (magic != "pan1" && magic != "pic1" && magic != "txt1" && magic != "wnd1" && magic != "bnd1")
                return false;
            read_pane(r, body, p);
            r.seek(body + pane_body_size);
            if (magic == "pic1")
            {
                p.kind = PaneKind::Picture;
                read_picture(r, p);
            }
            else if (magic == "txt1")
            {
                p.kind = PaneKind::Text;
                read_text(r, at, p);
            }
            else if (magic == "wnd1")
            {
                p.kind = PaneKind::Window;
                read_window(r, at, p);
            }
            else if (magic == "bnd1")
                p.kind = PaneKind::Bounding;
            return true;
        }
    }

    int Layout::find_pane(std::string_view n) const
    {
        for (size_t i = 0; i < panes.size(); ++i)
            if (panes[i].name == n)
                return int(i);
        return -1;
    }

    int Layout::find_group(std::string_view n) const
    {
        for (size_t i = 0; i < groups.size(); ++i)
            if (groups[i].name == n)
                return int(i);
        return -1;
    }

    bool parse(std::span<const byte> file, Layout& out)
    {
        filesys::ByteReader r(file, true);
        if (!r.magic("FLYT"))
            return false;
        r.bigEndian = r.read<u16>() == 0xFEFF;
        const u16 headerSize = r.read<u16>();
        r.skip(8);
        const u16 sectionCount = r.read<u16>();

        size_t at = headerSize;
        int lastPane = -1;
        std::vector<int> paneStack;
        int lastGroup = -1;
        std::vector<int> groupStack;
        int userDataTarget = -1;

        for (u16 s = 0; s < sectionCount && at + 8 <= file.size(); ++s)
        {
            r.seek(at);
            const std::string magic = fixed_string(r, at, 4);
            r.skip(4);
            const u32 size = r.read<u32>();
            const size_t body = at + 8;

            if (magic == "lyt1")
            {
                r.seek(body);
                out.centered = r.read<u8>() != 0;
                r.skip(3);
                out.screenSize = r.read_vec2();
                r.skip(8);
                out.name = r.string_at(r.position());
            }
            else if (magic == "txl1")
                out.textures = read_name_table(r, body);
            else if (magic == "fnl1")
                out.fonts = read_name_table(r, body);
            else if (magic == "mat1")
            {
                r.seek(body);
                const u16 count = r.read<u16>();
                r.skip(2);
                for (u16 i = 0; i < count; ++i)
                {
                    r.seek(body + 4 + size_t(i) * 4);
                    out.materials.push_back(read_material(r, at + r.read<u32>()));
                }
            }
            else if (magic == "pan1" || magic == "pic1" || magic == "txt1" || magic == "wnd1" || magic == "prt1" ||
                     magic == "bnd1" || magic == "cpt1")
            {
                Pane p;
                read_pane(r, body, p);
                r.seek(body + pane_body_size);
                if (magic == "pic1")
                {
                    p.kind = PaneKind::Picture;
                    read_picture(r, p);
                }
                else if (magic == "txt1")
                {
                    p.kind = PaneKind::Text;
                    read_text(r, at, p);
                }
                else if (magic == "wnd1")
                {
                    p.kind = PaneKind::Window;
                    read_window(r, at, p);
                }
                else if (magic == "prt1")
                {
                    p.kind = PaneKind::Part;
                    read_part(r, at, p, out.overridePanes);
                }
                else if (magic == "bnd1")
                    p.kind = PaneKind::Bounding;
                else if (magic == "cpt1")
                    p.kind = PaneKind::Capture;

                p.parent = paneStack.empty() ? -1 : paneStack.back();
                lastPane = int(out.panes.size());
                if (p.parent >= 0)
                    out.panes[p.parent].children.push_back(lastPane);
                out.panes.push_back(std::move(p));
                userDataTarget = lastPane;
            }
            else if (magic == "usd1")
            {
                if (userDataTarget >= 0)
                    out.panes[userDataTarget].userData = read_user_data(r, body);
                userDataTarget = -1;
            }
            else if (magic == "pas1")
            {
                paneStack.push_back(lastPane);
                userDataTarget = -1;
            }
            else if (magic == "pae1")
            {
                if (!paneStack.empty())
                    paneStack.pop_back();
            }
            else if (magic == "grp1")
            {
                Group g;
                g.name = fixed_string(r, body, group_name_size);
                r.seek(body + group_name_size);
                const u16 count = r.read<u16>();
                for (u16 i = 0; i < count; ++i)
                    g.panes.push_back(fixed_string(r, body + group_name_size + 2 + size_t(i) * pane_name_size,
                                                   pane_name_size));
                g.parent = groupStack.empty() ? -1 : groupStack.back();
                lastGroup = int(out.groups.size());
                out.groups.push_back(std::move(g));
            }
            else if (magic == "grs1")
                groupStack.push_back(lastGroup);
            else if (magic == "gre1")
            {
                if (!groupStack.empty())
                    groupStack.pop_back();
            }

            if (size < 8)
                return false;
            at += size;
        }
        return !out.panes.empty();
    }
}