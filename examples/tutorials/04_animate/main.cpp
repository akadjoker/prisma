// Tutorial 4: the quad turns. Push constants send a few numbers to the shader every frame.
#include "Tutorial.h"

#include "spin.frag.h"
#include "spin.vert.h"

using namespace prisma;

int main(int argc, char** argv)
{
    tutorial::App app;
    if (!app.open(argc, argv, "tutorial_04_animate"))
    {
        app.close();
        return 1;
    }
    Driver* driver = app.driver;

    // [buffers]
    // The four corners, each stored once.
    // clang-format off
    const float vertices[] = {
    //   x      y      r     g     b
        -0.6f,  0.6f,  1.0f, 0.0f, 0.0f, // 0: top left
        -0.6f, -0.6f,  0.0f, 1.0f, 0.0f, // 1: bottom left
         0.6f, -0.6f,  0.0f, 0.0f, 1.0f, // 2: bottom right
         0.6f,  0.6f,  1.0f, 1.0f, 0.0f, // 3: top right
    };
    // Two triangles, as positions in the list above.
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
    indexDesc.indexFormat = IndexFormat::UInt16; // matches std::uint16_t
    indexDesc.size = sizeof(indices);
    indexDesc.data = indices;
    const BufferHandle indexBuffer = driver->createBuffer(indexDesc);
    // [buffers]

    // [pipeline]
    const ShaderHandle vertex = driver->createShader(shaderDesc(spin_vert, driver->caps()));
    const ShaderHandle fragment = driver->createShader(shaderDesc(spin_frag, driver->caps()));

    PipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.fragmentShader = fragment;
    // One vertex buffer, five floats per vertex.
    pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 5;
    pipelineDesc.vertexBufferCount = 1;
    // location 0: the position, the first two floats.
    pipelineDesc.attributes[0].location = 0;
    pipelineDesc.attributes[0].format = VertexFormat::Float2;
    pipelineDesc.attributes[0].offset = 0;
    // location 1: the colour, the next three.
    pipelineDesc.attributes[1].location = 1;
    pipelineDesc.attributes[1].format = VertexFormat::Float3;
    pipelineDesc.attributes[1].offset = sizeof(float) * 2;
    pipelineDesc.attributeCount = 2;
    const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
    // [pipeline]

    // [spin]
    // The same members, in the same order, as the push_constant block of spin.vert.
    struct Spin
    {
        float angle;
        float aspect;
    };
    // [spin]

    // [frame]
    while (app.running())
    {
        Spin spin;
        spin.angle = static_cast<float>(app.frame) * 0.02f; // radians
        spin.aspect = static_cast<float>(app.width) / static_cast<float>(app.height);

        driver->beginFrame();

        RenderPassDesc pass; // no targets: draws to the window and clears it
        pass.clearColor[0] = 0.1f;
        pass.clearColor[1] = 0.1f;
        pass.clearColor[2] = 0.15f;
        driver->beginRenderPass(pass);
        driver->bindPipeline(pipeline);
        driver->setPushConstants(0, &spin, sizeof(spin));
        driver->bindVertexBuffer(0, vertexBuffer, 0);
        driver->bindIndexBuffer(indexBuffer);
        driver->drawIndexed(6, 0); // 6 indices, starting at the first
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
    driver->destroy(indexBuffer);
    driver->destroy(vertexBuffer);
    return app.close();
    // [cleanup]
}
