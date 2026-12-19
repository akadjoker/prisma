#include "platform.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/ShaderBlob.h"

#include "bench_bloom.frag.h"
#include "bench_color.frag.h"
#include "bench_copy.frag.h"
#include "bench_fill.frag.h"
#include "bench_fullscreen.vert.h"
#include "bench_gbuffer.frag.h"
#include "bench_gbuffer.vert.h"
#include "bench_instanced.vert.h"
#include "bench_light.frag.h"
#include "bench_mesh.vert.h"
#include "bench_particles.comp.h"
#include "bench_points.vert.h"
#include "bench_quad.vert.h"

#include <ct/sort.hpp>
#include <ct/vector.hpp>

#ifdef PRISMA_BENCH_HEADLESS
#include "Headless.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace prisma;

namespace
{

const float kPi = 3.14159265358979f;

struct Options
{
    const char* backend = "gl";
    bool window = false;
    int frames = 300;
    int warmup = 20;
    const char* scene = "all";
    int width = 1280;
    int height = 720;
    const char* csv = nullptr;
    const char* save = nullptr;
    const char* compare = nullptr;
};

struct Size
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

int g_messages = 0;

void countLog(const char* message)
{
    if (g_messages++ < 3) fprintf(stderr, "driver: %s\n", message);
}

std::uint32_t hash(std::uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

float unit(std::uint32_t seed)
{
    return static_cast<float>(hash(seed) >> 8) * (1.0f / 16777216.0f);
}

std::uint32_t roundUp(std::uint32_t value, std::uint32_t alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

struct Context
{
    Driver* driver = nullptr;
    bool window = false;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    TextureHandle finalTexture;

    ShaderHandle shader(const ShaderBlob& blob) const
    {
        return driver->createShader(shaderDesc(blob, driver->caps()));
    }

    void finalTarget(PipelineDesc& desc) const
    {
        if (window)
        {
            desc.targets.window = true;
            return;
        }
        desc.targets.window = false;
        desc.targets.colors[0] = TextureFormat::RGBA8;
        desc.targets.colorCount = 1;
    }

    RenderPassDesc finalPass(bool clear, float red, float green, float blue) const
    {
        RenderPassDesc pass;
        if (!window)
        {
            pass.colors[0].texture = finalTexture;
            pass.colorCount = 1;
        }
        pass.colorLoad = clear ? LoadOp::Clear : LoadOp::Load;
        pass.clearColor[0] = red;
        pass.clearColor[1] = green;
        pass.clearColor[2] = blue;
        pass.clearColor[3] = 1.0f;
        return pass;
    }

    RenderTarget finalSource() const
    {
        RenderTarget target;
        if (!window) target.texture = finalTexture;
        return target;
    }
};

class Scene
{
public:
    virtual ~Scene() {}
    virtual const char* name() const = 0;
    virtual const char* unsupported(const Caps&) const { return nullptr; }
    virtual bool create(Context& context) = 0;
    virtual void record(Context& context, std::uint32_t frame) = 0;

    std::uint64_t triangles = 0;
    std::uint64_t items = 0;
    const char* itemUnit = "draws";

    void release(Driver* driver)
    {
        for (std::size_t i = 0; i < pipelines_.size(); ++i) driver->destroy(pipelines_[i]);
        for (std::size_t i = 0; i < shaders_.size(); ++i) driver->destroy(shaders_[i]);
        for (std::size_t i = 0; i < buffers_.size(); ++i) driver->destroy(buffers_[i]);
        for (std::size_t i = 0; i < textures_.size(); ++i) driver->destroy(textures_[i]);
        for (std::size_t i = 0; i < samplers_.size(); ++i) driver->destroy(samplers_[i]);
        pipelines_.clear();
        shaders_.clear();
        buffers_.clear();
        textures_.clear();
        samplers_.clear();
    }

protected:
    ShaderHandle shader(Context& context, const ShaderBlob& blob)
    {
        const ShaderHandle handle = context.shader(blob);
        if (handle.valid()) shaders_.push_back(handle);
        return handle;
    }

    PipelineHandle pipeline(Context& context, const PipelineDesc& desc)
    {
        const PipelineHandle handle = context.driver->createPipeline(desc);
        if (handle.valid()) pipelines_.push_back(handle);
        return handle;
    }

    PipelineHandle computePipeline(Context& context, const ComputePipelineDesc& desc)
    {
        const PipelineHandle handle = context.driver->createComputePipeline(desc);
        if (handle.valid()) pipelines_.push_back(handle);
        return handle;
    }

    BufferHandle buffer(Context& context, const BufferDesc& desc)
    {
        const BufferHandle handle = context.driver->createBuffer(desc);
        if (handle.valid()) buffers_.push_back(handle);
        return handle;
    }

    TextureHandle texture(Context& context, const TextureDesc& desc)
    {
        const TextureHandle handle = context.driver->createTexture(desc);
        if (handle.valid()) textures_.push_back(handle);
        return handle;
    }

    SamplerHandle sampler(Context& context, const SamplerDesc& desc)
    {
        const SamplerHandle handle = context.driver->createSampler(desc);
        if (handle.valid()) samplers_.push_back(handle);
        return handle;
    }

private:
    ct::Vector<PipelineHandle> pipelines_;
    ct::Vector<ShaderHandle> shaders_;
    ct::Vector<BufferHandle> buffers_;
    ct::Vector<TextureHandle> textures_;
    ct::Vector<SamplerHandle> samplers_;
};

PipelineDesc meshLayout()
{
    PipelineDesc desc;
    desc.vertexBuffers[0].stride = sizeof(float) * 2;
    desc.vertexBufferCount = 1;
    desc.attributes[0].location = 0;
    desc.attributes[0].format = VertexFormat::Float2;
    desc.attributeCount = 1;
    return desc;
}

struct DrawParams
{
    float color[4];
    float place[4];
    float axes[4];
};

class DrawsScene : public Scene
{
public:
    static const std::uint32_t kDraws = 20000;
    static const std::uint32_t kMeshes = 1024;
    static const std::uint32_t kColumns = 200;

    const char* name() const override { return "draws"; }

    bool create(Context& context) override
    {
        Driver* driver = context.driver;
        PipelineDesc desc = meshLayout();
        desc.vertexShader = shader(context, bench_mesh_vert);
        desc.fragmentShader = shader(context, bench_color_frag);
        desc.uniformBlockCount = 1;
        desc.uniformBlocks[0].name = "Params";
        desc.uniformBlocks[0].slot = 2;
        context.finalTarget(desc);
        pipeline_ = pipeline(context, desc);

        for (std::uint32_t i = 0; i < kMeshes; ++i)
        {
            float corners[8] = { -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, 1.0f };
            for (std::uint32_t k = 0; k < 8; ++k) corners[k] += (unit(i * 8 + k) - 0.5f) * 0.7f;
            BufferDesc bufferDesc;
            bufferDesc.size = sizeof(corners);
            bufferDesc.data = corners;
            meshes_.push_back(buffer(context, bufferDesc));
        }

        const std::uint16_t indices[6] = { 0, 1, 2, 0, 2, 3 };
        BufferDesc indexDesc;
        indexDesc.usage = BufferUsage::Index;
        indexDesc.size = sizeof(indices);
        indexDesc.data = indices;
        indexDesc.indexFormat = IndexFormat::UInt16;
        indices_ = buffer(context, indexDesc);

        stride_ = roundUp(sizeof(DrawParams), driver->caps().uniformBufferOffsetAlignment);
        ct::Vector<unsigned char> bytes;
        bytes.resize(static_cast<std::size_t>(stride_) * kDraws);
        memset(bytes.data(), 0, bytes.size());
        const std::uint32_t rows = kDraws / kColumns;
        const float radius = 1.6f;
        for (std::uint32_t i = 0; i < kDraws; ++i)
        {
            DrawParams params;
            const std::uint32_t seed = 0x10000u + i * 4;
            params.color[0] = 0.25f + 0.75f * unit(seed);
            params.color[1] = 0.25f + 0.75f * unit(seed + 1);
            params.color[2] = 0.25f + 0.75f * unit(seed + 2);
            params.color[3] = 1.0f;
            params.place[0] = (static_cast<float>(i % kColumns) + 0.5f) / kColumns * 2.0f - 1.0f;
            params.place[1] = (static_cast<float>(i / kColumns) + 0.5f) / rows * 2.0f - 1.0f;
            params.place[2] = radius * 2.0f / static_cast<float>(context.width);
            params.place[3] = radius * 2.0f / static_cast<float>(context.height);
            const float angle = unit(seed + 3) * 2.0f * kPi;
            params.axes[0] = cosf(angle);
            params.axes[1] = sinf(angle);
            params.axes[2] = 0.0f;
            params.axes[3] = 0.0f;
            memcpy(bytes.data() + static_cast<std::size_t>(i) * stride_, &params, sizeof(params));
        }
        BufferDesc uniformDesc;
        uniformDesc.usage = BufferUsage::Uniform;
        uniformDesc.size = static_cast<std::uint32_t>(bytes.size());
        uniformDesc.data = bytes.data();
        params_ = buffer(context, uniformDesc);

        triangles = kDraws * 2;
        items = kDraws;
        itemUnit = "draws";
        return pipeline_.valid() && indices_.valid() && params_.valid();
    }

    void record(Context& context, std::uint32_t) override
    {
        Driver* driver = context.driver;
        driver->beginRenderPass(context.finalPass(true, 0.04f, 0.04f, 0.06f));
        driver->bindPipeline(pipeline_);
        driver->bindIndexBuffer(indices_);
        for (std::uint32_t i = 0; i < kDraws; ++i)
        {
            driver->bindUniformBuffer(2, params_, i * stride_, sizeof(DrawParams));
            driver->bindVertexBuffer(0, meshes_[i % kMeshes], 0);
            driver->drawIndexed(6, 0);
        }
        driver->endRenderPass();
    }

private:
    PipelineHandle pipeline_;
    BufferHandle indices_;
    BufferHandle params_;
    ct::Vector<BufferHandle> meshes_;
    std::uint32_t stride_ = 0;
};

class InstancedScene : public Scene
{
public:
    static const std::uint32_t kColumns = 500;
    static const std::uint32_t kRows = 500;
    static const std::uint32_t kSides = 8;

    const char* name() const override { return "instanced"; }

    bool create(Context& context) override
    {
        PipelineDesc desc = meshLayout();
        desc.vertexShader = shader(context, bench_instanced_vert);
        desc.fragmentShader = shader(context, bench_color_frag);
        desc.vertexBuffers[1].stride = 12;
        desc.vertexBuffers[1].step = VertexStep::Instance;
        desc.vertexBufferCount = 2;
        desc.attributes[1].location = 1;
        desc.attributes[1].format = VertexFormat::Float2;
        desc.attributes[1].buffer = 1;
        desc.attributes[2].location = 2;
        desc.attributes[2].format = VertexFormat::UByte4Norm;
        desc.attributes[2].offset = 8;
        desc.attributes[2].buffer = 1;
        desc.attributeCount = 3;
        context.finalTarget(desc);
        pipeline_ = pipeline(context, desc);

        float vertices[(kSides + 1) * 2];
        vertices[0] = 0.0f;
        vertices[1] = 0.0f;
        for (std::uint32_t k = 0; k < kSides; ++k)
        {
            const float angle = static_cast<float>(k) * 2.0f * kPi / kSides;
            vertices[(k + 1) * 2] = cosf(angle);
            vertices[(k + 1) * 2 + 1] = sinf(angle);
        }
        BufferDesc vertexDesc;
        vertexDesc.size = sizeof(vertices);
        vertexDesc.data = vertices;
        mesh_ = buffer(context, vertexDesc);

        std::uint16_t indices[kSides * 3];
        for (std::uint32_t k = 0; k < kSides; ++k)
        {
            indices[k * 3] = 0;
            indices[k * 3 + 1] = static_cast<std::uint16_t>(k + 1);
            indices[k * 3 + 2] = static_cast<std::uint16_t>((k + 1) % kSides + 1);
        }
        BufferDesc indexDesc;
        indexDesc.usage = BufferUsage::Index;
        indexDesc.size = sizeof(indices);
        indexDesc.data = indices;
        indices_ = buffer(context, indexDesc);

        struct Instance
        {
            float x;
            float y;
            unsigned char color[4];
        };
        ct::Vector<Instance> instances;
        instances.resize(kColumns * kRows);
        for (std::uint32_t i = 0; i < kColumns * kRows; ++i)
        {
            Instance& instance = instances[i];
            instance.x = (static_cast<float>(i % kColumns) + 0.5f) / kColumns * 2.0f - 1.0f;
            instance.y = (static_cast<float>(i / kColumns) + 0.5f) / kRows * 2.0f - 1.0f;
            const std::uint32_t seed = 0x20000u + i;
            instance.color[0] = static_cast<unsigned char>(64 + hash(seed) % 192);
            instance.color[1] = static_cast<unsigned char>(64 + hash(seed + 7) % 192);
            instance.color[2] = static_cast<unsigned char>(64 + hash(seed + 13) % 192);
            instance.color[3] = 255;
        }
        BufferDesc instanceDesc;
        instanceDesc.size = static_cast<std::uint32_t>(instances.size() * sizeof(Instance));
        instanceDesc.data = instances.data();
        instances_ = buffer(context, instanceDesc);

        scaleX_ = 1.6f * 2.0f / static_cast<float>(context.width);
        scaleY_ = 1.6f * 2.0f / static_cast<float>(context.height);
        triangles = static_cast<std::uint64_t>(kColumns) * kRows * kSides;
        items = static_cast<std::uint64_t>(kColumns) * kRows;
        itemUnit = "instances";
        return pipeline_.valid() && mesh_.valid() && indices_.valid() && instances_.valid();
    }

    void record(Context& context, std::uint32_t frame) override
    {
        Driver* driver = context.driver;
        const float angle = static_cast<float>(frame) * 0.01f;
        const float spin[4] = { cosf(angle), sinf(angle), scaleX_, scaleY_ };
        driver->beginRenderPass(context.finalPass(true, 0.0f, 0.0f, 0.0f));
        driver->bindPipeline(pipeline_);
        driver->setPushConstants(0, spin, sizeof(spin));
        driver->bindVertexBuffer(0, mesh_, 0);
        driver->bindVertexBuffer(1, instances_, 0);
        driver->bindIndexBuffer(indices_);
        driver->drawIndexed(kSides * 3, 0, kColumns * kRows);
        driver->endRenderPass();
    }

private:
    PipelineHandle pipeline_;
    BufferHandle mesh_;
    BufferHandle indices_;
    BufferHandle instances_;
    float scaleX_ = 0.0f;
    float scaleY_ = 0.0f;
};

class FillScene : public Scene
{
public:
    static const std::uint32_t kPasses = 8;
    static const std::uint32_t kWidth = 1920;
    static const std::uint32_t kHeight = 1080;
    static const std::uint32_t kSource = 1024;

    const char* name() const override { return "fill"; }

    const char* unsupported(const Caps& caps) const override
    {
        if (!caps.halfFloatColorTargets) return "no half float colour targets";
        return nullptr;
    }

    bool create(Context& context) override
    {
        const ShaderHandle vertex = shader(context, bench_fullscreen_vert);
        PipelineDesc desc;
        desc.vertexShader = vertex;
        desc.fragmentShader = shader(context, bench_fill_frag);
        desc.textureCount = 1;
        desc.textures[0].name = "uTexture";
        desc.textures[0].slot = 3;
        desc.targets.window = false;
        desc.targets.colors[0] = TextureFormat::RGBA16F;
        desc.targets.colorCount = 1;
        desc.blend = true;
        desc.srcColor = BlendFactor::SrcAlpha;
        desc.dstColor = BlendFactor::OneMinusSrcAlpha;
        desc.srcAlpha = BlendFactor::One;
        desc.dstAlpha = BlendFactor::OneMinusSrcAlpha;
        fill_ = pipeline(context, desc);

        PipelineDesc copyDesc;
        copyDesc.vertexShader = vertex;
        copyDesc.fragmentShader = shader(context, bench_copy_frag);
        copyDesc.textureCount = 1;
        copyDesc.textures[0].name = "uTexture";
        copyDesc.textures[0].slot = 3;
        context.finalTarget(copyDesc);
        copy_ = pipeline(context, copyDesc);

        ct::Vector<unsigned char> texels;
        texels.resize(kSource * kSource * 4);
        for (std::uint32_t y = 0; y < kSource; ++y)
            for (std::uint32_t x = 0; x < kSource; ++x)
            {
                unsigned char* texel = texels.data() + (y * kSource + x) * 4;
                const unsigned checker = ((x / 64 + y / 64) & 1) ? 150 : 40;
                texel[0] = static_cast<unsigned char>(x * 255 / (kSource - 1));
                texel[1] = static_cast<unsigned char>(y * 255 / (kSource - 1));
                texel[2] = static_cast<unsigned char>(checker + (hash(x + y * kSource) & 63));
                texel[3] = 255;
            }
        TextureDesc sourceDesc;
        sourceDesc.width = kSource;
        sourceDesc.height = kSource;
        sourceDesc.mipLevels = 0;
        sourceDesc.generateMipmaps = true;
        sourceDesc.data = texels.data();
        source_ = texture(context, sourceDesc);

        TextureDesc accumulateDesc;
        accumulateDesc.format = TextureFormat::RGBA16F;
        accumulateDesc.width = kWidth;
        accumulateDesc.height = kHeight;
        accumulateDesc.usage = kTextureSampled | kTextureRenderTarget;
        accumulate_ = texture(context, accumulateDesc);

        SamplerDesc samplerDesc;
        samplerDesc.addressU = AddressMode::Repeat;
        samplerDesc.addressV = AddressMode::Repeat;
        sampler_ = sampler(context, samplerDesc);
        SamplerDesc clampDesc;
        clampDesc.mipFilter = MipFilter::None;
        clampDesc.addressU = AddressMode::ClampToEdge;
        clampDesc.addressV = AddressMode::ClampToEdge;
        clamp_ = sampler(context, clampDesc);

        triangles = kPasses + 1;
        items = static_cast<std::uint64_t>(kPasses) * kWidth * kHeight;
        itemUnit = "pixels";
        return fill_.valid() && copy_.valid() && source_.valid() && accumulate_.valid() &&
               sampler_.valid() && clamp_.valid();
    }

    void record(Context& context, std::uint32_t frame) override
    {
        Driver* driver = context.driver;
        for (std::uint32_t i = 0; i < kPasses; ++i)
        {
            RenderPassDesc pass;
            pass.colors[0].texture = accumulate_;
            pass.colorCount = 1;
            pass.colorLoad = i == 0 ? LoadOp::Clear : LoadOp::Load;
            pass.clearColor[0] = 0.0f;
            pass.clearColor[1] = 0.0f;
            pass.clearColor[2] = 0.0f;
            pass.clearColor[3] = 0.0f;
            driver->beginRenderPass(pass);
            driver->bindPipeline(fill_);
            driver->bindTexture(3, source_, sampler_);
            const float layer[7] = { 0.6f + 0.4f * unit(i), 0.6f + 0.4f * unit(i + 100),
                0.6f + 0.4f * unit(i + 200), 0.3f,
                0.07f * static_cast<float>(i) + static_cast<float>(frame) * 0.002f,
                0.05f * static_cast<float>(i), 1.0f + 0.12f * static_cast<float>(i) };
            driver->setPushConstants(0, layer, sizeof(layer));
            driver->draw(3, 0);
            driver->endRenderPass();
        }
        driver->beginRenderPass(context.finalPass(true, 0.0f, 0.0f, 0.0f));
        driver->bindPipeline(copy_);
        driver->bindTexture(3, accumulate_, clamp_);
        driver->draw(3, 0);
        driver->endRenderPass();
    }

private:
    PipelineHandle fill_;
    PipelineHandle copy_;
    TextureHandle source_;
    TextureHandle accumulate_;
    SamplerHandle sampler_;
    SamplerHandle clamp_;
};

class ComputeScene : public Scene
{
public:
    static const std::uint32_t kParticles = 1u << 20;

    const char* name() const override { return "compute"; }

    const char* unsupported(const Caps& caps) const override
    {
        if (!caps.compute) return "no compute shaders";
        if (!caps.storageBuffersInGraphics) return "no storage buffers in graphics shaders";
        return nullptr;
    }

    bool create(Context& context) override
    {
        ComputePipelineDesc computeDesc;
        computeDesc.shader = shader(context, bench_particles_comp);
        computeDesc.storageBufferCount = 1;
        computeDesc.storageBuffers[0].name = "Particles";
        computeDesc.storageBuffers[0].slot = 0;
        step_ = computePipeline(context, computeDesc);

        PipelineDesc desc;
        desc.vertexShader = shader(context, bench_points_vert);
        desc.fragmentShader = shader(context, bench_color_frag);
        desc.topology = Topology::Points;
        desc.storageBufferCount = 1;
        desc.storageBuffers[0].name = "Particles";
        desc.storageBuffers[0].slot = 0;
        desc.blend = true;
        desc.srcColor = BlendFactor::One;
        desc.dstColor = BlendFactor::One;
        desc.srcAlpha = BlendFactor::One;
        desc.dstAlpha = BlendFactor::One;
        context.finalTarget(desc);
        points_ = pipeline(context, desc);

        ct::Vector<float> particles;
        particles.resize(static_cast<std::size_t>(kParticles) * 4);
        for (std::uint32_t i = 0; i < kParticles; ++i)
        {
            float* particle = particles.data() + static_cast<std::size_t>(i) * 4;
            particle[0] = (unit(i * 4) * 2.0f - 1.0f) * 0.9f;
            particle[1] = (unit(i * 4 + 1) * 2.0f - 1.0f) * 0.9f;
            particle[2] = (unit(i * 4 + 2) * 2.0f - 1.0f) * 0.3f;
            particle[3] = (unit(i * 4 + 3) * 2.0f - 1.0f) * 0.3f;
        }
        BufferDesc bufferDesc;
        bufferDesc.usage = BufferUsage::Storage;
        bufferDesc.size = kParticles * 16;
        bufferDesc.data = particles.data();
        particles_ = buffer(context, bufferDesc);

        triangles = 0;
        items = kParticles;
        itemUnit = "particles";
        return step_.valid() && points_.valid() && particles_.valid();
    }

    void record(Context& context, std::uint32_t) override
    {
        Driver* driver = context.driver;
        struct Push
        {
            float dt;
            std::uint32_t count;
        } push = { 1.0f / 60.0f, kParticles };
        driver->beginComputePass();
        driver->bindPipeline(step_);
        driver->bindStorageBuffer(0, particles_, 0, kParticles * 16);
        driver->setPushConstants(0, &push, sizeof(push));
        driver->dispatch(kParticles / 256, 1, 1);
        driver->endComputePass();

        driver->beginRenderPass(context.finalPass(true, 0.0f, 0.0f, 0.0f));
        driver->bindPipeline(points_);
        driver->bindStorageBuffer(0, particles_, 0, kParticles * 16);
        driver->draw(kParticles, 0);
        driver->endRenderPass();
    }

private:
    PipelineHandle step_;
    PipelineHandle points_;
    BufferHandle particles_;
};

class UploadScene : public Scene
{
public:
    static const std::uint32_t kColumns = 256;
    static const std::uint32_t kRows = 256;
    static const std::uint32_t kVariants = 4;
    static const std::uint32_t kRegion = 1024;
    static const std::uint32_t kAtlas = 2048;
    static const std::uint32_t kVertexBytes = kColumns * kRows * 4 * 16;

    const char* name() const override { return "upload"; }

    bool create(Context& context) override
    {
        PipelineDesc desc;
        desc.vertexShader = shader(context, bench_quad_vert);
        desc.fragmentShader = shader(context, bench_copy_frag);
        desc.vertexBuffers[0].stride = 16;
        desc.vertexBufferCount = 1;
        desc.attributes[0].location = 0;
        desc.attributes[0].format = VertexFormat::Float2;
        desc.attributes[1].location = 1;
        desc.attributes[1].format = VertexFormat::Float2;
        desc.attributes[1].offset = 8;
        desc.attributeCount = 2;
        desc.textureCount = 1;
        desc.textures[0].name = "uTexture";
        desc.textures[0].slot = 3;
        context.finalTarget(desc);
        pipeline_ = pipeline(context, desc);

        vertexData_.resize(static_cast<std::size_t>(kVertexBytes) * kVariants / sizeof(float));
        for (std::uint32_t variant = 0; variant < kVariants; ++variant)
        {
            float* out = vertexData_.data() + static_cast<std::size_t>(variant) * kVertexBytes / 4;
            const float phase = static_cast<float>(variant) * 0.5f * kPi;
            for (std::uint32_t row = 0; row < kRows; ++row)
                for (std::uint32_t column = 0; column < kColumns; ++column)
                {
                    for (std::uint32_t corner = 0; corner < 4; ++corner)
                    {
                        const float cx = static_cast<float>(column + (corner & 1));
                        const float cy = static_cast<float>(row + (corner >> 1));
                        const float wobble =
                                0.12f / kColumns * sinf(phase + cx * 0.1f + cy * 0.07f);
                        out[0] = cx / kColumns * 2.0f - 1.0f + wobble;
                        out[1] = cy / kRows * 2.0f - 1.0f + wobble;
                        out[2] = cx / kColumns;
                        out[3] = cy / kRows;
                        out += 4;
                    }
                }
        }

        ct::Vector<std::uint32_t> indices;
        indices.resize(static_cast<std::size_t>(kColumns) * kRows * 6);
        for (std::uint32_t quad = 0; quad < kColumns * kRows; ++quad)
        {
            std::uint32_t* out = indices.data() + static_cast<std::size_t>(quad) * 6;
            const std::uint32_t base = quad * 4;
            out[0] = base;
            out[1] = base + 1;
            out[2] = base + 2;
            out[3] = base + 1;
            out[4] = base + 3;
            out[5] = base + 2;
        }
        BufferDesc indexDesc;
        indexDesc.usage = BufferUsage::Index;
        indexDesc.size = static_cast<std::uint32_t>(indices.size() * sizeof(std::uint32_t));
        indexDesc.data = indices.data();
        indexDesc.indexFormat = IndexFormat::UInt32;
        indices_ = buffer(context, indexDesc);

        BufferDesc vertexDesc;
        vertexDesc.size = kVertexBytes;
        vertexDesc.data = vertexData_.data();
        vertexDesc.update = BufferUpdate::Stream;
        vertices_ = buffer(context, vertexDesc);

        regionData_.resize(static_cast<std::size_t>(kRegion) * kRegion * kVariants);
        for (std::uint32_t variant = 0; variant < kVariants; ++variant)
            for (std::uint32_t y = 0; y < kRegion; ++y)
                for (std::uint32_t x = 0; x < kRegion; ++x)
                {
                    unsigned char texel[4];
                    texel[0] = static_cast<unsigned char>((x + variant * 64) & 255);
                    texel[1] = static_cast<unsigned char>((y * 2 + variant * 32) & 255);
                    texel[2] = static_cast<unsigned char>(
                            (((x >> 5) + (y >> 5) + variant) & 1) ? 220 : 60);
                    texel[3] = 255;
                    memcpy(&regionData_[(static_cast<std::size_t>(variant) * kRegion + y) *
                                                kRegion +
                                        x],
                            texel, 4);
                }

        ct::Vector<std::uint32_t> atlas;
        atlas.resize(static_cast<std::size_t>(kAtlas) * kAtlas);
        for (std::uint32_t y = 0; y < kAtlas; ++y)
            for (std::uint32_t x = 0; x < kAtlas; ++x)
                atlas[static_cast<std::size_t>(y) * kAtlas + x] = 0xff000000u | ((x & 255) << 16) |
                                                                  ((y & 255) << 8) |
                                                                  (hash(x * 31 + y) & 255);
        TextureDesc atlasDesc;
        atlasDesc.width = kAtlas;
        atlasDesc.height = kAtlas;
        atlasDesc.data = atlas.data();
        atlas_ = texture(context, atlasDesc);

        SamplerDesc samplerDesc;
        samplerDesc.mipFilter = MipFilter::None;
        samplerDesc.addressU = AddressMode::ClampToEdge;
        samplerDesc.addressV = AddressMode::ClampToEdge;
        sampler_ = sampler(context, samplerDesc);

        triangles = static_cast<std::uint64_t>(kColumns) * kRows * 2;
        items = 8;
        itemUnit = "MB";
        return pipeline_.valid() && indices_.valid() && vertices_.valid() && atlas_.valid() &&
               sampler_.valid();
    }

    void record(Context& context, std::uint32_t frame) override
    {
        Driver* driver = context.driver;
        const std::uint32_t variant = frame % kVariants;
        driver->updateBuffer(vertices_, 0,
                vertexData_.data() + static_cast<std::size_t>(variant) * kVertexBytes / 4,
                kVertexBytes);
        TextureRegion region;
        region.x = (frame & 1) * kRegion;
        region.y = ((frame >> 1) & 1) * kRegion;
        region.width = kRegion;
        region.height = kRegion;
        driver->updateTextureRegion(atlas_, region,
                &regionData_[static_cast<std::size_t>(variant) * kRegion * kRegion]);

        driver->beginRenderPass(context.finalPass(true, 0.0f, 0.0f, 0.0f));
        driver->bindPipeline(pipeline_);
        driver->bindTexture(3, atlas_, sampler_);
        driver->bindVertexBuffer(0, vertices_, 0);
        driver->bindIndexBuffer(indices_);
        driver->drawIndexed(kColumns * kRows * 6, 0);
        driver->endRenderPass();
    }

private:
    PipelineHandle pipeline_;
    BufferHandle indices_;
    BufferHandle vertices_;
    TextureHandle atlas_;
    SamplerHandle sampler_;
    ct::Vector<float> vertexData_;
    ct::Vector<std::uint32_t> regionData_;
};

class DeferredScene : public Scene
{
public:
    static const std::uint32_t kColumns = 25;
    static const std::uint32_t kRows = 16;
    static const std::uint32_t kSegments = 48;
    static const std::uint32_t kRings = 24;
    static const std::uint32_t kLights = 64;

    const char* name() const override { return "deferred"; }

    const char* unsupported(const Caps& caps) const override
    {
        if (caps.maxColorTargets < 3) return "fewer than 3 colour targets";
        if (!caps.halfFloatColorTargets) return "no half float colour targets";
        return nullptr;
    }

    bool create(Context& context) override
    {
        Driver* driver = context.driver;
        const ShaderHandle fullscreen = shader(context, bench_fullscreen_vert);

        PipelineDesc geometry;
        geometry.vertexShader = shader(context, bench_gbuffer_vert);
        geometry.fragmentShader = shader(context, bench_gbuffer_frag);
        geometry.vertexBuffers[0].stride = 12;
        geometry.vertexBuffers[1].stride = 20;
        geometry.vertexBuffers[1].step = VertexStep::Instance;
        geometry.vertexBufferCount = 2;
        geometry.attributes[0].location = 0;
        geometry.attributes[0].format = VertexFormat::Float3;
        geometry.attributes[1].location = 1;
        geometry.attributes[1].format = VertexFormat::Float4;
        geometry.attributes[1].buffer = 1;
        geometry.attributes[2].location = 2;
        geometry.attributes[2].format = VertexFormat::UByte4Norm;
        geometry.attributes[2].offset = 16;
        geometry.attributes[2].buffer = 1;
        geometry.attributeCount = 3;
        geometry.targets.window = false;
        geometry.targets.colors[0] = TextureFormat::RGBA8;
        geometry.targets.colors[1] = TextureFormat::RGBA16F;
        geometry.targets.colors[2] = TextureFormat::RGBA8;
        geometry.targets.colorCount = 3;
        geometry.targets.depth = TextureFormat::Depth32F;
        geometry.depthTest = true;
        geometry.depthWrite = true;
        geometry.depthCompare = CompareOp::Less;
        geometry_ = pipeline(context, geometry);

        PipelineDesc light;
        light.vertexShader = fullscreen;
        light.fragmentShader = shader(context, bench_light_frag);
        light.uniformBlockCount = 1;
        light.uniformBlocks[0].name = "Lights";
        light.uniformBlocks[0].slot = 2;
        light.textureCount = 4;
        light.textures[0].name = "uAlbedo";
        light.textures[0].slot = 3;
        light.textures[1].name = "uNormal";
        light.textures[1].slot = 4;
        light.textures[2].name = "uMaterial";
        light.textures[2].slot = 5;
        light.textures[3].name = "uDepth";
        light.textures[3].slot = 6;
        light.targets.window = false;
        light.targets.colors[0] = TextureFormat::RGBA16F;
        light.targets.colorCount = 1;
        light_ = pipeline(context, light);

        PipelineDesc bloom;
        bloom.vertexShader = fullscreen;
        bloom.fragmentShader = shader(context, bench_bloom_frag);
        bloom.textureCount = 1;
        bloom.textures[0].name = "uLit";
        bloom.textures[0].slot = 3;
        context.finalTarget(bloom);
        bloom_ = pipeline(context, bloom);

        const std::uint32_t vertexCount = (kSegments + 1) * (kRings + 1);
        ct::Vector<float> vertices;
        vertices.resize(static_cast<std::size_t>(vertexCount) * 3);
        for (std::uint32_t ring = 0; ring <= kRings; ++ring)
            for (std::uint32_t segment = 0; segment <= kSegments; ++segment)
            {
                const float theta = static_cast<float>(ring) * kPi / kRings;
                const float phi = static_cast<float>(segment) * 2.0f * kPi / kSegments;
                float* out = vertices.data() +
                             static_cast<std::size_t>(ring * (kSegments + 1) + segment) * 3;
                out[0] = sinf(theta) * cosf(phi);
                out[1] = cosf(theta);
                out[2] = -sinf(theta) * sinf(phi);
            }
        BufferDesc vertexDesc;
        vertexDesc.size = static_cast<std::uint32_t>(vertices.size() * sizeof(float));
        vertexDesc.data = vertices.data();
        sphere_ = buffer(context, vertexDesc);

        ct::Vector<std::uint16_t> indices;
        indices.resize(static_cast<std::size_t>(kSegments) * kRings * 6);
        std::size_t next = 0;
        for (std::uint32_t ring = 0; ring < kRings; ++ring)
            for (std::uint32_t segment = 0; segment < kSegments; ++segment)
            {
                const std::uint16_t a =
                        static_cast<std::uint16_t>(ring * (kSegments + 1) + segment);
                const std::uint16_t b = static_cast<std::uint16_t>(a + kSegments + 1);
                indices[next++] = a;
                indices[next++] = b;
                indices[next++] = static_cast<std::uint16_t>(a + 1);
                indices[next++] = static_cast<std::uint16_t>(a + 1);
                indices[next++] = b;
                indices[next++] = static_cast<std::uint16_t>(b + 1);
            }
        BufferDesc indexDesc;
        indexDesc.usage = BufferUsage::Index;
        indexDesc.size = static_cast<std::uint32_t>(indices.size() * sizeof(std::uint16_t));
        indexDesc.data = indices.data();
        indices_ = buffer(context, indexDesc);
        indexCount_ = kSegments * kRings * 6;

        struct Instance
        {
            float place[4];
            unsigned char color[4];
        };
        ct::Vector<Instance> instances;
        instances.resize(kColumns * kRows);
        for (std::uint32_t i = 0; i < kColumns * kRows; ++i)
        {
            Instance& instance = instances[i];
            const std::uint32_t seed = 0x30000u + i * 8;
            const float cx = static_cast<float>(i % kColumns) + 0.5f + (unit(seed) - 0.5f) * 0.8f;
            const float cy =
                    static_cast<float>(i / kColumns) + 0.5f + (unit(seed + 1) - 0.5f) * 0.8f;
            instance.place[0] = cx / kColumns * 2.0f - 1.0f;
            instance.place[1] = cy / kRows * 2.0f - 1.0f;
            instance.place[2] = 0.15f + 0.7f * unit(seed + 2);
            instance.place[3] = 0.085f + 0.04f * unit(seed + 3);
            instance.color[0] = static_cast<unsigned char>(80 + hash(seed + 4) % 176);
            instance.color[1] = static_cast<unsigned char>(80 + hash(seed + 5) % 176);
            instance.color[2] = static_cast<unsigned char>(80 + hash(seed + 6) % 176);
            instance.color[3] = 255;
        }
        BufferDesc instanceDesc;
        instanceDesc.size = static_cast<std::uint32_t>(instances.size() * sizeof(Instance));
        instanceDesc.data = instances.data();
        instances_ = buffer(context, instanceDesc);
        instanceCount_ = kColumns * kRows;

        float lights[kLights * 8];
        for (std::uint32_t i = 0; i < kLights; ++i)
        {
            const std::uint32_t seed = 0x40000u + i * 8;
            lights[i * 4] = unit(seed) * 2.0f - 1.0f;
            lights[i * 4 + 1] = unit(seed + 1) * 2.0f - 1.0f;
            lights[i * 4 + 2] = unit(seed + 2);
            lights[i * 4 + 3] = 0.35f + 0.25f * unit(seed + 3);
            lights[kLights * 4 + i * 4] = 0.4f + 1.2f * unit(seed + 4);
            lights[kLights * 4 + i * 4 + 1] = 0.4f + 1.2f * unit(seed + 5);
            lights[kLights * 4 + i * 4 + 2] = 0.4f + 1.2f * unit(seed + 6);
            lights[kLights * 4 + i * 4 + 3] = 1.0f;
        }
        BufferDesc lightDesc;
        lightDesc.usage = BufferUsage::Uniform;
        lightDesc.size = sizeof(lights);
        lightDesc.data = lights;
        lights_ = buffer(context, lightDesc);

        TextureDesc targetDesc;
        targetDesc.width = context.width;
        targetDesc.height = context.height;
        targetDesc.usage = kTextureSampled | kTextureRenderTarget;
        albedo_ = texture(context, targetDesc);
        targetDesc.format = TextureFormat::RGBA16F;
        normal_ = texture(context, targetDesc);
        targetDesc.format = TextureFormat::RGBA8;
        material_ = texture(context, targetDesc);
        targetDesc.format = TextureFormat::Depth32F;
        depth_ = texture(context, targetDesc);
        targetDesc.format = TextureFormat::RGBA16F;
        targetDesc.mipLevels = 0;
        targetDesc.usage = kTextureSampled | kTextureRenderTarget | kTextureStorage;
        lit_ = texture(context, targetDesc);

        SamplerDesc nearestDesc;
        nearestDesc.minFilter = Filter::Nearest;
        nearestDesc.magFilter = Filter::Nearest;
        nearestDesc.mipFilter = MipFilter::None;
        nearestDesc.addressU = AddressMode::ClampToEdge;
        nearestDesc.addressV = AddressMode::ClampToEdge;
        nearest_ = sampler(context, nearestDesc);
        SamplerDesc linearDesc;
        linearDesc.addressU = AddressMode::ClampToEdge;
        linearDesc.addressV = AddressMode::ClampToEdge;
        linear_ = sampler(context, linearDesc);

        aspect_ = static_cast<float>(context.height) / static_cast<float>(context.width);
        triangles = static_cast<std::uint64_t>(kSegments) * kRings * 2 * instanceCount_ + 2;
        items = instanceCount_;
        itemUnit = "spheres";
        (void) driver;
        return geometry_.valid() && light_.valid() && bloom_.valid() && sphere_.valid() &&
               indices_.valid() && instances_.valid() && lights_.valid() && albedo_.valid() &&
               normal_.valid() && material_.valid() && depth_.valid() && lit_.valid() &&
               nearest_.valid() && linear_.valid();
    }

    void record(Context& context, std::uint32_t) override
    {
        Driver* driver = context.driver;
        RenderPassDesc gbuffer;
        gbuffer.colors[0].texture = albedo_;
        gbuffer.colors[1].texture = normal_;
        gbuffer.colors[2].texture = material_;
        gbuffer.colorCount = 3;
        gbuffer.depth.texture = depth_;
        gbuffer.clearColor[0] = 0.0f;
        gbuffer.clearColor[1] = 0.0f;
        gbuffer.clearColor[2] = 0.0f;
        gbuffer.clearColor[3] = 0.0f;
        driver->beginRenderPass(gbuffer);
        driver->bindPipeline(geometry_);
        driver->setPushConstants(0, &aspect_, sizeof(aspect_));
        driver->bindVertexBuffer(0, sphere_, 0);
        driver->bindVertexBuffer(1, instances_, 0);
        driver->bindIndexBuffer(indices_);
        driver->drawIndexed(indexCount_, 0, instanceCount_);
        driver->endRenderPass();

        RenderPassDesc lighting;
        lighting.colors[0].texture = lit_;
        lighting.colorCount = 1;
        driver->beginRenderPass(lighting);
        driver->bindPipeline(light_);
        driver->bindUniformBuffer(2, lights_, 0, kLights * 32);
        driver->bindTexture(3, albedo_, nearest_);
        driver->bindTexture(4, normal_, nearest_);
        driver->bindTexture(5, material_, nearest_);
        driver->bindTexture(6, depth_, nearest_);
        driver->draw(3, 0);
        driver->endRenderPass();

        driver->generateMipmaps(lit_);

        driver->beginRenderPass(context.finalPass(true, 0.0f, 0.0f, 0.0f));
        driver->bindPipeline(bloom_);
        driver->bindTexture(3, lit_, linear_);
        driver->draw(3, 0);
        driver->endRenderPass();
    }

private:
    PipelineHandle geometry_;
    PipelineHandle light_;
    PipelineHandle bloom_;
    BufferHandle sphere_;
    BufferHandle indices_;
    BufferHandle instances_;
    BufferHandle lights_;
    TextureHandle albedo_;
    TextureHandle normal_;
    TextureHandle material_;
    TextureHandle depth_;
    TextureHandle lit_;
    SamplerHandle nearest_;
    SamplerHandle linear_;
    std::uint32_t indexCount_ = 0;
    std::uint32_t instanceCount_ = 0;
    float aspect_ = 1.0f;
};

double percentile(const ct::Vector<double>& sorted, double fraction)
{
    if (sorted.empty()) return -1.0;
    std::size_t index =
            static_cast<std::size_t>(ceil(fraction * static_cast<double>(sorted.size())));
    if (index > 0) --index;
    if (index >= sorted.size()) index = sorted.size() - 1;
    return sorted[index];
}

double median(const ct::Vector<double>& sorted)
{
    if (sorted.empty()) return -1.0;
    return (sorted[(sorted.size() - 1) / 2] + sorted[sorted.size() / 2]) * 0.5;
}

std::uint64_t checksum(const unsigned char* bytes, std::size_t size)
{
    std::uint64_t value = 1469598103934665603ull;
    for (std::size_t i = 0; i < size; ++i)
    {
        value ^= bytes[i];
        value *= 1099511628211ull;
    }
    return value;
}

bool savePpm(const char* path, const unsigned char* rgba, std::uint32_t width, std::uint32_t height)
{
    FILE* file = fopen(path, "wb");
    if (!file) return false;
    fprintf(file, "P6\n%u %u\n255\n", width, height);
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i)
        fwrite(rgba + i * 4, 1, 3, file);
    fclose(file);
    return true;
}

bool loadPpm(const char* path, ct::Vector<unsigned char>* rgb, std::uint32_t* width,
        std::uint32_t* height)
{
    FILE* file = fopen(path, "rb");
    if (!file) return false;
    unsigned w = 0;
    unsigned h = 0;
    unsigned maximum = 0;
    if (fscanf(file, "P6 %u %u %u", &w, &h, &maximum) != 3 || maximum != 255 || fgetc(file) == EOF)
    {
        fclose(file);
        return false;
    }
    rgb->resize(static_cast<std::size_t>(w) * h * 3);
    const bool read = fread(rgb->data(), 1, rgb->size(), file) == rgb->size();
    fclose(file);
    *width = w;
    *height = h;
    return read;
}

struct Result
{
    bool ran = false;
    double cpuMedian = -1.0;
    double cpuP95 = -1.0;
    double frameMedian = -1.0;
    double gpuMedian = -1.0;
    double gpuP95 = -1.0;
    int messages = 0;
    std::uint64_t checksum = 0;
    long diffPixels = -1;
    int maxDelta = 0;
};

struct Host
{
    Driver* driver = nullptr;
    PlatformWindow* window = nullptr;
    Size size;
};

bool pump(Host& host)
{
    if (!host.window) return true;
    window_begin_frame(host.window);
    return !window_should_close(host.window);
}

bool runScene(Host& host, Context& context, Scene& scene, const Options& options,
        const char* backend, Result* result)
{
    Driver* driver = context.driver;
    const int messagesBefore = g_messages;
    if (!scene.create(context))
    {
        printf("%-9s %-10s failed: could not create the scene's resources\n", backend,
                scene.name());
        scene.release(driver);
        return false;
    }

    const int kRing = 3;
    QueryHandle queries[kRing];
    if (driver->caps().timerQueries)
        for (int i = 0; i < kRing; ++i) queries[i] = driver->createQuery(QueryType::Time);
    const bool timed = queries[0].valid() && queries[1].valid() && queries[2].valid();

    ct::Vector<double> cpu;
    ct::Vector<double> period;
    ct::Vector<double> gpu;
    double previous = 0.0;
    const int total = options.warmup + options.frames;
    bool open = true;
    unsigned char probe[4];
    Rect probeRect;
    probeRect.width = 1;
    probeRect.height = 1;
    for (int frame = 0; frame < total + kRing - 1 && open; ++frame)
    {
        open = pump(host);
        const bool recording = frame < total;
        const double start = time_seconds();
        if (recording)
        {
            driver->beginFrame();
            const double begun = time_seconds();
            if (timed) driver->beginQuery(queries[frame % kRing]);
            scene.record(context, static_cast<std::uint32_t>(frame));
            if (timed) driver->endQuery(queries[frame % kRing]);
            else
                driver->readPixels(context.finalSource(), probeRect, probe);
            driver->endFrame();
            const double ended = time_seconds();
            driver->present();
            if (frame >= options.warmup)
            {
                cpu.push_back((ended - begun) * 1e3);
                if (frame > options.warmup) period.push_back((start - previous) * 1e3);
            }
            previous = start;
        }
        const int measured = frame - (kRing - 1);
        if (timed && measured >= 0)
        {
            std::uint64_t nanoseconds = 0;
            if (driver->queryResult(queries[measured % kRing], &nanoseconds, true) &&
                    measured >= options.warmup)
                gpu.push_back(static_cast<double>(nanoseconds) * 1e-6);
        }
    }

    ct::sort(cpu.begin(), cpu.end());
    ct::sort(period.begin(), period.end());
    ct::sort(gpu.begin(), gpu.end());
    result->cpuMedian = median(cpu);
    result->cpuP95 = percentile(cpu, 0.95);
    result->frameMedian = median(period);
    result->gpuMedian = median(gpu);
    result->gpuP95 = percentile(gpu, 0.95);

    ct::Vector<unsigned char> pixels;
    pixels.resize(static_cast<std::size_t>(context.width) * context.height * 4);
    driver->beginFrame();
    scene.record(context, static_cast<std::uint32_t>(total));
    Rect rect;
    rect.width = context.width;
    rect.height = context.height;
    const bool read = driver->readPixels(context.finalSource(), rect, pixels.data());
    driver->endFrame();
    driver->present();
    for (int i = 0; i < kRing; ++i)
        if (queries[i].valid()) driver->destroy(queries[i]);
    scene.release(driver);
    result->messages = g_messages - messagesBefore;
    result->ran = true;
    if (!read)
    {
        printf("%-9s %-10s failed: readPixels returned false\n", backend, scene.name());
        return false;
    }
    result->checksum = checksum(pixels.data(), pixels.size());

    char path[256];
    if (options.save)
    {
        snprintf(path, sizeof(path), "%s-%s.ppm", options.save, scene.name());
        if (!savePpm(path, pixels.data(), context.width, context.height))
            printf("could not write %s\n", path);
    }
    if (options.compare)
    {
        snprintf(path, sizeof(path), "%s-%s.ppm", options.compare, scene.name());
        ct::Vector<unsigned char> reference;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        if (!loadPpm(path, &reference, &width, &height))
            printf("could not read the reference %s\n", path);
        else if (width != context.width || height != context.height)
            printf("the reference %s is %ux%u, this run %ux%u\n", path, width, height,
                    context.width, context.height);
        else
        {
            long different = 0;
            int maxDelta = 0;
            for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i)
            {
                bool differs = false;
                for (int c = 0; c < 3; ++c)
                {
                    const int delta = abs(static_cast<int>(pixels[i * 4 + c]) -
                                          static_cast<int>(reference[i * 3 + c]));
                    if (delta > maxDelta) maxDelta = delta;
                    if (delta) differs = true;
                }
                if (differs) ++different;
            }
            result->diffPixels = different;
            result->maxDelta = maxDelta;
        }
    }
    return true;
}

void printResult(const char* backend, const Scene& scene, const Options& options,
        const Context& context, const Result& result)
{
    printf("%-9s %-10s frames=%d cpu_p50=%.3f cpu_p95=%.3f frame_p50=%.3f gpu_p50=%.3f ms "
           "tris=%llu items=%llu %s msgs=%d checksum=%016llx",
            backend, scene.name(), options.frames, result.cpuMedian, result.cpuP95,
            result.frameMedian, result.gpuMedian, static_cast<unsigned long long>(scene.triangles),
            static_cast<unsigned long long>(scene.items), scene.itemUnit, result.messages,
            static_cast<unsigned long long>(result.checksum));
    if (result.diffPixels >= 0)
        printf(" diff_pixels=%ld max_delta=%d", result.diffPixels, result.maxDelta);
    printf("\n");
    (void) context;
}

void writeCsv(const char* path, const char* backend, const Scene& scene, const Options& options,
        const Context& context, const Result& result)
{
    FILE* file = fopen(path, "ab");
    if (!file) return;
    fseek(file, 0, SEEK_END);
    if (ftell(file) == 0)
        fprintf(file, "backend,scene,frames,width,height,cpu_p50_ms,cpu_p95_ms,frame_p50_ms,"
                      "gpu_p50_ms,gpu_p95_ms,triangles,items,unit,messages,checksum,diff_pixels\n");
    fprintf(file, "%s,%s,%d,%u,%u,%.4f,%.4f,%.4f,%.4f,%.4f,%llu,%llu,%s,%d,%016llx,%ld\n", backend,
            scene.name(), options.frames, context.width, context.height, result.cpuMedian,
            result.cpuP95, result.frameMedian, result.gpuMedian, result.gpuP95,
            static_cast<unsigned long long>(scene.triangles),
            static_cast<unsigned long long>(scene.items), scene.itemUnit, result.messages,
            static_cast<unsigned long long>(result.checksum), result.diffPixels);
    fclose(file);
}

bool makeCurrent(void* user)
{
    window_make_current(static_cast<PlatformWindow*>(user));
    return true;
}

void swapBuffers(void* user) { window_swap(static_cast<PlatformWindow*>(user)); }

void windowSize(void* user, std::uint32_t* width, std::uint32_t* height)
{
    int w = 0;
    int h = 0;
    window_get_framebuffer_size(static_cast<PlatformWindow*>(user), &w, &h);
    *width = static_cast<std::uint32_t>(w);
    *height = static_cast<std::uint32_t>(h);
}

const char* const* windowExtensions(void*, std::uint32_t* count)
{
    return vulkan_instance_extensions(count);
}

bool windowSurface(void* user, void* instance, std::uint64_t* surface)
{
    return vulkan_create_surface(static_cast<PlatformWindow*>(user), instance, nullptr, surface);
}

void fixedSize(void* user, std::uint32_t* width, std::uint32_t* height)
{
    const Size* size = static_cast<const Size*>(user);
    *width = size->width;
    *height = size->height;
}

bool argumentIs(const char* argument, const char* name)
{
    if (strcmp(argument, name) == 0) return true;
    return argument[0] == '-' && argument[1] == '-' && strcmp(argument + 2, name) == 0;
}

bool parse(int argc, char** argv, Options* options)
{
    if (argc < 2) return false;
    options->backend = argv[1];
    for (int i = 2; i < argc; ++i)
    {
        const char* argument = argv[i];
        const bool more = i + 1 < argc;
        if (argumentIs(argument, "window")) options->window = true;
        else if (argumentIs(argument, "frames") && more)
            options->frames = atoi(argv[++i]);
        else if (argumentIs(argument, "warmup") && more)
            options->warmup = atoi(argv[++i]);
        else if (argumentIs(argument, "scene") && more)
            options->scene = argv[++i];
        else if (argumentIs(argument, "width") && more)
            options->width = atoi(argv[++i]);
        else if (argumentIs(argument, "height") && more)
            options->height = atoi(argv[++i]);
        else if (argumentIs(argument, "csv") && more)
            options->csv = argv[++i];
        else if (argumentIs(argument, "save") && more)
            options->save = argv[++i];
        else if (argumentIs(argument, "compare") && more)
            options->compare = argv[++i];
        else
        {
            printf("unknown argument '%s'\n", argument);
            return false;
        }
    }
    return options->frames > 0 && options->warmup >= 0 && options->width > 0 && options->height > 0;
}

} // namespace

int main(int argc, char** argv)
{
    Options options;
    if (!parse(argc, argv, &options))
    {
        printf("usage: example_bench <gl|vulkan|d3d12> [window] [frames N] [warmup N] "
               "[scene draws|instanced|fill|compute|upload|deferred|all] [width W] [height H] "
               "[--csv file] [--save prefix] [--compare prefix]\n");
        return 1;
    }
    const bool vulkan = strcmp(options.backend, "vulkan") == 0;
    const bool d3d12 = strcmp(options.backend, "d3d12") == 0;
    if (!vulkan && !d3d12 && strcmp(options.backend, "gl") != 0)
    {
        printf("unknown backend '%s'\n", options.backend);
        return 1;
    }
#ifndef _WIN32
    if (d3d12 && options.window)
    {
        printf("d3d12 window mode needs a DXGI swapchain, which exists on Windows only; "
               "run d3d12 without 'window'\n");
        return 2;
    }
#endif

#ifdef PRISMA_BENCH_HEADLESS
    const bool platformWindow = options.window;
#else
    const bool platformWindow = options.window || !d3d12;
#endif

    Host host;
    host.size.width = static_cast<std::uint32_t>(options.width);
    host.size.height = static_cast<std::uint32_t>(options.height);
    GLPlatform gl;
    VulkanPlatform vk;
    D3D12Platform d3d;
    Size hiddenSize;
    hiddenSize.width = 64;
    hiddenSize.height = 64;
#ifdef PRISMA_BENCH_HEADLESS
    headless::Context headlessContext;
    headless::Surface headlessSurface;
    headlessSurface.width = hiddenSize.width;
    headlessSurface.height = hiddenSize.height;
#endif

    if (platformWindow)
    {
        if (!platform_init())
        {
            printf("platform: %s\n", platform_get_error());
            return 1;
        }
        WindowConfig config = {};
        config.title = "prisma bench";
        config.width = options.window ? options.width : static_cast<int>(hiddenSize.width);
        config.height = options.window ? options.height : static_cast<int>(hiddenSize.height);
        config.x = WINDOW_POS_CENTERED;
        config.y = WINDOW_POS_CENTERED;
        config.monitor = MONITOR_CURRENT;
        config.render = vulkan || d3d12 ? RENDER_VULKAN : RENDER_GL;
        config.vsync = false;
        config.gl.profile = GL_PROFILE_CORE;
        config.gl.major = 4;
        config.gl.minor = 6;
        host.window = window_create(&config);
        if (!host.window)
        {
            printf("window: %s\n", platform_get_error());
            platform_shutdown();
            return 1;
        }
        gl.user = host.window;
        gl.makeCurrent = makeCurrent;
        gl.swapBuffers = swapBuffers;
        gl.framebufferSize = windowSize;
        gl.getProcAddress = gl_proc_address;
        vk.user = host.window;
        vk.instanceExtensions = windowExtensions;
        vk.createSurface = windowSurface;
        vk.framebufferSize = windowSize;
    }
#ifdef PRISMA_BENCH_HEADLESS
    else if (!d3d12)
    {
        if (!vulkan && (!headless::openContext(&headlessContext, false, false) ||
                               !headless::openSurface(&headlessContext, hiddenSize.width,
                                       hiddenSize.height, &headlessSurface)))
        {
            printf("no OpenGL context\n");
            return 1;
        }
        gl = headless::glPlatform(&headlessSurface);
#ifdef PRISMA_TEST_VULKAN
        vk = headless::vulkanPlatform(&headlessSurface);
#endif
    }
#endif
    if (host.window && d3d12)
    {
        d3d.user = host.window;
        d3d.window = window_native_handle(host.window, NATIVE_WINDOW);
        d3d.framebufferSize = windowSize;
    }
    else
    {
        d3d.user = &hiddenSize;
        d3d.framebufferSize = fixedSize;
    }

    DriverDesc desc;
    desc.type = vulkan ? DriverType::Vulkan : d3d12 ? DriverType::D3D12 : DriverType::OpenGL;
    desc.gl = &gl;
    desc.vulkan = &vk;
    desc.d3d12 = &d3d;
    desc.log = countLog;
    DriverError error = DriverError::None;
    host.driver = createDriver(desc, &error);
    if (!host.driver)
    {
        printf("%s: could not create the driver: %s\n", options.backend, driverErrorText(error));
        return 1;
    }
    Driver* driver = host.driver;
    if (options.window)
    {
        driver->setVSync(false, false);
    }

    Context context;
    context.driver = driver;
    context.window = options.window;
    context.width = static_cast<std::uint32_t>(options.width);
    context.height = static_cast<std::uint32_t>(options.height);
    if (options.window)
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        windowSize(host.window, &width, &height);
        if (width > 0 && height > 0)
        {
            context.width = width;
            context.height = height;
        }
    }
    else
    {
        TextureDesc finalDesc;
        finalDesc.width = context.width;
        finalDesc.height = context.height;
        finalDesc.usage = kTextureSampled | kTextureRenderTarget;
        finalDesc.debugName = "bench final";
        context.finalTexture = driver->createTexture(finalDesc);
        if (!context.finalTexture.valid())
        {
            printf("%s: could not create the %ux%u target\n", options.backend, context.width,
                    context.height);
            destroyDriver(driver);
            return 1;
        }
    }

    const Caps& caps = driver->caps();
    printf("backend %s, %s, %ux%u, %d frames after %d warm-up, timer queries %s\n", options.backend,
            options.window ? "window" : "offscreen", context.width, context.height, options.frames,
            options.warmup, caps.timerQueries ? "yes" : "no");

    DrawsScene draws;
    InstancedScene instanced;
    FillScene fill;
    ComputeScene compute;
    UploadScene upload;
    DeferredScene deferred;
    Scene* scenes[] = { &draws, &instanced, &fill, &compute, &upload, &deferred };

    int failures = 0;
    int ran = 0;
    for (Scene* scene: scenes)
    {
        if (strcmp(options.scene, "all") != 0 && strcmp(options.scene, scene->name()) != 0)
            continue;
        const char* reason = scene->unsupported(caps);
        if (reason)
        {
            printf("%-9s %-10s skipped: %s\n", options.backend, scene->name(), reason);
            continue;
        }
        Result result;
        if (runScene(host, context, *scene, options, options.backend, &result))
        {
            printResult(options.backend, *scene, options, context, result);
            if (options.csv)
                writeCsv(options.csv, options.backend, *scene, options, context, result);
            ++ran;
        }
        else
            ++failures;
    }
    if (ran == 0 && failures == 0) printf("no scene named '%s'\n", options.scene);
    if (g_messages) printf("%d driver messages in all\n", g_messages);

    if (context.finalTexture.valid()) driver->destroy(context.finalTexture);
    destroyDriver(driver);
    if (host.window)
    {
        window_destroy(host.window);
        platform_shutdown();
    }
#ifdef PRISMA_BENCH_HEADLESS
    else if (!vulkan && !d3d12)
    {
        headless::closeSurface(&headlessSurface);
        headless::closeContext(&headlessContext);
    }
#endif
    return failures || (ran == 0) ? 1 : 0;
}
