#include "bfres/bfres_internal.hpp"
#include "formats/gx2.hpp"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

float sample_curve(const bfrs::FSKA::FSKAAnimCurve& c, float frame)
{
    using Type = bfrs::FSKA::CurveType;

    if (c.frames.empty())
        return 0.0f;

    if (c.curveType == Type::BakedFloat || c.curveType == Type::BakedInt || c.curveType == Type::BakedBool)
    {
        const float local = std::clamp(frame - c.startFrame, 0.0f, float(c.keys.size() - 1));
        return c.keys[size_t(local)];
    }

    const size_t per = c.curveType == Type::Cubic ? 4 : c.curveType == Type::Linear ? 2 : 1;
    const size_t last = c.frames.size() - 1;

    if (frame <= c.frames.front())
        return c.keys[0];

    size_t i = size_t(std::upper_bound(c.frames.begin(), c.frames.end(), frame) - c.frames.begin()) - 1;
    if (i >= last)
        return c.keys[last * per];

    const float span = c.frames[i + 1] - c.frames[i];
    const float t = span > 0.0f ? (frame - c.frames[i]) / span : 0.0f;
    const float* k = &c.keys[i * per];

    if (per == 4)
        return k[0] + t * (k[1] + t * (k[2] + t * k[3]));
    if (per == 2)
        return k[0] + t * k[1];
    return k[0];
}

math::quat euler_zyx(float x, float y, float z)
{
    return math::angle_axis(z, {0, 0, 1}) * math::angle_axis(y, {0, 1, 0}) * math::angle_axis(x, {1, 0, 0});
}

bfrs::FSKA::FSKAAnimCurve load_anim_curve(filesys::ByteReader& r)
{
    bfrs::FSKA::FSKAAnimCurve curve{};

    auto flags = r.read<u16>();
    curve.frameType = (bfrs::FSKA::FrameType)(flags & 3);
    curve.keyType = (bfrs::FSKA::KeyType)((flags >> 2) & 3);
    curve.curveType = (bfrs::FSKA::CurveType)((flags >> 4) & 7);
    curve.preWrap = (bfrs::FSKA::WrapMode)((flags >> 8) & 3);
    curve.postWrap = (bfrs::FSKA::WrapMode)((flags >> 12) & 3);

    auto keyCount = r.read<u16>();
    curve.target = r.read<u32>();

    curve.startFrame = r.read<float>();
    curve.endFrame = r.read<float>();
    const u32 scaleBits = r.read<u32>();
    const u32 offsetBits = r.read<u32>();
    curve.scale = std::bit_cast<float>(scaleBits);
    curve.offset = std::bit_cast<float>(offsetBits);
    curve.delta = r.read<float>();

    auto framesOffset = r.read_rel_offset();
    auto keysOffset = r.read_rel_offset();

    r.seek(framesOffset);
    curve.frames.reserve(keyCount);
    for (u16 k = 0; k < keyCount; ++k)
    {
        switch (curve.frameType)
        {
            case bfrs::FSKA::FrameType::Float:
                curve.frames.push_back(r.read<float>());
                break;
            case bfrs::FSKA::FrameType::Fixed10x5:
                curve.frames.push_back(r.read<int16_t>() / 32.0f);
                break;
            case bfrs::FSKA::FrameType::Byte:
                curve.frames.push_back(float(r.read<u8>()));
                break;
            default:
                throw std::runtime_error("fska: unknown frame type");
        }
    }

    if (curve.curveType == bfrs::FSKA::CurveType::StepBool || curve.curveType == bfrs::FSKA::CurveType::BakedBool)
    {
        r.seek(keysOffset);
        std::vector<u32> words((size_t(keyCount) + 31) / 32);
        for (u32& w : words)
            w = r.read<u32>();
        for (u16 k = 0; k < keyCount; ++k)
            curve.keys.push_back(float((words[k / 32] >> (k % 32)) & 1u));
        return curve;
    }

    u32 elementsPerKey = 1;
    if (curve.curveType == bfrs::FSKA::CurveType::Cubic)
        elementsPerKey = 4;
    else if (curve.curveType == bfrs::FSKA::CurveType::Linear)
        elementsPerKey = 2;

    const bool integerKeys =
        curve.curveType == bfrs::FSKA::CurveType::StepInt || curve.curveType == bfrs::FSKA::CurveType::StepBool;

    r.seek(keysOffset);
    curve.keys.reserve(size_t(keyCount) * elementsPerKey);
    for (size_t k = 0; k < size_t(keyCount) * elementsPerKey; ++k)
    {
        switch (curve.keyType)
        {
            case bfrs::FSKA::KeyType::Float:
                curve.keys.push_back(integerKeys ? float(r.read<u32>()) : r.read<float>());
                break;
            case bfrs::FSKA::KeyType::Int16:
                curve.keys.push_back(float(r.read<int16_t>()));
                break;
            case bfrs::FSKA::KeyType::SByte:
                curve.keys.push_back(float(r.read<int8_t>()));
                break;
            default:
                throw std::runtime_error("fska: unknown key type");
        }
    }

    const bool intCurve =
        curve.curveType == bfrs::FSKA::CurveType::StepInt || curve.curveType == bfrs::FSKA::CurveType::BakedInt;
    for (size_t k = 0; k < curve.keys.size(); ++k)
    {
        if (intCurve)
            curve.keys[k] += float(int32_t(offsetBits));
        else
        {
            curve.keys[k] *= curve.scale;
            if (k % elementsPerKey == 0)
                curve.keys[k] += curve.offset;
        }
    }

    return curve;
}

BfresFile::FSKA load_skeletal_animation(filesys::ByteReader& r)
{
    bfrs::FSKA fska{};

    if (!r.magic("FSKA"))
        throw std::runtime_error("not fska");

    fska.name = r.read_string_offset();
    auto path = r.read_string_offset();

    fska.flags = r.read<u32>();
    fska.frameCount = r.read<u32>();

    auto boneAnimCount = r.read<u16>();
    r.read<u16>();
    auto curveCount = r.read<u32>();
    auto bakedSize = r.read<u32>();

    auto boneAnimArrayOffset = r.read_rel_offset();
    auto bindSkeletonOffset = r.read_rel_offset();
    auto bindIndexArrayOffset = r.read_rel_offset();

    r.seek(boneAnimArrayOffset);
    for (int i = 0; i < boneAnimCount; ++i)
    {
        r.seek(boneAnimArrayOffset + size_t(i) * 24);
        bfrs::FSKA::FSKABoneAnim anim{};

        anim.flags = r.read<u32>();
        anim.name = r.read_string_offset();
        auto beginRotate = r.read<byte>();
        auto beginTranslate = r.read<byte>();
        auto _curveCount = r.read<byte>();
        auto beginBaseTranslate = r.read<byte>();
        auto beginCurve = r.read<byte>();
        r.skip(3);
        auto curveArrayOffset = r.read_rel_offset();
        auto baseDataOffset = r.read_rel_offset();

        r.seek(baseDataOffset);
        {
            if (anim.flags & 0x08)
            {
                anim.baseScale = r.read_vec3();
            }
            if (anim.flags & 0x10)
            {
                anim.baseRotation = r.read_vec4();
            }
            if (anim.flags & 0x20)
            {
                anim.baseTranslation = r.read_vec3();
            }
        }

        for (int j = 0; j < _curveCount; ++j)
        {
            r.seek(curveArrayOffset + j * 36);
            anim.curves.push_back(load_anim_curve(r));
        }

        fska.bones.push_back(anim);
    }

    return fska;
}

struct CurveCursor
{
    const bfrs::FSKA::FSKAAnimCurve* c;
    size_t i = 0;

    float at(float frame)
    {
        using Type = bfrs::FSKA::CurveType;
        if (c->frames.empty())
            return 0.0f;
        if (c->curveType == Type::BakedFloat || c->curveType == Type::BakedInt || c->curveType == Type::BakedBool)
            return sample_curve(*c, frame);

        const size_t per = c->curveType == Type::Cubic ? 4 : c->curveType == Type::Linear ? 2 : 1;
        const size_t last = c->frames.size() - 1;
        if (frame <= c->frames.front())
            return c->keys[0];
        while (i < last && c->frames[i + 1] <= frame)
            ++i;
        if (i >= last)
            return c->keys[last * per];

        const float span = c->frames[i + 1] - c->frames[i];
        const float t = span > 0.0f ? (frame - c->frames[i]) / span : 0.0f;
        const float* k = &c->keys[i * per];
        if (per == 4)
            return k[0] + t * (k[1] + t * (k[2] + t * k[3]));
        if (per == 2)
            return k[0] + t * k[1];
        return k[0];
    }
};

graphics::AnimationData parse_skeletal_animation(const bfrs::FSKA& fska, const bfrs::FSKL& skeleton,
                                                 const std::unordered_map<std::string_view, u32>& boneLookup)
{
    using graphics::AnimPath;

    graphics::AnimationData anim{};
    anim.name = fska.name;
    anim.duration = float(fska.frameCount) / anim_fps;
    anim.loop = fska.loops();

    const bool euler = fska.eulerRotation();
    const u32 frameCount = fska.frameCount;

    for (const auto& boneAnim : fska.bones)
    {
        auto found = boneLookup.find(boneAnim.name);
        if (found == boneLookup.end())
            continue;
        const u32 node = found->second;
        const auto& bone = skeleton.bones[node];

        float base[10];
        const bool hasScale = boneAnim.flags & 0x08;
        const bool hasRotate = boneAnim.flags & 0x10;
        const bool hasTranslate = boneAnim.flags & 0x20;

        const math::vec3 s = hasScale ? boneAnim.baseScale : bone.scale;
        const math::vec3 t = hasTranslate ? boneAnim.baseTranslation : bone.position;
        math::vec4 r = hasRotate ? boneAnim.baseRotation : math::vec4{0.0f, 0.0f, 0.0f, 1.0f};
        if (!hasRotate && !euler)
            r = {bone.rotation.x, bone.rotation.y, bone.rotation.z, bone.rotation.w};

        base[0] = s.x;
        base[1] = s.y;
        base[2] = s.z;
        base[3] = r.x;
        base[4] = r.y;
        base[5] = r.z;
        base[6] = r.w;
        base[7] = t.x;
        base[8] = t.y;
        base[9] = t.z;

        auto slot = [](u32 target) -> int
        {
            switch (target)
            {
                case 0x04:
                    return 0;
                case 0x08:
                    return 1;
                case 0x0C:
                    return 2;
                case 0x20:
                    return 3;
                case 0x24:
                    return 4;
                case 0x28:
                    return 5;
                case 0x2C:
                    return 6;
                case 0x10:
                    return 7;
                case 0x14:
                    return 8;
                case 0x18:
                    return 9;
                default:
                    return -1;
            }
        };

        std::vector<std::pair<int, CurveCursor>> curves;
        curves.reserve(boneAnim.curves.size());
        bool curvedScale = false, curvedRotate = false, curvedTranslate = false;
        for (const auto& c : boneAnim.curves)
        {
            const int i = slot(c.target);
            if (i < 0)
                continue;
            curves.push_back({i, CurveCursor{&c}});
            curvedScale |= i <= 2;
            curvedRotate |= i >= 3 && i <= 6;
            curvedTranslate |= i >= 7;
        }

        const bool animScale = hasScale || curvedScale;
        const bool animRotate = hasRotate || curvedRotate;
        const bool animTranslate = hasTranslate || curvedTranslate;

        graphics::AnimationData::Channel sc, rc, tc;
        sc.node = rc.node = tc.node = node;
        sc.path = AnimPath::Scale;
        rc.path = AnimPath::Rotation;
        tc.path = AnimPath::Translation;
        sc.interp = rc.interp = tc.interp = graphics::AnimInterp::Linear;

        const u32 sFrames = curvedScale ? frameCount + 1 : 1;
        const u32 rFrames = curvedRotate ? frameCount + 1 : 1;
        const u32 tFrames = curvedTranslate ? frameCount + 1 : 1;
        const u32 lastFrame = std::max({sFrames, rFrames, tFrames});
        if (animScale)
            sc.times.reserve(sFrames), sc.values.reserve(sFrames);
        if (animRotate)
            rc.times.reserve(rFrames), rc.values.reserve(rFrames);
        if (animTranslate)
            tc.times.reserve(tFrames), tc.values.reserve(tFrames);

        float v[10];
        std::copy(std::begin(base), std::end(base), v);
        for (u32 f = 0; f < lastFrame; ++f)
        {
            for (auto& [i, cursor] : curves)
                v[i] = cursor.at(float(f));

            const float time = float(f) / anim_fps;

            if (animScale && f < sFrames)
            {
                sc.times.push_back(time);
                sc.values.push_back({v[0], v[1], v[2], 0.0f});
            }
            if (animRotate && f < rFrames)
            {
                const math::quat q =
                    math::normalize(euler ? euler_zyx(v[3], v[4], v[5]) : math::quat{v[3], v[4], v[5], v[6]});
                rc.times.push_back(time);
                rc.values.push_back({q.x, q.y, q.z, q.w});
            }
            if (animTranslate && f < tFrames)
            {
                tc.times.push_back(time);
                tc.values.push_back({v[7], v[8], v[9], 0.0f});
            }
        }

        if (animScale)
            anim.channels.push_back(std::move(sc));
        if (animRotate)
            anim.channels.push_back(std::move(rc));
        if (animTranslate)
            anim.channels.push_back(std::move(tc));
    }

    return anim;
}

bool BfresFile::FSKA::loops() const { return flags & 0x4; }

bool BfresFile::FSKA::eulerRotation() const { return (flags & 0x7000) == 0x1000; }

BfresFile::FSHU load_shader_param_animation(filesys::ByteReader& r)
{
    bfrs::FSHU anim{};
    if (!r.magic("FSHU"))
        throw std::runtime_error("not fshu");
    anim.name = r.read_string_offset();
    r.read_string_offset();
    anim.flags = r.read<u32>();
    anim.frameCount = r.read<u32>();
    const u16 matCount = r.read<u16>();
    r.read<u16>();
    r.read<u32>();
    r.read<u32>();
    r.read<u32>();
    r.read_rel_offset();
    r.read_rel_offset();
    const size_t matArray = r.read_rel_offset();

    for (u16 m = 0; m < matCount; ++m)
    {
        r.seek(matArray + size_t(m) * 32);
        bfrs::FSHU::MatAnim mat{};
        const u16 paramCount = r.read<u16>();
        const u16 curveCount = r.read<u16>();
        const u16 constantCount = r.read<u16>();
        r.read<u16>();
        r.read<u32>();
        r.read<u32>();
        mat.name = r.read_string_offset();
        const size_t infos = r.read_rel_offset();
        const size_t curves = r.read_rel_offset();
        const size_t constants = r.read_rel_offset();

        for (u16 i = 0; i < paramCount; ++i)
        {
            r.seek(infos + size_t(i) * 16);
            bfrs::FSHU::ParamInfo p{};
            p.beginCurve = r.read<u16>();
            p.floatCurves = r.read<u16>();
            p.intCurves = r.read<u16>();
            p.beginConstant = r.read<u16>();
            p.constantCount = r.read<u16>();
            r.read<u16>();
            p.name = r.read_string_offset();
            mat.params.push_back(std::move(p));
        }
        for (u16 i = 0; i < curveCount; ++i)
        {
            r.seek(curves + size_t(i) * 36);
            mat.curves.push_back(load_anim_curve(r));
        }
        if (constants)
            for (u16 i = 0; i < constantCount; ++i)
            {
                r.seek(constants + size_t(i) * 8);
                bfrs::FSHU::Constant c{};
                c.target = r.read<u32>();
                c.value = r.read<float>();
                mat.constants.push_back(c);
            }
        anim.materials.push_back(std::move(mat));
    }
    return anim;
}

BfresFile::FTXP load_texture_pattern_animation(filesys::ByteReader& r)
{
    bfrs::FTXP anim{};
    if (!r.magic("FTXP"))
        throw std::runtime_error("not ftxp");
    anim.name = r.read_string_offset();
    r.read_string_offset();
    anim.flags = r.read<u16>();
    r.read<u16>();
    anim.frameCount = r.read<u32>();
    r.read<u16>();
    const u16 matCount = r.read<u16>();
    r.read<u32>();
    r.read<u32>();
    r.read<u32>();
    r.read_rel_offset();
    r.read_rel_offset();
    const size_t matArray = r.read_rel_offset();
    const size_t texRefs = r.read_rel_offset();

    for (const auto& node : load_dictionary_at(r, texRefs).nodes)
        anim.textures.push_back(node.name);

    for (u16 m = 0; m < matCount; ++m)
    {
        r.seek(matArray + size_t(m) * 28);
        bfrs::FTXP::MatAnim mat{};
        const u16 patternCount = r.read<u16>();
        const u16 curveCount = r.read<u16>();
        r.read<u32>();
        r.read<u32>();
        mat.name = r.read_string_offset();
        const size_t infos = r.read_rel_offset();
        const size_t curves = r.read_rel_offset();
        const size_t base = r.read_rel_offset();

        for (u16 i = 0; i < patternCount; ++i)
        {
            r.seek(infos + size_t(i) * 8);
            bfrs::FTXP::PatternInfo p{};
            p.curveIndex = int(int8_t(r.read<byte>()));
            r.read<byte>();
            r.read<u16>();
            p.sampler = r.read_string_offset();
            mat.patterns.push_back(std::move(p));
        }
        for (u16 i = 0; i < curveCount; ++i)
        {
            r.seek(curves + size_t(i) * 36);
            mat.curves.push_back(load_anim_curve(r));
        }
        if (base)
            for (u16 i = 0; i < patternCount; ++i)
            {
                r.seek(base + size_t(i) * 2);
                mat.baseIndices.push_back(r.read<u16>());
            }
        anim.materials.push_back(std::move(mat));
    }
    return anim;
}

BfresFile::FVIS load_visibility_animation(filesys::ByteReader& r)
{
    bfrs::FVIS anim{};
    if (!r.magic("FVIS"))
        throw std::runtime_error("not fvis");
    anim.name = r.read_string_offset();
    r.read_string_offset();
    anim.flags = r.read<u16>();
    r.read<u16>();
    anim.frameCount = r.read<u32>();
    const u16 count = r.read<u16>();
    const u16 curveCount = r.read<u16>();
    r.read<u32>();
    r.read_rel_offset();
    r.read_rel_offset();
    const size_t names = r.read_rel_offset();
    const size_t curves = r.read_rel_offset();
    const size_t base = r.read_rel_offset();

    for (u16 i = 0; i < count; ++i)
    {
        r.seek(names + size_t(i) * 4);
        anim.names.push_back(r.read_string_offset());
    }
    for (u16 i = 0; i < curveCount; ++i)
    {
        r.seek(curves + size_t(i) * 36);
        anim.curves.push_back(load_anim_curve(r));
    }
    anim.base.assign(count, true);
    if (base)
    {
        u32 word = 0;
        for (u16 i = 0; i < count; ++i)
        {
            if (i % 32 == 0)
            {
                r.seek(base + size_t(i / 32) * 4);
                word = r.read<u32>();
            }
            anim.base[i] = ((word >> (i % 32)) & 1u) != 0;
        }
    }
    return anim;
}