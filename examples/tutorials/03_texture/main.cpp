// Tutorial 3: a textured quad. The picture is made in code, so there is no file to load.
#include "Tutorial.h"

#include "texture.frag.h"
#include "texture.vert.h"

using namespace prisma;

int main(int argc, char** argv)
{
    tutorial::App app;
    if (!app.open(argc, argv, "tutorial_03_texture"))
    {
        app.close();
        return 1;
    }
    Driver* driver = app.driver;

    // The corners now carry texture coordinates instead of colours: (0, 0) is the first
    // texel of the first row of the picture, (1, 1) the last texel of the last row.
    // clang-format off
    const float vertices[] = {
    //   x      y      u     v
        -0.6f,  0.8f,  0.0f, 0.0f, // top left
        -0.6f, -0.8f,  0.0f, 1.0f, // bottom left
         0.6f, -0.8f,  1.0f, 1.0f, // bottom right
         0.6f,  0.8f,  1.0f, 0.0f, // top right
    };
    const std::uint16_t indices[] = {
        0, 1, 2,
        0, 2, 3,
    };
    // clang-format on
    BufferDesc vertexDesc;
    vertexDesc.size = sizeof(vertices);
    vertexDesc.data = vertices;
    const BufferHandle vertexBuffer = driver->createBuffer(vertexDesc);

    BufferDesc indexDesc;
    indexDesc.usage = BufferUsage::Index;
    indexDesc.indexFormat = IndexFormat::UInt16;
    indexDesc.size = sizeof(indices);
    indexDesc.data = indices;
    const BufferHandle indexBuffer = driver->createBuffer(indexDesc);

    // [texture]
    // An 8x8 checkerboard, four bytes (red, green, blue, alpha) per texel. The first texel is
    // red, to show which corner it lands on.
    const std::uint32_t size = 8;
    unsigned char texels[size * size * 4];
    for (std::uint32_t y = 0; y < size; ++y)
    {
        for (std::uint32_t x = 0; x < size; ++x)
        {
            unsigned char* texel = texels + (y * size + x) * 4;
            const unsigned char shade = (x + y) % 2 == 0 ? 230 : 40;
            texel[0] = shade;
            texel[1] = shade;
            texel[2] = shade;
            texel[3] = 255;
        }
    }
    texels[1] = 0;
    texels[2] = 0;

    TextureDesc textureDesc;
    textureDesc.format = TextureFormat::RGBA8;
    textureDesc.width = size;
    textureDesc.height = size;
    textureDesc.data = texels;
    const TextureHandle texture = driver->createTexture(textureDesc);
    // [texture]

    // [sampler]
    // How the shader reads it: Nearest keeps the squares sharp, Linear would blur them.
    SamplerDesc samplerDesc;
    samplerDesc.minFilter = Filter::Nearest;
    samplerDesc.magFilter = Filter::Nearest;
    samplerDesc.mipFilter = MipFilter::None;
    samplerDesc.addressU = AddressMode::ClampToEdge;
    samplerDesc.addressV = AddressMode::ClampToEdge;
    const SamplerHandle sampler = driver->createSampler(samplerDesc);
    // [sampler]

    // [pipeline]
    const ShaderHandle vertex = driver->createShader(shaderDesc(texture_vert, driver->caps()));
    const ShaderHandle fragment = driver->createShader(shaderDesc(texture_frag, driver->caps()));

    PipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.fragmentShader = fragment;
    // One vertex buffer, four floats per vertex.
    pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 4;
    pipelineDesc.vertexBufferCount = 1;
    // location 0: the position, the first two floats.
    pipelineDesc.attributes[0].location = 0;
    pipelineDesc.attributes[0].format = VertexFormat::Float2;
    pipelineDesc.attributes[0].offset = 0;
    // location 1: the texture coordinates, the next two.
    pipelineDesc.attributes[1].location = 1;
    pipelineDesc.attributes[1].format = VertexFormat::Float2;
    pipelineDesc.attributes[1].offset = sizeof(float) * 2;
    pipelineDesc.attributeCount = 2;
    // The sampler of the fragment shader, by name, and the slot the application binds it to.
    pipelineDesc.textures[0].name = "uTexture";
    pipelineDesc.textures[0].slot = 0;
    pipelineDesc.textureCount = 1;
    const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
    // [pipeline]

    // [frame]
    while (app.running())
    {
        driver->beginFrame();

        RenderPassDesc pass; // no targets: draws to the window and clears it
        pass.clearColor[0] = 0.1f;
        pass.clearColor[1] = 0.1f;
        pass.clearColor[2] = 0.15f;
        driver->beginRenderPass(pass);
        driver->bindPipeline(pipeline);
        driver->bindVertexBuffer(0, vertexBuffer, 0);
        driver->bindIndexBuffer(indexBuffer);
        driver->bindTexture(0, texture, sampler); // slot 0
        driver->drawIndexed(6, 0);                // 6 indices, starting at the first
        driver->endRenderPass();

        app.capture(); // only for the "save" argument
        driver->endFrame();
        driver->present();
    }
    // [frame]

    // [cleanup]
    driver->destroy(pipeline);
    driver->destroy(fragment);
    driver->destroy(vertex);
    driver->destroy(sampler);
    driver->destroy(texture);
    driver->destroy(indexBuffer);
    driver->destroy(vertexBuffer);
    return app.close();
    // [cleanup]
}
