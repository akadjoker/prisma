// Ported from DirectX SDK Samples Tutorial10.cpp (MIT, Microsoft): a camera, a slider and a check box through DXUT.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/SdkMesh.cs --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs
//      --lib tutorials/dx11/common/SrgbTarget.cs
//      tutorials/dx11/Tutorial10/Tutorial10.cs <gl|vulkan|d3d12> [frames N] [time T] [puffiness 0-20] [spin 0|1] [--shot file.png]

static class Tutorial10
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
        return ZP.zp_pipeline_make("Tutorial10");
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        float fixedTime = -1.0f;
        string shot = null;
        float puffinessArg = 0.0f;
        bool spinArg = true;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) fixedTime = float.Parse(args[++i]);
            else if (args[i] == "puffiness" && i + 1 < args.Length) puffinessArg = float.Parse(args[++i]);
            else if (args[i] == "spin" && i + 1 < args.Length) spinArg = int.Parse(args[++i]) != 0;
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
        }

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "Tutorial10", 800, 600, false))
        {
            Console.WriteLine("Tutorial10: " + Error());
            return 1;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        SrgbTarget srgbTarget = new SrgbTarget();
        if (!srgbTarget.Create(dir))
        {
            Console.WriteLine("Tutorial10: " + Error());
            ZP.zp_close();
            return 1;
        }
        int vertexShader = ZP.zp_shader_load(dir + "/shaders/Tutorial10.vert.zps");
        int pixelShader = ZP.zp_shader_load(dir + "/shaders/Tutorial10.frag.zps");

        SdkMesh mesh = new SdkMesh();
        bool meshOk = mesh.Create(dir + "/../media/Tiny/tiny.sdkmesh");
        if (vertexShader == 0 || pixelShader == 0 || !meshOk)
        {
            Console.WriteLine("Tutorial10: " + Error());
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
        int cbChangesEveryFrame = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 144);

        float[] lightDir = DxMath.XMVectorSet(-0.577f, 0.577f, -0.577f, 0.0f);
        float[] cbLight = new float[4];
        cbLight[0] = lightDir[0];
        cbLight[1] = lightDir[1];
        cbLight[2] = lightDir[2];
        cbLight[3] = 1.0f;
        ZP.zp_buffer_update_f32(cbNeverChanges, 0, cbLight, 4);

        float[] world = DxMath.XMMatrixIdentity();
        ModelViewerCamera camera = new ModelViewerCamera();
        float[] eye = DxMath.XMVectorSet(0.0f, 3.0f, -800.0f, 0.0f);
        float[] at = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        camera.SetViewParams(eye, at);
        camera.ResetKey = Keys.KEY_BACKSPACE;

        int samplerLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_REPEAT,
                                                 ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, 1.0f, -1);

        if (!pipelinesOk || cbNeverChanges == 0 || cbChangesEveryFrame == 0 || samplerLinear == 0)
        {
            Console.WriteLine("Tutorial10: " + Error());
            ZP.zp_close();
            return 1;
        }

        int width = ZP.zp_width();
        int height = ZP.zp_height();
        float fAspect = width / (float)height;
        camera.SetProjParams(DxMath.XM_PI / 4, fAspect, 0.1f, 1000.0f);
        camera.SetWindow(width, height);
        camera.SetButtonMasks(ModelViewerCamera.MOUSE_LEFT_BUTTON, ModelViewerCamera.MOUSE_WHEEL, ModelViewerCamera.MOUSE_MIDDLE_BUTTON);

        Slider puffScale = new Slider(0, 2000, (int)(puffinessArg * 100.0f + 0.5f));
        CheckBox toggleSpin = new CheckBox(spinArg);
        float fModelPuffiness = puffScale.Value * 0.01f;
        bool bSpinning = toggleSpin.Checked;
        Console.WriteLine($"Puffiness: {fModelPuffiness:F2}");
        Console.WriteLine("Toggle Spinning: " + (bSpinning ? "on" : "off"));

        float[] cb = new float[36];
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            if (puffScale.HandleKeyboard())
            {
                fModelPuffiness = puffScale.Value * 0.01f;
                Console.WriteLine($"Puffiness: {fModelPuffiness:F2}");
            }
            if (toggleSpin.HandleKeyboard())
            {
                bSpinning = toggleSpin.Checked;
                Console.WriteLine("Toggle Spinning: " + (bSpinning ? "on" : "off"));
            }

            camera.Poll();
            camera.FrameMove();

            float t = fixedTime >= 0.0f ? fixedTime : (float)ZP.zp_time();
            if (bSpinning)
            {
                world = DxMath.XMMatrixRotationY(60.0f * DxMath.XMConvertToRadians(t));
            }
            else
            {
                world = DxMath.XMMatrixRotationY(DxMath.XMConvertToRadians(180.0f));
            }

            float[] mRot = DxMath.XMMatrixRotationX(DxMath.XMConvertToRadians(-90.0f));
            world = DxMath.XMMatrixMultiply(mRot, world);

            float[] mView = camera.GetViewMatrix();
            float[] mProj = camera.GetProjMatrix();
            float[] mWorldViewProjection = DxMath.XMMatrixMultiply(DxMath.XMMatrixMultiply(world, mView), mProj);
            float[] mWvp = DxMath.XMMatrixTranspose(mWorldViewProjection);
            float[] mWorld = DxMath.XMMatrixTranspose(world);
            for (int i = 0; i < 16; i++)
            {
                cb[i] = mWvp[i];
                cb[16 + i] = mWorld[i];
            }
            cb[32] = fModelPuffiness;
            ZP.zp_buffer_update_f32(cbChangesEveryFrame, 0, cb, cb.Length);

            srgbTarget.BeginPass(0.098039225f, 0.098039225f, 0.439215720f, 1.0f);
            ZP.zp_bind_vertex_buffer(0, mesh.GetVB(0, 0), 0);
            ZP.zp_bind_index_buffer(mesh.GetIB(0));
            ZP.zp_bind_uniform_buffer(0, cbNeverChanges, 0, 16);
            ZP.zp_bind_uniform_buffer(1, cbChangesEveryFrame, 0, 144);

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
                    Console.WriteLine("Tutorial10: " + Error());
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
