// Tutorial 6: a textured quad with HLSL shaders, Direct3D 12 only:
//   tutorial_06_hlsl d3d12
#include "Tutorial.h"

#include "quad_hlsl.h"

using namespace prisma;

int main(int argc, char** argv)
{
    tutorial::App app;
    if (!app.open(argc, argv, "tutorial_06_hlsl"))
    {
        app.close();
        return 1;
    }
    Driver* driver = app.driver;
    if (driver->type() != DriverType::D3D12)
    {
        printf("HLSL shaders need the d3d12 backend: run with the argument d3d12\n");
        app.close();
        return 1;
    }

    // [shaders]
    ShaderDesc shaderDesc;
    shaderDesc.stage = ShaderStage::Vertex;
    shaderDesc.hlsl = quad_hlsl;
    shaderDesc.entryPoint = "VSMain";
    const ShaderHandle vertex = driver->createShader(shaderDesc);
    shaderDesc.stage = ShaderStage::Fragment;
    shaderDesc.entryPoint = "PSMain";
    const ShaderHandle fragment = driver->createShader(shaderDesc);
    // [shaders]
    if (!vertex.valid() || !fragment.valid())
    {
        app.close();
        return 1;
    }

    // clang-format off
    const float vertices[] = {
    //   x      y     u     v
        -0.6f,  0.6f, 0.0f, 0.0f,
         0.6f,  0.6f, 1.0f, 0.0f,
         0.6f, -0.6f, 1.0f, 1.0f,
        -0.6f, -0.6f, 0.0f, 1.0f,
    };
    // clang-format on
    const std::uint16_t indices[] = { 0, 2, 1, 0, 3, 2 };
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(vertices);
    bufferDesc.data = vertices;
    const BufferHandle vertexBuffer = driver->createBuffer(bufferDesc);
    bufferDesc.usage = BufferUsage::Index;
    bufferDesc.size = sizeof(indices);
    bufferDesc.data = indices;
    const BufferHandle indexBuffer = driver->createBuffer(bufferDesc);
    const float tint[4] = { 1.0f, 0.9f, 0.6f, 1.0f };
    bufferDesc.usage = BufferUsage::Uniform;
    bufferDesc.size = sizeof(tint);
    bufferDesc.data = tint;
    const BufferHandle settings = driver->createBuffer(bufferDesc);

    // A checkerboard with a red square in the first texel, to see which way up it is.
    unsigned char texels[8 * 8 * 4];
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
        {
            unsigned char* texel = texels + (y * 8 + x) * 4;
            const unsigned char shade = (x + y) % 2 == 0 ? 230 : 40;
            texel[0] = shade;
            texel[1] = shade;
            texel[2] = shade;
            texel[3] = 255;
        }
    texels[0] = 230;
    texels[1] = 0;
    texels[2] = 0;
    TextureDesc textureDesc;
    textureDesc.width = 8;
    textureDesc.height = 8;
    textureDesc.data = texels;
    const TextureHandle texture = driver->createTexture(textureDesc);
    SamplerDesc samplerDesc;
    samplerDesc.minFilter = Filter::Nearest;
    samplerDesc.magFilter = Filter::Nearest;
    samplerDesc.mipFilter = MipFilter::None;
    const SamplerHandle sampler = driver->createSampler(samplerDesc);

    // [pipeline]
    PipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.fragmentShader = fragment;
    pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 4;
    pipelineDesc.vertexBufferCount = 1;
    // location N of an attribute is TEXCOORDN in HLSL.
    pipelineDesc.attributes[0].location = 0;
    pipelineDesc.attributes[0].format = VertexFormat::Float2;
    pipelineDesc.attributes[1].location = 1;
    pipelineDesc.attributes[1].format = VertexFormat::Float2;
    pipelineDesc.attributes[1].offset = sizeof(float) * 2;
    pipelineDesc.attributeCount = 2;
    const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
    // [pipeline]

    while (app.running())
    {
        driver->beginFrame();
        RenderPassDesc pass;
        pass.clearColor[0] = 0.1f;
        pass.clearColor[1] = 0.1f;
        pass.clearColor[2] = 0.15f;
        driver->beginRenderPass(pass);
        // [draw]
        driver->bindPipeline(pipeline);
        driver->bindUniformBuffer(0, settings, 0, sizeof(tint)); // b0
        driver->bindTexture(0, texture, sampler);                // t0 and s0
        driver->bindVertexBuffer(0, vertexBuffer, 0);
        driver->bindIndexBuffer(indexBuffer);
        driver->drawIndexed(6, 0);
        // [draw]
        driver->endRenderPass();
        app.capture();
        driver->endFrame();
        driver->present();
    }

    driver->destroy(pipeline);
    driver->destroy(sampler);
    driver->destroy(texture);
    driver->destroy(settings);
    driver->destroy(indexBuffer);
    driver->destroy(vertexBuffer);
    driver->destroy(fragment);
    driver->destroy(vertex);
    return app.close();
}
