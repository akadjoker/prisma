// Tutorial 5: a turning cube. A uniform buffer holds its matrix and the depth test keeps the
// near faces in front of the far ones.
#include "Tutorial.h"

#include "cube.frag.h"
#include "cube.vert.h"

#include <cmath>

using namespace prisma;

// [matrix]
// Turns the cube around y (angle), tilts it around x, moves it away from the eye and projects
// it. The result is stored column by column, as a mat4 in a std140 block expects. Depth goes
// from 0 at the near plane to 1 at the far plane on every backend.
static void cubeTransform(float angle, float aspect, float* out)
{
    const float ca = std::cos(angle);
    const float sa = std::sin(angle);
    const float ct = std::cos(0.5f);
    const float st = std::sin(0.5f);
    const float distance = 7.0f;
    const float nearPlane = 0.1f;
    const float farPlane = 100.0f;
    const float focal = 2.4f; // 1 / tan(half of the vertical field of view)
    const float x = focal / aspect;
    const float y = focal;
    const float z = farPlane / (nearPlane - farPlane);
    const float zw = nearPlane * farPlane / (nearPlane - farPlane);

    // clang-format off
    const float m[16] = {
        x * ca,   y * st * sa,   z * -ct * sa,           ct * sa,
        0.0f,     y * ct,        z * st,                 -st,
        x * sa,   y * -st * ca,  z * ct * ca,            -ct * ca,
        0.0f,     0.0f,          z * -distance + zw,     distance,
    };
    // clang-format on
    for (int i = 0; i < 16; ++i) out[i] = m[i];
}
// [matrix]

int main(int argc, char** argv)
{
    tutorial::App app;
    if (!app.open(argc, argv, "tutorial_05_cube"))
    {
        app.close();
        return 1;
    }
    Driver* driver = app.driver;

    // [buffers]
    // Four vertices per face, so that each face has its own colour. Seen from outside the cube,
    // the corners of every face go counter-clockwise.
    // clang-format off
    const float vertices[] = {
    //   x      y      z      r     g     b
        -1.0f, -1.0f,  1.0f,  0.9f, 0.2f, 0.2f, // front (+z), red
         1.0f, -1.0f,  1.0f,  0.9f, 0.2f, 0.2f,
         1.0f,  1.0f,  1.0f,  0.9f, 0.2f, 0.2f,
        -1.0f,  1.0f,  1.0f,  0.9f, 0.2f, 0.2f,

         1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.3f, // back (-z), green
        -1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.3f,
        -1.0f,  1.0f, -1.0f,  0.2f, 0.8f, 0.3f,
         1.0f,  1.0f, -1.0f,  0.2f, 0.8f, 0.3f,

         1.0f, -1.0f,  1.0f,  0.2f, 0.4f, 0.9f, // right (+x), blue
         1.0f, -1.0f, -1.0f,  0.2f, 0.4f, 0.9f,
         1.0f,  1.0f, -1.0f,  0.2f, 0.4f, 0.9f,
         1.0f,  1.0f,  1.0f,  0.2f, 0.4f, 0.9f,

        -1.0f, -1.0f, -1.0f,  0.9f, 0.8f, 0.2f, // left (-x), yellow
        -1.0f, -1.0f,  1.0f,  0.9f, 0.8f, 0.2f,
        -1.0f,  1.0f,  1.0f,  0.9f, 0.8f, 0.2f,
        -1.0f,  1.0f, -1.0f,  0.9f, 0.8f, 0.2f,

        -1.0f,  1.0f,  1.0f,  0.8f, 0.3f, 0.8f, // top (+y), magenta
         1.0f,  1.0f,  1.0f,  0.8f, 0.3f, 0.8f,
         1.0f,  1.0f, -1.0f,  0.8f, 0.3f, 0.8f,
        -1.0f,  1.0f, -1.0f,  0.8f, 0.3f, 0.8f,

        -1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.8f, // bottom (-y), cyan
         1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.8f,
         1.0f, -1.0f,  1.0f,  0.2f, 0.8f, 0.8f,
        -1.0f, -1.0f,  1.0f,  0.2f, 0.8f, 0.8f,
    };
    // clang-format on
    std::uint16_t indices[36];
    for (int face = 0; face < 6; ++face)
    {
        const int corners[6] = { 0, 1, 2, 0, 2, 3 };
        for (int i = 0; i < 6; ++i)
            indices[face * 6 + i] = static_cast<std::uint16_t>(face * 4 + corners[i]);
    }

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
    // [buffers]

    // [uniform]
    // Room for one mat4; Dynamic because its contents change every frame.
    BufferDesc uniformDesc;
    uniformDesc.usage = BufferUsage::Uniform;
    uniformDesc.update = BufferUpdate::Dynamic;
    uniformDesc.size = sizeof(float) * 16;
    const BufferHandle uniformBuffer = driver->createBuffer(uniformDesc);
    // [uniform]

    // [pipeline]
    const ShaderHandle vertex = driver->createShader(shaderDesc(cube_vert, driver->caps()));
    const ShaderHandle fragment = driver->createShader(shaderDesc(cube_frag, driver->caps()));

    PipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.fragmentShader = fragment;
    pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 6;
    pipelineDesc.vertexBufferCount = 1;
    pipelineDesc.attributes[0].location = 0;
    pipelineDesc.attributes[0].format = VertexFormat::Float3;
    pipelineDesc.attributes[1].location = 1;
    pipelineDesc.attributes[1].format = VertexFormat::Float3;
    pipelineDesc.attributes[1].offset = sizeof(float) * 3;
    pipelineDesc.attributeCount = 2;
    // The uniform block of the vertex shader, by name, and its slot.
    pipelineDesc.uniformBlocks[0].name = "Scene";
    pipelineDesc.uniformBlocks[0].slot = 0;
    pipelineDesc.uniformBlockCount = 1;
    // A pixel is written only when it is nearer than what is already there.
    pipelineDesc.depthTest = true;
    pipelineDesc.depthWrite = true;
    pipelineDesc.depthCompare = CompareOp::Less;
    // Faces seen from behind are not drawn.
    pipelineDesc.cullMode = CullMode::Back;
    pipelineDesc.frontFace = FrontFace::CounterClockwise;
    const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);
    // [pipeline]

    // [frame]
    while (app.running())
    {
        float transform[16];
        cubeTransform(0.6f + static_cast<float>(app.frame) * 0.02f,
                static_cast<float>(app.width) / static_cast<float>(app.height), transform);

        driver->beginFrame();
        driver->updateBuffer(uniformBuffer, 0, transform, sizeof(transform));

        RenderPassDesc pass; // clears the window's colour, and its depth to 1
        pass.clearColor[0] = 0.1f;
        pass.clearColor[1] = 0.1f;
        pass.clearColor[2] = 0.15f;
        driver->beginRenderPass(pass);
        driver->bindPipeline(pipeline);
        driver->bindUniformBuffer(0, uniformBuffer, 0, sizeof(transform));
        driver->bindVertexBuffer(0, vertexBuffer, 0);
        driver->bindIndexBuffer(indexBuffer);
        driver->drawIndexed(36, 0);
        driver->endRenderPass();

        app.capture();
        driver->endFrame();
        driver->present();
    }
    // [frame]

    driver->destroy(pipeline);
    driver->destroy(fragment);
    driver->destroy(vertex);
    driver->destroy(uniformBuffer);
    driver->destroy(indexBuffer);
    driver->destroy(vertexBuffer);
    return app.close();
}
