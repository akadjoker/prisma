#include "D3D12Hlsl.h"

#include "spirv_hlsl.hpp"

#include <exception>
#include <string>
#include <vector>

namespace prisma
{
namespace d3d12
{

namespace
{

class HlslCompiler : public SPIRV_CROSS_NAMESPACE::CompilerHLSL
{
public:
    HlslCompiler(const std::uint32_t* words, std::size_t count)
            : CompilerHLSL(words, count)
    {
    }

    void collect(spv::StorageClass storage, ct::Vector<std::uint32_t>* keys)
    {
        keys->clear();
        ir.for_each_typed_id<SPIRV_CROSS_NAMESPACE::SPIRVariable>(
                [&](std::uint32_t, SPIRV_CROSS_NAMESPACE::SPIRVariable& var)
                {
                    if (!linked(var, storage)) return;
                    const SPIRV_CROSS_NAMESPACE::SPIRType& type =
                            get<SPIRV_CROSS_NAMESPACE::SPIRType>(var.basetype);
                    if (has_decoration(type.self, spv::DecorationBlock))
                    {
                        for (std::uint32_t i = 0; i < type.member_types.size(); ++i)
                            keys->push_back(key(get_declared_member_location(var, i, false),
                                    get_member_decoration(type.self, i, spv::DecorationComponent)));
                    }
                    else
                        keys->push_back(variableKey(var));
                });
    }

    void hideUnread(const ct::Vector<std::uint32_t>& inputs)
    {
        ir.for_each_typed_id<SPIRV_CROSS_NAMESPACE::SPIRVariable>(
                [&](std::uint32_t, SPIRV_CROSS_NAMESPACE::SPIRVariable& var)
                {
                    if (!linked(var, spv::StorageClassOutput)) return;
                    const SPIRV_CROSS_NAMESPACE::SPIRType& type =
                            get<SPIRV_CROSS_NAMESPACE::SPIRType>(var.basetype);
                    if (has_decoration(type.self, spv::DecorationBlock))
                    {
                        for (std::uint32_t i = 0; i < type.member_types.size(); ++i)
                            if (found(inputs, key(get_declared_member_location(var, i, false),
                                                      get_member_decoration(type.self, i,
                                                              spv::DecorationComponent))))
                                return;
                    }
                    else if (found(inputs, variableKey(var)))
                        return;
                    var.storage = spv::StorageClassPrivate;
                });
    }

private:
    static std::uint32_t key(std::uint32_t location, std::uint32_t component)
    {
        return location << 2 | (component & 3);
    }

    static bool found(const ct::Vector<std::uint32_t>& keys, std::uint32_t wanted)
    {
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == wanted) return true;
        return false;
    }

    std::uint32_t variableKey(const SPIRV_CROSS_NAMESPACE::SPIRVariable& var) const
    {
        return key(get_decoration(var.self, spv::DecorationLocation),
                get_decoration(var.self, spv::DecorationComponent));
    }

    bool linked(const SPIRV_CROSS_NAMESPACE::SPIRVariable& var, spv::StorageClass storage) const
    {
        const SPIRV_CROSS_NAMESPACE::SPIRType& type =
                get<SPIRV_CROSS_NAMESPACE::SPIRType>(var.basetype);
        const spv::ExecutionModel model = get_execution_model();
        const bool external =
                (model == spv::ExecutionModelVertex && storage == spv::StorageClassInput) ||
                (model == spv::ExecutionModelFragment && storage == spv::StorageClassOutput);
        return var.storage == storage && !var.remapped_variable && type.pointer &&
               !is_builtin_variable(var) && interface_variable_exists_in_entry_point(var.self) &&
               !(external && is_hidden_variable(var));
    }
};

// Execution modes that are one choice each: the domain, the spacing, the vertex order, point mode.
const spv::ExecutionMode kTessellationGroups[4][3] = {
    { spv::ExecutionModeTriangles, spv::ExecutionModeQuads, spv::ExecutionModeIsolines },
    { spv::ExecutionModeSpacingEqual, spv::ExecutionModeSpacingFractionalEven,
        spv::ExecutionModeSpacingFractionalOdd },
    { spv::ExecutionModeVertexOrderCw, spv::ExecutionModeVertexOrderCcw, spv::ExecutionModeMax },
    { spv::ExecutionModePointMode, spv::ExecutionModeMax, spv::ExecutionModeMax },
};

void reflectTessellation(const SPIRV_CROSS_NAMESPACE::CompilerHLSL& compiler,
        ShaderReflection* reflection)
{
    const SPIRV_CROSS_NAMESPACE::Bitset& modes = compiler.get_execution_mode_bitset();
    for (int g = 0; g < 4; ++g)
        for (int m = 0; m < 3; ++m)
            if (kTessellationGroups[g][m] != spv::ExecutionModeMax &&
                    modes.get(kTessellationGroups[g][m]))
                reflection->tessellationModes.push_back(kTessellationGroups[g][m]);
    if (modes.get(spv::ExecutionModeOutputVertices))
        reflection->tessellationVertices =
                compiler.get_execution_mode_argument(spv::ExecutionModeOutputVertices);
}

// SPIR-V from GLSL puts the output control points on the control stage and the domain, spacing and
// vertex order on the evaluation stage; the HLSL hull and domain shaders each need both. Each group
// this stage leaves empty is taken from the other stage.
void completeTessellation(SPIRV_CROSS_NAMESPACE::CompilerHLSL& compiler,
        const ShaderReflection& partner)
{
    const SPIRV_CROSS_NAMESPACE::Bitset modes = compiler.get_execution_mode_bitset();
    for (int g = 0; g < 4; ++g)
    {
        bool chosen = false;
        for (int m = 0; m < 3 && !chosen; ++m)
            chosen = kTessellationGroups[g][m] != spv::ExecutionModeMax &&
                     modes.get(kTessellationGroups[g][m]);
        if (chosen) continue;
        for (std::size_t i = 0; i < partner.tessellationModes.size(); ++i)
            for (int m = 0; m < 3; ++m)
                if (partner.tessellationModes[i] ==
                        static_cast<std::uint32_t>(kTessellationGroups[g][m]))
                    compiler.set_execution_mode(kTessellationGroups[g][m]);
    }
    if (!modes.get(spv::ExecutionModeOutputVertices) && partner.tessellationVertices)
        compiler.set_execution_mode(spv::ExecutionModeOutputVertices, partner.tessellationVertices);
}

} // namespace

bool interfaceRead(const ct::Vector<std::uint32_t>& outputs,
        const ct::Vector<std::uint32_t>& inputs)
{
    for (std::size_t o = 0; o < outputs.size(); ++o)
    {
        bool read = false;
        for (std::size_t i = 0; i < inputs.size() && !read; ++i) read = inputs[i] == outputs[o];
        if (!read) return false;
    }
    return true;
}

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
        HlslCompiler compiler(static_cast<const std::uint32_t*>(desc.spirv), desc.spirvSize / 4);
        const auto& capabilities = compiler.get_declared_capabilities();
        for (std::size_t i = 0; i < capabilities.size(); ++i)
        {
            if (capabilities[i] == spv::CapabilityRayQueryKHR)
            {
                *error = "ray queries are not supported by the d3d12 driver yet";
                return false;
            }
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

        const bool tessellation =
                compiler.get_execution_model() == spv::ExecutionModelTessellationControl ||
                compiler.get_execution_model() == spv::ExecutionModelTessellationEvaluation;
        if (tessellation) reflectTessellation(compiler, reflection);

        compiler.collect(spv::StorageClassInput, &reflection->inputs);
        compiler.collect(spv::StorageClassOutput, &reflection->outputs);
        if (settings.readInputs) compiler.hideUnread(*settings.readInputs);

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
        if (settings.reflectOnly) return true;
        if (tessellation)
        {
            if (!settings.tessellationPartner)
            {
                *error = "a tessellation shader is written as HLSL only with the other stage of "
                         "its pipeline";
                return false;
            }
            completeTessellation(compiler, *settings.tessellationPartner);
        }

        SPIRV_CROSS_NAMESPACE::CompilerHLSL::Options options;
        options.shader_model = *model;
        options.force_storage_buffer_as_uav = true;
        options.point_size_compat = true;
        options.point_coord_compat = true;
        options.support_nonzero_base_vertex_base_instance = true;
        options.tess_input_control_points = settings.patchControlPoints;
        // prisma's clip space is OpenGL's (y up), and so is the tessellator's domain.
        options.tess_domain_origin_lower_left = true;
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
