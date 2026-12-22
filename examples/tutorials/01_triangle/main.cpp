// Tutorial 1: one coloured triangle.
#include "Tutorial.h"

#include "triangle.frag.h"
#include "triangle.vert.h"

using namespace prisma;

int main(int argc, char** argv)
{
    tutorial::App app;
    if (!app.open(argc, argv, "tutorial_01_triangle"))
    {
        app.close();
        return 1;
    }
    Driver* driver = app.driver;

    // [vertices]
    // clang-format off
    const float vertices[] = {
    //   x      y      r     g     b
         0.0f,  0.7f,  1.0f, 0.0f, 0.0f,
        -0.7f, -0.7f,  0.0f, 1.0f, 0.0f,
         0.7f, -0.7f,  0.0f, 0.0f, 1.0f,
    };
    // clang-format on
    BufferDesc bufferDesc;
    bufferDesc.size = sizeof(vertices);
    bufferDesc.data = vertices;
    const BufferHandle vertexBuffer = driver->createBuffer(bufferDesc);
    // [vertices]

    // [pipeline]
    const ShaderHandle vertex = driver->createShader(shaderDesc(triangle_vert, driver->caps()));
    const ShaderHandle fragment = driver->createShader(shaderDesc(triangle_frag, driver->caps()));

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
        driver->draw(3, 0);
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
    driver->destroy(vertexBuffer);
    return app.close();
    // [cleanup]
}
