// Ported from DirectX SDK Samples Tutorial04.cpp (MIT, Microsoft): 3D spaces, a spinning coloured cube.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs tutorials/dx11/Tutorial04/Tutorial04.cs
//      <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]

static class Tutorial04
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
        if (!ZP.zp_open(driverType, "Direct3D 11 Tutorial 4: 3D Spaces", 800, 600, false))
        {
            Console.WriteLine("Tutorial04: " + Error());
            return 1;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        int vertexShader = ZP.zp_shader_load(dir + "/shaders/Tutorial04.vert.zps");
        int pixelShader = ZP.zp_shader_load(dir + "/shaders/Tutorial04.frag.zps");

        ZP.zp_pipeline_begin(vertexShader, pixelShader);
        ZP.zp_pipeline_vertex_buffer(0, 28, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT4, 12, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_ALWAYS);
        ZP.zp_pipeline_targets_window();
        int pipeline = ZP.zp_pipeline_make("Tutorial04");

        float[] vertices = {
            -1.0f, 1.0f, -1.0f, 0.0f, 0.0f, 1.0f, 1.0f,
            1.0f, 1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f,
            1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f,
            -1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
            -1.0f, -1.0f, -1.0f, 1.0f, 0.0f, 1.0f, 1.0f,
            1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 0.0f, 1.0f,
            1.0f, -1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
            -1.0f, -1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f,
        };
        int vertexBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, vertices.Length * 4);
        ZP.zp_buffer_update_f32(vertexBuffer, 0, vertices, vertices.Length);

        ushort[] indices = {
            3, 1, 0,
            2, 1, 3,

            0, 5, 4,
            1, 5, 0,

            3, 4, 7,
            0, 4, 3,

            1, 6, 5,
            2, 6, 1,

            2, 7, 6,
            3, 7, 2,

            6, 4, 5,
            7, 4, 6,
        };
        int indexBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_INDEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, indices.Length * 2);
        ZP.zp_buffer_update_u16(indexBuffer, 0, indices, indices.Length);

        int constantBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 192);

        if (vertexShader == 0 || pixelShader == 0 || pipeline == 0 || vertexBuffer == 0 || indexBuffer == 0 || constantBuffer == 0)
        {
            Console.WriteLine("Tutorial04: " + Error());
            ZP.zp_close();
            return 1;
        }

        int width = ZP.zp_width();
        int height = ZP.zp_height();
        float[] world = DxMath.XMMatrixIdentity();
        float[] eye = DxMath.XMVectorSet(0.0f, 1.0f, -5.0f, 0.0f);
        float[] at = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] up = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] view = DxMath.XMMatrixLookAtLH(eye, at, up);
        float[] projection = DxMath.XMMatrixPerspectiveFovLH(DxMath.XM_PIDIV2, width / (float)height, 0.01f, 100.0f);

        float[] cb = new float[48];
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            float t = fixedTime >= 0.0f ? fixedTime : (float)ZP.zp_time();
            world = DxMath.XMMatrixRotationY(t);

            float[] mWorld = DxMath.XMMatrixTranspose(world);
            float[] mView = DxMath.XMMatrixTranspose(view);
            float[] mProjection = DxMath.XMMatrixTranspose(projection);
            for (int i = 0; i < 16; i++)
            {
                cb[i] = mWorld[i];
                cb[16 + i] = mView[i];
                cb[32 + i] = mProjection[i];
            }
            ZP.zp_buffer_update_f32(constantBuffer, 0, cb, cb.Length);

            ZP.zp_pass_window(0.098039225f, 0.098039225f, 0.439215720f, 1.0f, 1.0f);
            ZP.zp_pass_open();
            ZP.zp_bind_pipeline(pipeline);
            ZP.zp_bind_vertex_buffer(0, vertexBuffer, 0);
            ZP.zp_bind_index_buffer(indexBuffer);
            ZP.zp_bind_uniform_buffer(0, constantBuffer, 0, 192);
            ZP.zp_draw_indexed(36, 0, 1, 0, 0);
            ZP.zp_pass_close();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("Tutorial04: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();
        }

        ZP.zp_pipeline_destroy(pipeline);
        ZP.zp_buffer_destroy(constantBuffer);
        ZP.zp_buffer_destroy(indexBuffer);
        ZP.zp_buffer_destroy(vertexBuffer);
        ZP.zp_shader_destroy(vertexShader);
        ZP.zp_shader_destroy(pixelShader);
        ZP.zp_close();
        return status;
    }
}
