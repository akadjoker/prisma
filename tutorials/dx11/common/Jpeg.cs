// Ported from stb_image.h v2.23 (public domain, Sean Barrett): the baseline JPEG decoder, as RGBA8.
// Where the original uses a pointer, this uses an array and an offset. Progressive and four-component files are refused.

class JpegHuffman
{
    public int[] fast = new int[512];
    public int[] code = new int[256];
    public int[] values = new int[256];
    public int[] size = new int[257];
    public long[] maxcode = new long[18];
    public int[] delta = new int[17];
}

class JpegComponent
{
    public int id;
    public int h;
    public int v;
    public int tq;
    public int hd;
    public int ha;
    public int dc_pred;
    public int x;
    public int y;
    public int w2;
    public int h2;
    public byte[] data;
    public byte[] linebuf;
}

class JpegImage
{
    public int Width;
    public int Height;
    public byte[] Rgba;
}

class JpegDecoder
{
    const int FAST_BITS = 9;
    const int MARKER_NONE = 255;

    byte[] file;
    int fileAt;
    int img_x;
    int img_y;
    int img_n;

    JpegHuffman[] huff_dc = new JpegHuffman[4];
    JpegHuffman[] huff_ac = new JpegHuffman[4];
    int[][] dequant = new int [4][];
    int[][] fast_ac = new int [4][];

    int img_h_max;
    int img_v_max;
    int img_mcu_x;
    int img_mcu_y;
    int img_mcu_w;
    int img_mcu_h;
    JpegComponent[] img_comp = new JpegComponent[4];

    uint code_buffer;
    int code_bits;
    int marker;
    int nomore;

    int progressive;
    int spec_start;
    int spec_end;
    int jfif;
    int app14_color_transform;
    int rgb;

    int scan_n;
    int[] order = new int[4];
    int restart_interval;
    int todo;

    string error = "";

    int[] bmask = new int[] { 0, 1, 3, 7, 15, 31, 63, 127, 255, 511, 1023, 2047, 4095, 8191, 16383, 32767, 65535 };
    int[] jbias = new int[] { 0, -1, -3, -7, -15, -31, -63, -127, -255, -511, -1023, -2047, -4095, -8191, -16383, -32767 };
    int[] dezigzag = new int[] {
        0, 1, 8, 16, 9, 2, 3, 10,
        17, 24, 32, 25, 18, 11, 4, 5,
        12, 19, 26, 33, 40, 48, 41, 34,
        27, 20, 13, 6, 7, 14, 21, 28,
        35, 42, 49, 56, 57, 50, 43, 36,
        29, 22, 15, 23, 30, 37, 44, 51,
        58, 59, 52, 45, 38, 31, 39, 46,
        53, 60, 61, 54, 47, 55, 62, 63,
        63, 63, 63, 63, 63, 63, 63, 63,
        63, 63, 63, 63, 63, 63, 63
    };

    int[] idctValues = new int[64];
    int[] idctOut = new int[8];
    int[] block = new int[64];

    public string Error
    {
        get {
            return error;
        }
    }

    public JpegDecoder()
    {
        for (int i = 0; i < 4; i++)
        {
            huff_dc[i] = new JpegHuffman();
            huff_ac[i] = new JpegHuffman();
            dequant[i] = new int[64];
            fast_ac[i] = new int[1 << FAST_BITS];
            img_comp[i] = new JpegComponent();
        }
    }

    bool Fail(string reason)
    {
        error = reason;
        return false;
    }

    int Get8()
    {
        if (fileAt < file.Length)
        {
            return file[fileAt++];
        }
        return 0;
    }

    int Get16be()
    {
        int z = Get8();
        return (z << 8) + Get8();
    }

    bool AtEof()
    {
        return fileAt >= file.Length;
    }

    void Skip(int n)
    {
        fileAt += n;
    }

    bool BuildHuffman(JpegHuffman h, int[] count)
    {
        int i;
        int j;
        int k = 0;
        int code;
        for (i = 0; i < 16; ++i)
        {
            for (j = 0; j < count[i]; ++j)
            {
                h.size[k++] = i + 1;
            }
        }
        h.size[k] = 0;

        code = 0;
        k = 0;
        for (j = 1; j <= 16; ++j)
        {
            h.delta[j] = k - code;
            if (h.size[k] == j)
            {
                while (h.size[k] == j)
                {
                    h.code[k++] = code++;
                }
                if (code - 1 >= (1 << j))
                {
                    return Fail("bad code lengths");
                }
            }
            h.maxcode[j] = (long)code << (16 - j);
            code <<= 1;
        }
        h.maxcode[j] = 0xffffffffL;

        for (i = 0; i < (1 << FAST_BITS); i++)
        {
            h.fast[i] = 255;
        }
        for (i = 0; i < k; ++i)
        {
            int s = h.size[i];
            if (s <= FAST_BITS)
            {
                int c = h.code[i] << (FAST_BITS - s);
                int m = 1 << (FAST_BITS - s);
                for (j = 0; j < m; ++j)
                {
                    h.fast[c + j] = i;
                }
            }
        }
        return true;
    }

    void BuildFastAc(int[] fastAc, JpegHuffman h)
    {
        for (int i = 0; i < (1 << FAST_BITS); ++i)
        {
            int fast = h.fast[i];
            fastAc[i] = 0;
            if (fast < 255)
            {
                int rs = h.values[fast];
                int run = (rs >> 4) & 15;
                int magbits = rs & 15;
                int len = h.size[fast];

                if (magbits != 0 && len + magbits <= FAST_BITS)
                {
                    int k = ((i << len) & ((1 << FAST_BITS) - 1)) >> (FAST_BITS - magbits);
                    int m = 1 << (magbits - 1);
                    if (k < m)
                    {
                        k += (-1 << magbits) + 1;
                    }
                    if (k >= -128 && k <= 127)
                    {
                        fastAc[i] = (k * 256) + (run * 16) + (len + magbits);
                    }
                }
            }
        }
    }

    void GrowBufferUnsafe()
    {
        do
        {
            uint b = nomore != 0 ? 0u : (uint)Get8();
            if (b == 0xff)
            {
                int c = Get8();
                while (c == 0xff)
                {
                    c = Get8();
                }
                if (c != 0)
                {
                    marker = c;
                    nomore = 1;
                    return;
                }
            }
            code_buffer |= b << (24 - code_bits);
            code_bits += 8;
        } while (code_bits <= 24);
    }

    int HuffDecode(JpegHuffman h)
    {
        long temp;
        int c;
        int k;

        if (code_bits < 16)
        {
            GrowBufferUnsafe();
        }

        c = (int)((code_buffer >> (32 - FAST_BITS)) & 511u);
        k = h.fast[c];
        if (k < 255)
        {
            int s = h.size[k];
            if (s > code_bits)
            {
                return -1;
            }
            code_buffer <<= s;
            code_bits -= s;
            return h.values[k];
        }

        temp = (long)(code_buffer >> 16);
        for (k = FAST_BITS + 1;; ++k)
        {
            if (temp < h.maxcode[k])
            {
                break;
            }
        }
        if (k == 17)
        {
            code_bits -= 16;
            return -1;
        }

        if (k > code_bits)
        {
            return -1;
        }

        c = (int)((code_buffer >> (32 - k)) & (uint)bmask[k]) + h.delta[k];

        code_bits -= k;
        code_buffer <<= k;
        return h.values[c];
    }

    int ExtendReceive(int n)
    {
        uint k;
        int sgn;
        if (code_bits < n)
        {
            GrowBufferUnsafe();
        }

        sgn = (code_buffer >> 31) != 0 ? -1 : 0;
        k = (code_buffer << n) | (code_buffer >> (32 - n));
        code_buffer = k & (0xffffffffu ^ (uint)bmask[n]);
        k &= (uint)bmask[n];
        code_bits -= n;
        return (int)k + (jbias[n] & ~sgn);
    }

    static int ToShort(int v)
    {
        return ((v & 0xffff) ^ 0x8000) - 0x8000;
    }

    bool DecodeBlock(int[] data, JpegHuffman hdc, JpegHuffman hac, int[] fac, int b, int[] dq)
    {
        int diff;
        int dc;
        int k;
        int t;

        if (code_bits < 16)
        {
            GrowBufferUnsafe();
        }
        t = HuffDecode(hdc);
        if (t < 0)
        {
            return Fail("bad huffman code");
        }

        for (int i = 0; i < 64; i++)
        {
            data[i] = 0;
        }

        diff = t != 0 ? ExtendReceive(t) : 0;
        dc = img_comp[b].dc_pred + diff;
        img_comp[b].dc_pred = dc;
        data[0] = ToShort(dc * dq[0]);

        k = 1;
        do
        {
            int zig;
            int c;
            int r;
            int s;
            if (code_bits < 16)
            {
                GrowBufferUnsafe();
            }
            c = (int)((code_buffer >> (32 - FAST_BITS)) & 511u);
            r = fac[c];
            if (r != 0)
            {
                k += (r >> 4) & 15;
                s = r & 15;
                code_buffer <<= s;
                code_bits -= s;
                zig = dezigzag[k++];
                data[zig] = ToShort((r >> 8) * dq[zig]);
            }
            else
            {
                int rs = HuffDecode(hac);
                if (rs < 0)
                {
                    return Fail("bad huffman code");
                }
                s = rs & 15;
                r = rs >> 4;
                if (s == 0)
                {
                    if (rs != 0xf0)
                    {
                        break;
                    }
                    k += 16;
                }
                else
                {
                    k += r;
                    zig = dezigzag[k++];
                    data[zig] = ToShort(ExtendReceive(s) * dq[zig]);
                }
            }
        } while (k < 64);
        return true;
    }

    static byte Clamp(int x)
    {
        if (x < 0) return 0;
        if (x > 255) return 255;
        return (byte)x;
    }

    void Idct1D(int s0, int s1, int s2, int s3, int s4, int s5, int s6, int s7)
    {
        int t0;
        int t1;
        int t2;
        int t3;
        int p1;
        int p2;
        int p3;
        int p4;
        int p5;
        int x0;
        int x1;
        int x2;
        int x3;
        p2 = s2;
        p3 = s6;
        p1 = (p2 + p3) * 2217;
        t2 = p1 + p3 * -7567;
        t3 = p1 + p2 * 3135;
        p2 = s0;
        p3 = s4;
        t0 = (p2 + p3) * 4096;
        t1 = (p2 - p3) * 4096;
        x0 = t0 + t3;
        x3 = t0 - t3;
        x1 = t1 + t2;
        x2 = t1 - t2;
        t0 = s7;
        t1 = s5;
        t2 = s3;
        t3 = s1;
        p3 = t0 + t2;
        p4 = t1 + t3;
        p1 = t0 + t3;
        p2 = t1 + t2;
        p5 = (p3 + p4) * 4816;
        t0 = t0 * 1223;
        t1 = t1 * 8410;
        t2 = t2 * 12586;
        t3 = t3 * 6149;
        p1 = p5 + p1 * -3685;
        p2 = p5 + p2 * -10497;
        p3 = p3 * -8034;
        p4 = p4 * -1597;
        t3 += p1 + p4;
        t2 += p2 + p3;
        t1 += p2 + p4;
        t0 += p1 + p3;
        idctOut[0] = x0;
        idctOut[1] = x1;
        idctOut[2] = x2;
        idctOut[3] = x3;
        idctOut[4] = t0;
        idctOut[5] = t1;
        idctOut[6] = t2;
        idctOut[7] = t3;
    }

    void IdctBlock(byte[] output, int outAt, int outStride, int[] data)
    {
        int[] val = idctValues;
        for (int i = 0; i < 8; ++i)
        {
            if (data[8 + i] == 0 && data[16 + i] == 0 && data[24 + i] == 0 && data[32 + i] == 0 && data[40 + i] == 0 && data[48 + i] == 0 && data[56 + i] == 0)
            {
                int dcterm = data[i] * 4;
                val[i] = val[8 + i] = val[16 + i] = val[24 + i] = val[32 + i] = val[40 + i] = val[48 + i] = val[56 + i] = dcterm;
            }
            else
            {
                Idct1D(data[i], data[8 + i], data[16 + i], data[24 + i], data[32 + i], data[40 + i], data[48 + i], data[56 + i]);
                int x0 = idctOut[0] + 512;
                int x1 = idctOut[1] + 512;
                int x2 = idctOut[2] + 512;
                int x3 = idctOut[3] + 512;
                int t0 = idctOut[4];
                int t1 = idctOut[5];
                int t2 = idctOut[6];
                int t3 = idctOut[7];
                val[i] = (x0 + t3) >> 10;
                val[56 + i] = (x0 - t3) >> 10;
                val[8 + i] = (x1 + t2) >> 10;
                val[48 + i] = (x1 - t2) >> 10;
                val[16 + i] = (x2 + t1) >> 10;
                val[40 + i] = (x2 - t1) >> 10;
                val[24 + i] = (x3 + t0) >> 10;
                val[32 + i] = (x3 - t0) >> 10;
            }
        }

        for (int i = 0; i < 8; ++i)
        {
            int v = i * 8;
            int o = outAt + i * outStride;
            Idct1D(val[v], val[v + 1], val[v + 2], val[v + 3], val[v + 4], val[v + 5], val[v + 6], val[v + 7]);
            int x0 = idctOut[0] + 65536 + (128 << 17);
            int x1 = idctOut[1] + 65536 + (128 << 17);
            int x2 = idctOut[2] + 65536 + (128 << 17);
            int x3 = idctOut[3] + 65536 + (128 << 17);
            int t0 = idctOut[4];
            int t1 = idctOut[5];
            int t2 = idctOut[6];
            int t3 = idctOut[7];
            output[o + 0] = Clamp((x0 + t3) >> 17);
            output[o + 7] = Clamp((x0 - t3) >> 17);
            output[o + 1] = Clamp((x1 + t2) >> 17);
            output[o + 6] = Clamp((x1 - t2) >> 17);
            output[o + 2] = Clamp((x2 + t1) >> 17);
            output[o + 5] = Clamp((x2 - t1) >> 17);
            output[o + 3] = Clamp((x3 + t0) >> 17);
            output[o + 4] = Clamp((x3 - t0) >> 17);
        }
    }

    int GetMarker()
    {
        int x;
        if (marker != MARKER_NONE)
        {
            x = marker;
            marker = MARKER_NONE;
            return x;
        }
        x = Get8();
        if (x != 0xff)
        {
            return MARKER_NONE;
        }
        while (x == 0xff)
        {
            x = Get8();
        }
        return x;
    }

    static bool IsRestart(int x)
    {
        return x >= 0xd0 && x <= 0xd7;
    }

    void JpegReset()
    {
        code_bits = 0;
        code_buffer = 0;
        nomore = 0;
        img_comp[0].dc_pred = img_comp[1].dc_pred = img_comp[2].dc_pred = img_comp[3].dc_pred = 0;
        marker = MARKER_NONE;
        todo = restart_interval != 0 ? restart_interval : 0x7fffffff;
    }

    bool ParseEntropyCodedData()
    {
        JpegReset();
        if (progressive == 0)
        {
            if (scan_n == 1)
            {
                int n = order[0];
                int w = (img_comp[n].x + 7) >> 3;
                int h = (img_comp[n].y + 7) >> 3;
                for (int j = 0; j < h; ++j)
                {
                    for (int i = 0; i < w; ++i)
                    {
                        int ha = img_comp[n].ha;
                        if (!DecodeBlock(block, huff_dc[img_comp[n].hd], huff_ac[ha], fast_ac[ha], n, dequant[img_comp[n].tq]))
                        {
                            return false;
                        }
                        IdctBlock(img_comp[n].data, img_comp[n].w2 * j * 8 + i * 8, img_comp[n].w2, block);
                        if (--todo <= 0)
                        {
                            if (code_bits < 24)
                            {
                                GrowBufferUnsafe();
                            }
                            if (!IsRestart(marker))
                            {
                                return true;
                            }
                            JpegReset();
                        }
                    }
                }
                return true;
            }
            else
            {
                for (int j = 0; j < img_mcu_y; ++j)
                {
                    for (int i = 0; i < img_mcu_x; ++i)
                    {
                        for (int k = 0; k < scan_n; ++k)
                        {
                            int n = order[k];
                            for (int y = 0; y < img_comp[n].v; ++y)
                            {
                                for (int x = 0; x < img_comp[n].h; ++x)
                                {
                                    int x2 = (i * img_comp[n].h + x) * 8;
                                    int y2 = (j * img_comp[n].v + y) * 8;
                                    int ha = img_comp[n].ha;
                                    if (!DecodeBlock(block, huff_dc[img_comp[n].hd], huff_ac[ha], fast_ac[ha], n, dequant[img_comp[n].tq]))
                                    {
                                        return false;
                                    }
                                    IdctBlock(img_comp[n].data, img_comp[n].w2 * y2 + x2, img_comp[n].w2, block);
                                }
                            }
                        }
                        if (--todo <= 0)
                        {
                            if (code_bits < 24)
                            {
                                GrowBufferUnsafe();
                            }
                            if (!IsRestart(marker))
                            {
                                return true;
                            }
                            JpegReset();
                        }
                    }
                }
                return true;
            }
        }
        return Fail("progressive JPEG is not supported");
    }

    bool ProcessMarker(int m)
    {
        int L;
        if (m == MARKER_NONE)
        {
            return Fail("expected marker");
        }

        if (m == 0xDD)
        {
            if (Get16be() != 4)
            {
                return Fail("bad DRI len");
            }
            restart_interval = Get16be();
            return true;
        }

        if (m == 0xDB)
        {
            L = Get16be() - 2;
            while (L > 0)
            {
                int q = Get8();
                int p = q >> 4;
                bool sixteen = p != 0;
                int t = q & 15;
                if (p != 0 && p != 1)
                {
                    return Fail("bad DQT type");
                }
                if (t > 3)
                {
                    return Fail("bad DQT table");
                }

                for (int i = 0; i < 64; ++i)
                {
                    dequant[t][dezigzag[i]] = sixteen ? Get16be() : Get8();
                }
                L -= sixteen ? 129 : 65;
            }
            return L == 0;
        }

        if (m == 0xC4)
        {
            L = Get16be() - 2;
            while (L > 0)
            {
                int[] sizes = new int[16];
                int n = 0;
                int q = Get8();
                int tc = q >> 4;
                int th = q & 15;
                if (tc > 1 || th > 3)
                {
                    return Fail("bad DHT header");
                }
                for (int i = 0; i < 16; ++i)
                {
                    sizes[i] = Get8();
                    n += sizes[i];
                }
                L -= 17;
                JpegHuffman h = tc == 0 ? huff_dc[th] : huff_ac[th];
                if (!BuildHuffman(h, sizes))
                {
                    return false;
                }
                for (int i = 0; i < n; ++i)
                {
                    h.values[i] = Get8();
                }
                if (tc != 0)
                {
                    BuildFastAc(fast_ac[th], huff_ac[th]);
                }
                L -= n;
            }
            return L == 0;
        }

        if ((m >= 0xE0 && m <= 0xEF) || m == 0xFE)
        {
            L = Get16be();
            if (L < 2)
            {
                return Fail(m == 0xFE ? "bad COM len" : "bad APP len");
            }
            L -= 2;

            if (m == 0xE0 && L >= 5)
            {
                int[] tag = new int[] { 'J', 'F', 'I', 'F', 0 };
                bool ok = true;
                for (int i = 0; i < 5; ++i)
                {
                    if (Get8() != tag[i])
                    {
                        ok = false;
                    }
                }
                L -= 5;
                if (ok)
                {
                    jfif = 1;
                }
            }
            else if (m == 0xEE && L >= 12)
            {
                int[] tag = new int[] { 'A', 'd', 'o', 'b', 'e', 0 };
                bool ok = true;
                for (int i = 0; i < 6; ++i)
                {
                    if (Get8() != tag[i])
                    {
                        ok = false;
                    }
                }
                L -= 6;
                if (ok)
                {
                    Get8();
                    Get16be();
                    Get16be();
                    app14_color_transform = Get8();
                    L -= 6;
                }
            }

            Skip(L);
            return true;
        }

        return Fail("unknown marker");
    }

    bool ProcessScanHeader()
    {
        int Ls = Get16be();
        scan_n = Get8();
        if (scan_n < 1 || scan_n > 4 || scan_n > img_n)
        {
            return Fail("bad SOS component count");
        }
        if (Ls != 6 + 2 * scan_n)
        {
            return Fail("bad SOS len");
        }
        for (int i = 0; i < scan_n; ++i)
        {
            int id = Get8();
            int which;
            int q = Get8();
            for (which = 0; which < img_n; ++which)
            {
                if (img_comp[which].id == id)
                {
                    break;
                }
            }
            if (which == img_n)
            {
                return false;
            }
            img_comp[which].hd = q >> 4;
            if (img_comp[which].hd > 3)
            {
                return Fail("bad DC huff");
            }
            img_comp[which].ha = q & 15;
            if (img_comp[which].ha > 3)
            {
                return Fail("bad AC huff");
            }
            order[i] = which;
        }

        spec_start = Get8();
        spec_end = Get8();
        int aa = Get8();
        int succ_high = aa >> 4;
        int succ_low = aa & 15;
        if (spec_start != 0)
        {
            return Fail("bad SOS");
        }
        if (succ_high != 0 || succ_low != 0)
        {
            return Fail("bad SOS");
        }
        spec_end = 63;
        return true;
    }

    bool ProcessFrameHeader()
    {
        int Lf;
        int p;
        int i;
        int q;
        int h_max = 1;
        int v_max = 1;
        int c;
        Lf = Get16be();
        if (Lf < 11)
        {
            return Fail("bad SOF len");
        }
        p = Get8();
        if (p != 8)
        {
            return Fail("only 8-bit JPEG is supported");
        }
        img_y = Get16be();
        if (img_y == 0)
        {
            return Fail("no header height");
        }
        img_x = Get16be();
        if (img_x == 0)
        {
            return Fail("0 width");
        }
        c = Get8();
        if (c != 3 && c != 1)
        {
            return Fail("bad component count");
        }
        img_n = c;
        for (i = 0; i < c; ++i)
        {
            img_comp[i].data = null;
            img_comp[i].linebuf = null;
        }

        if (Lf != 8 + 3 * img_n)
        {
            return Fail("bad SOF len");
        }

        rgb = 0;
        int[] rgbTag = new int[] { 'R', 'G', 'B' };
        for (i = 0; i < img_n; ++i)
        {
            img_comp[i].id = Get8();
            if (img_n == 3 && img_comp[i].id == rgbTag[i])
            {
                ++rgb;
            }
            q = Get8();
            img_comp[i].h = q >> 4;
            if (img_comp[i].h == 0 || img_comp[i].h > 4)
            {
                return Fail("bad H");
            }
            img_comp[i].v = q & 15;
            if (img_comp[i].v == 0 || img_comp[i].v > 4)
            {
                return Fail("bad V");
            }
            img_comp[i].tq = Get8();
            if (img_comp[i].tq > 3)
            {
                return Fail("bad TQ");
            }
        }

        for (i = 0; i < img_n; ++i)
        {
            if (img_comp[i].h > h_max) h_max = img_comp[i].h;
            if (img_comp[i].v > v_max) v_max = img_comp[i].v;
        }

        img_h_max = h_max;
        img_v_max = v_max;
        img_mcu_w = h_max * 8;
        img_mcu_h = v_max * 8;
        img_mcu_x = (img_x + img_mcu_w - 1) / img_mcu_w;
        img_mcu_y = (img_y + img_mcu_h - 1) / img_mcu_h;

        for (i = 0; i < img_n; ++i)
        {
            img_comp[i].x = (img_x * img_comp[i].h + h_max - 1) / h_max;
            img_comp[i].y = (img_y * img_comp[i].v + v_max - 1) / v_max;
            img_comp[i].w2 = img_mcu_x * img_comp[i].h * 8;
            img_comp[i].h2 = img_mcu_y * img_comp[i].v * 8;
            img_comp[i].data = new byte[img_comp[i].w2 * img_comp[i].h2];
        }

        return true;
    }

    bool DecodeJpegHeader()
    {
        int m;
        jfif = 0;
        app14_color_transform = -1;
        marker = MARKER_NONE;
        m = GetMarker();
        if (m != 0xd8)
        {
            return Fail("no SOI");
        }
        m = GetMarker();
        while (!(m == 0xc0 || m == 0xc1 || m == 0xc2))
        {
            if (!ProcessMarker(m))
            {
                return false;
            }
            m = GetMarker();
            while (m == MARKER_NONE)
            {
                if (AtEof())
                {
                    return Fail("no SOF");
                }
                m = GetMarker();
            }
        }
        progressive = m == 0xc2 ? 1 : 0;
        if (!ProcessFrameHeader())
        {
            return false;
        }
        return true;
    }

    bool DecodeJpegImage()
    {
        int m;
        restart_interval = 0;
        if (!DecodeJpegHeader())
        {
            return false;
        }
        m = GetMarker();
        while (m != 0xd9)
        {
            if (m == 0xda)
            {
                if (!ProcessScanHeader())
                {
                    return false;
                }
                if (!ParseEntropyCodedData())
                {
                    return false;
                }
                if (marker == MARKER_NONE)
                {
                    while (!AtEof())
                    {
                        int x = Get8();
                        if (x == 255)
                        {
                            marker = Get8();
                            break;
                        }
                    }
                }
            }
            else if (m == 0xdc)
            {
                int Ld = Get16be();
                int NL = Get16be();
                if (Ld != 4)
                {
                    return Fail("bad DNL len");
                }
                if (NL != img_y)
                {
                    return Fail("bad DNL height");
                }
            }
            else
            {
                if (!ProcessMarker(m))
                {
                    return false;
                }
            }
            m = GetMarker();
        }
        return true;
    }

    static int Div4(int x)
    {
        return (x >> 2) & 255;
    }

    static int Div16(int x)
    {
        return (x >> 4) & 255;
    }

    static void ResampleRow1(byte[] output, byte[] inNear, int nearAt, int w)
    {
        for (int i = 0; i < w; ++i)
        {
            output[i] = inNear[nearAt + i];
        }
    }

    static void ResampleRowV2(byte[] output, byte[] inNear, int nearAt, byte[] inFar, int farAt, int w)
    {
        for (int i = 0; i < w; ++i)
        {
            output[i] = (byte)Div4(3 * inNear[nearAt + i] + inFar[farAt + i] + 2);
        }
    }

    static void ResampleRowH2(byte[] output, byte[] input, int at, int w)
    {
        int i;
        if (w == 1)
        {
            output[0] = output[1] = input[at];
            return;
        }

        output[0] = input[at];
        output[1] = (byte)Div4(input[at] * 3 + input[at + 1] + 2);
        for (i = 1; i < w - 1; ++i)
        {
            int n = 3 * input[at + i] + 2;
            output[i * 2 + 0] = (byte)Div4(n + input[at + i - 1]);
            output[i * 2 + 1] = (byte)Div4(n + input[at + i + 1]);
        }
        output[i * 2 + 0] = (byte)Div4(input[at + w - 2] * 3 + input[at + w - 1] + 2);
        output[i * 2 + 1] = input[at + w - 1];
    }

    static void ResampleRowHv2(byte[] output, byte[] inNear, int nearAt, byte[] inFar, int farAt, int w)
    {
        int i;
        int t0;
        int t1;
        if (w == 1)
        {
            output[0] = output[1] = (byte)Div4(3 * inNear[nearAt] + inFar[farAt] + 2);
            return;
        }

        t1 = 3 * inNear[nearAt] + inFar[farAt];
        output[0] = (byte)Div4(t1 + 2);
        for (i = 1; i < w; ++i)
        {
            t0 = t1;
            t1 = 3 * inNear[nearAt + i] + inFar[farAt + i];
            output[i * 2 - 1] = (byte)Div16(3 * t0 + t1 + 8);
            output[i * 2] = (byte)Div16(3 * t1 + t0 + 8);
        }
        output[w * 2 - 1] = (byte)Div4(t1 + 2);
    }

    static void ResampleRowGeneric(byte[] output, byte[] inNear, int nearAt, int w, int hs)
    {
        for (int i = 0; i < w; ++i)
        {
            for (int j = 0; j < hs; ++j)
            {
                output[i * hs + j] = inNear[nearAt + i];
            }
        }
    }

    static void YCbCrToRgbRow(byte[] output, int outAt, byte[] y, byte[] pcb, byte[] pcr, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            int y_fixed = (y[i] << 20) + (1 << 19);
            int r;
            int g;
            int b;
            int cr = pcr[i] - 128;
            int cb = pcb[i] - 128;
            r = y_fixed + cr * 1470208;
            g = y_fixed + (cr * -748800) + ((cb * -360960) & -65536);
            b = y_fixed + cb * 1858048;
            r >>= 20;
            g >>= 20;
            b >>= 20;
            if (r < 0) r = 0;
            else if (r > 255) r = 255;
            if (g < 0) g = 0;
            else if (g > 255) g = 255;
            if (b < 0) b = 0;
            else if (b > 255) b = 255;
            output[outAt + 0] = (byte)r;
            output[outAt + 1] = (byte)g;
            output[outAt + 2] = (byte)b;
            output[outAt + 3] = 255;
            outAt += 4;
        }
    }

    public JpegImage Decode(byte[] bytes)
    {
        file = bytes;
        fileAt = 0;
        error = "";
        marker = MARKER_NONE;
        for (int i = 0; i < 4; i++)
        {
            img_comp[i].dc_pred = 0;
        }
        if (!DecodeJpegImage())
        {
            return null;
        }

        int n = 4;
        bool is_rgb = img_n == 3 && (rgb == 3 || (app14_color_transform == 0 && jfif == 0));
        int decode_n = img_n;

        int[] hs = new int[4];
        int[] vs = new int[4];
        int[] ystep = new int[4];
        int[] w_lores = new int[4];
        int[] ypos = new int[4];
        int[] line0 = new int[4];
        int[] line1 = new int[4];
        for (int k = 0; k < decode_n; ++k)
        {
            img_comp[k].linebuf = new byte[img_x + 3];
            hs[k] = img_h_max / img_comp[k].h;
            vs[k] = img_v_max / img_comp[k].v;
            ystep[k] = vs[k] >> 1;
            w_lores[k] = (img_x + hs[k] - 1) / hs[k];
            ypos[k] = 0;
            line0[k] = 0;
            line1[k] = 0;
        }

        JpegImage image = new JpegImage();
        image.Width = img_x;
        image.Height = img_y;
        image.Rgba = new byte[n * img_x * img_y];

        for (int j = 0; j < img_y; ++j)
        {
            int outAt = n * img_x * j;
            for (int k = 0; k < decode_n; ++k)
            {
                bool y_bot = ystep[k] >= (vs[k] >> 1);
                byte[] data = img_comp[k].data;
                int nearAt = y_bot ? line1[k] : line0[k];
                int farAt = y_bot ? line0[k] : line1[k];
                if (hs[k] == 1 && vs[k] == 1) ResampleRow1(img_comp[k].linebuf, data, nearAt, w_lores[k]);
                else if (hs[k] == 1 && vs[k] == 2) ResampleRowV2(img_comp[k].linebuf, data, nearAt, data, farAt, w_lores[k]);
                else if (hs[k] == 2 && vs[k] == 1) ResampleRowH2(img_comp[k].linebuf, data, nearAt, w_lores[k]);
                else if (hs[k] == 2 && vs[k] == 2) ResampleRowHv2(img_comp[k].linebuf, data, nearAt, data, farAt, w_lores[k]);
                else ResampleRowGeneric(img_comp[k].linebuf, data, nearAt, w_lores[k], hs[k]);
                if (++ystep[k] >= vs[k])
                {
                    ystep[k] = 0;
                    line0[k] = line1[k];
                    if (++ypos[k] < img_comp[k].y)
                    {
                        line1[k] += img_comp[k].w2;
                    }
                }
            }
            byte[] cy = img_comp[0].linebuf;
            if (img_n == 3)
            {
                if (is_rgb)
                {
                    for (int i = 0; i < img_x; ++i)
                    {
                        image.Rgba[outAt] = cy[i];
                        image.Rgba[outAt + 1] = img_comp[1].linebuf[i];
                        image.Rgba[outAt + 2] = img_comp[2].linebuf[i];
                        image.Rgba[outAt + 3] = 255;
                        outAt += n;
                    }
                }
                else
                {
                    YCbCrToRgbRow(image.Rgba, outAt, cy, img_comp[1].linebuf, img_comp[2].linebuf, img_x);
                }
            }
            else
            {
                for (int i = 0; i < img_x; ++i)
                {
                    image.Rgba[outAt] = image.Rgba[outAt + 1] = image.Rgba[outAt + 2] = cy[i];
                    image.Rgba[outAt + 3] = 255;
                    outAt += n;
                }
            }
        }
        return image;
    }
}

static class Jpeg
{
    public static JpegImage Load(string path)
    {
        byte[] data = File.ReadAllBytes(path);
        if (data == null || data.Length < 4)
        {
            Console.WriteLine("Jpeg: cannot read " + path);
            return null;
        }
        JpegDecoder decoder = new JpegDecoder();
        JpegImage image = decoder.Decode(data);
        if (image == null)
        {
            Console.WriteLine("Jpeg: " + path + ": " + decoder.Error);
        }
        return image;
    }

    public static int LoadTexture(string path, bool forceSrgb)
    {
        JpegImage image = Load(path);
        if (image == null)
        {
            return 0;
        }
        int format = forceSrgb ? ZP.ZP_FORMAT_RGBA8_SRGB : ZP.ZP_FORMAT_RGBA8;
        int texture = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, format, image.Width, image.Height, 1, 0, 1, ZP.ZP_TEXTURE_SAMPLED);
        if (texture == 0)
        {
            return 0;
        }
        ZP.zp_texture_update(texture, 0, 0, image.Rgba, image.Rgba.Length);
        ZP.zp_texture_generate_mipmaps(texture);
        return texture;
    }
}
