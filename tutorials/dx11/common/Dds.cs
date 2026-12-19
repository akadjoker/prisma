// Loads a .dds file into a prisma texture, with all its mip levels. It reads the DX9 style header: uncompressed
// 32-bit RGBA and the DXT1 to DXT5 block formats. The DX10 header, cube maps and volumes are refused.
// The stand-in for CreateDDSTextureFromFile of the DirectX SDK samples (DDSTextureLoader.cpp).

static class Dds
{
    static int Read32(byte[] data, int at)
    {
        return data[at] | (data[at + 1] << 8) | (data[at + 2] << 16) | (data[at + 3] << 24);
    }

    static int MipSize(int format, int width, int height)
    {
        if (format == ZP.ZP_FORMAT_RGBA8)
        {
            return width * height * 4;
        }
        int blockBytes = format == ZP.ZP_FORMAT_BC1 ? 8 : 16;
        int blocksX = (width + 3) / 4;
        int blocksY = (height + 3) / 4;
        if (blocksX < 1) blocksX = 1;
        if (blocksY < 1) blocksY = 1;
        return blocksX * blocksY * blockBytes;
    }

    public static int Load(string path)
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
        int caps2 = Read32(data, 112);
        if (mipCount < 1) mipCount = 1;
        if ((flags & 0x800000) != 0 || (caps2 & 0x200) != 0 || (caps2 & 0x200000) != 0)
        {
            Console.WriteLine("Dds: " + path + " is a cube map or a volume, which this loader does not read");
            return 0;
        }

        int format = 0;
        if ((pixelFlags & 4) != 0)
        {
            if (fourCC == 0x31545844) format = ZP.ZP_FORMAT_BC1;
            else if (fourCC == 0x32545844 || fourCC == 0x33545844) format = ZP.ZP_FORMAT_BC2;
            else if (fourCC == 0x34545844 || fourCC == 0x35545844) format = ZP.ZP_FORMAT_BC3;
        }
        else if ((pixelFlags & 64) != 0 && bitCount == 32 && Read32(data, 92) == 0xff && Read32(data, 96) == 0xff00 && Read32(data, 100) == 0xff0000 && Read32(data, 104) == -16777216)
        {
            format = ZP.ZP_FORMAT_RGBA8;
        }
        if (format == 0)
        {
            Console.WriteLine("Dds: " + path + " has a pixel format this loader does not read");
            return 0;
        }

        int texture = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, format, width, height, 1, mipCount, 1, ZP.ZP_TEXTURE_SAMPLED);
        if (texture == 0)
        {
            return 0;
        }

        int at = 128;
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
            for (int i = 0; i < size; i++)
            {
                level[i] = data[at + i];
            }
            ZP.zp_texture_update(texture, mip, 0, level, size);
            at += size;
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
        return texture;
    }
}
