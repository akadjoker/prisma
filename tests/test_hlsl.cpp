// HLSL and DXIL shaders on the Direct3D 12 backend, checked by reading pixels and buffers back.
// It draws off screen: test_hlsl
#include "Check.h"
#include "no_buffer.vert.h"
#include "prisma/rhi/Driver.h"
#include "prisma/rhi/ShaderBlob.h"
#include "prisma/rhi/d3d12/D3D12Compiler.h"
#include "red.frag.h"

#include <cstring>

using namespace prisma;

namespace
{

const std::uint32_t kWidth = 64;
const std::uint32_t kHeight = 64;

int messages = 0;
char lastMessage[2048] = {};

void countMessage(const char* message)
{
    ++messages;
    snprintf(lastMessage, sizeof(lastMessage), "%s", message);
    if (getenv("PRISMA_TEST_LOG")) fprintf(stderr, "log: %s\n", message);
}

unsigned char pixels[kWidth * kHeight * 4];

bool readTarget(Driver* driver, const RenderTarget& target)
{
    Rect rect;
    rect.width = kWidth;
    rect.height = kHeight;
    return driver->readPixels(target, rect, pixels);
}

bool pixelIs(std::uint32_t x, std::uint32_t y, int red, int green, int blue)
{
    const unsigned char* p = pixels + (y * kWidth + x) * 4;
    const bool same = abs(p[0] - red) <= 1 && abs(p[1] - green) <= 1 && abs(p[2] - blue) <= 1;
    if (!same) printf("pixel (%u,%u) is %d,%d,%d\n", x, y, p[0], p[1], p[2]);
    return same;
}

// The whole viewport, or its top half in Direct3D's clip space, without vertex buffers.
const char* const kCover = R"(
struct Varyings
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};
Varyings full(uint id : SV_VertexID)
{
    Varyings o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
Varyings topHalf(uint id : SV_VertexID)
{
    const float2 corners[6] = { float2(-1, 0), float2(-1, 1), float2(1, 1),
                                float2(-1, 0), float2(1, 1), float2(1, 0) };
    Varyings o;
    o.uv = 0;
    o.position = float4(corners[id], 0, 1);
    return o;
}
)";

const char* const kBlue = "float4 main() : SV_Target0 { return float4(0, 0, 1, 1); }";

const char* const kSample = R"(
Texture2D picture : register(t2, space1);
SamplerState pictureSampler : register(s2, space1);
float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    return picture.Sample(pictureSampler, uv);
}
)";

const char* const kColored = R"(
cbuffer Tint : register(b3, space0)
{
    float4 tint;
};
cbuffer Push : register(b0, space15)
{
    float2 offset;
};
struct Varyings
{
    float4 position : SV_Position;
    float3 color : COLOR;
};
Varyings vs(float2 position : TEXCOORD0, float3 color : TEXCOORD1)
{
    Varyings o;
    o.position = float4(position + offset, 0, 1);
    o.color = color;
    return o;
}
float4 ps(Varyings i) : SV_Target0
{
    return float4(i.color, 1) * tint;
}
)";

const char* const kFill = R"(
RWByteAddressBuffer output : register(u4, space2);
[numthreads(4, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    output.Store(id.x * 4, id.x * 3 + 7);
}
)";

const char* const kShowBuffer = R"(
RWByteAddressBuffer values : register(u4, space2);
float4 main() : SV_Target0
{
    return float4(values.Load(0), values.Load(4), values.Load(8), values.Load(12)) / 255.0;
}
)";

const char* const kPaint = R"(
RWTexture2D<unorm float4> image : register(u1, space3);
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    image[id.xy] = id.y < 32 ? float4(1, 0, 0, 1) : float4(0, 1, 0, 1);
}
)";

const char* const kGeometry = R"(
struct Point
{
    float4 position : SV_Position;
};
Point vs()
{
    Point o;
    o.position = float4(0, 0, 0, 1);
    return o;
}
[maxvertexcount(4)]
void gs(point Point input[1], inout TriangleStream<Point> stream)
{
    const float2 corners[4] = { float2(-.5, -.5), float2(-.5, .5), float2(.5, -.5), float2(.5, .5) };
    for (int i = 0; i < 4; ++i)
    {
        Point o;
        o.position = float4(corners[i], 0, 1);
        stream.Append(o);
    }
}
)";

const char* const kTessellation = R"(
struct Control
{
    float3 position : POSITION;
};
struct Factors
{
    float edges[3] : SV_TessFactor;
    float inside : SV_InsideTessFactor;
};
Control vs(uint id : SV_VertexID)
{
    const float2 corners[3] = { float2(-1, -1), float2(0, 1), float2(1, -1) };
    Control o;
    o.position = float3(corners[id], 0);
    return o;
}
Factors constants(InputPatch<Control, 3> patch)
{
    Factors f;
    f.edges[0] = f.edges[1] = f.edges[2] = 4;
    f.inside = 4;
    return f;
}
[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("constants")]
Control hs(InputPatch<Control, 3> patch, uint id : SV_OutputControlPointID)
{
    return patch[id];
}
[domain("tri")]
float4 ds(Factors f, float3 at : SV_DomainLocation, const OutputPatch<Control, 3> patch) : SV_Position
{
    return float4(at.x * patch[0].position + at.y * patch[1].position + at.z * patch[2].position, 1);
}
)";

ShaderHandle make(Driver* driver, ShaderStage stage, const char* source,
        const char* entry = nullptr)
{
    ShaderDesc desc;
    desc.stage = stage;
    desc.hlsl = source;
    desc.entryPoint = entry;
    return driver->createShader(desc);
}

PipelineHandle makePipeline(Driver* driver, ShaderHandle vertex, ShaderHandle fragment, bool window)
{
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    if (!window)
    {
        desc.targets.window = false;
        desc.targets.colors[0] = TextureFormat::RGBA8;
        desc.targets.colorCount = 1;
    }
    return driver->createPipeline(desc);
}

TextureHandle makeTarget(Driver* driver, std::uint32_t extraUsage = 0)
{
    TextureDesc desc;
    desc.width = kWidth;
    desc.height = kHeight;
    desc.usage = kTextureSampled | kTextureRenderTarget | extraUsage;
    return driver->createTexture(desc);
}

// One pass over the target, or the window without one, with what draw records. A window can be
// read only inside the frame, so the result is read into pixels before it ends.
template<class Draw>
bool frame(Driver* driver, TextureHandle target, Draw draw)
{
    driver->beginFrame();
    RenderPassDesc pass;
    if (target.valid())
    {
        pass.colors[0].texture = target;
        pass.colorCount = 1;
    }
    driver->beginRenderPass(pass);
    draw();
    driver->endRenderPass();
    RenderTarget result;
    result.texture = target;
    const bool read = readTarget(driver, result);
    driver->endFrame();
    driver->present();
    return read;
}

void testDrawing(Driver* driver)
{
    const float vertices[] = { -1, -1, 1, 1, 1, -1, 3, 1, 1, 1, 3, -1, 1, 1, 1 };
    const float tint[4] = { 1.0f, 0.5f, 0.0f, 1.0f };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(vertices);
    bufferDesc.data = vertices;
    const BufferHandle buffer = driver->createBuffer(bufferDesc);
    bufferDesc.usage = BufferUsage::Uniform;
    bufferDesc.size = sizeof(tint);
    bufferDesc.data = tint;
    const BufferHandle uniform = driver->createBuffer(bufferDesc);

    const ShaderHandle vertex = make(driver, ShaderStage::Vertex, kColored, "vs");
    const ShaderHandle fragment = make(driver, ShaderStage::Fragment, kColored, "ps");
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.vertexBuffers[0].stride = sizeof(float) * 5;
    desc.vertexBufferCount = 1;
    desc.attributes[0].format = VertexFormat::Float2;
    desc.attributes[1].location = 1;
    desc.attributes[1].offset = sizeof(float) * 2;
    desc.attributeCount = 2;
    const PipelineHandle pipeline = driver->createPipeline(desc);
    CHECK(pipeline.valid());

    // Vertex attributes, a constant buffer and push constants.
    // The push constants move the triangle right, past the left half of the window.
    const float offset[2] = { 1.0f, 0.0f };
    CHECK(frame(driver, TextureHandle(),
            [&]()
            {
                driver->bindPipeline(pipeline);
                driver->setPushConstants(0, offset, sizeof(offset));
                driver->bindUniformBuffer(3, uniform, 0, sizeof(tint));
                driver->bindVertexBuffer(0, buffer, 0);
                driver->draw(3, 0);
            }));
    CHECK(pixelIs(48, 32, 255, 128, 0));
    CHECK(pixelIs(8, 32, 0, 0, 0));

    driver->destroy(pipeline);
    driver->destroy(vertex);
    driver->destroy(fragment);
    driver->destroy(uniform);
    driver->destroy(buffer);
}

void testOrientation(Driver* driver)
{
    const ShaderHandle full = make(driver, ShaderStage::Vertex, kCover, "full");
    const ShaderHandle half = make(driver, ShaderStage::Vertex, kCover, "topHalf");
    const ShaderHandle blue = make(driver, ShaderStage::Fragment, kBlue);
    const ShaderHandle sample = make(driver, ShaderStage::Fragment, kSample);
    const PipelineHandle halfWindow = makePipeline(driver, half, blue, true);
    const PipelineHandle halfTexture = makePipeline(driver, half, blue, false);
    const PipelineHandle fullTexture = makePipeline(driver, full, blue, false);
    const PipelineHandle show = makePipeline(driver, full, sample, true);
    const TextureHandle target = makeTarget(driver);
    SamplerDesc samplerDesc;
    samplerDesc.minFilter = Filter::Nearest;
    samplerDesc.magFilter = Filter::Nearest;
    samplerDesc.mipFilter = MipFilter::None;
    samplerDesc.addressU = AddressMode::ClampToEdge;
    samplerDesc.addressV = AddressMode::ClampToEdge;
    const SamplerHandle sampler = driver->createSampler(samplerDesc);

    // Direct3D's clip space: y = 1 is the top row, of the window and of a texture.
    CHECK(frame(driver, TextureHandle(),
            [&]()
            {
                driver->bindPipeline(halfWindow);
                driver->draw(6, 0);
            }));
    CHECK(pixelIs(32, 8, 0, 0, 255));
    CHECK(pixelIs(32, 56, 0, 0, 0));
    CHECK(frame(driver, target,
            [&]()
            {
                driver->bindPipeline(halfTexture);
                driver->draw(6, 0);
            }));
    CHECK(pixelIs(32, 8, 0, 0, 255));
    CHECK(pixelIs(32, 56, 0, 0, 0));
    // And sampled with v = 0 at the top, it shows the same way up.
    CHECK(frame(driver, TextureHandle(),
            [&]()
            {
                driver->bindPipeline(show);
                driver->bindTexture(2, target, sampler);
                driver->draw(3, 0);
            }));
    CHECK(pixelIs(32, 8, 0, 0, 255));
    CHECK(pixelIs(32, 56, 0, 0, 0));

    // A viewport and a scissor set before the pipeline is bound count from the top.
    Viewport viewport;
    viewport.width = kWidth;
    viewport.height = 16;
    CHECK(frame(driver, target,
            [&]()
            {
                driver->setViewport(viewport);
                driver->bindPipeline(fullTexture);
                driver->draw(3, 0);
            }));
    CHECK(pixelIs(32, 8, 0, 0, 255));
    CHECK(pixelIs(32, 24, 0, 0, 0));
    CHECK(pixelIs(32, 56, 0, 0, 0));
    Rect scissor;
    scissor.width = kWidth;
    scissor.height = 16;
    CHECK(frame(driver, target,
            [&]()
            {
                driver->setScissor(scissor);
                driver->bindPipeline(fullTexture);
                driver->draw(3, 0);
            }));
    CHECK(pixelIs(32, 8, 0, 0, 255));
    CHECK(pixelIs(32, 24, 0, 0, 0));
    CHECK(pixelIs(32, 56, 0, 0, 0));

    // HLSL and SPIR-V stages do not go in one pipeline.
    const ShaderHandle red = driver->createShader(shaderDesc(red_frag, driver->caps()));
    CHECK(red.valid());
    CHECK(!makePipeline(driver, full, red, false).valid());
    CHECK(messages == 1 && strstr(lastMessage, "cannot be mixed"));
    messages = 0;

    // A SPIR-V pipeline in the same pass keeps its own orientation: under the same scissor it
    // covers the same rows as when it is alone, whichever pipeline was bound first.
    const ShaderHandle plain = driver->createShader(shaderDesc(no_buffer_vert, driver->caps()));
    const PipelineHandle glsl = makePipeline(driver, plain, red, false);
    CHECK(glsl.valid());
    scissor.width = kWidth / 2;
    CHECK(frame(driver, target,
            [&]()
            {
                driver->setScissor(scissor);
                driver->bindPipeline(glsl);
                driver->draw(3, 0);
            }));
    static unsigned char alone[sizeof(pixels)];
    memcpy(alone, pixels, sizeof(pixels));
    Rect right = scissor;
    right.x = static_cast<std::int32_t>(kWidth / 2);
    for (int hlslFirst = 0; hlslFirst < 2; ++hlslFirst)
    {
        CHECK(frame(driver, target,
                [&]()
                {
                    if (hlslFirst)
                    {
                        driver->setScissor(right);
                        driver->bindPipeline(fullTexture);
                        driver->draw(3, 0);
                    }
                    driver->setScissor(scissor);
                    driver->bindPipeline(glsl);
                    driver->draw(3, 0);
                    if (!hlslFirst)
                    {
                        driver->bindPipeline(fullTexture);
                        driver->setScissor(right);
                        driver->draw(3, 0);
                    }
                }));
        bool sameLeft = true;
        for (std::uint32_t y = 0; y < kHeight; ++y)
            sameLeft = sameLeft &&
                       memcmp(pixels + y * kWidth * 4, alone + y * kWidth * 4, kWidth / 2 * 4) == 0;
        CHECK(sameLeft);
        CHECK(pixelIs(48, 8, 0, 0, 255));
        CHECK(pixelIs(48, 56, 0, 0, 0));
    }
    CHECK(messages == 0);
    driver->destroy(glsl);
    driver->destroy(plain);
    driver->destroy(red);

    driver->destroy(sampler);
    driver->destroy(target);
    driver->destroy(show);
    driver->destroy(fullTexture);
    driver->destroy(halfTexture);
    driver->destroy(halfWindow);
    driver->destroy(sample);
    driver->destroy(blue);
    driver->destroy(half);
    driver->destroy(full);
}

void testCompute(Driver* driver)
{
    const ShaderHandle fill = make(driver, ShaderStage::Compute, kFill);
    const ShaderHandle paint = make(driver, ShaderStage::Compute, kPaint);
    ComputePipelineDesc fillDesc;
    fillDesc.shader = fill;
    fillDesc.storageBuffers[0].slot = 4;
    fillDesc.storageBufferCount = 1;
    const PipelineHandle filling = driver->createComputePipeline(fillDesc);
    ComputePipelineDesc paintDesc;
    paintDesc.shader = paint;
    paintDesc.storageTextures[0].slot = 1;
    paintDesc.storageTextureCount = 1;
    const PipelineHandle painting = driver->createComputePipeline(paintDesc);
    CHECK(filling.valid() && painting.valid());
    BufferDesc bufferDesc;
    bufferDesc.usage = BufferUsage::Storage;
    bufferDesc.size = 16;
    const BufferHandle buffer = driver->createBuffer(bufferDesc);
    const TextureHandle image = makeTarget(driver, kTextureStorage);

    driver->beginFrame();
    driver->beginComputePass();
    driver->bindPipeline(filling);
    driver->bindStorageBuffer(4, buffer, 0, 16);
    driver->dispatch(1, 1, 1);
    driver->bindPipeline(painting);
    driver->bindStorageTexture(1, image, 0, StorageAccess::Write);
    driver->dispatch(8, 8, 1);
    driver->endComputePass();
    driver->endFrame();

    std::uint32_t values[4] = {};
    CHECK(driver->readBuffer(buffer, 0, sizeof(values), values));
    CHECK(values[0] == 7 && values[1] == 10 && values[2] == 13 && values[3] == 16);
    RenderTarget painted;
    painted.texture = image;
    CHECK(readTarget(driver, painted));
    CHECK(pixelIs(32, 8, 255, 0, 0));
    CHECK(pixelIs(32, 56, 0, 255, 0));

    // A graphics pipeline reads what the compute shader wrote.
    const ShaderHandle full = make(driver, ShaderStage::Vertex, kCover, "full");
    const ShaderHandle show = make(driver, ShaderStage::Fragment, kShowBuffer);
    PipelineDesc showDesc;
    showDesc.vertexShader = full;
    showDesc.fragmentShader = show;
    showDesc.storageBuffers[0].slot = 4;
    showDesc.storageBufferCount = 1;
    const PipelineHandle showing = driver->createPipeline(showDesc);
    CHECK(showing.valid());
    CHECK(frame(driver, TextureHandle(),
            [&]()
            {
                driver->bindPipeline(showing);
                driver->bindStorageBuffer(4, buffer, 0, 16);
                driver->draw(3, 0);
            }));
    CHECK(pixelIs(32, 32, 7, 10, 13));
    driver->destroy(showing);
    driver->destroy(show);
    driver->destroy(full);

    driver->destroy(image);
    driver->destroy(buffer);
    driver->destroy(painting);
    driver->destroy(filling);
    driver->destroy(paint);
    driver->destroy(fill);
}

void testStages(Driver* driver)
{
    const ShaderHandle blue = make(driver, ShaderStage::Fragment, kBlue);

    const ShaderHandle pointVertex = make(driver, ShaderStage::Vertex, kGeometry, "vs");
    const ShaderHandle geometry = make(driver, ShaderStage::Geometry, kGeometry, "gs");
    PipelineDesc desc;
    desc.vertexShader = pointVertex;
    desc.geometryShader = geometry;
    desc.fragmentShader = blue;
    desc.topology = Topology::Points;
    const PipelineHandle points = driver->createPipeline(desc);
    CHECK(points.valid());
    CHECK(frame(driver, TextureHandle(),
            [&]()
            {
                driver->bindPipeline(points);
                driver->draw(1, 0);
            }));
    CHECK(pixelIs(32, 32, 0, 0, 255));
    CHECK(pixelIs(4, 4, 0, 0, 0));

    const ShaderHandle patchVertex = make(driver, ShaderStage::Vertex, kTessellation, "vs");
    const ShaderHandle control = make(driver, ShaderStage::TessControl, kTessellation, "hs");
    const ShaderHandle evaluation = make(driver, ShaderStage::TessEval, kTessellation, "ds");
    PipelineDesc patches;
    patches.vertexShader = patchVertex;
    patches.tessControlShader = control;
    patches.tessEvalShader = evaluation;
    patches.fragmentShader = blue;
    patches.topology = Topology::Patches;
    patches.patchControlPoints = 3;
    const PipelineHandle tessellated = driver->createPipeline(patches);
    CHECK(tessellated.valid());
    CHECK(frame(driver, TextureHandle(),
            [&]()
            {
                driver->bindPipeline(tessellated);
                driver->draw(3, 0);
            }));
    CHECK(pixelIs(32, 40, 0, 0, 255));
    CHECK(pixelIs(4, 4, 0, 0, 0));

    driver->destroy(tessellated);
    driver->destroy(points);
    driver->destroy(evaluation);
    driver->destroy(control);
    driver->destroy(patchVertex);
    driver->destroy(geometry);
    driver->destroy(pointVertex);
    driver->destroy(blue);
}

void testDxil(Driver* driver)
{
    d3d12::ShaderCompiler compiler;
    ct::String error;
    CHECK(compiler.load(&error));
    ct::Vector<unsigned char> vertexCode;
    ct::Vector<unsigned char> fragmentCode;
    CHECK(compiler.compileHlsl(kCover, strlen(kCover), L"vs_6_0", true, &vertexCode, &error,
            "full"));
    CHECK(compiler.compileHlsl(kBlue, strlen(kBlue), L"ps_6_0", true, &fragmentCode, &error));

    ShaderDesc desc;
    desc.stage = ShaderStage::Vertex;
    desc.dxil = vertexCode.data();
    desc.dxilSize = static_cast<std::uint32_t>(vertexCode.size());
    const ShaderHandle vertex = driver->createShader(desc);
    desc.stage = ShaderStage::Fragment;
    desc.dxil = fragmentCode.data();
    desc.dxilSize = static_cast<std::uint32_t>(fragmentCode.size());
    const ShaderHandle fragment = driver->createShader(desc);
    const PipelineHandle pipeline = makePipeline(driver, vertex, fragment, true);
    CHECK(pipeline.valid());
    CHECK(frame(driver, TextureHandle(),
            [&]()
            {
                driver->bindPipeline(pipeline);
                driver->draw(3, 0);
            }));
    CHECK(pixelIs(32, 32, 0, 0, 255));
    CHECK(messages == 0);

    desc.stage = ShaderStage::Vertex;
    CHECK(!driver->createShader(desc).valid());
    CHECK(strstr(lastMessage, "not of the stage"));
    desc.dxil = "not a container";
    desc.dxilSize = 16;
    CHECK(!driver->createShader(desc).valid());
    CHECK(messages == 2);
    messages = 0;

    driver->destroy(pipeline);
    driver->destroy(fragment);
    driver->destroy(vertex);
}

void testRefusals(Driver* driver)
{
    const char* const wrong[][2] = {
        { "Texture2D t : register(t0); float4 main() : SV_Target0 { return t.Load(int3(0,0,0)); }",
            "space1" },
        { "StructuredBuffer<float4> b : register(t0, space2);"
          "float4 main() : SV_Target0 { return b[0]; }",
            "only cbuffer" },
        { "cbuffer C : register(b12) { float4 c; }; float4 main() : SV_Target0 { return c; }",
            "b0 to b11" },
        { "float4 main() : SV_Target0 { return undefined; }", "undefined" },
    };
    for (const auto& one: wrong)
    {
        messages = 0;
        CHECK(!make(driver, ShaderStage::Fragment, one[0]).valid());
        const bool said = messages == 1 && strstr(lastMessage, one[1]);
        CHECK(said);
        if (!said) printf("unexpected: %s\n", lastMessage);
    }

    const ShaderHandle vertex = make(driver, ShaderStage::Vertex, kCover, "full");
    PipelineDesc desc;
    desc.vertexShader = vertex;
    desc.specializationConstantCount = 1;
    messages = 0;
    CHECK(!driver->createPipeline(desc).valid());
    CHECK(strstr(lastMessage, "no specialization constants"));
    messages = 0;
    driver->destroy(vertex);
}

int cacheInserts = 0;

// Two entry points of one source and one stage are two cache entries.
void testCacheKeys(const D3D12Platform& platform)
{
    DriverDesc desc;
    desc.type = DriverType::D3D12;
    desc.d3d12 = &platform;
    desc.log = countMessage;
    desc.blobCache.insert = [](void*, const void*, std::size_t, const void*, std::size_t)
    { ++cacheInserts; };
    Driver* driver = createDriver(desc);
    CHECK(driver != nullptr);
    if (!driver) return;
    // The driver stores its own shaders when it is created.
    const int before = cacheInserts;
    const ShaderHandle full = make(driver, ShaderStage::Vertex, kCover, "full");
    const int first = cacheInserts;
    const ShaderHandle half = make(driver, ShaderStage::Vertex, kCover, "topHalf");
    // The driver keeps no cache with a compiler that does not say its version.
    if (cacheInserts == 0)
        printf("SKIP cache keys: this dxcompiler gives no version, so the cache is off\n");
    else
        CHECK(first == before + 1 && cacheInserts == before + 2);
    driver->destroy(half);
    driver->destroy(full);
    destroyDriver(driver);
}

void windowSize(void*, std::uint32_t* width, std::uint32_t* height)
{
    *width = kWidth;
    *height = kHeight;
}

} // namespace

int main()
{
    // No window: the driver draws to textures of this size in its place.
    D3D12Platform platform;
    platform.framebufferSize = windowSize;
    DriverDesc desc;
    desc.type = DriverType::D3D12;
    desc.d3d12 = &platform;
    desc.log = countMessage;
    Driver* driver = createDriver(desc);
    CHECK(driver != nullptr);
    if (driver)
    {
        testDrawing(driver);
        CHECK(messages == 0);
        messages = 0;
        testOrientation(driver);
        testCompute(driver);
        testStages(driver);
        CHECK(messages == 0);
        messages = 0;
        testDxil(driver);
        testRefusals(driver);
        destroyDriver(driver);
        testCacheKeys(platform);
    }
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
