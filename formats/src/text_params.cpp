#include "formats/text_params.hpp"

#include "core/strings.hpp"

#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    struct Token
    {
        enum class Kind
        {
            Open,
            Close,
            String,
            Word,
            End
        } kind;
        std::string text;
    };

    struct Lexer
    {
        std::span<const byte> src;
        size_t pos = 0;

        Token next()
        {
            for (;;)
            {
                while (pos < src.size() &&
                       (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n'))
                    ++pos;
                if (pos < src.size() && src[pos] == '#')
                {
                    while (pos < src.size() && src[pos] != '\n')
                        ++pos;
                    continue;
                }
                break;
            }

            if (pos >= src.size())
                return {Token::Kind::End, {}};

            const byte c = src[pos];
            if (c == '{')
            {
                ++pos;
                return {Token::Kind::Open, {}};
            }
            if (c == '}')
            {
                ++pos;
                return {Token::Kind::Close, {}};
            }
            if (c == '"')
            {
                const size_t start = ++pos;
                while (pos < src.size() && src[pos] != '"')
                    ++pos;
                Token t{Token::Kind::String,
                        std::string(reinterpret_cast<const char*>(src.data() + start), pos - start)};
                if (pos < src.size())
                    ++pos;
                return t;
            }

            const size_t start = pos;
            while (pos < src.size() && src[pos] > ' ' && src[pos] != '{' && src[pos] != '}' && src[pos] != '#')
                ++pos;
            return {Token::Kind::Word, std::string(reinterpret_cast<const char*>(src.data() + start), pos - start)};
        }
    };

    void parse_block(Lexer& lex, const std::string& prefix, TextParams& out, int depth)
    {
        if (depth > 64)
            throw std::runtime_error("params: nesting too deep");

        std::string name;
        std::vector<std::string> values;
        bool first = true;

        for (;;)
        {
            Token t = lex.next();
            switch (t.kind)
            {
                case Token::Kind::End:
                    throw std::runtime_error("params: unexpected end of file");
                case Token::Kind::Open:
                    parse_block(lex, name.empty() ? prefix : prefix + name + "/", out, depth + 1);
                    break;
                case Token::Kind::Close:
                    if (!name.empty() && !values.empty())
                        out.entries.push_back({name, prefix + name, std::move(values)});
                    return;
                case Token::Kind::String:
                    if (first)
                        name = std::move(t.text);
                    else
                        values.push_back(std::move(t.text));
                    break;
                case Token::Kind::Word:
                    values.push_back(std::move(t.text));
                    break;
            }
            first = false;
        }
    }

    float to_float(const std::string& s, float fallback)
    {
        float v = fallback;
        return util::parse_float(s, v) ? v : fallback;
    }
}

const TextParams::Entry* TextParams::find(std::string_view name) const
{
    for (const auto& e : entries)
        if (e.name == name || e.path == name)
            return &e;
    return nullptr;
}

float TextParams::get_float(std::string_view name, float fallback) const
{
    const Entry* e = find(name);
    return e ? to_float(e->values[0], fallback) : fallback;
}

int32_t TextParams::get_int(std::string_view name, int32_t fallback) const
{
    return int32_t(get_float(name, float(fallback)));
}

bool TextParams::get_bool(std::string_view name, bool fallback) const
{
    const Entry* e = find(name);
    if (!e)
        return fallback;
    const std::string& v = e->values[0];
    return v == "true" || v == "1";
}

std::string TextParams::get_string(std::string_view name, std::string fallback) const
{
    const Entry* e = find(name);
    return e ? e->values[0] : fallback;
}

math::vec3 TextParams::get_vec3(std::string_view name, math::vec3 fallback) const
{
    const Entry* e = find(name);
    if (!e)
        return fallback;
    math::vec3 v = fallback;
    for (size_t i = 0; i < 3 && i < e->values.size(); ++i)
        v[int(i)] = to_float(e->values[i], v[int(i)]);
    return v;
}

TextParams load_text_params(std::span<const byte> data)
{
    TextParams out;
    Lexer lex{data};
    for (;;)
    {
        Token t = lex.next();
        if (t.kind == Token::Kind::End)
            break;
        if (t.kind != Token::Kind::Open)
            throw std::runtime_error("params: expected '{'");
        parse_block(lex, {}, out, 0);
    }
    return out;
}
