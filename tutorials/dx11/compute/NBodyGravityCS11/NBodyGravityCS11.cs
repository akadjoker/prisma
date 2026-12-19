// Ported from DirectX SDK Samples NBodyGravityCS11.cpp (MIT, Microsoft): 10000 bodies in a compute shader, drawn by a geometry shader.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs --lib tutorials/dx11/common/SrgbTarget.cs
//      tutorials/dx11/compute/NBodyGravityCS11/NBodyGravityCS11.cs <gl|vulkan|d3d12> [frames N] [time T] [seed S]
//      [dump file.bin] [--shot file.png]

static class NBodyGravityCS11
{
    const int MAX_PARTICLES = 10000;
    const float g_fSpread = 400.0f;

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

    static int Rand()
    {
        randSeed = randSeed * 214013u + 2531011u;
        return (int)((randSeed >> 16) & 0x7fff);
    }

    static float RPercent()
    {
        float ret = (float)((Rand() % 10000) - 5000);
        return ret / 5000.0f;
    }

    static void LoadParticles(float[] particles, int first, float cx, float cy, float cz, float vx, float vy, float vz, float vw, float spread, int numParticles)
    {
        for (int i = 0; i < numParticles; i++)
        {
            float dx = spread;
            float dy = spread;
            float dz = spread;

            while (dx * dx + dy * dy + dz * dz > spread * spread)
            {
                dx = RPercent() * spread;
                dy = RPercent() * spread;
                dz = RPercent() * spread;
            }

            int at = (first + i) * 8;
            particles[at] = cx + dx;
            particles[at + 1] = cy + dy;
            particles[at + 2] = cz + dz;
            particles[at + 3] = 10000.0f * 10000.0f;

            particles[at + 4] = vx;
            particles[at + 5] = vy;
            particles[at + 6] = vz;
            particles[at + 7] = vw;
        }
    }

    static void FillParticles(float[] pData1)
    {
        float fCenterSpread = g_fSpread * 0.50f;
        LoadParticles(pData1, 0, fCenterSpread, 0.0f, 0.0f, 0.0f, 0.0f, -20.0f, 1 / 10000.0f / 10000.0f, g_fSpread, MAX_PARTICLES / 2);
        LoadParticles(pData1, MAX_PARTICLES / 2, -fCenterSpread, 0.0f, 0.0f, 0.0f, 0.0f, 20.0f, 1 / 10000.0f / 10000.0f, g_fSpread, MAX_PARTICLES / 2);
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        string shot = null;
        string dump = null;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) i++;
            else if (args[i] == "seed" && i + 1 < args.Length) randSeed = uint.Parse(args[++i]);
            else if (args[i] == "dump" && i + 1 < args.Length) dump = args[++i];
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
        }

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "NBodyGravityCS11", 800, 600, false))
        {
            Console.WriteLine("NBodyGravityCS11: " + Error());
            return 1;
        }

        if (!ZP.zp_caps_compute() || !ZP.zp_caps_storage_buffers_in_graphics())
        {
            Console.WriteLine("SKIP: NBodyGravityCS11: this backend has no compute shaders or no storage buffers in the vertex stage.");
            ZP.zp_close();
            return 0;
        }
        if (!ZP.zp_caps_geometry_shaders())
        {
            Console.WriteLine("SKIP: NBodyGravityCS11: this backend has no geometry shader stage in prisma, so the particle sprites cannot be drawn here.");
            ZP.zp_close();
            return 0;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        SrgbTarget srgbTarget = new SrgbTarget();
        if (!srgbTarget.Create(dir + "/.."))
        {
            Console.WriteLine("NBodyGravityCS11: " + Error());
            ZP.zp_close();
            return 1;
        }

        int renderParticlesVS = ZP.zp_shader_load(dir + "/shaders/ParticleDraw.vert.zps");
        int renderParticlesGS = ZP.zp_shader_load(dir + "/shaders/ParticleDraw.geom.zps");
        int renderParticlesPS = ZP.zp_shader_load(dir + "/shaders/ParticleDraw.frag.zps");
        int calcCS = ZP.zp_shader_load(dir + "/shaders/NBodyGravityCS11.comp.zps");
        if (renderParticlesVS == 0 || renderParticlesGS == 0 || renderParticlesPS == 0 || calcCS == 0)
        {
            Console.WriteLine("NBodyGravityCS11: " + Error());
            ZP.zp_close();
            return 1;
        }

        ZP.zp_compute_pipeline_begin(calcCS);
        int calcPipeline = ZP.zp_compute_pipeline_make("CSMain");

        ZP.zp_pipeline_begin(renderParticlesVS, renderParticlesPS);
        ZP.zp_pipeline_geometry(renderParticlesGS);
        ZP.zp_pipeline_vertex_buffer(0, 16, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT4, 0, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_POINTS);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_ALWAYS);
        ZP.zp_pipeline_blend(0, true, ZP.ZP_BLEND_SRC_ALPHA, ZP.ZP_BLEND_ONE, ZP.ZP_BLEND_OP_ADD, ZP.ZP_BLEND_ZERO, ZP.ZP_BLEND_ZERO, ZP.ZP_BLEND_OP_ADD, ZP.ZP_COLOR_ALL);
        SrgbTarget.PipelineTargets();
        int renderPipeline = ZP.zp_pipeline_make("ParticleDraw");

        float[] pVertices = new float[MAX_PARTICLES * 4];
        for (int i = 0; i < MAX_PARTICLES; i++)
        {
            pVertices[i * 4] = 1.0f;
            pVertices[i * 4 + 1] = 1.0f;
            pVertices[i * 4 + 2] = 0.2f;
            pVertices[i * 4 + 3] = 1.0f;
        }
        int particleBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, MAX_PARTICLES * 16);

        int dimx = (int)MathF.Ceiling(MAX_PARTICLES / 128.0f);
        int posVeloSize = dimx * 128 * 32;
        int[] posVelo = new int[2];
        posVelo[0] = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, posVeloSize);
        posVelo[1] = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, posVeloSize);

        int cbGS = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 128);
        int cbCS = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 32);

        int particleTexRV = Dds.LoadWithMips(dir + "/../../media/misc/Particle.dds");
        int samplerLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, 1.0f, -1);

        if (calcPipeline == 0 || renderPipeline == 0 || particleBuffer == 0 || posVelo[0] == 0 || posVelo[1] == 0 || cbGS == 0 || cbCS == 0 || particleTexRV == 0 || samplerLinear == 0)
        {
            Console.WriteLine("NBodyGravityCS11: " + Error());
            ZP.zp_close();
            return 1;
        }
        ZP.zp_buffer_update_f32(particleBuffer, 0, pVertices, pVertices.Length);

        float[] pData1 = new float[dimx * 128 * 8];
        FillParticles(pData1);
        ZP.zp_buffer_update_f32(posVelo[0], 0, pData1, pData1.Length);
        ZP.zp_buffer_update_f32(posVelo[1], 0, pData1, pData1.Length);

        ModelViewerCamera camera = new ModelViewerCamera();
        float[] vecEye = DxMath.XMVectorSet(-g_fSpread * 2, g_fSpread * 4, -g_fSpread * 3, 0.0f);
        float[] vecAt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
        camera.SetViewParams(vecEye, vecAt);
        int width = ZP.zp_width();
        int height = ZP.zp_height();
        camera.SetProjParams(DxMath.XM_PI / 4, width / (float)height, 10.0f, 500000.0f);
        camera.SetWindow(width, height);
        camera.SetButtonMasks(0, ModelViewerCamera.MOUSE_WHEEL, ModelViewerCamera.MOUSE_LEFT_BUTTON | ModelViewerCamera.MOUSE_MIDDLE_BUTTON | ModelViewerCamera.MOUSE_RIGHT_BUTTON);

        int timeQuery = ZP.zp_caps_timer_queries() ? ZP.zp_query_create(ZP.ZP_QUERY_TIME) : 0;
        int renderQuery = ZP.zp_caps_timer_queries() ? ZP.zp_query_create(ZP.ZP_QUERY_TIME) : 0;
        double computeNs = 0.0;
        double renderNs = 0.0;
        int computeSamples = 0;
        int renderSamples = 0;

        int[] cbCSData = new int[8];
        cbCSData[0] = MAX_PARTICLES;
        cbCSData[1] = dimx;
        cbCSData[4] = BitConverter.SingleToInt32Bits(0.1f);
        cbCSData[5] = BitConverter.SingleToInt32Bits(1.0f);
        float[] cbGSData = new float[32];

        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            if (ZP.zp_key_pressed(Keys.KEY_R))
            {
                FillParticles(pData1);
                ZP.zp_buffer_update_f32(posVelo[0], 0, pData1, pData1.Length);
                ZP.zp_buffer_update_f32(posVelo[1], 0, pData1, pData1.Length);
            }

            ZP.zp_buffer_update_i32(cbCS, 0, cbCSData, 8);

            if (timeQuery != 0) ZP.zp_query_begin(timeQuery);
            ZP.zp_compute_begin();
            ZP.zp_bind_pipeline(calcPipeline);
            ZP.zp_bind_uniform_buffer(0, cbCS, 0, 32);
            ZP.zp_bind_storage_buffer(0, posVelo[0], 0, posVeloSize);
            ZP.zp_bind_storage_buffer(1, posVelo[1], 0, posVeloSize);
            ZP.zp_dispatch(dimx, 1, 1);
            ZP.zp_compute_end();
            if (timeQuery != 0) ZP.zp_query_end(timeQuery);

            int swap = posVelo[0];
            posVelo[0] = posVelo[1];
            posVelo[1] = swap;

            camera.Poll();
            camera.FrameMove();

            float[] mView = camera.GetViewMatrix();
            float[] mProj = camera.GetProjMatrix();
            float[] mWorldViewProj = DxMath.XMMatrixMultiply(mView, mProj);
            float[] mInvView = DxMath.XMMatrixInverse(mView);
            for (int i = 0; i < 16; i++)
            {
                cbGSData[i] = mWorldViewProj[i];
                cbGSData[16 + i] = mInvView[i];
            }
            ZP.zp_buffer_update_f32(cbGS, 0, cbGSData, 32);

            if (renderQuery != 0) ZP.zp_query_begin(renderQuery);
            srgbTarget.BeginPass(0.0f, 0.0f, 0.0f, 0.0f);
            ZP.zp_bind_pipeline(renderPipeline);
            ZP.zp_bind_vertex_buffer(0, particleBuffer, 0);
            ZP.zp_bind_storage_buffer(0, posVelo[0], 0, posVeloSize);
            ZP.zp_bind_uniform_buffer(0, cbGS, 0, 128);
            ZP.zp_bind_texture(0, particleTexRV, samplerLinear);
            ZP.zp_draw(MAX_PARTICLES, 0, 1, 0);
            ZP.zp_pass_close();
            srgbTarget.CopyToWindow();
            if (renderQuery != 0) ZP.zp_query_end(renderQuery);

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("NBodyGravityCS11: " + Error());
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
                    computeNs += ns;
                    computeSamples++;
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

        if (frames > 0)
        {
            float[] result = new float[MAX_PARTICLES * 8];
            if (!ZP.zp_read_buffer_f32(posVelo[0], 0, result, result.Length, result.Length))
            {
                Console.WriteLine("NBodyGravityCS11: " + Error());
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
            if (computeSamples > 0)
            {
                Console.WriteLine($"GPU time of the compute pass: {computeNs / computeSamples / 1000000.0:F3} ms per step ({computeSamples} steps)");
            }
            if (renderSamples > 0)
            {
                Console.WriteLine($"GPU time of the draw pass: {renderNs / renderSamples / 1000000.0:F3} ms per frame ({renderSamples} frames)");
            }
        }

        if (timeQuery != 0) ZP.zp_query_destroy(timeQuery);
        if (renderQuery != 0) ZP.zp_query_destroy(renderQuery);
        ZP.zp_sampler_destroy(samplerLinear);
        ZP.zp_texture_destroy(particleTexRV);
        ZP.zp_buffer_destroy(cbCS);
        ZP.zp_buffer_destroy(cbGS);
        ZP.zp_buffer_destroy(posVelo[1]);
        ZP.zp_buffer_destroy(posVelo[0]);
        ZP.zp_buffer_destroy(particleBuffer);
        ZP.zp_pipeline_destroy(renderPipeline);
        ZP.zp_pipeline_destroy(calcPipeline);
        ZP.zp_shader_destroy(calcCS);
        ZP.zp_shader_destroy(renderParticlesPS);
        ZP.zp_shader_destroy(renderParticlesGS);
        ZP.zp_shader_destroy(renderParticlesVS);
        srgbTarget.Destroy();
        ZP.zp_close();
        return status;
    }
}
