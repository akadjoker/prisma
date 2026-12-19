// Ported from DirectX SDK Samples HDRToneMappingCS11.cpp and skybox11.cpp (MIT, Microsoft): HDR post-processing with compute shaders or pixel shaders.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/SdkMesh.cs --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs
//      --lib tutorials/dx11/common/SrgbTarget.cs --lib tutorials/dx11/common/XnaCollision.cs --lib tutorials/dx11/common/Jpeg.cs
//      tutorials/dx11/hdr/HDRToneMappingCS11/HDRToneMappingCS11.cs <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]
//      [tech cs|ps] [post 0|1] [bloom 0|1] [blur 0|1]

static class HDRToneMappingCS11
{
    const int NUM_TONEMAP_TEXTURES = 5;
    const int NUM_BLOOM_TEXTURES = 2;
    const int ToneMappingTexSize = 81;
    const int PM_COMPUTE_SHADER = 0;
    const int PM_PIXEL_SHADER = 1;

    static ModelViewerCamera g_Camera = new ModelViewerCamera();
    static int g_ePostProcessMode = PM_COMPUTE_SHADER;
    static bool g_bBloom = false;
    static bool g_bFullScrBlur = false;
    static bool g_bPostProcessON = true;
    static ComboBox g_ComboBoxTech = new ComboBox(2, 0, Keys.KEY_T);
    static CheckBox g_CheckBloom = new CheckBox(false);
    static CheckBox g_CheckScrBlur = new CheckBox(false);
    static CheckBox g_CheckPostProcess = new CheckBox(true);

    static int width = 0;
    static int height = 0;
    static bool failed = false;
    static bool report = false;

    static int cubeTexture = 0;
    static int samplerPoint = 0;
    static int samplerLinear = 0;
    static int samplerSky = 0;

    static int texRender = 0;
    static int texBlurred = 0;
    static int[] texToneMap = new int[NUM_TONEMAP_TEXTURES];
    static int texBrightPass = 0;
    static int[] texBloom = new int[NUM_BLOOM_TEXTURES];
    static int texBlack = 0;

    static int bufferReduction0 = 0;
    static int bufferReduction1 = 0;
    static int bufferBlur0 = 0;
    static int bufferBlur1 = 0;
    static int[] bufBloom = new int[NUM_BLOOM_TEXTURES];
    static int bufferReadout = 0;

    static int vbQuad = 0;
    static int vbSky = 0;

    static int cbSky = 0;
    static int cbReduce1D = 0;
    static int[] cbReduceSingle = new int[8];
    static int cbBright = 0;
    static int cbVertBloom = 0;
    static int cbFilterFull = 0;
    static int cbDumpBloom = 0;
    static int cbDumpFull = 0;
    static int cbFinal = 0;
    static int cbBloomHSmall = 0;
    static int cbBloomVSmall = 0;
    static int cbBloomHFull = 0;
    static int cbBloomVFull = 0;
    static int[][] reduceParams = new int [8][];
    static int reduceIterations = 0;

    static int vsSky = 0;
    static int fsSky = 0;
    static int vsQuad = 0;
    static int csReduceTo1D = 0;
    static int csReduceToSingle = 0;
    static int csBrightPass = 0;
    static int csVertFilter = 0;
    static int csHorizFilter = 0;
    static int csReadout = 0;
    static int fsFinalCS = 0;
    static int fsDump = 0;
    static int fsDownScale2x2 = 0;
    static int fsDownScale3x3 = 0;
    static int fsOldFinal = 0;
    static int fsBrightPass = 0;
    static int fsBloom = 0;

    static int plSkyTexture = 0;
    static int plSkyWindow = 0;
    static int plFinalCS = 0;
    static int plOldFinal = 0;
    static int plDumpBloom = 0;
    static int plDumpFull = 0;
    static int plDownScale2x2 = 0;
    static int plDownScale3x3 = 0;
    static int plBrightPass = 0;
    static int plBloomSmall = 0;
    static int plBloomFull = 0;
    static int cpReduceTo1D = 0;
    static int cpReduceToSingle = 0;
    static int cpBrightPass = 0;
    static int cpVertFilter = 0;
    static int cpHorizFilter = 0;
    static int cpReadout = 0;

    static int qSky = 0;
    static int qLum = 0;
    static int qBlur = 0;
    static int qBloom = 0;
    static int qDump = 0;
    static int qFinal = 0;
    static double[] times = new double[6];
    static int[] timeSamples = new int[6];

    static string Error()
    {
        byte[] text = new byte[1024];
        int n = ZP.zp_error(text, text.Length);
        string s = "";
        for (int i = 0; i < n && i < text.Length; i++)
        {
            s += (char)text[i];
        }
        return s;
    }

    static int Bits(float v)
    {
        return BitConverter.SingleToInt32Bits(v);
    }

    static int Ceil(float v)
    {
        return (int)MathF.Ceiling(v);
    }

    static int UniformBuffer(int bytes)
    {
        return ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, bytes);
    }

    static int StorageBuffer(int bytes)
    {
        return ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, bytes);
    }

    static int RenderTexture(int format, int w, int h)
    {
        return ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, format, w, h, 1, 1, 1, ZP.ZP_TEXTURE_RENDER_TARGET | ZP.ZP_TEXTURE_SAMPLED);
    }

    static float GaussianDistribution(float x, float y, float rho)
    {
        float g = 1.0f / MathF.Sqrt(2.0f * DxMath.XM_PI * rho * rho);
        g *= MathF.Exp(-(x * x + y * y) / (2 * rho * rho));

        return g;
    }

    static void GetSampleOffsets_Bloom_D3D11(int dwD3DTexSize, float[] afTexCoordOffset, float[] avColorWeight, float fDeviation, float fMultiplier)
    {
        int i = 0;
        float tu = 1.0f / (float)dwD3DTexSize;

        float weight = 1.0f * GaussianDistribution(0, 0, fDeviation);
        avColorWeight[7 * 4] = weight;
        avColorWeight[7 * 4 + 1] = weight;
        avColorWeight[7 * 4 + 2] = weight;
        avColorWeight[7 * 4 + 3] = 1.0f;

        afTexCoordOffset[7] = 0.0f;

        for (i = 1; i < 8; i++)
        {
            weight = fMultiplier * GaussianDistribution((float)i, 0, fDeviation);
            afTexCoordOffset[7 - i] = -i * tu;
            avColorWeight[(7 - i) * 4] = weight;
            avColorWeight[(7 - i) * 4 + 1] = weight;
            avColorWeight[(7 - i) * 4 + 2] = weight;
            avColorWeight[(7 - i) * 4 + 3] = 1.0f;
        }

        for (i = 8; i < 15; i++)
        {
            for (int c = 0; c < 4; c++)
            {
                avColorWeight[i * 4 + c] = avColorWeight[(14 - i) * 4 + c];
            }
            afTexCoordOffset[i] = -afTexCoordOffset[14 - i];
        }
    }

    static void GetSampleWeights_D3D11(float[] avColorWeight, float fDeviation, float fMultiplier)
    {
        float weight = 1.0f * GaussianDistribution(0, 0, fDeviation);
        avColorWeight[7 * 4] = weight;
        avColorWeight[7 * 4 + 1] = weight;
        avColorWeight[7 * 4 + 2] = weight;
        avColorWeight[7 * 4 + 3] = 1.0f;

        for (int i = 1; i < 8; i++)
        {
            weight = fMultiplier * GaussianDistribution((float)i, 0, fDeviation);
            avColorWeight[(7 - i) * 4] = weight;
            avColorWeight[(7 - i) * 4 + 1] = weight;
            avColorWeight[(7 - i) * 4 + 2] = weight;
            avColorWeight[(7 - i) * 4 + 3] = 1.0f;
        }

        for (int i = 8; i < 15; i++)
        {
            for (int c = 0; c < 4; c++)
            {
                avColorWeight[i * 4 + c] = avColorWeight[(14 - i) * 4 + c];
            }
        }
    }

    static void WriteBloomConstants(int buffer, int texSize, bool horizontal)
    {
        float[] afSampleOffsets = new float[15];
        float[] avSampleWeights = new float[60];
        GetSampleOffsets_Bloom_D3D11(texSize, afSampleOffsets, avSampleWeights, 3.0f, 1.25f);
        int[] cb = new int[120];
        for (int i = 0; i < 15; i++)
        {
            cb[i * 4] = Bits(horizontal ? afSampleOffsets[i] : 0.0f);
            cb[i * 4 + 1] = Bits(horizontal ? 0.0f : afSampleOffsets[i]);
            cb[i * 4 + 2] = 0;
            cb[i * 4 + 3] = 0;
        }
        for (int i = 0; i < 60; i++)
        {
            cb[60 + i] = Bits(avSampleWeights[i]);
        }
        ZP.zp_buffer_update_i32(buffer, 0, cb, 120);
    }

    static void WriteFilterConstants(int buffer, int outputwidth, int outputheight, float finverse, bool bright, int inputw, int inputh)
    {
        float[] avSampleWeights = new float[60];
        GetSampleWeights_D3D11(avSampleWeights, 3.0f, 1.25f);
        int[] cb = new int[64];
        for (int i = 0; i < 60; i++)
        {
            cb[i] = Bits(avSampleWeights[i]);
        }
        if (bright)
        {
            cb[60] = outputwidth;
            cb[61] = Bits(finverse);
        }
        else
        {
            cb[60] = outputwidth;
            cb[61] = outputheight;
        }
        cb[62] = inputw;
        cb[63] = inputh;
        ZP.zp_buffer_update_i32(buffer, 0, cb, 64);
    }

    static int MakeQuadPipeline(int fs, int format, string name)
    {
        ZP.zp_pipeline_begin(vsQuad, fs);
        ZP.zp_pipeline_vertex_buffer(0, 24, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT4, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT2, 16, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLE_STRIP);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_NONE, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_ALWAYS);
        if (format == 0)
        {
            ZP.zp_pipeline_targets_window();
        }
        else
        {
            ZP.zp_pipeline_target_color(0, format);
        }
        return ZP.zp_pipeline_make(name);
    }

    static int MakeSkyPipeline(bool window)
    {
        ZP.zp_pipeline_begin(vsSky, fsSky);
        ZP.zp_pipeline_vertex_buffer(0, 16, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT4, 0, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLE_STRIP);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_NONE, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_ALWAYS);
        if (window)
        {
            ZP.zp_pipeline_targets_window();
        }
        else
        {
            ZP.zp_pipeline_target_color(0, ZP.ZP_FORMAT_RGBA32F);
        }
        return ZP.zp_pipeline_make("Skybox");
    }

    static int MakeComputePipeline(int shader, string name)
    {
        ZP.zp_compute_pipeline_begin(shader);
        return ZP.zp_compute_pipeline_make(name);
    }

    static int Shader(string dir, string name)
    {
        int shader = ZP.zp_shader_load(dir + "/shaders/" + name + ".zps");
        if (shader == 0)
        {
            failed = true;
        }
        return shader;
    }

    static bool OnD3D11CreateDevice(string dir)
    {
        cubeTexture = Dds.Load(dir + "/../../media/Light Probes/uffizi_cross.dds");
        if (cubeTexture == 0)
        {
            return false;
        }

        vsSky = Shader(dir, "skybox11.vert");
        fsSky = Shader(dir, "skybox11.frag");
        vsQuad = Shader(dir, "QuadVS.vert");
        csReduceTo1D = Shader(dir, "ReduceTo1DCS.comp");
        csReduceToSingle = Shader(dir, "ReduceToSingleCS.comp");
        csBrightPass = Shader(dir, "BrightPassAndHorizFilterCS.comp");
        csVertFilter = Shader(dir, "CSVerticalFilter.comp");
        csHorizFilter = Shader(dir, "CSHorizFilter.comp");
        csReadout = Shader(dir, "LuminanceReadout.comp");
        fsFinalCS = Shader(dir, "PSFinalPass.frag");
        fsDump = Shader(dir, "DumpToTexture.frag");
        fsDownScale2x2 = Shader(dir, "DownScale2x2_Lum.frag");
        fsDownScale3x3 = Shader(dir, "DownScale3x3.frag");
        fsOldFinal = Shader(dir, "FinalPass.frag");
        fsBrightPass = Shader(dir, "DownScale3x3_BrightPass.frag");
        fsBloom = Shader(dir, "Bloom.frag");
        if (failed)
        {
            return false;
        }

        cpReduceTo1D = MakeComputePipeline(csReduceTo1D, "ReduceTo1D");
        cpReduceToSingle = MakeComputePipeline(csReduceToSingle, "ReduceToSingle");
        cpBrightPass = MakeComputePipeline(csBrightPass, "BrightPassAndHorizFilter");
        cpVertFilter = MakeComputePipeline(csVertFilter, "VerticalFilter");
        cpHorizFilter = MakeComputePipeline(csHorizFilter, "HorizFilter");
        cpReadout = MakeComputePipeline(csReadout, "Readout");

        plSkyTexture = MakeSkyPipeline(false);
        plSkyWindow = MakeSkyPipeline(true);
        plFinalCS = MakeQuadPipeline(fsFinalCS, 0, "FinalPass CS");
        plOldFinal = MakeQuadPipeline(fsOldFinal, 0, "FinalPass PS");
        plDumpBloom = MakeQuadPipeline(fsDump, ZP.ZP_FORMAT_RGBA8, "Dump bloom");
        plDumpFull = MakeQuadPipeline(fsDump, ZP.ZP_FORMAT_RGBA32F, "Dump full");
        plDownScale2x2 = MakeQuadPipeline(fsDownScale2x2, ZP.ZP_FORMAT_R32F, "DownScale2x2");
        plDownScale3x3 = MakeQuadPipeline(fsDownScale3x3, ZP.ZP_FORMAT_R32F, "DownScale3x3");
        plBrightPass = MakeQuadPipeline(fsBrightPass, ZP.ZP_FORMAT_RGBA8, "BrightPass");
        plBloomSmall = MakeQuadPipeline(fsBloom, ZP.ZP_FORMAT_RGBA8, "Bloom small");
        plBloomFull = MakeQuadPipeline(fsBloom, ZP.ZP_FORMAT_RGBA32F, "Bloom full");

        samplerLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, 1.0f, -1);
        samplerPoint = ZP.zp_sampler_create(ZP.ZP_FILTER_NEAREST, ZP.ZP_FILTER_NEAREST, ZP.ZP_MIP_NEAREST, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, 1.0f, -1);
        samplerSky = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, 1.0f, -1);

        cbSky = UniformBuffer(64);
        cbReduce1D = UniformBuffer(16);
        for (int i = 0; i < 8; i++)
        {
            cbReduceSingle[i] = UniformBuffer(16);
        }
        cbBright = UniformBuffer(256);
        cbVertBloom = UniformBuffer(256);
        cbFilterFull = UniformBuffer(256);
        cbDumpBloom = UniformBuffer(16);
        cbDumpFull = UniformBuffer(16);
        cbFinal = UniformBuffer(16);
        cbBloomHSmall = UniformBuffer(480);
        cbBloomVSmall = UniformBuffer(480);
        cbBloomHFull = UniformBuffer(480);
        cbBloomVFull = UniformBuffer(480);

        vbQuad = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, 4 * 24);
        float[] svQuad = new float[] {
            -1.0f, 1.0f, 0.5f, 1.0f, 0.0f, 1.0f,
            1.0f, 1.0f, 0.5f, 1.0f, 1.0f, 1.0f,
            -1.0f, -1.0f, 0.5f, 1.0f, 0.0f, 0.0f,
            1.0f, -1.0f, 0.5f, 1.0f, 1.0f, 0.0f
        };
        ZP.zp_buffer_update_f32(vbQuad, 0, svQuad, 24);

        float[] eye = DxMath.XMVectorSet(0.0f, -10.5f, -3.0f, 0.0f);
        float[] at = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
        g_Camera.SetViewParams(eye, at);

        if (ZP.zp_caps_timer_queries())
        {
            qSky = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            qLum = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            qBlur = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            qBloom = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            qDump = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            qFinal = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
        }

        texBlack = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_RGBA8, 1, 1, 1, 1, 1, ZP.ZP_TEXTURE_SAMPLED);
        ZP.zp_texture_update(texBlack, 0, 0, new byte[] { 0, 0, 0, 0 }, 4);

        return !failed && cubeTexture != 0 && texBlack != 0 && cbSky != 0 && vbQuad != 0;
    }

    static bool OnD3D11ResizedSwapChain()
    {
        float aspect = (float)width / (float)height;
        g_Camera.SetProjParams(DxMath.XM_PI / 4, aspect, 0.1f, 5000.0f);
        g_Camera.SetWindow(width, height);

        float fHighW = -1.0f - (1.0f / (float)width);
        float fHighH = -1.0f - (1.0f / (float)height);
        float fLowW = 1.0f + (1.0f / (float)width);
        float fLowH = 1.0f + (1.0f / (float)height);
        vbSky = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, 4 * 16);
        float[] sky = new float[] {
            fLowW, fLowH, 1.0f, 1.0f,
            fLowW, fHighH, 1.0f, 1.0f,
            fHighW, fLowH, 1.0f, 1.0f,
            fHighW, fHighH, 1.0f, 1.0f
        };
        ZP.zp_buffer_update_f32(vbSky, 0, sky, 16);

        texRender = RenderTexture(ZP.ZP_FORMAT_RGBA32F, width, height);
        texBlurred = RenderTexture(ZP.ZP_FORMAT_RGBA32F, width, height);

        bufferBlur0 = StorageBuffer(16 * width * height);
        bufferBlur1 = StorageBuffer(16 * width * height);

        int reductionBytes = (int)(MathF.Ceiling(width / 8.0f) * MathF.Ceiling(height / 8.0f)) * 4;
        bufferReduction0 = StorageBuffer(reductionBytes);
        bufferReduction1 = StorageBuffer(reductionBytes);
        bufferReadout = StorageBuffer(4);

        int nSampleLen = 1;
        for (int i = 0; i < NUM_TONEMAP_TEXTURES; i++)
        {
            texToneMap[i] = RenderTexture(ZP.ZP_FORMAT_R32F, nSampleLen, nSampleLen);
            nSampleLen *= 3;
        }

        for (int i = 0; i < NUM_BLOOM_TEXTURES; i++)
        {
            texBloom[i] = RenderTexture(ZP.ZP_FORMAT_RGBA8, width / 8, height / 8);
            bufBloom[i] = StorageBuffer(width / 8 * height / 8 * 16);
        }
        texBrightPass = RenderTexture(ZP.ZP_FORMAT_RGBA8, width / 8, height / 8);

        int dimx = Ceil(ToneMappingTexSize / 8.0f);
        int dimy = dimx;
        int[] cb = new int[4];
        cb[0] = dimx;
        cb[1] = dimy;
        cb[2] = width;
        cb[3] = height;
        ZP.zp_buffer_update_i32(cbReduce1D, 0, cb, 4);

        int dim = dimx * dimy;
        int nNumToReduce = dim;
        dim = Ceil(dim / 128.0f);
        reduceIterations = 0;
        if (nNumToReduce > 1)
        {
            for (;;)
            {
                reduceParams[reduceIterations] = new int[] { nNumToReduce, dim, 0, 0 };
                ZP.zp_buffer_update_i32(cbReduceSingle[reduceIterations], 0, reduceParams[reduceIterations], 4);
                reduceIterations++;
                nNumToReduce = dim;
                dim = Ceil(dim / 128.0f);
                if (nNumToReduce == 1)
                    break;
            }
        }

        WriteFilterConstants(cbBright, width / 8, 0, 1.0f / (ToneMappingTexSize * ToneMappingTexSize), true, width, height);
        WriteFilterConstants(cbVertBloom, width / 8, height / 8, 0.0f, false, width / 8, height / 8);
        WriteFilterConstants(cbFilterFull, width, height, 0.0f, false, width, height);
        ZP.zp_buffer_update_i32(cbDumpBloom, 0, new int[] { width / 8, height / 8, 0, 0 }, 4);
        ZP.zp_buffer_update_i32(cbDumpFull, 0, new int[] { width, height, 0, 0 }, 4);
        ZP.zp_buffer_update_i32(cbFinal, 0, new int[] { Bits(1.0f / (ToneMappingTexSize * ToneMappingTexSize)), 0, 0, 0 }, 4);
        WriteBloomConstants(cbBloomHSmall, width / 8, true);
        WriteBloomConstants(cbBloomVSmall, height / 8, false);
        WriteBloomConstants(cbBloomHFull, width, true);
        WriteBloomConstants(cbBloomVFull, height, false);

        return texRender != 0 && texBlurred != 0 && bufferBlur0 != 0 && bufferBlur1 != 0 && bufferReduction0 != 0 && bufferReduction1 != 0 && texBrightPass != 0;
    }

    static void OnD3D11DestroyDevice()
    {
        int[] buffers = new int[] { bufferReduction0, bufferReduction1, bufferBlur0, bufferBlur1, bufBloom[0], bufBloom[1], bufferReadout, vbQuad, vbSky, cbSky, cbReduce1D, cbBright, cbVertBloom, cbFilterFull, cbDumpBloom, cbDumpFull, cbFinal, cbBloomHSmall, cbBloomVSmall, cbBloomHFull, cbBloomVFull };
        for (int i = 0; i < buffers.Length; i++)
        {
            if (buffers[i] != 0) ZP.zp_buffer_destroy(buffers[i]);
        }
        for (int i = 0; i < 8; i++)
        {
            if (cbReduceSingle[i] != 0) ZP.zp_buffer_destroy(cbReduceSingle[i]);
        }
        int[] textures = new int[] { cubeTexture, texRender, texBlurred, texBrightPass, texBloom[0], texBloom[1], texBlack };
        for (int i = 0; i < textures.Length; i++)
        {
            if (textures[i] != 0) ZP.zp_texture_destroy(textures[i]);
        }
        for (int i = 0; i < NUM_TONEMAP_TEXTURES; i++)
        {
            if (texToneMap[i] != 0) ZP.zp_texture_destroy(texToneMap[i]);
        }
        int[] pipelines = new int[] { plSkyTexture, plSkyWindow, plFinalCS, plOldFinal, plDumpBloom, plDumpFull, plDownScale2x2, plDownScale3x3, plBrightPass, plBloomSmall, plBloomFull, cpReduceTo1D, cpReduceToSingle, cpBrightPass, cpVertFilter, cpHorizFilter, cpReadout };
        for (int i = 0; i < pipelines.Length; i++)
        {
            if (pipelines[i] != 0) ZP.zp_pipeline_destroy(pipelines[i]);
        }
        int[] shaders = new int[] { vsSky, fsSky, vsQuad, csReduceTo1D, csReduceToSingle, csBrightPass, csVertFilter, csHorizFilter, csReadout, fsFinalCS, fsDump, fsDownScale2x2, fsDownScale3x3, fsOldFinal, fsBrightPass, fsBloom };
        for (int i = 0; i < shaders.Length; i++)
        {
            if (shaders[i] != 0) ZP.zp_shader_destroy(shaders[i]);
        }
        int[] samplers = new int[] { samplerPoint, samplerLinear, samplerSky };
        for (int i = 0; i < samplers.Length; i++)
        {
            if (samplers[i] != 0) ZP.zp_sampler_destroy(samplers[i]);
        }
        int[] queries = new int[] { qSky, qLum, qBlur, qBloom, qDump, qFinal };
        for (int i = 0; i < queries.Length; i++)
        {
            if (queries[i] != 0) ZP.zp_query_destroy(queries[i]);
        }
    }

    static void BeginQuery(int query)
    {
        if (query != 0) ZP.zp_query_begin(query);
    }

    static void EndQuery(int query)
    {
        if (query != 0) ZP.zp_query_end(query);
    }

    static void BeginTexturePass(int texture, int w, int h, bool clear)
    {
        ZP.zp_pass_begin();
        ZP.zp_pass_color(0, texture, 0, 0, clear ? ZP.ZP_LOAD_CLEAR : ZP.ZP_LOAD_DONT_CARE, ZP.ZP_STORE_STORE, 0.3f, 0.3f, 0.3f, 1.0f);
        ZP.zp_pass_open();
        ZP.zp_viewport(0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f);
    }

    static void DrawQuad(int pipeline)
    {
        ZP.zp_bind_pipeline(pipeline);
        ZP.zp_bind_vertex_buffer(0, vbQuad, 0);
        ZP.zp_draw(4, 0, 1, 0);
    }

    static void RenderSkybox(int pipeline)
    {
        ZP.zp_bind_pipeline(pipeline);
        ZP.zp_bind_vertex_buffer(0, vbSky, 0);
        ZP.zp_bind_uniform_buffer(0, cbSky, 0, 64);
        ZP.zp_bind_texture(0, cubeTexture, samplerSky);
        ZP.zp_draw(4, 0, 1, 0);
    }

    static void SwapReduction()
    {
        int buffer = bufferReduction0;
        bufferReduction0 = bufferReduction1;
        bufferReduction1 = buffer;
    }

    static void MeasureLuminanceCS11()
    {
        ZP.zp_compute_begin();

        ZP.zp_bind_pipeline(cpReduceTo1D);
        ZP.zp_bind_uniform_buffer(0, cbReduce1D, 0, 16);
        ZP.zp_bind_texture(0, texRender, samplerPoint);
        ZP.zp_bind_storage_buffer(1, bufferReduction0, 0, (int)(MathF.Ceiling(width / 8.0f) * MathF.Ceiling(height / 8.0f)) * 4);
        ZP.zp_dispatch(Ceil(ToneMappingTexSize / 8.0f), Ceil(ToneMappingTexSize / 8.0f), 1);

        int reductionBytes = (int)(MathF.Ceiling(width / 8.0f) * MathF.Ceiling(height / 8.0f)) * 4;
        if (reduceIterations > 0)
        {
            for (int iteration = 0; iteration < reduceIterations; iteration++)
            {
                ZP.zp_bind_pipeline(cpReduceToSingle);
                ZP.zp_bind_uniform_buffer(0, cbReduceSingle[iteration], 0, 16);
                ZP.zp_bind_storage_buffer(0, bufferReduction0, 0, reductionBytes);
                ZP.zp_bind_storage_buffer(1, bufferReduction1, 0, reductionBytes);
                ZP.zp_dispatch(reduceParams[iteration][1], 1, 1);

                if (iteration == reduceIterations - 1)
                    break;
                SwapReduction();
            }
        }
        else
        {
            SwapReduction();
        }

        ZP.zp_compute_end();
    }

    static void FullScrBlurCS11()
    {
        int bytes = 16 * width * height;
        ZP.zp_compute_begin();
        ZP.zp_bind_pipeline(cpHorizFilter);
        ZP.zp_bind_uniform_buffer(0, cbFilterFull, 0, 256);
        ZP.zp_bind_texture(1, texRender, samplerPoint);
        ZP.zp_bind_storage_buffer(2, bufferBlur0, 0, bytes);
        ZP.zp_dispatch(Ceil((float)width / (128 - 7 * 2)), height, 1);

        ZP.zp_bind_pipeline(cpVertFilter);
        ZP.zp_bind_uniform_buffer(0, cbFilterFull, 0, 256);
        ZP.zp_bind_storage_buffer(0, bufferBlur0, 0, bytes);
        ZP.zp_bind_storage_buffer(2, bufferBlur1, 0, bytes);
        ZP.zp_dispatch(width, Ceil((float)height / (128 - 7 * 2)), 1);
        ZP.zp_compute_end();
    }

    static void BloomCS11()
    {
        int bytes = width / 8 * height / 8 * 16;
        int reductionBytes = (int)(MathF.Ceiling(width / 8.0f) * MathF.Ceiling(height / 8.0f)) * 4;
        ZP.zp_compute_begin();
        ZP.zp_bind_pipeline(cpBrightPass);
        ZP.zp_bind_uniform_buffer(0, cbBright, 0, 256);
        ZP.zp_bind_texture(0, texRender, samplerPoint);
        ZP.zp_bind_storage_buffer(1, bufferReduction1, 0, reductionBytes);
        ZP.zp_bind_storage_buffer(2, bufBloom[1], 0, bytes);
        ZP.zp_dispatch(Ceil((float)(width / 8) / (128 - 7 * 2)), height / 8, 1);

        ZP.zp_bind_pipeline(cpVertFilter);
        ZP.zp_bind_uniform_buffer(0, cbVertBloom, 0, 256);
        ZP.zp_bind_storage_buffer(0, bufBloom[1], 0, bytes);
        ZP.zp_bind_storage_buffer(2, bufBloom[0], 0, bytes);
        ZP.zp_dispatch(width / 8, Ceil((float)(height / 8) / (128 - 7 * 2)), 1);
        ZP.zp_compute_end();
    }

    static void DumpToTexture(int pipeline, int target, int w, int h, int source, int sourceBytes, int constants)
    {
        BeginTexturePass(target, w, h, false);
        ZP.zp_bind_uniform_buffer(0, constants, 0, 16);
        ZP.zp_bind_storage_buffer(0, source, 0, sourceBytes);
        DrawQuad(pipeline);
        ZP.zp_pass_close();
    }

    static void MeasureLuminancePS11()
    {
        BeginTexturePass(texToneMap[NUM_TONEMAP_TEXTURES - 1], ToneMappingTexSize, ToneMappingTexSize, false);
        ZP.zp_bind_texture(0, texRender, samplerPoint);
        DrawQuad(plDownScale2x2);
        ZP.zp_pass_close();

        for (int i = NUM_TONEMAP_TEXTURES - 1; i > 0; i--)
        {
            int size = 1;
            for (int k = 0; k < i; k++)
            {
                size *= 3;
            }
            BeginTexturePass(texToneMap[i - 1], size / 3, size / 3, false);
            ZP.zp_bind_texture(0, texToneMap[i], samplerPoint);
            DrawQuad(plDownScale3x3);
            ZP.zp_pass_close();
        }
    }

    static void BlurPS11(int pipeline, int w, int h, int fromTexture, int auxTexture, int toTexture, int constantsH, int constantsV)
    {
        BeginTexturePass(auxTexture, w, h, false);
        ZP.zp_bind_uniform_buffer(0, constantsH, 0, 480);
        ZP.zp_bind_texture(0, fromTexture, samplerPoint);
        DrawQuad(pipeline);
        ZP.zp_pass_close();

        BeginTexturePass(toTexture, w, h, false);
        ZP.zp_bind_uniform_buffer(0, constantsV, 0, 480);
        ZP.zp_bind_texture(0, auxTexture, samplerPoint);
        DrawQuad(pipeline);
        ZP.zp_pass_close();
    }

    static void RenderFrame()
    {
        float[] mWorld = g_Camera.GetWorldMatrix();
        float[] mView = g_Camera.GetViewMatrix();
        float[] mProj = g_Camera.GetProjMatrix();
        float[] mWorldViewProjection = DxMath.XMMatrixMultiply(DxMath.XMMatrixMultiply(mWorld, mView), mProj);
        float[] inverse = DxMath.XMMatrixTranspose(DxMath.XMMatrixInverse(mWorldViewProjection));
        int[] cb = new int[16];
        for (int i = 0; i < 16; i++)
        {
            cb[i] = Bits(inverse[i]);
        }
        ZP.zp_buffer_update_i32(cbSky, 0, cb, 16);

        int bloomBytes = width / 8 * height / 8 * 16;
        int reductionBytes = (int)(MathF.Ceiling(width / 8.0f) * MathF.Ceiling(height / 8.0f)) * 4;

        if (!g_bPostProcessON)
        {
            ZP.zp_pass_window(0.3f, 0.3f, 0.3f, 1.0f, 1.0f);
            ZP.zp_pass_open();
            RenderSkybox(plSkyWindow);
            ZP.zp_pass_close();
            return;
        }

        BeginQuery(qSky);
        BeginTexturePass(texRender, width, height, true);
        RenderSkybox(plSkyTexture);
        ZP.zp_pass_close();
        EndQuery(qSky);

        if (g_ePostProcessMode == PM_COMPUTE_SHADER)
        {
            BeginQuery(qLum);
            MeasureLuminanceCS11();
            EndQuery(qLum);

            BeginQuery(qBlur);
            if (g_bFullScrBlur)
                FullScrBlurCS11();
            EndQuery(qBlur);

            BeginQuery(qBloom);
            if (g_bBloom)
            {
                BloomCS11();
            }
            EndQuery(qBloom);

            BeginQuery(qDump);
            DumpToTexture(plDumpBloom, texBloom[0], width / 8, height / 8, bufBloom[0], bloomBytes, cbDumpBloom);

            if (g_bFullScrBlur)
                DumpToTexture(plDumpFull, texRender, width, height, bufferBlur1, 16 * width * height, cbDumpFull);
            EndQuery(qDump);
        }
        else
        {
            BeginQuery(qLum);
            MeasureLuminancePS11();
            EndQuery(qLum);

            BeginQuery(qBloom);
            if (g_bBloom)
            {
                BeginTexturePass(texBrightPass, width / 8, height / 8, false);
                ZP.zp_bind_texture(0, texRender, samplerPoint);
                ZP.zp_bind_texture(1, texToneMap[0], samplerPoint);
                DrawQuad(plBrightPass);
                ZP.zp_pass_close();

                BlurPS11(plBloomSmall, width / 8, height / 8, texBrightPass, texBloom[1], texBloom[0], cbBloomHSmall, cbBloomVSmall);
            }
            EndQuery(qBloom);

            BeginQuery(qBlur);
            if (g_bFullScrBlur)
                BlurPS11(plBloomFull, width, height, texRender, texBlurred, texRender, cbBloomHFull, cbBloomVFull);
            EndQuery(qBlur);

            if (report)
            {
                ZP.zp_compute_begin();
                ZP.zp_bind_pipeline(cpReadout);
                ZP.zp_bind_texture(0, texToneMap[0], samplerPoint);
                ZP.zp_bind_storage_buffer(1, bufferReadout, 0, 4);
                ZP.zp_dispatch(1, 1, 1);
                ZP.zp_compute_end();
            }
        }

        BeginQuery(qFinal);
        ZP.zp_pass_window(0.3f, 0.3f, 0.3f, 1.0f, 1.0f);
        ZP.zp_pass_open();
        if (g_ePostProcessMode == PM_COMPUTE_SHADER)
        {
            ZP.zp_bind_texture(0, texRender, samplerPoint);
            ZP.zp_bind_storage_buffer(1, bufferReduction1, 0, reductionBytes);
            ZP.zp_bind_texture(2, g_bBloom ? texBloom[0] : texBlack, samplerLinear);
            ZP.zp_bind_uniform_buffer(0, cbFinal, 0, 16);
            DrawQuad(plFinalCS);
        }
        else
        {
            ZP.zp_bind_texture(0, texRender, samplerPoint);
            ZP.zp_bind_texture(1, texToneMap[0], samplerPoint);
            ZP.zp_bind_texture(2, g_bBloom ? texBloom[0] : texBlack, samplerLinear);
            DrawQuad(plOldFinal);
        }
        ZP.zp_pass_close();
        EndQuery(qFinal);
    }

    static void HandleControls()
    {
        if (g_CheckPostProcess.HandleKeyboardKey(Keys.KEY_P))
        {
            g_bPostProcessON = g_CheckPostProcess.Checked;
            Console.WriteLine(g_bPostProcessON ? "Post process: on" : "Post process: off");
        }
        if (g_ComboBoxTech.HandleKeyboard())
        {
            g_ePostProcessMode = g_ComboBoxTech.Selected;
            Console.WriteLine(g_ePostProcessMode == PM_COMPUTE_SHADER ? "Post processing tech: Compute Shader" : "Post processing tech: Pixel Shader");
        }
        if (g_CheckBloom.HandleKeyboardKey(Keys.KEY_B))
        {
            g_bBloom = g_CheckBloom.Checked;
            Console.WriteLine(g_bBloom ? "Show Bloom: on" : "Show Bloom: off");
        }
        if (g_CheckScrBlur.HandleKeyboardKey(Keys.KEY_S))
        {
            g_bFullScrBlur = g_CheckScrBlur.Checked;
            Console.WriteLine(g_bFullScrBlur ? "Full Screen Blur: on" : "Full Screen Blur: off");
        }
    }

    static void CollectTimes()
    {
        int[] queries = new int[] { qSky, qLum, qBlur, qBloom, qDump, qFinal };
        for (int i = 0; i < 6; i++)
        {
            if (queries[i] != 0)
            {
                double ns = ZP.zp_query_result(queries[i], true);
                if (ns >= 0.0)
                {
                    times[i] += ns;
                    timeSamples[i]++;
                }
            }
        }
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        string shot = null;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) i++;
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
            else if (args[i] == "tech" && i + 1 < args.Length)
            {
                g_ePostProcessMode = args[++i] == "ps" ? PM_PIXEL_SHADER : PM_COMPUTE_SHADER;
                g_ComboBoxTech.Selected = g_ePostProcessMode;
            }
            else if (args[i] == "post" && i + 1 < args.Length)
            {
                g_bPostProcessON = int.Parse(args[++i]) != 0;
                g_CheckPostProcess.Checked = g_bPostProcessON;
            }
            else if (args[i] == "bloom" && i + 1 < args.Length)
            {
                g_bBloom = int.Parse(args[++i]) != 0;
                g_CheckBloom.Checked = g_bBloom;
            }
            else if (args[i] == "blur" && i + 1 < args.Length)
            {
                g_bFullScrBlur = int.Parse(args[++i]) != 0;
                g_CheckScrBlur.Checked = g_bFullScrBlur;
            }
        }
        report = frames > 0;

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "HDRToneMappingCS11", 640, 480, false))
        {
            Console.WriteLine("HDRToneMappingCS11: " + Error());
            return 1;
        }
        if (!ZP.zp_caps_compute() || !ZP.zp_caps_storage_buffers_in_graphics() || !ZP.zp_caps_float_color_targets())
        {
            Console.WriteLine("SKIP: HDRToneMappingCS11: this backend needs compute shaders, storage buffers in graphics shaders and float color targets.");
            ZP.zp_close();
            return 0;
        }

        width = ZP.zp_width();
        height = ZP.zp_height();
        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        if (!OnD3D11CreateDevice(dir) || !OnD3D11ResizedSwapChain())
        {
            Console.WriteLine("HDRToneMappingCS11: " + Error());
            ZP.zp_close();
            return 1;
        }

        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            HandleControls();
            ZP.zp_frame_begin();

            g_Camera.Poll();
            g_Camera.FrameMove();

            RenderFrame();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("HDRToneMappingCS11: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();

            if (frames > 0 && frame > 1)
            {
                CollectTimes();
            }
        }

        if (frames > 0 && g_bPostProcessON)
        {
            float[] value = new float[1];
            if (g_ePostProcessMode == PM_COMPUTE_SHADER)
            {
                if (ZP.zp_read_buffer_f32(bufferReduction1, 0, value, 1, 1))
                {
                    Console.WriteLine($"Luminance (compute shader reduction): {value[0] / (ToneMappingTexSize * ToneMappingTexSize):F6}");
                }
            }
            else
            {
                if (ZP.zp_read_buffer_f32(bufferReadout, 0, value, 1, 1))
                {
                    Console.WriteLine($"Luminance (pixel shader reduction): {value[0]:F6}");
                }
            }
        }

        if (frames > 0 && status == 0)
        {
            string[] names = new string[] { "skybox", "luminance", "full screen blur", "bloom", "dump to texture", "final" };
            for (int i = 0; i < 6; i++)
            {
                if (timeSamples[i] > 0)
                {
                    Console.WriteLine($"GPU time of the {names[i]} pass: {times[i] / timeSamples[i] / 1000000.0:F3} ms per frame ({timeSamples[i]} frames)");
                }
            }
        }

        OnD3D11DestroyDevice();
        ZP.zp_close();
        return status;
    }
}
