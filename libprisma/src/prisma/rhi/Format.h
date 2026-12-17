#pragma once

#include "prisma/rhi/Caps.h"
#include "prisma/rhi/Types.h"

#include <cstddef>
#include <cstdint>

namespace prisma
{

enum class FormatFamily : std::uint8_t
{
    Plain,
    BC,
    ETC2,
    ASTC
};

struct FormatBlock
{
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t bytes;
};

inline FormatFamily formatFamily(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::BC1:
        case TextureFormat::BC1Srgb:
        case TextureFormat::BC2:
        case TextureFormat::BC2Srgb:
        case TextureFormat::BC3:
        case TextureFormat::BC3Srgb:
        case TextureFormat::BC4:
        case TextureFormat::BC5:
        case TextureFormat::BC6H:
        case TextureFormat::BC7:
        case TextureFormat::BC7Srgb:
            return FormatFamily::BC;
        case TextureFormat::ETC2RGB8:
        case TextureFormat::ETC2RGB8Srgb:
        case TextureFormat::ETC2RGBA8:
        case TextureFormat::ETC2RGBA8Srgb:
        case TextureFormat::EACR11:
        case TextureFormat::EACRG11:
            return FormatFamily::ETC2;
        case TextureFormat::ASTC4x4:
        case TextureFormat::ASTC4x4Srgb:
        case TextureFormat::ASTC6x6:
        case TextureFormat::ASTC6x6Srgb:
        case TextureFormat::ASTC8x8:
        case TextureFormat::ASTC8x8Srgb:
            return FormatFamily::ASTC;
        default:
            return FormatFamily::Plain;
    }
}

inline bool isCompressedFormat(TextureFormat format)
{
    return formatFamily(format) != FormatFamily::Plain;
}

inline bool isDepthFormat(TextureFormat format)
{
    return format == TextureFormat::Depth32F || format == TextureFormat::Depth24Stencil8;
}

inline FormatBlock formatBlock(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::R8:
            return { 1, 1, 1 };
        case TextureFormat::RG8:
            return { 1, 1, 2 };
        case TextureFormat::RGBA16F:
        case TextureFormat::RG32F:
            return { 1, 1, 8 };
        case TextureFormat::R16F:
            return { 1, 1, 2 };
        case TextureFormat::RGBA32F:
        case TextureFormat::RGBA32UInt:
            return { 1, 1, 16 };
        case TextureFormat::BC1:
        case TextureFormat::BC1Srgb:
        case TextureFormat::BC4:
        case TextureFormat::ETC2RGB8:
        case TextureFormat::ETC2RGB8Srgb:
        case TextureFormat::EACR11:
            return { 4, 4, 8 };
        case TextureFormat::BC2:
        case TextureFormat::BC2Srgb:
        case TextureFormat::BC3:
        case TextureFormat::BC3Srgb:
        case TextureFormat::BC5:
        case TextureFormat::BC6H:
        case TextureFormat::BC7:
        case TextureFormat::BC7Srgb:
        case TextureFormat::ETC2RGBA8:
        case TextureFormat::ETC2RGBA8Srgb:
        case TextureFormat::EACRG11:
        case TextureFormat::ASTC4x4:
        case TextureFormat::ASTC4x4Srgb:
            return { 4, 4, 16 };
        case TextureFormat::ASTC6x6:
        case TextureFormat::ASTC6x6Srgb:
            return { 6, 6, 16 };
        case TextureFormat::ASTC8x8:
        case TextureFormat::ASTC8x8Srgb:
            return { 8, 8, 16 };
        default:
            return { 1, 1, 4 };
    }
}

inline std::size_t levelBytes(TextureFormat format, std::uint32_t width, std::uint32_t height)
{
    const FormatBlock block = formatBlock(format);
    const std::size_t columns = (static_cast<std::size_t>(width) + block.width - 1) / block.width;
    const std::size_t rows = (static_cast<std::size_t>(height) + block.height - 1) / block.height;
    return columns * rows * block.bytes;
}

inline bool validRegion(TextureFormat format, std::uint32_t levelWidth, std::uint32_t levelHeight,
        const TextureRegion& region)
{
    const FormatBlock block = formatBlock(format);
    const std::uint64_t right = static_cast<std::uint64_t>(region.x) + region.width;
    const std::uint64_t bottom = static_cast<std::uint64_t>(region.y) + region.height;
    if (region.width == 0 || region.height == 0 || right > levelWidth || bottom > levelHeight)
        return false;
    if (region.x % block.width != 0 || region.y % block.height != 0) return false;
    if (region.width % block.width != 0 && right != levelWidth) return false;
    if (region.height % block.height != 0 && bottom != levelHeight) return false;
    if (region.depth == 0) return false;
    if (region.rowLength != 0 &&
            (region.rowLength < region.width || region.rowLength % block.width != 0))
        return false;
    if (region.imageHeight != 0 &&
            (region.imageHeight < region.height || region.imageHeight % block.height != 0))
        return false;
    return true;
}

struct UploadLayout
{
    std::size_t rowBytes;
    std::size_t rowPitch;
    std::size_t imagePitch;
    std::size_t size;
    std::uint32_t rows;
};

inline UploadLayout uploadLayout(TextureFormat format, const TextureRegion& region)
{
    const FormatBlock block = formatBlock(format);
    const std::uint32_t rowLength = region.rowLength ? region.rowLength : region.width;
    const std::uint32_t imageHeight = region.imageHeight ? region.imageHeight : region.height;
    UploadLayout layout;
    layout.rows = (region.height + block.height - 1) / block.height;
    layout.rowBytes = levelBytes(format, region.width, 1);
    layout.rowPitch = levelBytes(format, rowLength, 1);
    layout.imagePitch = layout.rowPitch * ((imageHeight + block.height - 1) / block.height);
    layout.size = layout.imagePitch * (region.depth - 1) + layout.rowPitch * (layout.rows - 1) +
                  layout.rowBytes;
    return layout;
}

inline bool tightLayout(const UploadLayout& layout)
{
    return layout.rowPitch == layout.rowBytes && layout.imagePitch == layout.rowPitch * layout.rows;
}

inline bool isAdjacency(Topology topology)
{
    return topology == Topology::LinesAdjacency || topology == Topology::LineStripAdjacency ||
           topology == Topology::TrianglesAdjacency || topology == Topology::TriangleStripAdjacency;
}

inline bool isFloatFormat(TextureFormat format)
{
    return format == TextureFormat::RGBA16F || format == TextureFormat::R11G11B10F ||
           format == TextureFormat::R16F || format == TextureFormat::RG16F ||
           format == TextureFormat::R32F || format == TextureFormat::RG32F ||
           format == TextureFormat::RGBA32F;
}

inline bool textureFits(const TextureDesc& desc, const Caps& caps)
{
    const std::uint32_t largest = desc.width > desc.height ? desc.width : desc.height;
    switch (desc.type)
    {
        case TextureType::Texture3D:
            return largest <= caps.max3DTextureSize && desc.depth <= caps.max3DTextureSize;
        case TextureType::TextureCube:
            return largest <= caps.maxCubeTextureSize;
        case TextureType::TextureCubeArray:
            return largest <= caps.maxCubeTextureSize &&
                   static_cast<std::uint64_t>(desc.depth) * 6 <= caps.maxArrayLayers;
        case TextureType::Texture2DArray:
            return largest <= caps.maxTextureSize && desc.depth <= caps.maxArrayLayers;
        default:
            return largest <= caps.maxTextureSize;
    }
}

template <typename Desc>
bool bindingsFit(const Desc& desc, const Caps& caps)
{
    if (desc.textureCount > caps.maxStageTextures ||
            desc.uniformBlockCount > caps.maxStageUniformBlocks)
        return false;
    for (std::uint32_t i = 0; i < desc.textureCount; ++i)
        if (desc.textures[i].slot >= caps.maxTextureBindings) return false;
    for (std::uint32_t i = 0; i < desc.uniformBlockCount; ++i)
        if (desc.uniformBlocks[i].slot >= caps.maxUniformBindings) return false;
    return true;
}

inline bool specializationFits(const SpecializationConstant* constants, std::uint32_t count)
{
    if (count > kMaxSpecializationConstants) return false;
    for (std::uint32_t i = 0; i < count; ++i)
        for (std::uint32_t j = 0; j < i; ++j)
            if (constants[i].id == constants[j].id) return false;
    return true;
}

inline std::uint32_t vertexFormatBytes(VertexFormat format)
{
    switch (format)
    {
        case VertexFormat::Float1:
        case VertexFormat::Half2:
        case VertexFormat::UByte4Norm:
        case VertexFormat::Byte4Norm:
        case VertexFormat::UShort2Norm:
        case VertexFormat::Short2Norm:
        case VertexFormat::Int1010102Norm:
        case VertexFormat::UByte4:
        case VertexFormat::UInt1:
            return 4;
        case VertexFormat::Float2:
        case VertexFormat::Half4:
        case VertexFormat::UShort4Norm:
        case VertexFormat::Short4Norm:
        case VertexFormat::UShort4:
        case VertexFormat::UInt2:
            return 8;
        case VertexFormat::Float3:
        case VertexFormat::UInt3:
            return 12;
        case VertexFormat::Float4:
        case VertexFormat::UInt4:
            return 16;
    }
    return 16;
}

inline bool vertexLayoutFits(const PipelineDesc& desc, const Caps& caps)
{
    if (desc.vertexBufferCount > PipelineDesc::kMaxVertexBuffers ||
            desc.attributeCount > PipelineDesc::kMaxAttributes)
        return false;
    for (std::uint32_t i = 0; i < desc.vertexBufferCount; ++i)
        if (desc.vertexBuffers[i].stride > caps.maxVertexStride) return false;
    for (std::uint32_t i = 0; i < desc.attributeCount; ++i)
    {
        const VertexAttribute& attribute = desc.attributes[i];
        if (attribute.buffer >= desc.vertexBufferCount) return false;
        const std::uint32_t stride = desc.vertexBuffers[attribute.buffer].stride;
        if (stride == 0 ||
                static_cast<std::uint64_t>(attribute.offset) + vertexFormatBytes(attribute.format) >
                        stride)
            return false;
    }
    return true;
}

inline bool isHalfFloatFormat(TextureFormat format)
{
    return format == TextureFormat::RGBA16F || format == TextureFormat::R16F ||
           format == TextureFormat::RG16F;
}

inline bool floatTargetSupported(TextureFormat format, const Caps& caps)
{
    if (!isFloatFormat(format) || caps.floatColorTargets) return true;
    return caps.halfFloatColorTargets && isHalfFloatFormat(format);
}

inline bool isFloat32Format(TextureFormat format)
{
    return format == TextureFormat::R32F || format == TextureFormat::RG32F ||
           format == TextureFormat::RGBA32F;
}

inline bool isUIntFormat(TextureFormat format)
{
    return format == TextureFormat::R32UInt || format == TextureFormat::RGBA32UInt;
}

inline bool canGenerateMipmaps(TextureFormat format, bool floatLinearFiltering)
{
    return !isDepthFormat(format) && !isCompressedFormat(format) && !isUIntFormat(format) &&
           (floatLinearFiltering || !isFloat32Format(format));
}

inline bool isStorageFormat(TextureFormat format, bool gles)
{
    if (format == TextureFormat::RGBA8 || format == TextureFormat::RGBA16F ||
            format == TextureFormat::RGBA32F || format == TextureFormat::R32F ||
            isUIntFormat(format))
        return true;
    if (gles) return false;
    return format == TextureFormat::R8 || format == TextureFormat::RG8 ||
           format == TextureFormat::RGB10A2 || format == TextureFormat::R11G11B10F ||
           format == TextureFormat::R16F || format == TextureFormat::RG16F ||
           format == TextureFormat::RG32F;
}

inline bool validIndirect(bool valid, std::uint32_t bufferSize, std::uint32_t offset,
        std::uint32_t drawCount, std::uint32_t stride, std::uint32_t commandSize)
{
    const std::uint32_t step = stride ? stride : commandSize;
    return valid && drawCount > 0 && step >= commandSize && step % 4 == 0 && offset % 4 == 0 &&
           static_cast<std::uint64_t>(offset) + static_cast<std::uint64_t>(drawCount - 1) * step +
                           commandSize <=
                   bufferSize;
}

inline TextureRegion sourceRegion(const TextureCopy& copy)
{
    TextureRegion region;
    region.mip = copy.sourceMip;
    region.layer = copy.sourceLayer;
    region.x = copy.sourceX;
    region.y = copy.sourceY;
    region.width = copy.width;
    region.height = copy.height;
    return region;
}

inline TextureRegion destinationRegion(const TextureCopy& copy)
{
    TextureRegion region;
    region.mip = copy.destinationMip;
    region.layer = copy.destinationLayer;
    region.x = copy.destinationX;
    region.y = copy.destinationY;
    region.width = copy.width;
    region.height = copy.height;
    return region;
}

template<typename Texture>
bool validCopy(const Texture* source, const Texture* destination, const TextureCopy& copy,
        std::uint32_t sourceLayers, std::uint32_t destinationLayers)
{
    if (!source || !destination || source->format != destination->format || source->samples != 1 ||
            destination->samples != 1)
        return false;
    if (copy.sourceMip >= source->mipLevels || copy.destinationMip >= destination->mipLevels ||
            copy.sourceLayer >= sourceLayers || copy.destinationLayer >= destinationLayers)
        return false;
    if (copy.source == copy.destination && copy.sourceMip == copy.destinationMip &&
            copy.sourceLayer == copy.destinationLayer)
        return false;
    const std::uint32_t sourceWidth = source->width >> copy.sourceMip;
    const std::uint32_t sourceHeight = source->height >> copy.sourceMip;
    const std::uint32_t destinationWidth = destination->width >> copy.destinationMip;
    const std::uint32_t destinationHeight = destination->height >> copy.destinationMip;
    return validRegion(source->format, sourceWidth ? sourceWidth : 1,
                   sourceHeight ? sourceHeight : 1, sourceRegion(copy)) &&
           validRegion(destination->format, destinationWidth ? destinationWidth : 1,
                   destinationHeight ? destinationHeight : 1, destinationRegion(copy));
}

inline bool validBufferCopy(bool valid, bool sameBuffer, bool sourceIndex, bool destinationIndex,
        std::uint32_t sourceSize, std::uint32_t sourceOffset, std::uint32_t destinationSize,
        std::uint32_t destinationOffset, std::uint32_t size)
{
    return valid && !sameBuffer && sourceIndex == destinationIndex && size > 0 &&
           static_cast<std::uint64_t>(sourceOffset) + size <= sourceSize &&
           static_cast<std::uint64_t>(destinationOffset) + size <= destinationSize;
}

// The rules of TextureDesc::alias that do not depend on the backend.
inline bool validAlias(const TextureDesc& desc, std::uint32_t aliasUsage)
{
    const std::uint32_t written = kTextureRenderTarget | kTextureStorage;
    return !desc.data && !desc.generateMipmaps && desc.viewFormatCount == 0 &&
           (desc.usage & written) && !(desc.usage & kTextureTransient) && (aliasUsage & written) &&
           !(aliasUsage & kTextureTransient);
}

// Pipeline state that needs a capability.
inline bool secondSource(BlendFactor factor) { return factor >= BlendFactor::Src1Color; }

inline bool secondSource(const BlendState& state)
{
    return state.blend && (secondSource(state.srcColor) || secondSource(state.dstColor) ||
                                  secondSource(state.srcAlpha) || secondSource(state.dstAlpha));
}

inline bool usesSecondSource(const PipelineDesc& desc)
{
    if (!desc.independentBlend)
        return desc.blend && (secondSource(desc.srcColor) || secondSource(desc.dstColor) ||
                                     secondSource(desc.srcAlpha) || secondSource(desc.dstAlpha));
    for (std::uint32_t i = 0; i < TargetFormats::kMaxColors; ++i)
        if (secondSource(desc.targetBlend[i])) return true;
    return false;
}

inline bool meshFits(const PipelineDesc& desc, const Caps& caps)
{
    if (!desc.meshShader.valid()) return !desc.taskShader.valid();
    return caps.meshShaders && !desc.vertexShader.valid() && !desc.geometryShader.valid() &&
           !desc.tessControlShader.valid() && !desc.tessEvalShader.valid() &&
           desc.attributeCount == 0 && desc.vertexBufferCount == 0 && !desc.feedbackVaryings &&
           desc.topology != Topology::Patches && !isAdjacency(desc.topology);
}

inline bool rasterFits(const PipelineDesc& desc, const Caps& caps)
{
    if (!meshFits(desc, caps)) return false;
    if (usesSecondSource(desc) && (!caps.dualSourceBlend || desc.targets.colorCount > 1))
        return false;
    return (!desc.depthClamp || caps.depthClamp) &&
           (desc.depthBiasClamp == 0.0f || caps.depthBiasClamp) &&
           (desc.minSampleShading == 0.0f || caps.sampleShading) && desc.minSampleShading >= 0.0f &&
           desc.minSampleShading <= 1.0f;
}

inline bool validTransient(const TextureDesc& desc)
{
    if (!(desc.usage & kTextureTransient)) return true;
    return desc.usage == (kTextureRenderTarget | kTextureTransient) && desc.mipLevels == 1 &&
           !desc.data && !desc.generateMipmaps;
}

inline bool transientLoad(const RenderPassDesc& desc, std::uint32_t usage, bool depth)
{
    if (!(usage & kTextureTransient)) return false;
    return depth ? desc.depthLoad == LoadOp::Load || desc.stencilLoad == LoadOp::Load
                 : desc.colorLoad == LoadOp::Load;
}

inline TextureFormat srgbTwin(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::RGBA8: return TextureFormat::RGBA8Srgb;
        case TextureFormat::RGBA8Srgb: return TextureFormat::RGBA8;
        case TextureFormat::BC1: return TextureFormat::BC1Srgb;
        case TextureFormat::BC1Srgb: return TextureFormat::BC1;
        case TextureFormat::BC2: return TextureFormat::BC2Srgb;
        case TextureFormat::BC2Srgb: return TextureFormat::BC2;
        case TextureFormat::BC3: return TextureFormat::BC3Srgb;
        case TextureFormat::BC3Srgb: return TextureFormat::BC3;
        case TextureFormat::BC7: return TextureFormat::BC7Srgb;
        case TextureFormat::BC7Srgb: return TextureFormat::BC7;
        case TextureFormat::ETC2RGB8: return TextureFormat::ETC2RGB8Srgb;
        case TextureFormat::ETC2RGB8Srgb: return TextureFormat::ETC2RGB8;
        case TextureFormat::ETC2RGBA8: return TextureFormat::ETC2RGBA8Srgb;
        case TextureFormat::ETC2RGBA8Srgb: return TextureFormat::ETC2RGBA8;
        case TextureFormat::ASTC4x4: return TextureFormat::ASTC4x4Srgb;
        case TextureFormat::ASTC4x4Srgb: return TextureFormat::ASTC4x4;
        case TextureFormat::ASTC6x6: return TextureFormat::ASTC6x6Srgb;
        case TextureFormat::ASTC6x6Srgb: return TextureFormat::ASTC6x6;
        case TextureFormat::ASTC8x8: return TextureFormat::ASTC8x8Srgb;
        case TextureFormat::ASTC8x8Srgb: return TextureFormat::ASTC8x8;
        default: return TextureFormat::None;
    }
}

inline bool viewCompatible(TextureFormat format, TextureFormat view)
{
    if (format == view) return true;
    if (format == TextureFormat::None || view == TextureFormat::None || isDepthFormat(format) ||
            isDepthFormat(view))
        return false;
    if (isCompressedFormat(format) || isCompressedFormat(view)) return srgbTwin(format) == view;
    return formatBlock(format).bytes == formatBlock(view).bytes;
}

inline std::uint64_t formatBit(TextureFormat format)
{
    return 1ull << static_cast<std::uint32_t>(format);
}

inline bool viewFormatMask(const TextureDesc& desc, std::uint64_t* mask)
{
    *mask = formatBit(desc.format);
    if (desc.viewFormatCount > kMaxViewFormats || (desc.viewFormatCount && !desc.viewFormats))
        return false;
    for (std::uint32_t i = 0; i < desc.viewFormatCount; ++i)
    {
        if (!viewCompatible(desc.format, desc.viewFormats[i])) return false;
        *mask |= formatBit(desc.viewFormats[i]);
    }
    return desc.viewFormatCount == 0 || desc.samples == 1;
}

} // namespace prisma
