#pragma once

#include "core/types.hpp"
#include "graphics/render_state.hpp"
#include "io/byte_blob.hpp"
#include "math/matrix.hpp"
#include "math/quaternion.hpp"
#include "math/vector.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace graphics
{
    using ModelHandle = u32;
    constexpr ModelHandle invalid_model = UINT32_MAX;
    constexpr MaterialHandle invalid_material = UINT32_MAX;

    struct MeshData
    {
        std::string name;
        std::vector<math::vec3> positions;
        std::vector<math::vec3> normals;
        std::vector<math::vec4> tangents;
        std::array<std::vector<math::vec2>, 4> uvs;
        std::vector<math::vec4> colors;
        std::vector<std::array<u16, 4>> joints;
        std::vector<math::vec4> weights;
        std::vector<u32> indices;
        u32 material = 0;
        int visNode = -1;
    };

    enum class TextureFormat : u8
    {
        R8,
        RG8,
        RGB8,
        RGBA8,
        BC1,
        BC2,
        BC3,
        BC4,
        BC5
    };

    struct TextureData
    {
        std::string name;
        u32 width = 0, height = 0;
        TextureFormat format = TextureFormat::RGBA8;
        std::vector<filesys::ByteBlob> mips;
        bool srgb = false;
        u32 swizzle = 0x00010203;
        std::string cacheKey;
    };

    using ParamValue = std::variant<float, int, math::vec2, math::vec3, math::vec4>;

    struct MaterialData
    {
        std::string name;
        std::string shader;
        std::unordered_map<std::string, ParamValue> params;
        std::unordered_map<std::string, u32> textures;
        RenderState state;
    };

    struct NodeData
    {
        std::string name;
        int parent = -1;
        math::vec3 translation{};
        math::quat rotation = math::quat::identity();
        math::vec3 scale{1.0f, 1.0f, 1.0f};
        std::vector<u32> meshes;
        int skin = -1;
        bool segmentScaleCompensate = false;
    };

    enum class AnimPath : u8
    {
        Translation,
        Rotation,
        Scale
    };
    enum class AnimInterp : u8
    {
        Step,
        Linear,
        CubicSpline
    };

    struct AnimationData
    {
        struct Channel
        {
            u32 node = 0;
            AnimPath path = AnimPath::Translation;
            AnimInterp interp = AnimInterp::Linear;
            std::vector<float> times;
            std::vector<math::vec4> values;
        };

        std::string name;
        float duration = 0.0f;
        bool loop = true;
        std::vector<Channel> channels;
        std::vector<std::pair<u32, bool>> segmentScale;
    };

    struct SkinData
    {
        std::vector<u32> joints;
        std::vector<math::mat4> inverseBind;
    };

    struct MaterialAnimData
    {
        struct ParamTrack
        {
            u32 material = 0;
            std::string param;
            u32 component = 0;
            std::vector<float> samples;
        };

        struct TextureTrack
        {
            u32 material = 0;
            std::vector<std::string> samplers;
            u16 base = 0;
            std::vector<u16> samples;
        };

        std::string name;
        u32 frameCount = 0;
        bool loop = false;
        std::vector<std::string> textures;
        std::vector<ParamTrack> params;
        std::vector<TextureTrack> patterns;
    };

    struct VisibilityAnimData
    {
        std::string name;
        u32 frameCount = 0;
        bool loop = false;
        std::vector<u32> nodes;
        std::vector<std::vector<u8>> samples;
    };

    struct CameraAnimData
    {
        enum Track : u32
        {
            Near,
            Far,
            Aspect,
            FieldOfView,
            PositionX,
            PositionY,
            PositionZ,
            RotationX,
            RotationY,
            RotationZ,
            Twist,
            TrackCount
        };

        std::string name;
        u32 frameCount = 0;
        bool loop = false;
        bool euler = false;
        std::array<std::vector<float>, TrackCount> tracks;

        float sample(Track t, float frame) const
        {
            const std::vector<float>& s = tracks[t];
            if (s.empty())
                return 0.0f;
            if (s.size() == 1)
                return s[0];
            const float f = std::clamp(frame, 0.0f, float(s.size() - 1));
            const size_t i = std::min(size_t(f), s.size() - 2);
            const float k = f - float(i);
            return s[i] + (s[i + 1] - s[i]) * k;
        }
    };

    struct CollisionGeometry;

    struct ModelData
    {
        std::vector<MeshData> meshes;
        std::vector<MaterialData> materials;
        std::vector<TextureData> textures;
        std::vector<NodeData> nodes;
        std::vector<AnimationData> animations;
        std::vector<SkinData> skins;
        std::vector<MaterialAnimData> materialAnims;
        std::vector<VisibilityAnimData> visibilityAnims;
        std::shared_ptr<const void> source;
        std::shared_ptr<const CollisionGeometry> collision;
    };

    struct CollisionGeometry
    {
        std::vector<math::vec3> positions;
        std::vector<u32> indices;
        std::vector<math::vec2> uv1;
        std::vector<math::vec3> normals;
        std::vector<u8> wallPaintable;
    };

    constexpr size_t paint_uv_set = 2;
    constexpr size_t detail_uv_set = 3;

    const std::vector<math::vec2>& paint_uvs(const MeshData& mesh);

    struct PaintLayout
    {
        int size = 0;
        float texelsPerUnit = 0.0f;
        size_t charts = 0;
        std::vector<MeshData> rims;
    };

    PaintLayout generate_paint_uvs(ModelData& data, float texelsPerUnit, int largest = 4096);

    std::shared_ptr<const CollisionGeometry> build_collision_geometry(const ModelData& data,
                                                                      std::span<const math::mat4> nodeWorld);

    struct LoadContext
    {
        std::string baseDir;
        std::function<std::vector<byte>(const std::string& path)> read;
    };

    class ModelLoader
    {
    public:
        virtual ~ModelLoader() = default;
        virtual bool handles(std::string_view extension) const = 0;
        virtual ModelData load(std::span<const byte> data, const LoadContext& ctx) = 0;
    };
}
