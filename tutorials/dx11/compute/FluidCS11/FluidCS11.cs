// Ported from DirectX SDK Samples FluidCS11.cpp (MIT, Microsoft): smoothed particle hydrodynamics in compute shaders.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs --lib tutorials/dx11/common/SrgbTarget.cs
//      tutorials/dx11/compute/FluidCS11/FluidCS11.cs <gl|vulkan|d3d12> [frames N] [time T] [particles 8192|16384|32768|65536]
//      [mode simple|shared|grid] [gravity down|up|left|right] [dump file.bin] [--shot file.png]

static class FluidCS11
{
    const int NUM_GRID_INDICES = 65536;
    const int SIMULATION_BLOCK_SIZE = 256;
    const int BITONIC_BLOCK_SIZE = 512;
    const int TRANSPOSE_BLOCK_SIZE = 16;

    const int SIM_MODE_SIMPLE = 0;
    const int SIM_MODE_SHARED = 1;
    const int SIM_MODE_GRID = 2;

    static int g_iNumParticles = 16 * 1024;

    static float g_fInitialParticleSpacing = 0.0045f;
    static float g_fSmoothlen = 0.012f;
    static float g_fPressureStiffness = 200.0f;
    static float g_fRestDensity = 1000.0f;
    static float g_fParticleMass = 0.0002f;
    static float g_fViscosity = 0.1f;
    static float g_fMaxAllowableTimeStep = 0.005f;
    static float g_fParticleRenderSize = 0.003f;

    static float[] g_vGravity = new float[] { 0.0f, -0.5f };

    static float g_fMapHeight = 1.2f;
    static float g_fMapWidth = (4.0f / 3.0f) * 1.2f;

    static float g_fWallStiffness = 3000.0f;
    static float[] g_vPlanes;

    static int g_eSimMode = SIM_MODE_GRID;

    static int particles;
    static int sortedParticles;
    static int particleForces;
    static int particleDensity;
    static int grid;
    static int gridPingPong;
    static int gridIndices;

    static int[] sortSteps;
    static int sortStepCount;
    static int sortConstantsStride;
    static int sortCB;

    static uint randSeed = 1;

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

    static void DestroySimulationBuffers()
    {
        if (particles != 0) ZP.zp_buffer_destroy(particles);
        if (sortedParticles != 0) ZP.zp_buffer_destroy(sortedParticles);
        if (particleForces != 0) ZP.zp_buffer_destroy(particleForces);
        if (particleDensity != 0) ZP.zp_buffer_destroy(particleDensity);
        if (grid != 0) ZP.zp_buffer_destroy(grid);
        if (gridPingPong != 0) ZP.zp_buffer_destroy(gridPingPong);
        if (gridIndices != 0) ZP.zp_buffer_destroy(gridIndices);
        if (sortCB != 0) ZP.zp_buffer_destroy(sortCB);
        particles = 0;
        sortedParticles = 0;
        particleForces = 0;
        particleDensity = 0;
        grid = 0;
        gridPingPong = 0;
        gridIndices = 0;
        sortCB = 0;
    }

    static int NewStorage(int size)
    {
        int buffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, size);
        if (buffer != 0)
        {
            ZP.zp_fill_buffer(buffer, 0, size, 0);
        }
        return buffer;
    }

    static void AddSortStep(int kind, int constants, int inBuffer, int outBuffer, int groupsX, int groupsY)
    {
        int at = sortStepCount * 6;
        sortSteps[at] = kind;
        sortSteps[at + 1] = constants;
        sortSteps[at + 2] = inBuffer;
        sortSteps[at + 3] = outBuffer;
        sortSteps[at + 4] = groupsX;
        sortSteps[at + 5] = groupsY;
        sortStepCount++;
    }

    static bool CreateSimulationBuffers()
    {
        DestroySimulationBuffers();

        int iStartingWidth = (int)MathF.Sqrt((float)g_iNumParticles);
        float[] pData = new float[g_iNumParticles * 4];
        for (int i = 0; i < g_iNumParticles; i++)
        {
            int x = i % iStartingWidth;
            int y = i / iStartingWidth;
            pData[i * 4] = g_fInitialParticleSpacing * (float)x;
            pData[i * 4 + 1] = g_fInitialParticleSpacing * (float)y;
        }

        particles = NewStorage(g_iNumParticles * 16);
        sortedParticles = NewStorage(g_iNumParticles * 16);
        particleForces = NewStorage(g_iNumParticles * 8);
        particleDensity = NewStorage(g_iNumParticles * 4);
        grid = NewStorage(g_iNumParticles * 4);
        gridPingPong = NewStorage(g_iNumParticles * 4);
        gridIndices = NewStorage(NUM_GRID_INDICES * 8);
        if (particles == 0 || sortedParticles == 0 || particleForces == 0 || particleDensity == 0 || grid == 0 || gridPingPong == 0 || gridIndices == 0)
        {
            return false;
        }
        ZP.zp_buffer_update_f32(particles, 0, pData, pData.Length);
        ZP.zp_buffer_update_f32(sortedParticles, 0, pData, pData.Length);

        int alignment = ZP.zp_caps_uniform_buffer_offset_alignment();
        sortConstantsStride = alignment > 16 ? alignment : 16;
        int[] constants = new int[64 * sortConstantsStride / 4];
        int constantsCount = 0;
        sortSteps = new int[64 * 6];
        sortStepCount = 0;

        int NUM_ELEMENTS = g_iNumParticles;
        int MATRIX_WIDTH = BITONIC_BLOCK_SIZE;
        int MATRIX_HEIGHT = NUM_ELEMENTS / BITONIC_BLOCK_SIZE;

        for (int level = 2; level <= BITONIC_BLOCK_SIZE; level <<= 1)
        {
            int at = constantsCount * sortConstantsStride / 4;
            constants[at] = level;
            constants[at + 1] = level;
            constants[at + 2] = MATRIX_HEIGHT;
            constants[at + 3] = MATRIX_WIDTH;
            AddSortStep(0, constantsCount * sortConstantsStride, 0, 0, NUM_ELEMENTS / BITONIC_BLOCK_SIZE, 1);
            constantsCount++;
        }

        for (int level = BITONIC_BLOCK_SIZE << 1; level <= NUM_ELEMENTS; level <<= 1)
        {
            int at1 = constantsCount * sortConstantsStride / 4;
            constants[at1] = level / BITONIC_BLOCK_SIZE;
            constants[at1 + 1] = (level & ~NUM_ELEMENTS) / BITONIC_BLOCK_SIZE;
            constants[at1 + 2] = MATRIX_WIDTH;
            constants[at1 + 3] = MATRIX_HEIGHT;
            int offset1 = constantsCount * sortConstantsStride;
            constantsCount++;

            AddSortStep(1, offset1, 0, 1, MATRIX_WIDTH / TRANSPOSE_BLOCK_SIZE, MATRIX_HEIGHT / TRANSPOSE_BLOCK_SIZE);
            AddSortStep(0, offset1, 1, 1, NUM_ELEMENTS / BITONIC_BLOCK_SIZE, 1);

            int at2 = constantsCount * sortConstantsStride / 4;
            constants[at2] = BITONIC_BLOCK_SIZE;
            constants[at2 + 1] = level;
            constants[at2 + 2] = MATRIX_HEIGHT;
            constants[at2 + 3] = MATRIX_WIDTH;
            int offset2 = constantsCount * sortConstantsStride;
            constantsCount++;

            AddSortStep(1, offset2, 1, 0, MATRIX_HEIGHT / TRANSPOSE_BLOCK_SIZE, MATRIX_WIDTH / TRANSPOSE_BLOCK_SIZE);
            AddSortStep(0, offset2, 0, 0, NUM_ELEMENTS / BITONIC_BLOCK_SIZE, 1);
        }

        sortCB = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, constantsCount * sortConstantsStride);
        if (sortCB == 0)
        {
            return false;
        }
        ZP.zp_buffer_update_i32(sortCB, 0, constants, constantsCount * sortConstantsStride / 4);
        return true;
    }

    static int MakeCompute(string dir, string name, int[] shaders, int index)
    {
        int shader = ZP.zp_shader_load(dir + "/shaders/" + name + ".comp.zps");
        shaders[index] = shader;
        if (shader == 0)
        {
            return 0;
        }
        ZP.zp_compute_pipeline_begin(shader);
        return ZP.zp_compute_pipeline_make(name);
    }

    static void GPUSort(int bitonicPipeline, int transposePipeline)
    {
        int[] pair = new int[2];
        pair[0] = grid;
        pair[1] = gridPingPong;
        int size = g_iNumParticles * 4;
        for (int s = 0; s < sortStepCount; s++)
        {
            int at = s * 6;
            ZP.zp_bind_uniform_buffer(0, sortCB, sortSteps[at + 1], 16);
            if (sortSteps[at] == 0)
            {
                ZP.zp_bind_pipeline(bitonicPipeline);
                ZP.zp_bind_storage_buffer(1, pair[sortSteps[at + 3]], 0, size);
            }
            else
            {
                ZP.zp_bind_pipeline(transposePipeline);
                ZP.zp_bind_storage_buffer(0, pair[sortSteps[at + 2]], 0, size);
                ZP.zp_bind_storage_buffer(1, pair[sortSteps[at + 3]], 0, size);
            }
            ZP.zp_dispatch(sortSteps[at + 4], sortSteps[at + 5], 1);
        }
    }

    static void Dispatch(int cb, int pipeline, int groups)
    {
        ZP.zp_bind_pipeline(pipeline);
        ZP.zp_bind_uniform_buffer(0, cb, 0, 144);
        ZP.zp_dispatch(groups, 1, 1);
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        float fixedStep = -1.0f;
        string shot = null;
        string dump = null;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) fixedStep = float.Parse(args[++i]);
            else if (args[i] == "particles" && i + 1 < args.Length) g_iNumParticles = int.Parse(args[++i]);
            else if (args[i] == "mode" && i + 1 < args.Length)
            {
                string mode = args[++i];
                g_eSimMode = mode == "simple" ? SIM_MODE_SIMPLE : (mode == "shared" ? SIM_MODE_SHARED : SIM_MODE_GRID);
            }
            else if (args[i] == "gravity" && i + 1 < args.Length)
            {
                string gravity = args[++i];
                if (gravity == "up") g_vGravity = new float[] { 0.0f, 0.5f };
                else if (gravity == "left") g_vGravity = new float[] { -0.5f, 0.0f };
                else if (gravity == "right") g_vGravity = new float[] { 0.5f, 0.0f };
                else g_vGravity = new float[] { 0.0f, -0.5f };
            }
            else if (args[i] == "dump" && i + 1 < args.Length) dump = args[++i];
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
        }
        if (g_iNumParticles != 8192 && g_iNumParticles != 16384 && g_iNumParticles != 32768 && g_iNumParticles != 65536)
        {
            Console.WriteLine("FluidCS11: particles must be 8192, 16384, 32768 or 65536");
            return 1;
        }

        g_vPlanes = new float[] { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, -1.0f, 0.0f, g_fMapWidth, 0.0f, -1.0f, g_fMapHeight };

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "FluidCS11", 1024, 768, false))
        {
            Console.WriteLine("FluidCS11: " + Error());
            return 1;
        }

        if (!ZP.zp_caps_compute() || !ZP.zp_caps_storage_buffers_in_graphics())
        {
            Console.WriteLine("SKIP: FluidCS11: this backend has no compute shaders or no storage buffers in the vertex stage.");
            ZP.zp_close();
            return 0;
        }
        if (!ZP.zp_caps_geometry_shaders())
        {
            Console.WriteLine("SKIP: FluidCS11: this backend has no geometry shader stage in prisma, so the particle sprites cannot be drawn here.");
            ZP.zp_close();
            return 0;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        SrgbTarget srgbTarget = new SrgbTarget();
        if (!srgbTarget.Create(dir + "/.."))
        {
            Console.WriteLine("FluidCS11: " + Error());
            ZP.zp_close();
            return 1;
        }

        int[] shaders = new int[16];
        int particleVS = ZP.zp_shader_load(dir + "/shaders/FluidRender.vert.zps");
        int particleGS = ZP.zp_shader_load(dir + "/shaders/FluidRender.geom.zps");
        int particlePS = ZP.zp_shader_load(dir + "/shaders/FluidRender.frag.zps");
        int integratePipeline = MakeCompute(dir, "IntegrateCS", shaders, 0);
        int densitySimplePipeline = MakeCompute(dir, "DensityCS_Simple", shaders, 1);
        int forceSimplePipeline = MakeCompute(dir, "ForceCS_Simple", shaders, 2);
        int densitySharedPipeline = MakeCompute(dir, "DensityCS_Shared", shaders, 3);
        int forceSharedPipeline = MakeCompute(dir, "ForceCS_Shared", shaders, 4);
        int densityGridPipeline = MakeCompute(dir, "DensityCS_Grid", shaders, 5);
        int forceGridPipeline = MakeCompute(dir, "ForceCS_Grid", shaders, 6);
        int buildGridPipeline = MakeCompute(dir, "BuildGridCS", shaders, 7);
        int clearGridIndicesPipeline = MakeCompute(dir, "ClearGridIndicesCS", shaders, 8);
        int buildGridIndicesPipeline = MakeCompute(dir, "BuildGridIndicesCS", shaders, 9);
        int rearrangePipeline = MakeCompute(dir, "RearrangeParticlesCS", shaders, 10);
        int bitonicPipeline = MakeCompute(dir, "BitonicSort", shaders, 11);
        int transposePipeline = MakeCompute(dir, "MatrixTranspose", shaders, 12);
        if (particleVS == 0 || particleGS == 0 || particlePS == 0 || integratePipeline == 0 || densitySimplePipeline == 0 || forceSimplePipeline == 0 ||
            densitySharedPipeline == 0 || forceSharedPipeline == 0 || densityGridPipeline == 0 || forceGridPipeline == 0 || buildGridPipeline == 0 ||
            clearGridIndicesPipeline == 0 || buildGridIndicesPipeline == 0 || rearrangePipeline == 0 || bitonicPipeline == 0 || transposePipeline == 0)
        {
            Console.WriteLine("FluidCS11: " + Error());
            ZP.zp_close();
            return 1;
        }

        ZP.zp_pipeline_begin(particleVS, particlePS);
        ZP.zp_pipeline_geometry(particleGS);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_POINTS);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        SrgbTarget.PipelineTargets();
        int renderPipeline = ZP.zp_pipeline_make("ParticleVS");

        int cbSimulationConstants = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 144);
        int cbRenderConstants = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 80);
        if (renderPipeline == 0 || cbSimulationConstants == 0 || cbRenderConstants == 0 || !CreateSimulationBuffers())
        {
            Console.WriteLine("FluidCS11: " + Error());
            ZP.zp_close();
            return 1;
        }

        ComboBox numParticlesBox = new ComboBox(4, g_iNumParticles == 8192 ? 0 : (g_iNumParticles == 16384 ? 1 : (g_iNumParticles == 32768 ? 2 : 3)), Keys.KEY_N);
        ComboBox gravityBox = new ComboBox(4, g_vGravity[1] > 0.0f ? 1 : (g_vGravity[0] < 0.0f ? 2 : (g_vGravity[0] > 0.0f ? 3 : 0)), Keys.KEY_G);
        ComboBox modeBox = new ComboBox(3, g_eSimMode, Keys.KEY_M);
        Console.WriteLine($"{g_iNumParticles} Particles");

        int timeQuery = ZP.zp_caps_timer_queries() ? ZP.zp_query_create(ZP.ZP_QUERY_TIME) : 0;
        int renderQuery = ZP.zp_caps_timer_queries() ? ZP.zp_query_create(ZP.ZP_QUERY_TIME) : 0;
        double simNs = 0.0;
        double renderNs = 0.0;
        int simSamples = 0;
        int renderSamples = 0;

        int[] simData = new int[36];
        float[] renderData = new float[20];
        double lastTime = ZP.zp_time();
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            bool recreate = ZP.zp_key_pressed(Keys.KEY_R);
            if (numParticlesBox.HandleKeyboard())
            {
                g_iNumParticles = 8192 << numParticlesBox.Selected;
                Console.WriteLine($"{g_iNumParticles} Particles");
                recreate = true;
            }
            if (gravityBox.HandleKeyboard())
            {
                g_vGravity = gravityBox.Selected == 0 ? new float[] { 0.0f, -0.5f } : (gravityBox.Selected == 1 ? new float[] { 0.0f, 0.5f } : (gravityBox.Selected == 2 ? new float[] { -0.5f, 0.0f } : new float[] { 0.5f, 0.0f }));
            }
            if (modeBox.HandleKeyboard())
            {
                g_eSimMode = modeBox.Selected;
                Console.WriteLine(g_eSimMode == SIM_MODE_SIMPLE ? "Simple N^2" : (g_eSimMode == SIM_MODE_SHARED ? "Shared Memory N^2" : "Grid + Sort"));
            }
            if (recreate && !CreateSimulationBuffers())
            {
                Console.WriteLine("FluidCS11: " + Error());
                status = 1;
                break;
            }

            ZP.zp_frame_begin();

            double now = ZP.zp_time();
            float fElapsedTime = fixedStep >= 0.0f ? fixedStep : (frames > 0 ? 1.0f / 60.0f : (float)(now - lastTime));
            lastTime = now;

            simData[0] = g_iNumParticles;
            float fTimeStep = MathF.Min(g_fMaxAllowableTimeStep, fElapsedTime);
            simData[1] = Bits(fTimeStep);
            simData[2] = Bits(g_fSmoothlen);
            simData[3] = Bits(g_fPressureStiffness);
            simData[4] = Bits(g_fRestDensity);
            double pow9 = Math.Pow((double)g_fSmoothlen, 9.0);
            double pow6 = Math.Pow((double)g_fSmoothlen, 6.0);
            simData[5] = Bits((float)((double)(g_fParticleMass * 315.0f) / ((double)(64.0f * DxMath.XM_PI) * pow9)));
            simData[6] = Bits((float)((double)(g_fParticleMass * -45.0f) / ((double)DxMath.XM_PI * pow6)));
            simData[7] = Bits((float)((double)(g_fParticleMass * g_fViscosity * 45.0f) / ((double)DxMath.XM_PI * pow6)));
            simData[8] = Bits(g_fWallStiffness);
            simData[12] = Bits(g_vGravity[0]);
            simData[13] = Bits(g_vGravity[1]);
            simData[16] = Bits(1.0f / g_fSmoothlen);
            simData[17] = Bits(1.0f / g_fSmoothlen);
            for (int i = 0; i < 4; i++)
            {
                simData[20 + i * 4] = Bits(g_vPlanes[i * 3]);
                simData[21 + i * 4] = Bits(g_vPlanes[i * 3 + 1]);
                simData[22 + i * 4] = Bits(g_vPlanes[i * 3 + 2]);
            }
            ZP.zp_buffer_update_i32(cbSimulationConstants, 0, simData, simData.Length);

            int groups = g_iNumParticles / SIMULATION_BLOCK_SIZE;
            int particleSize = g_iNumParticles * 16;
            int forcesSize = g_iNumParticles * 8;
            int densitySize = g_iNumParticles * 4;
            int gridSize = g_iNumParticles * 4;

            if (timeQuery != 0) ZP.zp_query_begin(timeQuery);
            if (g_eSimMode == SIM_MODE_GRID)
            {
                ZP.zp_compute_begin();

                ZP.zp_bind_storage_buffer(0, particles, 0, particleSize);
                ZP.zp_bind_storage_buffer(5, grid, 0, gridSize);
                Dispatch(cbSimulationConstants, buildGridPipeline, groups);

                GPUSort(bitonicPipeline, transposePipeline);

                ZP.zp_bind_storage_buffer(3, grid, 0, gridSize);
                ZP.zp_bind_storage_buffer(5, gridIndices, 0, NUM_GRID_INDICES * 8);
                Dispatch(cbSimulationConstants, clearGridIndicesPipeline, NUM_GRID_INDICES / SIMULATION_BLOCK_SIZE);
                Dispatch(cbSimulationConstants, buildGridIndicesPipeline, groups);

                ZP.zp_bind_storage_buffer(0, particles, 0, particleSize);
                ZP.zp_bind_storage_buffer(3, grid, 0, gridSize);
                ZP.zp_bind_storage_buffer(5, sortedParticles, 0, particleSize);
                Dispatch(cbSimulationConstants, rearrangePipeline, groups);

                ZP.zp_bind_storage_buffer(0, sortedParticles, 0, particleSize);
                ZP.zp_bind_storage_buffer(3, grid, 0, gridSize);
                ZP.zp_bind_storage_buffer(4, gridIndices, 0, NUM_GRID_INDICES * 8);

                ZP.zp_bind_storage_buffer(5, particleDensity, 0, densitySize);
                Dispatch(cbSimulationConstants, densityGridPipeline, groups);

                ZP.zp_bind_storage_buffer(5, particleForces, 0, forcesSize);
                ZP.zp_bind_storage_buffer(1, particleDensity, 0, densitySize);
                Dispatch(cbSimulationConstants, forceGridPipeline, groups);

                ZP.zp_bind_storage_buffer(5, particles, 0, particleSize);
                ZP.zp_bind_storage_buffer(2, particleForces, 0, forcesSize);
                Dispatch(cbSimulationConstants, integratePipeline, groups);

                ZP.zp_compute_end();
            }
            else
            {
                int densityPipeline = g_eSimMode == SIM_MODE_SIMPLE ? densitySimplePipeline : densitySharedPipeline;
                int forcePipeline = g_eSimMode == SIM_MODE_SIMPLE ? forceSimplePipeline : forceSharedPipeline;

                ZP.zp_compute_begin();

                ZP.zp_bind_storage_buffer(0, particles, 0, particleSize);

                ZP.zp_bind_storage_buffer(5, particleDensity, 0, densitySize);
                Dispatch(cbSimulationConstants, densityPipeline, groups);

                ZP.zp_bind_storage_buffer(5, particleForces, 0, forcesSize);
                ZP.zp_bind_storage_buffer(1, particleDensity, 0, densitySize);
                Dispatch(cbSimulationConstants, forcePipeline, groups);
                ZP.zp_compute_end();

                ZP.zp_copy_buffer(particles, 0, sortedParticles, 0, particleSize);

                ZP.zp_compute_begin();
                ZP.zp_bind_storage_buffer(0, sortedParticles, 0, particleSize);
                ZP.zp_bind_storage_buffer(5, particles, 0, particleSize);
                ZP.zp_bind_storage_buffer(2, particleForces, 0, forcesSize);
                Dispatch(cbSimulationConstants, integratePipeline, groups);
                ZP.zp_compute_end();
            }
            if (timeQuery != 0) ZP.zp_query_end(timeQuery);

            float[] mView = DxMath.XMMatrixTranslation(-g_fMapWidth / 2.0f, -g_fMapHeight / 2.0f, 0.0f);
            float[] mProjection = DxMath.XMMatrixOrthographicLH(g_fMapWidth, g_fMapHeight, 0.0f, 1.0f);
            float[] mViewProjection = DxMath.XMMatrixMultiply(mView, mProjection);
            float[] tViewProjection = DxMath.XMMatrixTranspose(mViewProjection);
            for (int i = 0; i < 16; i++)
            {
                renderData[i] = tViewProjection[i];
            }
            renderData[16] = g_fParticleRenderSize;
            ZP.zp_buffer_update_f32(cbRenderConstants, 0, renderData, renderData.Length);

            if (renderQuery != 0) ZP.zp_query_begin(renderQuery);
            srgbTarget.BeginPass(0.05f, 0.05f, 0.05f, 0.0f);
            ZP.zp_bind_pipeline(renderPipeline);
            ZP.zp_bind_uniform_buffer(0, cbRenderConstants, 0, 80);
            ZP.zp_bind_storage_buffer(0, particles, 0, particleSize);
            ZP.zp_bind_storage_buffer(1, particleDensity, 0, densitySize);
            ZP.zp_draw(g_iNumParticles, 0, 1, 0);
            ZP.zp_pass_close();
            srgbTarget.CopyToWindow();
            if (renderQuery != 0) ZP.zp_query_end(renderQuery);

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("FluidCS11: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();

            if (timeQuery != 0 && frames > 0)
            {
                double ns = ZP.zp_query_result(timeQuery, true);
                if (ns >= 0.0)
                {
                    simNs += ns;
                    simSamples++;
                }
            }
            if (renderQuery != 0 && frames > 0)
            {
                double ns = ZP.zp_query_result(renderQuery, true);
                if (ns >= 0.0)
                {
                    renderNs += ns;
                    renderSamples++;
                }
            }
        }

        if (frames > 0 && status == 0)
        {
            float[] result = new float[g_iNumParticles * 4];
            if (!ZP.zp_read_buffer_f32(particles, 0, result, result.Length, result.Length))
            {
                Console.WriteLine("FluidCS11: " + Error());
                status = 1;
            }
            else
            {
                uint hash = 2166136261u;
                for (int i = 0; i < result.Length; i++)
                {
                    hash = (hash ^ (uint)BitConverter.SingleToInt32Bits(result[i])) * 16777619u;
                }
                Console.WriteLine($"CHECKSUM: {hash:x8} after {frames} steps");
                if (dump != null)
                {
                    byte[] bytes = new byte[result.Length * 4];
                    for (int i = 0; i < result.Length; i++)
                    {
                        int bits = BitConverter.SingleToInt32Bits(result[i]);
                        bytes[i * 4] = (byte)(bits & 255);
                        bytes[i * 4 + 1] = (byte)((bits >> 8) & 255);
                        bytes[i * 4 + 2] = (byte)((bits >> 16) & 255);
                        bytes[i * 4 + 3] = (byte)((bits >> 24) & 255);
                    }
                    File.WriteAllBytes(dump, bytes);
                }
            }
            if (simSamples > 0)
            {
                Console.WriteLine($"GPU time of the simulation: {simNs / simSamples / 1000000.0:F3} ms per step ({simSamples} steps)");
            }
            if (renderSamples > 0)
            {
                Console.WriteLine($"GPU time of the draw pass: {renderNs / renderSamples / 1000000.0:F3} ms per frame ({renderSamples} frames)");
            }
        }

        if (timeQuery != 0) ZP.zp_query_destroy(timeQuery);
        if (renderQuery != 0) ZP.zp_query_destroy(renderQuery);
        DestroySimulationBuffers();
        ZP.zp_buffer_destroy(cbRenderConstants);
        ZP.zp_buffer_destroy(cbSimulationConstants);
        ZP.zp_pipeline_destroy(renderPipeline);
        srgbTarget.Destroy();
        ZP.zp_close();
        return status;
    }
}
