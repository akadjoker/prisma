// Ported from DirectX SDK Samples Tutorial14.cpp (MIT, Microsoft): the blend, rasterizer and depth-stencil states.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/SdkMesh.cs --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs
//      --lib tutorials/dx11/common/SrgbTarget.cs
//      tutorials/dx11/Tutorial14/Tutorial14.cs <gl|vulkan|d3d12> [frames N] [time T] [quad 0-4] [raster 0-5] [depthstencil 0-8]
//      [spin 0|1] [--shot file.png]

static class Tutorial14
{
    static string[] g_szQuadTechniques = {
        "RenderQuadSolid",
        "RenderQuadSrcAlphaAdd",
        "RenderQuadSrcAlphaSub",
        "RenderQuadSrcColorAdd",
        "RenderQuadSrcColorSub",
    };

    static string[] g_szDepthStencilModes = {
        "DepthOff/StencilOff",
        "DepthLess/StencilOff",
        "DepthGreater/StencilOff",

        "DepthOff/StencilIncOnFail",
        "DepthLess/StencilIncOnFail",
        "DepthGreater/StencilIncOnFail",

        "DepthOff/StencilIncOnPass",
        "DepthLess/StencilIncOnPass",
        "DepthGreater/StencilIncOnPass",
    };

    static string[] g_szRasterizerModes = {
        "CullOff/FillSolid",
        "CullFront/FillSolid",
        "CullBack/FillSolid",

        "CullOff/FillWire",
        "CullFront/FillWire",
        "CullBack/FillWire",
    };

    const int MAX_QUAD_TECHNIQUES = 5;
    const int MAX_DEPTH_STENCIL_MODES = 9;
    const int MAX_RASTERIZER_MODES = 6;

    const int TECHNIQUE_SCENE = 0;
    const int TECHNIQUE_QUAD_FIRST = 1;
    const int TECHNIQUE_RENDER_WITH_STENCIL = 6;

    static int g_vsScene = 0;
    static int g_psScene = 0;
    static int g_vsQuad = 0;
    static int g_vsScreenQuad = 0;
    static int g_psQuad = 0;
    static SdkMesh g_Mesh = null;
    static Dictionary<int, int> g_pipelines = new Dictionary<int, int>();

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

    static void SetRasterizerState(int mode)
    {
        bool wireframe = mode >= 3;
        int cull = ZP.ZP_CULL_NONE;
        if (mode % 3 == 1) cull = ZP.ZP_CULL_FRONT;
        else if (mode % 3 == 2) cull = ZP.ZP_CULL_BACK;
        ZP.zp_pipeline_raster(cull, ZP.ZP_FRONT_CW, wireframe);
    }

    static void SetDepthStencilState(int mode)
    {
        bool[] bDepthEnable = { false, true, true, false, true, true, false, true, true };
        bool[] bStencilEnable = { false, false, false, true, true, true, true, true, true };
        int[] compFunc = {
            ZP.ZP_COMPARE_LESS, ZP.ZP_COMPARE_LESS, ZP.ZP_COMPARE_GREATER,
            ZP.ZP_COMPARE_LESS, ZP.ZP_COMPARE_LESS, ZP.ZP_COMPARE_GREATER,
            ZP.ZP_COMPARE_LESS, ZP.ZP_COMPARE_LESS, ZP.ZP_COMPARE_GREATER,
        };
        int[] depthFailOp = {
            ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP,
            ZP.ZP_STENCIL_INCREMENT_CLAMP, ZP.ZP_STENCIL_INCREMENT_CLAMP, ZP.ZP_STENCIL_INCREMENT_CLAMP,
            ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP,
        };
        int[] passOp = {
            ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP,
            ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP,
            ZP.ZP_STENCIL_INCREMENT_CLAMP, ZP.ZP_STENCIL_INCREMENT_CLAMP, ZP.ZP_STENCIL_INCREMENT_CLAMP,
        };
        ZP.zp_pipeline_depth(bDepthEnable[mode], bDepthEnable[mode], compFunc[mode]);
        ZP.zp_pipeline_stencil(bStencilEnable[mode], ZP.ZP_COMPARE_ALWAYS, ZP.ZP_STENCIL_KEEP, depthFailOp[mode], passOp[mode], 255, 255);
    }

    static void SetBlendState(int quadMode)
    {
        if (quadMode == 0)
        {
            ZP.zp_pipeline_blend(0, false, ZP.ZP_BLEND_ONE, ZP.ZP_BLEND_ZERO, ZP.ZP_BLEND_OP_ADD, ZP.ZP_BLEND_ONE, ZP.ZP_BLEND_ZERO, ZP.ZP_BLEND_OP_ADD, ZP.ZP_COLOR_ALL);
        }
        else
        {
            int srcBlend = quadMode <= 2 ? ZP.ZP_BLEND_SRC_ALPHA : ZP.ZP_BLEND_SRC_COLOR;
            int blendOp = quadMode % 2 == 1 ? ZP.ZP_BLEND_OP_ADD : ZP.ZP_BLEND_OP_SUBTRACT;
            ZP.zp_pipeline_blend(0, true, srcBlend, ZP.ZP_BLEND_ONE, blendOp, ZP.ZP_BLEND_ZERO, ZP.ZP_BLEND_ZERO, ZP.ZP_BLEND_OP_ADD, ZP.ZP_COLOR_ALL);
        }
    }

    static int PipelineKey(int technique, int topology, int rasterMode, int depthStencilMode)
    {
        return ((topology * 7 + technique) * MAX_RASTERIZER_MODES + rasterMode) * MAX_DEPTH_STENCIL_MODES + depthStencilMode;
    }

    static int MakePipeline(int technique, int topology, int rasterMode, int depthStencilMode)
    {
        if (technique == TECHNIQUE_SCENE)
        {
            ZP.zp_pipeline_begin(g_vsScene, g_psScene);
            ZP.zp_pipeline_vertex_buffer(0, g_Mesh.GetVertexStride(0, 0), ZP.ZP_STEP_VERTEX);
            ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
            ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT3, 12, 0);
            ZP.zp_pipeline_attribute(2, ZP.ZP_VERTEX_FLOAT2, 24, 0);
            ZP.zp_pipeline_topology(topology);
            SetBlendState(0);
            SetRasterizerState(rasterMode);
            SetDepthStencilState(depthStencilMode);
        }
        else
        {
            if (technique == TECHNIQUE_RENDER_WITH_STENCIL)
            {
                ZP.zp_pipeline_begin(g_vsScreenQuad, g_psQuad);
            }
            else
            {
                ZP.zp_pipeline_begin(g_vsQuad, g_psQuad);
            }
            ZP.zp_pipeline_vertex_buffer(0, 24, ZP.ZP_STEP_VERTEX);
            ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT4, 0, 0);
            ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT2, 16, 0);
            ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLE_STRIP);
            SetRasterizerState(rasterMode);
            if (technique == TECHNIQUE_RENDER_WITH_STENCIL)
            {
                SetBlendState(0);
                ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_LESS);
                ZP.zp_pipeline_stencil(true, ZP.ZP_COMPARE_NOT_EQUAL, ZP.ZP_STENCIL_ZERO, ZP.ZP_STENCIL_KEEP, ZP.ZP_STENCIL_KEEP, 255, 0);
            }
            else
            {
                SetBlendState(technique - TECHNIQUE_QUAD_FIRST);
                SetDepthStencilState(depthStencilMode);
            }
        }
        SrgbTarget.PipelineTargets();
        return ZP.zp_pipeline_make("Tutorial14");
    }

    static bool BuildPipeline(int technique, int topology, int rasterMode, int depthStencilMode)
    {
        int pipeline = MakePipeline(technique, topology, rasterMode, depthStencilMode);
        if (pipeline == 0)
        {
            return false;
        }
        g_pipelines[PipelineKey(technique, topology, rasterMode, depthStencilMode)] = pipeline;
        return true;
    }

    static bool BuildPipelines(int rasterModes)
    {
        for (int rasterMode = 0; rasterMode < rasterModes; rasterMode++)
        {
            if (!BuildPipeline(TECHNIQUE_RENDER_WITH_STENCIL, ZP.ZP_TOPOLOGY_TRIANGLE_STRIP, rasterMode, 0))
            {
                return false;
            }
            for (int depthStencilMode = 0; depthStencilMode < MAX_DEPTH_STENCIL_MODES; depthStencilMode++)
            {
                for (int subset = 0; subset < g_Mesh.GetNumSubsets(0); subset++)
                {
                    int topology = g_Mesh.GetPrimitiveType(g_Mesh.GetSubset(0, subset).PrimitiveType);
                    if (!g_pipelines.ContainsKey(PipelineKey(TECHNIQUE_SCENE, topology, rasterMode, depthStencilMode)) &&
                        !BuildPipeline(TECHNIQUE_SCENE, topology, rasterMode, depthStencilMode))
                    {
                        return false;
                    }
                }
                for (int quad = 0; quad < MAX_QUAD_TECHNIQUES; quad++)
                {
                    if (!BuildPipeline(TECHNIQUE_QUAD_FIRST + quad, ZP.ZP_TOPOLOGY_TRIANGLE_STRIP, rasterMode, depthStencilMode))
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    static int GetPipeline(int technique, int topology, int rasterMode, int depthStencilMode)
    {
        return g_pipelines[PipelineKey(technique, topology, rasterMode, depthStencilMode)];
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        float fixedTime = -1.0f;
        string shot = null;
        int quadArg = 0;
        int rasterArg = 0;
        int depthStencilArg = 0;
        bool spinArg = true;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) fixedTime = float.Parse(args[++i]);
            else if (args[i] == "quad" && i + 1 < args.Length) quadArg = int.Parse(args[++i]);
            else if (args[i] == "raster" && i + 1 < args.Length) rasterArg = int.Parse(args[++i]);
            else if (args[i] == "depthstencil" && i + 1 < args.Length) depthStencilArg = int.Parse(args[++i]);
            else if (args[i] == "spin" && i + 1 < args.Length) spinArg = int.Parse(args[++i]) != 0;
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
        }
        if (quadArg < 0 || quadArg >= MAX_QUAD_TECHNIQUES || rasterArg < 0 || rasterArg >= MAX_RASTERIZER_MODES ||
            depthStencilArg < 0 || depthStencilArg >= MAX_DEPTH_STENCIL_MODES)
        {
            Console.WriteLine("Tutorial14: quad is 0 to 4, raster 0 to 5 and depthstencil 0 to 8");
            return 1;
        }

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "Tutorial14", 800, 600, false))
        {
            Console.WriteLine("Tutorial14: " + Error());
            return 1;
        }

        int rasterModes = ZP.zp_caps_wireframe() ? MAX_RASTERIZER_MODES : 3;
        if (rasterArg >= rasterModes)
        {
            Console.WriteLine("SKIP: Tutorial14: this backend cannot draw wireframes, so raster modes 3 to 5 are not available.");
            ZP.zp_close();
            return 0;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        SrgbTarget srgbTarget = new SrgbTarget();
        if (!srgbTarget.Create(dir))
        {
            Console.WriteLine("Tutorial14: " + Error());
            ZP.zp_close();
            return 1;
        }
        g_vsScene = ZP.zp_shader_load(dir + "/shaders/Tutorial14.vert.zps");
        g_psScene = ZP.zp_shader_load(dir + "/shaders/Tutorial14.frag.zps");
        g_vsQuad = ZP.zp_shader_load(dir + "/shaders/Tutorial14Quad.vert.zps");
        g_vsScreenQuad = ZP.zp_shader_load(dir + "/shaders/Tutorial14ScreenQuad.vert.zps");
        g_psQuad = ZP.zp_shader_load(dir + "/shaders/Tutorial14Quad.frag.zps");

        g_Mesh = new SdkMesh();
        bool meshOk = g_Mesh.Create(dir + "/../media/Tiny/tiny.sdkmesh");
        if (g_vsScene == 0 || g_psScene == 0 || g_vsQuad == 0 || g_vsScreenQuad == 0 || g_psQuad == 0 || !meshOk)
        {
            Console.WriteLine("Tutorial14: " + Error());
            ZP.zp_close();
            return 1;
        }

        int cbConstant = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, 16);
        int cbSceneFrame = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 192);
        int cbQuadFrame = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 192);

        float[] lightDir = DxMath.XMVectorSet(-0.577f, 0.577f, -0.577f, 0.0f);
        float[] cbLight = new float[4];
        cbLight[0] = lightDir[0];
        cbLight[1] = lightDir[1];
        cbLight[2] = lightDir[2];
        ZP.zp_buffer_update_f32(cbConstant, 0, cbLight, 4);

        float[] world = DxMath.XMMatrixIdentity();

        float fSize = 1.0f;
        float[] svQuad = {
            -fSize, fSize, 0.0f, 1.0f, 0.0f, 0.0f,
            fSize, fSize, 0.0f, 1.0f, 1.0f, 0.0f,
            -fSize, -fSize, 0.0f, 1.0f, 0.0f, 1.0f,
            fSize, -fSize, 0.0f, 1.0f, 1.0f, 1.0f,
        };
        int screenQuadVB = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, svQuad.Length * 4);
        ZP.zp_buffer_update_f32(screenQuadVB, 0, svQuad, svQuad.Length);

        int[] screenRV = new int[2];
        screenRV[0] = Dds.Load(dir + "/../media/misc/MarbleClouds.dds");
        screenRV[1] = Dds.Load(dir + "/../media/misc/NormTest.dds");

        ModelViewerCamera camera = new ModelViewerCamera();
        float[] eye = DxMath.XMVectorSet(0.0f, 3.0f, -800.0f, 0.0f);
        float[] at = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        camera.SetViewParams(eye, at);

        int samplerLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_REPEAT,
                                                 ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, 1.0f, -1);

        if (cbConstant == 0 || cbSceneFrame == 0 || cbQuadFrame == 0 || screenQuadVB == 0 || screenRV[0] == 0 || screenRV[1] == 0 || samplerLinear == 0)
        {
            Console.WriteLine("Tutorial14: " + Error());
            ZP.zp_close();
            return 1;
        }

        if (!BuildPipelines(rasterModes))
        {
            Console.WriteLine("Tutorial14: " + Error());
            ZP.zp_close();
            return 1;
        }

        int width = ZP.zp_width();
        int height = ZP.zp_height();
        float fAspectRatio = width / (float)height;
        camera.SetProjParams(DxMath.XM_PI / 4, fAspectRatio, 0.1f, 5000.0f);
        camera.SetWindow(width, height);
        camera.SetButtonMasks(ModelViewerCamera.MOUSE_LEFT_BUTTON, ModelViewerCamera.MOUSE_WHEEL, ModelViewerCamera.MOUSE_MIDDLE_BUTTON);

        ComboBox quadRenderMode = new ComboBox(MAX_QUAD_TECHNIQUES, quadArg, Keys.KEY_Q);
        ComboBox sceneRasterizerMode = new ComboBox(rasterModes, rasterArg, Keys.KEY_R);
        ComboBox sceneDepthStencilMode = new ComboBox(MAX_DEPTH_STENCIL_MODES, depthStencilArg, Keys.KEY_S);
        CheckBox toggleSpin = new CheckBox(spinArg);
        bool g_bSpinning = toggleSpin.Checked;
        Console.WriteLine("(Q)uad Render Mode: " + g_szQuadTechniques[quadRenderMode.Selected]);
        Console.WriteLine("Scene (R)asterizer Mode: " + g_szRasterizerModes[sceneRasterizerMode.Selected]);
        Console.WriteLine("Scene Depth/(S)tencil Mode: " + g_szDepthStencilModes[sceneDepthStencilMode.Selected]);
        Console.WriteLine("Toggle Spinning: " + (g_bSpinning ? "on" : "off"));

        float[] cb = new float[48];
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            if (quadRenderMode.HandleKeyboard())
            {
                Console.WriteLine("(Q)uad Render Mode: " + g_szQuadTechniques[quadRenderMode.Selected]);
            }
            if (sceneRasterizerMode.HandleKeyboard())
            {
                Console.WriteLine("Scene (R)asterizer Mode: " + g_szRasterizerModes[sceneRasterizerMode.Selected]);
            }
            if (sceneDepthStencilMode.HandleKeyboard())
            {
                Console.WriteLine("Scene Depth/(S)tencil Mode: " + g_szDepthStencilModes[sceneDepthStencilMode.Selected]);
            }
            if (toggleSpin.HandleKeyboard())
            {
                g_bSpinning = toggleSpin.Checked;
                Console.WriteLine("Toggle Spinning: " + (g_bSpinning ? "on" : "off"));
            }

            camera.Poll();
            camera.FrameMove();

            float t = fixedTime >= 0.0f ? fixedTime : (float)ZP.zp_time();
            if (g_bSpinning)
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
            float[] tView = DxMath.XMMatrixTranspose(mView);
            float[] tProj = DxMath.XMMatrixTranspose(mProj);
            float[] tWorld = DxMath.XMMatrixTranspose(world);
            for (int i = 0; i < 16; i++)
            {
                cb[i] = tWorld[i];
                cb[16 + i] = tView[i];
                cb[32 + i] = tProj[i];
            }
            ZP.zp_buffer_update_f32(cbSceneFrame, 0, cb, cb.Length);

            float[] mWorld = DxMath.XMMatrixTranspose(DxMath.XMMatrixScaling(150.0f, 150.0f, 1.0f));
            for (int i = 0; i < 16; i++)
            {
                cb[i] = mWorld[i];
            }
            ZP.zp_buffer_update_f32(cbQuadFrame, 0, cb, cb.Length);

            int rasterMode = sceneRasterizerMode.Selected;
            int depthStencilMode = sceneDepthStencilMode.Selected;

            srgbTarget.BeginPass(0.098039225f, 0.098039225f, 0.439215720f, 1.0f);
            ZP.zp_set_stencil_reference(0);
            ZP.zp_bind_uniform_buffer(0, cbConstant, 0, 16);

            ZP.zp_bind_vertex_buffer(0, g_Mesh.GetVB(0, 0), 0);
            ZP.zp_bind_index_buffer(g_Mesh.GetIB(0));
            ZP.zp_bind_uniform_buffer(1, cbSceneFrame, 0, 192);
            for (int subset = 0; subset < g_Mesh.GetNumSubsets(0); subset++)
            {
                SdkSubset pSubset = g_Mesh.GetSubset(0, subset);
                int topology = g_Mesh.GetPrimitiveType(pSubset.PrimitiveType);
                ZP.zp_bind_pipeline(GetPipeline(TECHNIQUE_SCENE, topology, rasterMode, depthStencilMode));
                ZP.zp_bind_texture(0, g_Mesh.GetDiffuseRV(pSubset.MaterialID), samplerLinear);
                ZP.zp_draw_indexed(pSubset.IndexCount, 0, 1, pSubset.VertexStart, 0);
            }

            ZP.zp_bind_vertex_buffer(0, screenQuadVB, 0);
            ZP.zp_bind_uniform_buffer(1, cbQuadFrame, 0, 192);
            ZP.zp_bind_pipeline(GetPipeline(TECHNIQUE_QUAD_FIRST + quadRenderMode.Selected, ZP.ZP_TOPOLOGY_TRIANGLE_STRIP, rasterMode, depthStencilMode));
            ZP.zp_bind_texture(0, screenRV[0], samplerLinear);
            ZP.zp_draw(4, 0, 1, 0);

            ZP.zp_bind_pipeline(GetPipeline(TECHNIQUE_RENDER_WITH_STENCIL, ZP.ZP_TOPOLOGY_TRIANGLE_STRIP, rasterMode, 0));
            ZP.zp_bind_texture(0, screenRV[1], samplerLinear);
            ZP.zp_draw(4, 0, 1, 0);
            ZP.zp_pass_close();
            srgbTarget.CopyToWindow();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("Tutorial14: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();
        }

        foreach (KeyValuePair<int, int> pipeline in g_pipelines)
        {
            ZP.zp_pipeline_destroy(pipeline.Value);
        }
        ZP.zp_sampler_destroy(samplerLinear);
        ZP.zp_texture_destroy(screenRV[1]);
        ZP.zp_texture_destroy(screenRV[0]);
        ZP.zp_buffer_destroy(screenQuadVB);
        g_Mesh.Destroy();
        ZP.zp_buffer_destroy(cbQuadFrame);
        ZP.zp_buffer_destroy(cbSceneFrame);
        ZP.zp_buffer_destroy(cbConstant);
        ZP.zp_shader_destroy(g_vsScene);
        ZP.zp_shader_destroy(g_psScene);
        ZP.zp_shader_destroy(g_vsQuad);
        ZP.zp_shader_destroy(g_vsScreenQuad);
        ZP.zp_shader_destroy(g_psQuad);
        srgbTarget.Destroy();
        ZP.zp_close();
        return status;
    }
}
