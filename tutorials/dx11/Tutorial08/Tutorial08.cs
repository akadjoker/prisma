// Ported from DirectX SDK Samples Tutorial08.cpp (MIT, Microsoft): a first look at DXUT, with a textured cube.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/SrgbTarget.cs
//      tutorials/dx11/Tutorial08/Tutorial08.cs <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]

static class Tutorial08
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
        if (!ZP.zp_open(driverType, "Tutorial08", 800, 600, false))
        {
            Console.WriteLine("Tutorial08: " + Error());
            return 1;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        SrgbTarget srgbTarget = new SrgbTarget();
        if (!srgbTarget.Create(dir))
        {
            Console.WriteLine("Tutorial08: " + Error());
            ZP.zp_close();
            return 1;
        }
        int vertexShader = ZP.zp_shader_load(dir + "/shaders/Tutorial08.vert.zps");
        int pixelShader = ZP.zp_shader_load(dir + "/shaders/Tutorial08.frag.zps");

        ZP.zp_pipeline_begin(vertexShader, pixelShader);
        ZP.zp_pipeline_vertex_buffer(0, 20, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT2, 12, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        SrgbTarget.PipelineTargets();
        int pipeline = ZP.zp_pipeline_make("Tutorial08");

        float[] vertices = {
            -1.0f, 1.0f, -1.0f, 1.0f, 0.0f,
            1.0f, 1.0f, -1.0f, 0.0f, 0.0f,
            1.0f, 1.0f, 1.0f, 0.0f, 1.0f,
            -1.0f, 1.0f, 1.0f, 1.0f, 1.0f,

            -1.0f, -1.0f, -1.0f, 0.0f, 0.0f,
            1.0f, -1.0f, -1.0f, 1.0f, 0.0f,
            1.0f, -1.0f, 1.0f, 1.0f, 1.0f,
            -1.0f, -1.0f, 1.0f, 0.0f, 1.0f,

            -1.0f, -1.0f, 1.0f, 0.0f, 1.0f,
            -1.0f, -1.0f, -1.0f, 1.0f, 1.0f,
            -1.0f, 1.0f, -1.0f, 1.0f, 0.0f,
            -1.0f, 1.0f, 1.0f, 0.0f, 0.0f,

            1.0f, -1.0f, 1.0f, 1.0f, 1.0f,
            1.0f, -1.0f, -1.0f, 0.0f, 1.0f,
            1.0f, 1.0f, -1.0f, 0.0f, 0.0f,
            1.0f, 1.0f, 1.0f, 1.0f, 0.0f,

            -1.0f, -1.0f, -1.0f, 0.0f, 1.0f,
            1.0f, -1.0f, -1.0f, 1.0f, 1.0f,
            1.0f, 1.0f, -1.0f, 1.0f, 0.0f,
            -1.0f, 1.0f, -1.0f, 0.0f, 0.0f,

            -1.0f, -1.0f, 1.0f, 1.0f, 1.0f,
            1.0f, -1.0f, 1.0f, 0.0f, 1.0f,
            1.0f, 1.0f, 1.0f, 0.0f, 0.0f,
            -1.0f, 1.0f, 1.0f, 1.0f, 0.0f,
        };
        int vertexBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, vertices.Length * 4);
        ZP.zp_buffer_update_f32(vertexBuffer, 0, vertices, vertices.Length);

        int[] indices = {
            3, 1, 0,
            2, 1, 3,

            6, 4, 5,
            7, 4, 6,

            11, 9, 8,
            10, 9, 11,

            14, 12, 13,
            15, 12, 14,

            19, 17, 16,
            18, 17, 19,

            22, 20, 21,
            23, 20, 22,
        };
        int indexBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_INDEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U32, indices.Length * 4);
        ZP.zp_buffer_update_i32(indexBuffer, 0, indices, indices.Length);

        int cbChangesEveryFrame = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 144);

        float[] world = DxMath.XMMatrixIdentity();
        float[] eye = DxMath.XMVectorSet(0.0f, 3.0f, -6.0f, 0.0f);
        float[] at = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] up = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] view = DxMath.XMMatrixLookAtLH(eye, at, up);

        int textureRV = Dds.Load(dir + "/../media/misc/seafloor.dds");
        int samplerLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_REPEAT,
                                                 ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, 1.0f, -1);

        if (vertexShader == 0 || pixelShader == 0 || pipeline == 0 || vertexBuffer == 0 || indexBuffer == 0 ||
            cbChangesEveryFrame == 0 || textureRV == 0 || samplerLinear == 0)
        {
            Console.WriteLine("Tutorial08: " + Error());
            ZP.zp_close();
            return 1;
        }

        int width = ZP.zp_width();
        int height = ZP.zp_height();
        float fAspect = width / (float)height;
        float[] projection = DxMath.XMMatrixPerspectiveFovLH(DxMath.XM_PI * 0.25f, fAspect, 0.1f, 100.0f);

        float[] vMeshColor = DxMath.XMVectorSet(0.7f, 0.7f, 0.7f, 1.0f);
        float[] cb = new float[36];
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            float t = fixedTime >= 0.0f ? fixedTime : (float)ZP.zp_time();
            world = DxMath.XMMatrixRotationY(60.0f * DxMath.XMConvertToRadians(t));

            vMeshColor[0] = (MathF.Sin(t * 1.0f) + 1.0f) * 0.5f;
            vMeshColor[1] = (MathF.Cos(t * 3.0f) + 1.0f) * 0.5f;
            vMeshColor[2] = (MathF.Sin(t * 5.0f) + 1.0f) * 0.5f;

            float[] mWorldViewProjection = DxMath.XMMatrixMultiply(DxMath.XMMatrixMultiply(world, view), projection);
            float[] mWvp = DxMath.XMMatrixTranspose(mWorldViewProjection);
            float[] mWorld = DxMath.XMMatrixTranspose(world);
            for (int i = 0; i < 16; i++)
            {
                cb[i] = mWvp[i];
                cb[16 + i] = mWorld[i];
            }
            for (int i = 0; i < 4; i++)
            {
                cb[32 + i] = vMeshColor[i];
            }
            ZP.zp_buffer_update_f32(cbChangesEveryFrame, 0, cb, cb.Length);

            srgbTarget.BeginPass(0.098039225f, 0.098039225f, 0.439215720f, 1.0f);
            ZP.zp_bind_pipeline(pipeline);
            ZP.zp_bind_vertex_buffer(0, vertexBuffer, 0);
            ZP.zp_bind_index_buffer(indexBuffer);
            ZP.zp_bind_uniform_buffer(0, cbChangesEveryFrame, 0, 144);
            ZP.zp_bind_texture(0, textureRV, samplerLinear);
            ZP.zp_draw_indexed(36, 0, 1, 0, 0);
            ZP.zp_pass_close();
            srgbTarget.CopyToWindow();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("Tutorial08: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();
        }

        ZP.zp_pipeline_destroy(pipeline);
        ZP.zp_sampler_destroy(samplerLinear);
        ZP.zp_texture_destroy(textureRV);
        ZP.zp_buffer_destroy(cbChangesEveryFrame);
        ZP.zp_buffer_destroy(indexBuffer);
        ZP.zp_buffer_destroy(vertexBuffer);
        ZP.zp_shader_destroy(vertexShader);
        ZP.zp_shader_destroy(pixelShader);
        srgbTarget.Destroy();
        ZP.zp_close();
        return status;
    }
}
