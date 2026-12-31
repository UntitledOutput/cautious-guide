#pragma once

#include "graphics/model_data.hpp"
#include "graphics/render.hpp"

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace filesys
{
    class FilesystemOperator;
}

namespace graphics
{
    struct ModelAsset
    {
        struct Part
        {
            MeshHandle mesh;
            u32 materialSlot;
            u32 node;
            int skin = -1;
            int visNode = -1;
        };

        std::string name;
        std::vector<Part> parts;
        std::vector<MaterialHandle> materials;
        std::vector<NodeData> nodes;
        std::vector<math::mat4> restWorld;
        std::vector<AnimationData> animations;
        std::vector<SkinData> skins;
        std::shared_ptr<const CollisionGeometry> collision;
        std::vector<MaterialData> materialData;
        std::vector<MaterialAnimData> materialAnims;
        std::vector<VisibilityAnimData> visibilityAnims;
        std::unordered_map<std::string, TextureHandle> textureByName;
        std::vector<MeshHandle> meshHandles;
        std::vector<TextureHandle> ownedTextures;
        std::vector<BufferHandle> ownedBuffers;
        math::vec3 boundsMin{};
        math::vec3 boundsMax{};
        bool bounded = false;
        bool released = false;
    };

    using MaterialResolver = std::function<MaterialHandle(const MaterialData&, std::span<const TextureHandle>)>;
    using PrimeHook = std::function<void(std::span<const ModelData* const>)>;
    using UploadHook = std::function<void(const std::string& key, const ModelData&, ModelAsset&)>;

    struct ModelCacheSettings
    {
        bool keepCollisionGeometry = true;
    };

    class ModelCache
    {
    public:
        ModelCache(RenderMgr& renderer, filesys::FilesystemOperator& fs) : renderer(renderer), fs(fs) {}

        void add_loader(std::unique_ptr<ModelLoader> loader) { loaders.push_back(std::move(loader)); }

        void set_material_resolver(MaterialResolver r) { resolver = std::move(r); }
        void set_upload_hook(UploadHook h) { uploadHook = std::move(h); }
        void set_prime_hook(PrimeHook h) { primeHook = std::move(h); }
        void prime(std::span<const ModelData* const> models) const
        {
            if (primeHook && !models.empty())
                primeHook(models);
        }

        ModelHandle load(const std::string& path);
        ModelHandle load(std::string key, std::span<const byte> data, std::string ext);
        ModelHandle generate(std::string key, const ModelData& data);
        ModelHandle generate(std::string key, ModelData&& data);

        template <class Build>
        void prepare(const std::string& key, Build&& build)
        {
            {
                std::lock_guard lock(preparedMutex);
                if (byPath.contains(key) || !preparing.insert(key).second)
                    return;
            }
            ModelData data = build();
            prime(std::array<const ModelData*, 1>{&data});
            std::lock_guard lock(preparedMutex);
            prepared.insert_or_assign(key, std::move(data));
        }
        std::optional<ModelData> take_prepared(const std::string& key);
        void drop_prepared();

        const ModelAsset& get(ModelHandle h) const { return assets[h]; }

        void release(ModelHandle h);

        bool alive(ModelHandle h) const { return h < assets.size() && !assets[h].released; }

        const ModelHandle find(std::string path);
        ModelHandle find_cached(const std::string& key) const;

        void SetSettings(ModelCacheSettings& _settings) { this->settings = _settings; }

    private:
        ModelData read(const std::string& path);
        ModelData read(std::span<const byte> data, std::string ext);
        ModelHandle store(std::string key, ModelAsset asset);
        ModelAsset upload(const std::string& key, const ModelData& data, ModelData* owned = nullptr);

        RenderMgr& renderer;
        filesys::FilesystemOperator& fs;
        MaterialResolver resolver;
        UploadHook uploadHook;
        PrimeHook primeHook;
        std::vector<std::unique_ptr<ModelLoader>> loaders;
        std::vector<ModelAsset> assets;
        std::unordered_map<std::string, ModelHandle> byPath;
        std::unordered_map<std::string, ModelData> prepared;
        std::unordered_set<std::string> preparing;
        std::mutex preparedMutex;
        std::unordered_map<std::string, TextureHandle> textureCache;
        std::unordered_map<TextureHandle, u32> textureRefs;
        std::unordered_map<TextureHandle, std::string> textureKeys;

        ModelCacheSettings settings;
    };

    TextureHandle create_texture(RenderMgr& r, const TextureData& t, bool generateMips = true);
    MeshHandle create_mesh(RenderMgr& r, const MeshData& m);
    void compute_node_world(std::span<const NodeData> nodes, std::span<math::mat4> out);

    void submit_model(RenderMgr& r, const ModelAsset& model, const math::mat4& world,
                      std::span<const MaterialHandle> overrides = {}, std::span<const math::mat4> pose = {},
                      bool castShadow = true, std::span<const u8> nodeVisible = {});
}
