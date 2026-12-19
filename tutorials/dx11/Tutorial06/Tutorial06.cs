// Ported from DirectX SDK Samples Tutorial06.cpp (MIT, Microsoft): lighting, a cube lit by two directional lights.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs tutorials/dx11/Tutorial06/Tutorial06.cs
//      <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]

static class Tutorial06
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

    static void Fill(float[] cb, float[] mWorld, float[] mView, float[] mProjection, float[][] lightDirs, float[][] lightColors, float[] outputColor)
    {
        for (int i = 0; i < 16; i++)
        {
            cb[i] = mWorld[i];
            cb[16 + i] = mView[i];
            cb[32 + i] = mProjection[i];
        }
        for (int i = 0; i < 4; i++)
        {
            cb[48 + i] = lightDirs[0][i];
            cb[52 + i] = lightDirs[1][i];
            cb[56 + i] = lightColors[0][i];
            cb[60 + i] = lightColors[1][i];
            cb[64 + i] = outputColor[i];
        }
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
        if (!ZP.zp_open(driverType, "Direct3D 11 Tutorial 6", 800, 600, false))
        {
            Console.WriteLine("Tutorial06: " + Error());
            return 1;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        int vertexShader = ZP.zp_shader_load(dir + "/shaders/Tutorial06.vert.zps");
        int pixelShader = ZP.zp_shader_load(dir + "/shaders/Tutorial06.frag.zps");
        int pixelShaderSolid = ZP.zp_shader_load(dir + "/shaders/Tutorial06Solid.frag.zps");

        ZP.zp_pipeline_begin(vertexShader, pixelShader);
        ZP.zp_pipeline_vertex_buffer(0, 24, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT3, 12, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        ZP.zp_pipeline_targets_window();
        int pipeline = ZP.zp_pipeline_make("Tutorial06");

        ZP.zp_pipeline_begin(vertexShader, pixelShaderSolid);
        ZP.zp_pipeline_vertex_buffer(0, 24, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT3, 12, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        ZP.zp_pipeline_targets_window();
        int pipelineSolid = ZP.zp_pipeline_make("Tutorial06Solid");

        float[] vertices = {
            -1.0f, 1.0f, -1.0f, 0.0f, 1.0f, 0.0f,
            1.0f, 1.0f, -1.0f, 0.0f, 1.0f, 0.0f,
            1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f,
            -1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f,

            -1.0f, -1.0f, -1.0f, 0.0f, -1.0f, 0.0f,
            1.0f, -1.0f, -1.0f, 0.0f, -1.0f, 0.0f,
            1.0f, -1.0f, 1.0f, 0.0f, -1.0f, 0.0f,
            -1.0f, -1.0f, 1.0f, 0.0f, -1.0f, 0.0f,

            -1.0f, -1.0f, 1.0f, -1.0f, 0.0f, 0.0f,
            -1.0f, -1.0f, -1.0f, -1.0f, 0.0f, 0.0f,
            -1.0f, 1.0f, -1.0f, -1.0f, 0.0f, 0.0f,
            -1.0f, 1.0f, 1.0f, -1.0f, 0.0f, 0.0f,

            1.0f, -1.0f, 1.0f, 1.0f, 0.0f, 0.0f,
            1.0f, -1.0f, -1.0f, 1.0f, 0.0f, 0.0f,
            1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 0.0f,
            1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f,

            -1.0f, -1.0f, -1.0f, 0.0f, 0.0f, -1.0f,
            1.0f, -1.0f, -1.0f, 0.0f, 0.0f, -1.0f,
            1.0f, 1.0f, -1.0f, 0.0f, 0.0f, -1.0f,
            -1.0f, 1.0f, -1.0f, 0.0f, 0.0f, -1.0f,

            -1.0f, -1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
            1.0f, -1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
            1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
            -1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
        };
        int vertexBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, vertices.Length * 4);
        ZP.zp_buffer_update_f32(vertexBuffer, 0, vertices, vertices.Length);

        ushort[] indices = {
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
        int indexBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_INDEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, indices.Length * 2);
        ZP.zp_buffer_update_u16(indexBuffer, 0, indices, indices.Length);

        int constantBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 272);
        int constantBufferLight0 = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 272);
        int constantBufferLight1 = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 272);

        if (vertexShader == 0 || pixelShader == 0 || pixelShaderSolid == 0 || pipeline == 0 || pipelineSolid == 0 || vertexBuffer == 0 ||
            indexBuffer == 0 || constantBuffer == 0 || constantBufferLight0 == 0 || constantBufferLight1 == 0)
        {
            Console.WriteLine("Tutorial06: " + Error());
            ZP.zp_close();
            return 1;
        }

        int width = ZP.zp_width();
        int height = ZP.zp_height();
        float[] world = DxMath.XMMatrixIdentity();
        float[] eye = DxMath.XMVectorSet(0.0f, 4.0f, -10.0f, 0.0f);
        float[] at = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] up = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] view = DxMath.XMMatrixLookAtLH(eye, at, up);
        float[] projection = DxMath.XMMatrixPerspectiveFovLH(DxMath.XM_PIDIV4, width / (float)height, 0.01f, 100.0f);

        float[] cb = new float[68];
        float[][] cbLight = new float[2][];
        cbLight[0] = new float[68];
        cbLight[1] = new float[68];
        int[] constantBufferLights = new int[2];
        constantBufferLights[0] = constantBufferLight0;
        constantBufferLights[1] = constantBufferLight1;
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            float t = fixedTime >= 0.0f ? fixedTime : (float)ZP.zp_time();
            world = DxMath.XMMatrixRotationY(t);

            float[][] vLightDirs = new float[2][];
            vLightDirs[0] = DxMath.XMVectorSet(-0.577f, 0.577f, -0.577f, 1.0f);
            vLightDirs[1] = DxMath.XMVectorSet(0.0f, 0.0f, -1.0f, 1.0f);
            float[][] vLightColors = new float[2][];
            vLightColors[0] = DxMath.XMVectorSet(0.5f, 0.5f, 0.5f, 1.0f);
            vLightColors[1] = DxMath.XMVectorSet(0.5f, 0.0f, 0.0f, 1.0f);

            float[] mRotate = DxMath.XMMatrixRotationY(-2.0f * t);
            vLightDirs[1] = DxMath.XMVector3Transform(vLightDirs[1], mRotate);

            float[] mView = DxMath.XMMatrixTranspose(view);
            float[] mProjection = DxMath.XMMatrixTranspose(projection);
            Fill(cb, DxMath.XMMatrixTranspose(world), mView, mProjection, vLightDirs, vLightColors, DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f));
            ZP.zp_buffer_update_f32(constantBuffer, 0, cb, cb.Length);

            for (int m = 0; m < 2; m++)
            {
                float[] lightDir = vLightDirs[m];
                float[] mLight = DxMath.XMMatrixTranslationFromVector(
                    DxMath.XMVectorSet(5.0f * lightDir[0], 5.0f * lightDir[1], 5.0f * lightDir[2], 5.0f * lightDir[3]));
                float[] mLightScale = DxMath.XMMatrixScaling(0.2f, 0.2f, 0.2f);
                mLight = DxMath.XMMatrixMultiply(mLightScale, mLight);
                Fill(cbLight[m], DxMath.XMMatrixTranspose(mLight), mView, mProjection, vLightDirs, vLightColors, vLightColors[m]);
                ZP.zp_buffer_update_f32(constantBufferLights[m], 0, cbLight[m], cbLight[m].Length);
            }

            ZP.zp_pass_window(0.098039225f, 0.098039225f, 0.439215720f, 1.0f, 1.0f);
            ZP.zp_pass_open();
            ZP.zp_bind_pipeline(pipeline);
            ZP.zp_bind_vertex_buffer(0, vertexBuffer, 0);
            ZP.zp_bind_index_buffer(indexBuffer);
            ZP.zp_bind_uniform_buffer(0, constantBuffer, 0, 272);
            ZP.zp_draw_indexed(36, 0, 1, 0, 0);

            ZP.zp_bind_pipeline(pipelineSolid);
            ZP.zp_bind_vertex_buffer(0, vertexBuffer, 0);
            ZP.zp_bind_index_buffer(indexBuffer);
            for (int m = 0; m < 2; m++)
            {
                ZP.zp_bind_uniform_buffer(0, constantBufferLights[m], 0, 272);
                ZP.zp_draw_indexed(36, 0, 1, 0, 0);
            }
            ZP.zp_pass_close();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("Tutorial06: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();
        }

        ZP.zp_pipeline_destroy(pipelineSolid);
        ZP.zp_pipeline_destroy(pipeline);
        ZP.zp_buffer_destroy(constantBufferLight1);
        ZP.zp_buffer_destroy(constantBufferLight0);
        ZP.zp_buffer_destroy(constantBuffer);
        ZP.zp_buffer_destroy(indexBuffer);
        ZP.zp_buffer_destroy(vertexBuffer);
        ZP.zp_shader_destroy(vertexShader);
        ZP.zp_shader_destroy(pixelShader);
        ZP.zp_shader_destroy(pixelShaderSolid);
        ZP.zp_close();
        return status;
    }
}
