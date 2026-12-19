// Ported from DirectX SDK Samples Tutorial09.cpp (MIT, Microsoft): mesh loading through DXUT.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/SdkMesh.cs
//      --lib tutorials/dx11/common/SrgbTarget.cs tutorials/dx11/Tutorial09/Tutorial09.cs <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]

static class Tutorial09
{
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

    static int MakePipeline(int vertexShader, int pixelShader, SdkMesh mesh, int topology)
    {
        ZP.zp_pipeline_begin(vertexShader, pixelShader);
        ZP.zp_pipeline_vertex_buffer(0, mesh.GetVertexStride(0, 0), ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT3, 12, 0);
        ZP.zp_pipeline_attribute(2, ZP.ZP_VERTEX_FLOAT2, 24, 0);
        ZP.zp_pipeline_topology(topology);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        SrgbTarget.PipelineTargets();
        return ZP.zp_pipeline_make("Tutorial09");
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        float fixedTime = -1.0f;
        string shot = null;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) fixedTime = float.Parse(args[++i]);
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
        }

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "Tutorial09", 800, 600, false))
        {
            Console.WriteLine("Tutorial09: " + Error());
            return 1;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        SrgbTarget srgbTarget = new SrgbTarget();
        if (!srgbTarget.Create(dir))
        {
            Console.WriteLine("Tutorial09: " + Error());
            ZP.zp_close();
            return 1;
        }
        int vertexShader = ZP.zp_shader_load(dir + "/shaders/Tutorial09.vert.zps");
        int pixelShader = ZP.zp_shader_load(dir + "/shaders/Tutorial09.frag.zps");

        SdkMesh mesh = new SdkMesh();
        bool meshOk = mesh.Create(dir + "/../media/Tiny/tiny.sdkmesh");
        if (vertexShader == 0 || pixelShader == 0 || !meshOk)
        {
            Console.WriteLine("Tutorial09: " + Error());
            ZP.zp_close();
            return 1;
        }

        int[] pipelines = new int[mesh.GetNumSubsets(0)];
        bool pipelinesOk = true;
        for (int subset = 0; subset < pipelines.Length; subset++)
        {
            pipelines[subset] = MakePipeline(vertexShader, pixelShader, mesh, mesh.GetPrimitiveType(mesh.GetSubset(0, subset).PrimitiveType));
            if (pipelines[subset] == 0)
            {
                pipelinesOk = false;
            }
        }

        int cbNeverChanges = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, 16);
        int cbChangesEveryFrame = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 128);

        float[] lightDir = DxMath.XMVectorSet(-0.577f, 0.577f, -0.577f, 0.0f);
        float[] cbLight = new float[4];
        cbLight[0] = lightDir[0];
        cbLight[1] = lightDir[1];
        cbLight[2] = lightDir[2];
        cbLight[3] = 1.0f;
        ZP.zp_buffer_update_f32(cbNeverChanges, 0, cbLight, 4);

        float[] world = DxMath.XMMatrixIdentity();
        float[] eye = DxMath.XMVectorSet(0.0f, 3.0f, -500.0f, 0.0f);
        float[] at = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] up = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] view = DxMath.XMMatrixLookAtLH(eye, at, up);

        int samplerLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_REPEAT,
                                                 ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, 1.0f, -1);

        if (!pipelinesOk || cbNeverChanges == 0 || cbChangesEveryFrame == 0 || samplerLinear == 0)
        {
            Console.WriteLine("Tutorial09: " + Error());
            ZP.zp_close();
            return 1;
        }

        int width = ZP.zp_width();
        int height = ZP.zp_height();
        float fAspect = width / (float)height;
        float[] projection = DxMath.XMMatrixPerspectiveFovLH(DxMath.XM_PI * 0.25f, fAspect, 0.5f, 1000.0f);

        float[] cb = new float[32];
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            float t = fixedTime >= 0.0f ? fixedTime : (float)ZP.zp_time();
            world = DxMath.XMMatrixRotationY(60.0f * DxMath.XMConvertToRadians(t));

            float[] mWorldViewProjection = DxMath.XMMatrixMultiply(DxMath.XMMatrixMultiply(world, view), projection);
            float[] mWvp = DxMath.XMMatrixTranspose(mWorldViewProjection);
            float[] mWorld = DxMath.XMMatrixTranspose(world);
            for (int i = 0; i < 16; i++)
            {
                cb[i] = mWvp[i];
                cb[16 + i] = mWorld[i];
            }
            ZP.zp_buffer_update_f32(cbChangesEveryFrame, 0, cb, cb.Length);

            srgbTarget.BeginPass(0.098039225f, 0.098039225f, 0.439215720f, 1.0f);
            ZP.zp_bind_vertex_buffer(0, mesh.GetVB(0, 0), 0);
            ZP.zp_bind_index_buffer(mesh.GetIB(0));
            ZP.zp_bind_uniform_buffer(0, cbNeverChanges, 0, 16);
            ZP.zp_bind_uniform_buffer(1, cbChangesEveryFrame, 0, 128);

            for (int subset = 0; subset < mesh.GetNumSubsets(0); subset++)
            {
                SdkSubset pSubset = mesh.GetSubset(0, subset);
                ZP.zp_bind_pipeline(pipelines[subset]);
                ZP.zp_bind_texture(0, mesh.GetDiffuseRV(pSubset.MaterialID), samplerLinear);
                ZP.zp_draw_indexed(pSubset.IndexCount, 0, 1, pSubset.VertexStart, 0);
            }
            ZP.zp_pass_close();
            srgbTarget.CopyToWindow();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("Tutorial09: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();
        }

        for (int subset = 0; subset < pipelines.Length; subset++)
        {
            ZP.zp_pipeline_destroy(pipelines[subset]);
        }
        ZP.zp_sampler_destroy(samplerLinear);
        mesh.Destroy();
        ZP.zp_buffer_destroy(cbChangesEveryFrame);
        ZP.zp_buffer_destroy(cbNeverChanges);
        ZP.zp_shader_destroy(vertexShader);
        ZP.zp_shader_destroy(pixelShader);
        srgbTarget.Destroy();
        ZP.zp_close();
        return status;
    }
}
