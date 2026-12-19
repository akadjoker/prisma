// Ported from DDSTextureLoader.cpp (MIT, Microsoft): loads a .dds file into a prisma texture, with all its mip levels. It reads the DX9 style header: uncompressed
// 32-bit RGBA and BGRA/BGRX, the DXT1 to DXT5 block formats, D3DFMT_A32B32G32R32F, and cube maps with six faces.
// The DX10 header and volumes are refused. forceSrgb is DDS_LOADER_FORCE_SRGB.
// The stand-in for CreateDDSTextureFromFile of the DirectX SDK samples.

static class Dds
{
    static int Read32(byte[] data, int at)
    {
        return data[at] | (data[at + 1] << 8) | (data[at + 2] << 16) | (data[at + 3] << 24);
    }

    static bool IsBlock(int format)
    {
        return format == ZP.ZP_FORMAT_BC1 || format == ZP.ZP_FORMAT_BC1_SRGB || format == ZP.ZP_FORMAT_BC2 ||
               format == ZP.ZP_FORMAT_BC2_SRGB || format == ZP.ZP_FORMAT_BC3 || format == ZP.ZP_FORMAT_BC3_SRGB;
    }

    static int MipSize(int format, int width, int height)
    {
        if (format == ZP.ZP_FORMAT_RGBA8 || format == ZP.ZP_FORMAT_RGBA8_SRGB)
        {
            return width * height * 4;
        }
        if (format == ZP.ZP_FORMAT_RGBA32F)
        {
            return width * height * 16;
        }
        int blockBytes = format == ZP.ZP_FORMAT_BC1 || format == ZP.ZP_FORMAT_BC1_SRGB ? 8 : 16;
        int blocksX = (width + 3) / 4;
        int blocksY = (height + 3) / 4;
        if (blocksX < 1) blocksX = 1;
        if (blocksY < 1) blocksY = 1;
        return blocksX * blocksY * blockBytes;
    }

    static int MakeSrgb(int format)
    {
        if (format == ZP.ZP_FORMAT_RGBA8) return ZP.ZP_FORMAT_RGBA8_SRGB;
        if (format == ZP.ZP_FORMAT_BC1) return ZP.ZP_FORMAT_BC1_SRGB;
        if (format == ZP.ZP_FORMAT_BC2) return ZP.ZP_FORMAT_BC2_SRGB;
        if (format == ZP.ZP_FORMAT_BC3) return ZP.ZP_FORMAT_BC3_SRGB;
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
        bool cube = false;
        if ((caps2 & 0x200) != 0)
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
        if ((pixelFlags & 4) != 0)
        {
            if (fourCC == 0x31545844) format = ZP.ZP_FORMAT_BC1;
            else if (fourCC == 0x32545844 || fourCC == 0x33545844) format = ZP.ZP_FORMAT_BC2;
            else if (fourCC == 0x34545844 || fourCC == 0x35545844) format = ZP.ZP_FORMAT_BC3;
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
            Console.WriteLine("Dds: " + path + " is block compressed (BC1 to BC3) and this device does not support BC textures");
            return 0;
        }
        if (format == ZP.ZP_FORMAT_RGBA32F && !ZP.zp_caps_float_linear_filtering())
        {
            Console.WriteLine("Dds: " + path + " is 32-bit float and this device cannot filter 32-bit float textures");
            return 0;
        }
        if (forceSrgb)
        {
            format = MakeSrgb(format);
        }

        bool buildChain = generateMips && mipCount == 1 && layers == 1 && !IsBlock(format);
        int texture = ZP.zp_texture_create(cube ? ZP.ZP_TEXTURE_CUBE : ZP.ZP_TEXTURE_2D, format, width, height, 1, buildChain ? 0 : mipCount, 1, ZP.ZP_TEXTURE_SAMPLED);
        if (texture == 0)
        {
            return 0;
        }

        int at = 128;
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
