// Ported from DirectX SDK Samples Tutorial02.cpp (MIT, Microsoft): rendering a triangle.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs tutorials/dx11/Tutorial02/Tutorial02.cs <gl|vulkan|d3d12> [frames N] [--shot file.png]

static class Tutorial02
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
        string shot = null;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
        }

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "Direct3D 11 Tutorial 2: Rendering a Triangle", 800, 600, false))
        {
            Console.WriteLine("Tutorial02: " + Error());
            return 1;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        int vertexShader = ZP.zp_shader_load(dir + "/shaders/Tutorial02.vert.zps");
        int pixelShader = ZP.zp_shader_load(dir + "/shaders/Tutorial02.frag.zps");

        ZP.zp_pipeline_begin(vertexShader, pixelShader);
        ZP.zp_pipeline_vertex_buffer(0, 12, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_ALWAYS);
        ZP.zp_pipeline_targets_window();
        int pipeline = ZP.zp_pipeline_make("Tutorial02");

        float[] vertices = {
            0.0f, 0.5f, 0.5f,
            0.5f, -0.5f, 0.5f,
            -0.5f, -0.5f, 0.5f,
        };
        int vertexBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, vertices.Length * 4);
        ZP.zp_buffer_update_f32(vertexBuffer, 0, vertices, vertices.Length);

        if (vertexShader == 0 || pixelShader == 0 || pipeline == 0 || vertexBuffer == 0)
        {
            Console.WriteLine("Tutorial02: " + Error());
            ZP.zp_close();
            return 1;
        }

        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            ZP.zp_pass_window(0.098039225f, 0.098039225f, 0.439215720f, 1.0f, 1.0f);
            ZP.zp_pass_open();
            ZP.zp_bind_pipeline(pipeline);
            ZP.zp_bind_vertex_buffer(0, vertexBuffer, 0);
            ZP.zp_draw(3, 0, 1, 0);
            ZP.zp_pass_close();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("Tutorial02: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();
        }

        ZP.zp_pipeline_destroy(pipeline);
        ZP.zp_buffer_destroy(vertexBuffer);
        ZP.zp_shader_destroy(vertexShader);
        ZP.zp_shader_destroy(pixelShader);
        ZP.zp_close();
        return status;
    }
}
