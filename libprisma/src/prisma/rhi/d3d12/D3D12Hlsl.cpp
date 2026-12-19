#include "D3D12Hlsl.h"

#include "spirv_hlsl.hpp"

#include <exception>
#include <string>
#include <vector>

namespace prisma
{
namespace d3d12
{

bool spirvToHlsl(const ShaderDesc& desc, const HlslOptions& settings, std::uint32_t* model,
        ShaderReflection* reflection, ct::String* hlsl, ct::String* error)
{
    if (!desc.spirv || desc.spirvSize == 0)
    {
        *error = "the shader has no SPIR-V";
        return false;
    }
    try
    {
        SPIRV_CROSS_NAMESPACE::CompilerHLSL compiler(static_cast<const std::uint32_t*>(desc.spirv),
                desc.spirvSize / 4);
        const auto& capabilities = compiler.get_declared_capabilities();
        for (std::size_t i = 0; i < capabilities.size(); ++i)
        {
            if (capabilities[i] == spv::CapabilityRayQueryKHR)
            {
                *error = "ray queries are not supported by the d3d12 driver yet";
                return false;
            }
        }
        if (compiler.get_execution_model() == spv::ExecutionModelTessellationControl ||
                compiler.get_execution_model() == spv::ExecutionModelTessellationEvaluation)
        {
            *error = "tessellation shaders cannot be written as HLSL hull and domain shaders by "
                     "SPIRV-Cross";
            return false;
        }
        const SPIRV_CROSS_NAMESPACE::ShaderResources resources = compiler.get_shader_resources();
        const SPIRV_CROSS_NAMESPACE::SmallVector<SPIRV_CROSS_NAMESPACE::Resource>* lists[] = {
            &resources.sampled_images, &resources.separate_images, &resources.separate_samplers,
            &resources.storage_images, &resources.uniform_buffers, &resources.storage_buffers,
            &resources.acceleration_structures
        };
        for (std::size_t l = 0; l < sizeof(lists) / sizeof(lists[0]); ++l)
        {
            for (std::size_t i = 0; i < lists[l]->size(); ++i)
            {
                const std::uint32_t set =
                        compiler.get_decoration((*lists[l])[i].id, spv::DecorationDescriptorSet);
                if (set == kBindlessSet || set == 5)
                {
                    *error = "bindless textures and acceleration structures are not supported by "
                             "the d3d12 driver yet";
                    return false;
                }
            }
        }

        *reflection = ShaderReflection();
        const SPIRV_CROSS_NAMESPACE::SmallVector<SPIRV_CROSS_NAMESPACE::Resource>* images[] = {
            &resources.sampled_images, &resources.separate_images
        };
        for (std::size_t l = 0; l < 2; ++l)
        {
            for (std::size_t i = 0; i < images[l]->size(); ++i)
            {
                const std::uint32_t id = (*images[l])[i].id;
                const std::uint32_t binding = compiler.get_decoration(id, spv::DecorationBinding);
                if (compiler.get_decoration(id, spv::DecorationDescriptorSet) == 1 && binding < 32)
                    reflection->textures |= 1u << binding;
            }
        }
        for (std::size_t i = 0; i < resources.storage_buffers.size(); ++i)
        {
            const std::uint32_t id = resources.storage_buffers[i].id;
            const std::uint32_t binding = compiler.get_decoration(id, spv::DecorationBinding);
            if (compiler.get_decoration(id, spv::DecorationDescriptorSet) != 2 || binding >= 16)
            {
                *error = "a storage buffer is not in set 2 or its binding is past 15";
                return false;
            }
            reflection->storageBuffers |= 1u << binding;
            if (!compiler.get_buffer_block_flags(id).get(spv::DecorationNonWritable))
                reflection->storageWritten |= 1u << binding;
        }
        for (std::size_t i = 0; i < resources.storage_images.size(); ++i)
        {
            const std::uint32_t id = resources.storage_images[i].id;
            const std::uint32_t binding = compiler.get_decoration(id, spv::DecorationBinding);
            if (compiler.get_decoration(id, spv::DecorationDescriptorSet) != 3 || binding >= 8)
            {
                *error = "a storage image is not in set 3 or its binding is past 7";
                return false;
            }
            reflection->storageImages |= 1u << binding;
        }

        if (compiler.get_execution_model() == spv::ExecutionModelVertex)
        {
            compiler.update_active_builtins();
            reflection->vertexBase =
                    compiler.has_active_builtin(spv::BuiltInVertexIndex, spv::StorageClassInput) ||
                    compiler.has_active_builtin(spv::BuiltInVertexId, spv::StorageClassInput) ||
                    compiler.has_active_builtin(spv::BuiltInInstanceIndex,
                            spv::StorageClassInput) ||
                    compiler.has_active_builtin(spv::BuiltInBaseVertex, spv::StorageClassInput) ||
                    compiler.has_active_builtin(spv::BuiltInBaseInstance, spv::StorageClassInput);
        }

        const SPIRV_CROSS_NAMESPACE::SmallVector<SPIRV_CROSS_NAMESPACE::SpecializationConstant>
                specialized = compiler.get_specialization_constants();
        for (std::size_t i = 0; i < specialized.size(); ++i)
            reflection->constantIds.push_back(specialized[i].constant_id);
        if (settings.constantCount > 0)
        {
            for (std::size_t i = 0; i < specialized.size(); ++i)
            {
                for (std::uint32_t c = 0; c < settings.constantCount; ++c)
                {
                    if (settings.constants[c].id != specialized[i].constant_id) continue;
                    compiler.get_constant(specialized[i].id).m.c[0].r[0].u32 =
                            settings.constants[c].u;
                }
            }
        }

        SPIRV_CROSS_NAMESPACE::CompilerHLSL::Options options;
        options.shader_model = *model;
        options.force_storage_buffer_as_uav = true;
        options.point_size_compat = true;
        options.point_coord_compat = true;
        options.support_nonzero_base_vertex_base_instance = true;
        compiler.set_hlsl_options(options);
        compiler.set_hlsl_aux_buffer_binding(
                SPIRV_CROSS_NAMESPACE::HLSL_AUX_BINDING_BASE_VERTEX_INSTANCE, kBaseRegister,
                kPushSpace);
        if (settings.flipY)
        {
            SPIRV_CROSS_NAMESPACE::CompilerGLSL::Options common = compiler.get_common_options();
            common.vertex.flip_vert_y = true;
            compiler.set_common_options(common);
        }

        SPIRV_CROSS_NAMESPACE::RootConstants layout;
        layout.start = 0;
        layout.end = kMaxPushConstantSize;
        layout.binding = 0;
        layout.space = kPushSpace;
        std::vector<SPIRV_CROSS_NAMESPACE::RootConstants> layouts;
        layouts.push_back(layout);
        compiler.set_root_constant_layouts(layouts);

        const std::string text = compiler.compile();
        if (settings.flipY && compiler.get_execution_model() == spv::ExecutionModelGeometry &&
                compiler.has_active_builtin(spv::BuiltInPosition, spv::StorageClassOutput))
        {
            static const char kAppend[] = "geometry_stream.Append(stage_output);";
            static const char kFlip[] =
                    "stage_output.gl_Position.y = -stage_output.gl_Position.y; ";
            hlsl->clear();
            std::size_t start = 0;
            std::size_t found = text.find(kAppend);
            while (found != std::string::npos)
            {
                hlsl->append(text.data() + start, found - start);
                hlsl->append(kFlip);
                start = found;
                found = text.find(kAppend, found + 1);
            }
            hlsl->append(text.data() + start, text.size() - start);
        }
        else
            hlsl->assign(text.data(), text.size());
    }
    catch (const std::exception& failure)
    {
        *error = "SPIR-V to HLSL: ";
        *error += failure.what();
        return false;
    }
    return true;
}

} // namespace d3d12
} // namespace prisma
