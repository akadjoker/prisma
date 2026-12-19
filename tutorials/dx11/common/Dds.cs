// Ported from DDSTextureLoader.cpp (MIT, Microsoft): loads a .dds file into a prisma texture, with all its mip levels. It reads the DX9 style header: uncompressed
// 32-bit RGBA and BGRA/BGRX, the DXT1 to DXT5 block formats, the D3DFMT float formats (R16F to A32B32G32R32F), and cube maps with six faces;
// and the DX10 header (DXGI formats that prisma has, 2D texture arrays and cube maps). Volumes and cube map arrays are refused. forceSrgb is DDS_LOADER_FORCE_SRGB.
// The stand-in for CreateDDSTextureFromFile of the DirectX SDK samples.

static class Dds
{
    static int Read32(byte[] data, int at)
    {
        return data[at] | (data[at + 1] << 8) | (data[at + 2] << 16) | (data[at + 3] << 24);
    }

    static int BlockBytes(int format)
    {
        if (format == ZP.ZP_FORMAT_BC1 || format == ZP.ZP_FORMAT_BC1_SRGB || format == ZP.ZP_FORMAT_BC4)
        {
            return 8;
        }
        if (format == ZP.ZP_FORMAT_BC2 || format == ZP.ZP_FORMAT_BC2_SRGB || format == ZP.ZP_FORMAT_BC3 || format == ZP.ZP_FORMAT_BC3_SRGB ||
            format == ZP.ZP_FORMAT_BC5 || format == ZP.ZP_FORMAT_BC6H || format == ZP.ZP_FORMAT_BC7 || format == ZP.ZP_FORMAT_BC7_SRGB)
        {
            return 16;
        }
        return 0;
    }

    static bool IsBlock(int format)
    {
        return BlockBytes(format) != 0;
    }

    static int PixelBytes(int format)
    {
        if (format == ZP.ZP_FORMAT_R8) return 1;
        if (format == ZP.ZP_FORMAT_RG8 || format == ZP.ZP_FORMAT_R16F) return 2;
        if (format == ZP.ZP_FORMAT_RGBA16F || format == ZP.ZP_FORMAT_RG32F) return 8;
        if (format == ZP.ZP_FORMAT_RGBA32F) return 16;
        return 4;
    }

    static int MipSize(int format, int width, int height)
    {
        int blockBytes = BlockBytes(format);
        if (blockBytes == 0)
        {
            return width * height * PixelBytes(format);
        }
        int blocksX = (width + 3) / 4;
        int blocksY = (height + 3) / 4;
        if (blocksX < 1) blocksX = 1;
        if (blocksY < 1) blocksY = 1;
        return blocksX * blocksY * blockBytes;
    }

    static bool dxgiBgr = false;
    static bool dxgiOpaque = false;

    static int FormatFromDxgi(int dxgi)
    {
        dxgiBgr = false;
        dxgiOpaque = false;
        if (dxgi == 2) return ZP.ZP_FORMAT_RGBA32F;
        if (dxgi == 10) return ZP.ZP_FORMAT_RGBA16F;
        if (dxgi == 16) return ZP.ZP_FORMAT_RG32F;
        if (dxgi == 34) return ZP.ZP_FORMAT_RG16F;
        if (dxgi == 41) return ZP.ZP_FORMAT_R32F;
        if (dxgi == 54) return ZP.ZP_FORMAT_R16F;
        if (dxgi == 61) return ZP.ZP_FORMAT_R8;
        if (dxgi == 49) return ZP.ZP_FORMAT_RG8;
        if (dxgi == 24) return ZP.ZP_FORMAT_RGB10A2;
        if (dxgi == 26) return ZP.ZP_FORMAT_R11G11B10F;
        if (dxgi == 28) return ZP.ZP_FORMAT_RGBA8;
        if (dxgi == 29) return ZP.ZP_FORMAT_RGBA8_SRGB;
        if (dxgi == 87)
        {
            dxgiBgr = true;
            return ZP.ZP_FORMAT_RGBA8;
        }
        if (dxgi == 91)
        {
            dxgiBgr = true;
            return ZP.ZP_FORMAT_RGBA8_SRGB;
        }
        if (dxgi == 88)
        {
            dxgiBgr = true;
            dxgiOpaque = true;
            return ZP.ZP_FORMAT_RGBA8;
        }
        if (dxgi == 71) return ZP.ZP_FORMAT_BC1;
        if (dxgi == 72) return ZP.ZP_FORMAT_BC1_SRGB;
        if (dxgi == 74) return ZP.ZP_FORMAT_BC2;
        if (dxgi == 75) return ZP.ZP_FORMAT_BC2_SRGB;
        if (dxgi == 77) return ZP.ZP_FORMAT_BC3;
        if (dxgi == 78) return ZP.ZP_FORMAT_BC3_SRGB;
        if (dxgi == 80) return ZP.ZP_FORMAT_BC4;
        if (dxgi == 83) return ZP.ZP_FORMAT_BC5;
        if (dxgi == 95) return ZP.ZP_FORMAT_BC6H;
        if (dxgi == 98) return ZP.ZP_FORMAT_BC7;
        if (dxgi == 99) return ZP.ZP_FORMAT_BC7_SRGB;
        return 0;
    }

    static int MakeSrgb(int format)
    {
        if (format == ZP.ZP_FORMAT_RGBA8) return ZP.ZP_FORMAT_RGBA8_SRGB;
        if (format == ZP.ZP_FORMAT_BC1) return ZP.ZP_FORMAT_BC1_SRGB;
        if (format == ZP.ZP_FORMAT_BC2) return ZP.ZP_FORMAT_BC2_SRGB;
        if (format == ZP.ZP_FORMAT_BC3) return ZP.ZP_FORMAT_BC3_SRGB;
        if (format == ZP.ZP_FORMAT_BC7) return ZP.ZP_FORMAT_BC7_SRGB;
        return format;
    }

    public static int Load(string path)
    {
        return Load(path, false);
    }

    public static int Load(string path, bool forceSrgb)
    {
        return Load(path, forceSrgb, false);
    }

    public static int LoadWithMips(string path)
    {
        return Load(path, false, true);
    }

    static int Load(string path, bool forceSrgb, bool generateMips)
    {
        byte[] data = File.ReadAllBytes(path);
        if (data == null || data.Length < 128 || Read32(data, 0) != 0x20534444 || Read32(data, 4) != 124)
        {
            Console.WriteLine("Dds: " + path + " is not a DDS file");
            return 0;
        }

        int flags = Read32(data, 8);
        int height = Read32(data, 12);
        int width = Read32(data, 16);
        int mipCount = Read32(data, 28);
        int pixelFlags = Read32(data, 80);
        int fourCC = Read32(data, 84);
        int bitCount = Read32(data, 88);
        int redMask = Read32(data, 92);
        int greenMask = Read32(data, 96);
        int blueMask = Read32(data, 100);
        int alphaMask = Read32(data, 104);
        int caps2 = Read32(data, 112);
        if (mipCount < 1) mipCount = 1;
        if ((flags & 0x800000) != 0 || (caps2 & 0x200000) != 0)
        {
            Console.WriteLine("Dds: " + path + " is a volume, which this loader does not read");
            return 0;
        }

        int layers = 1;
        int arraySize = 1;
        int headerSize = 128;
        bool cube = false;
        bool dx10 = (pixelFlags & 4) != 0 && fourCC == 0x30315844;
        int dxgiFormat = 0;
        if (dx10)
        {
            if (data.Length < 148)
            {
                Console.WriteLine("Dds: " + path + " is cut short");
                return 0;
            }
            headerSize = 148;
            dxgiFormat = Read32(data, 128);
            int resourceDimension = Read32(data, 132);
            int miscFlag = Read32(data, 136);
            arraySize = Read32(data, 140);
            if (resourceDimension != 3)
            {
                Console.WriteLine("Dds: " + path + " is not a 2D texture, which is all this loader reads");
                return 0;
            }
            if (arraySize < 1)
            {
                arraySize = 1;
            }
            if ((miscFlag & 4) != 0)
            {
                cube = true;
                layers = arraySize * 6;
            }
            else
            {
                layers = arraySize;
            }
        }
        else if ((caps2 & 0x200) != 0)
        {
            if ((caps2 & 0xfe00) != 0xfe00)
            {
                Console.WriteLine("Dds: " + path + " is a cube map without all six faces");
                return 0;
            }
            layers = 6;
            cube = true;
        }

        int format = 0;
        bool bgr = false;
        bool opaque = false;
        if (dx10)
        {
            format = FormatFromDxgi(dxgiFormat);
            bgr = dxgiBgr;
            opaque = dxgiOpaque;
        }
        else if ((pixelFlags & 4) != 0)
        {
            if (fourCC == 0x31545844) format = ZP.ZP_FORMAT_BC1;
            else if (fourCC == 0x32545844 || fourCC == 0x33545844) format = ZP.ZP_FORMAT_BC2;
            else if (fourCC == 0x34545844 || fourCC == 0x35545844) format = ZP.ZP_FORMAT_BC3;
            else if (fourCC == 111) format = ZP.ZP_FORMAT_R16F;
            else if (fourCC == 112) format = ZP.ZP_FORMAT_RG16F;
            else if (fourCC == 113) format = ZP.ZP_FORMAT_RGBA16F;
            else if (fourCC == 114) format = ZP.ZP_FORMAT_R32F;
            else if (fourCC == 115) format = ZP.ZP_FORMAT_RG32F;
            else if (fourCC == 116) format = ZP.ZP_FORMAT_RGBA32F;
        }
        else if ((pixelFlags & 64) != 0 && bitCount == 32)
        {
            if (redMask == 0xff && greenMask == 0xff00 && blueMask == 0xff0000 && alphaMask == -16777216)
            {
                format = ZP.ZP_FORMAT_RGBA8;
            }
            else if (redMask == 0xff0000 && greenMask == 0xff00 && blueMask == 0xff && alphaMask == -16777216)
            {
                format = ZP.ZP_FORMAT_RGBA8;
                bgr = true;
            }
            else if (redMask == 0xff0000 && greenMask == 0xff00 && blueMask == 0xff && alphaMask == 0)
            {
                format = ZP.ZP_FORMAT_RGBA8;
                bgr = true;
                opaque = true;
            }
        }
        if (format == 0)
        {
            Console.WriteLine("Dds: " + path + " has a pixel format this loader does not read");
            return 0;
        }
        if (IsBlock(format) && !ZP.zp_caps_texture_bc())
        {
            Console.WriteLine("Dds: " + path + " is block compressed and this device does not support BC textures");
            return 0;
        }
        if (forceSrgb)
        {
            format = MakeSrgb(format);
        }

        bool buildChain = generateMips && mipCount == 1 && layers == 1 && !IsBlock(format);
        int type = ZP.ZP_TEXTURE_2D;
        int count = 1;
        if (cube && arraySize > 1)
        {
            Console.WriteLine("Dds: " + path + " is a cube map array, which this loader does not read");
            return 0;
        }
        if (cube)
        {
            type = ZP.ZP_TEXTURE_CUBE;
        }
        else if (layers > 1)
        {
            type = ZP.ZP_TEXTURE_2D_ARRAY;
            count = layers;
        }
        int texture = ZP.zp_texture_create(type, format, width, height, count, buildChain ? 0 : mipCount, 1, ZP.ZP_TEXTURE_SAMPLED);
        if (texture == 0)
        {
            return 0;
        }

        int at = headerSize;
        for (int layer = 0; layer < layers; layer++)
        {
            int w = width;
            int h = height;
            for (int mip = 0; mip < mipCount; mip++)
            {
                int size = MipSize(format, w, h);
                if (at + size > data.Length)
                {
                    Console.WriteLine("Dds: " + path + " is cut short");
                    ZP.zp_texture_destroy(texture);
                    return 0;
                }
                byte[] level = new byte[size];
                Array.Copy(data, at, level, 0, size);
                if (bgr)
                {
                    for (int i = 0; i < size; i += 4)
                    {
                        byte blue = level[i];
                        level[i] = level[i + 2];
                        level[i + 2] = blue;
                        if (opaque)
                        {
                            level[i + 3] = 255;
                        }
                    }
                }
                ZP.zp_texture_update(texture, mip, layer, level, size);
                at += size;
                w = w > 1 ? w / 2 : 1;
                h = h > 1 ? h / 2 : 1;
            }
        }
        if (buildChain)
        {
            ZP.zp_texture_generate_mipmaps(texture);
        }
        return texture;
    }
}
