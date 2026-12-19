// Ported from DirectX SDK Samples ContactHardeningShadows11.cpp and ContactHardeningShadows11.hlsl (MIT, Microsoft): contact hardening shadows.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/SdkMesh.cs --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs
//      --lib tutorials/dx11/common/SrgbTarget.cs --lib tutorials/dx11/common/XnaCollision.cs --lib tutorials/dx11/common/Jpeg.cs
//      tutorials/dx11/shadows/ContactHardeningShadows11/ContactHardeningShadows11.cs <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]
//      [sunwidth 0-100] [lightyaw DEG] [lightpitch DEG]

static class ContactHardeningShadows11
{
    const float g_fShadowMapWidth = 1024.0f;
    const float g_fShadowMapHeight = 1024.0f;
    const int CB_FLOATS = 44;

    static FirstPersonCamera g_Camera;
    static ModelViewerCamera g_LCamera;
    static SdkMesh g_SceneMesh = new SdkMesh();
    static SdkMesh g_Poles = new SdkMesh();

    static float g_fSunWidth = 2.0f;
    static int sunSlider = 66;
    static bool g_bGuiVisible = true;
    static bool g_bLeftButtonDown = false;
    static bool g_bRightButtonDown = false;
    static bool g_bMiddleButtonDown = false;

    static int shadowTexture = 0;
    static int samplePoint = 0;
    static int sampleLinear = 0;
    static int samplePointCmp = 0;
    static int cbShadow = 0;
    static int cbScene = 0;
    static int sceneVS = 0;
    static int scenePS = 0;
    static int smVS = 0;
    static Dictionary<int, int> shadowPipelines = new Dictionary<int, int>();
    static Dictionary<int, int> scenePipelines = new Dictionary<int, int>();
    static int shadowQuery = 0;
    static int sceneQuery = 0;
    static double shadowNs = 0.0;
    static int shadowSamples = 0;
    static double sceneNs = 0.0;
    static int sceneSamples = 0;
    static bool failed = false;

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

    static void SetSunWidth(int value)
    {
        if (value < 0) value = 0;
        if (value > 100) value = 100;
        sunSlider = value;
        g_fSunWidth = ((float)value / 100.0f) * 3.0f;
    }

    static void MouseProc(bool bLeftButtonDown, bool bRightButtonDown, bool bMiddleButtonDown)
    {
        bool bOldLeftButtonDown = g_bLeftButtonDown;
        bool bOldRightButtonDown = g_bRightButtonDown;
        bool bOldMiddleButtonDown = g_bMiddleButtonDown;
        g_bLeftButtonDown = bLeftButtonDown;
        g_bMiddleButtonDown = bMiddleButtonDown;
        g_bRightButtonDown = bRightButtonDown;

        if (bOldLeftButtonDown && !g_bLeftButtonDown)
            g_Camera.SetEnablePositionMovement(false);
        else if (!bOldLeftButtonDown && g_bLeftButtonDown)
            g_Camera.SetEnablePositionMovement(true);

        if (!bOldRightButtonDown && g_bRightButtonDown)
        {
            g_Camera.SetEnablePositionMovement(false);
        }

        if (!bOldMiddleButtonDown && g_bMiddleButtonDown)
        {
            g_Camera.SetEnablePositionMovement(false);
        }

        if (!g_bLeftButtonDown && !g_bRightButtonDown && !g_bMiddleButtonDown)
            g_Camera.SetEnablePositionMovement(true);
    }

    static void HandleControls()
    {
        MouseProc(ZP.zp_mouse_down(0), ZP.zp_mouse_down(1), ZP.zp_mouse_down(2));

        if (ZP.zp_key_released(Keys.KEY_G))
        {
            g_bGuiVisible = g_bGuiVisible ? false : true;
            Console.WriteLine(g_bGuiVisible ? "GUI: on" : "GUI: off");
        }

        int step = ZP.zp_key_down(Keys.KEY_LEFT_SHIFT) ? 10 : 1;
        if (Keys.Down(Keys.KEY_X))
        {
            SetSunWidth(sunSlider + step);
            Console.WriteLine($"SunWidth = {g_fSunWidth:F2}");
        }
        if (Keys.Down(Keys.KEY_Z))
        {
            SetSunWidth(sunSlider - step);
            Console.WriteLine($"SunWidth = {g_fSunWidth:F2}");
        }
    }

    static int MakeShadowPipeline(int stride)
    {
        ZP.zp_pipeline_begin(smVS, 0);
        ZP.zp_pipeline_vertex_buffer(0, stride, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        ZP.zp_pipeline_target_depth(ZP.ZP_FORMAT_DEPTH32F);
        return ZP.zp_pipeline_make("CHS Shadow");
    }

    static int MakeScenePipeline(int stride)
    {
        ZP.zp_pipeline_begin(sceneVS, scenePS);
        ZP.zp_pipeline_vertex_buffer(0, stride, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT3, 12, 0);
        ZP.zp_pipeline_attribute(2, ZP.ZP_VERTEX_FLOAT2, 24, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_BACK, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        ZP.zp_pipeline_targets_window();
        return ZP.zp_pipeline_make("CHS Scene");
    }

    static void MakePipelines(SdkMesh mesh)
    {
        List<int> strides = mesh.GetVertexStrides();
        for (int i = 0; i < strides.Count; i++)
        {
            if (!shadowPipelines.ContainsKey(strides[i]))
            {
                int pipeline = MakeShadowPipeline(strides[i]);
                if (pipeline == 0) failed = true;
                shadowPipelines[strides[i]] = pipeline;
            }
            if (!scenePipelines.ContainsKey(strides[i]))
            {
                int pipeline = MakeScenePipeline(strides[i]);
                if (pipeline == 0) failed = true;
                scenePipelines[strides[i]] = pipeline;
            }
        }
    }

    static bool OnD3D11CreateDevice(string dir)
    {
        shadowTexture = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_DEPTH32F, (int)g_fShadowMapWidth, (int)g_fShadowMapHeight, 1, 1, 1, ZP.ZP_TEXTURE_RENDER_TARGET | ZP.ZP_TEXTURE_SAMPLED);

        cbShadow = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, CB_FLOATS * 4);
        cbScene = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, CB_FLOATS * 4);

        if (!g_SceneMesh.Create(dir + "/../../media/ColumnScene/scene.sdkmesh", false))
        {
            return false;
        }
        if (!g_Poles.Create(dir + "/../../media/ColumnScene/Poles.sdkmesh", false))
        {
            return false;
        }

        float[] vecEye = DxMath.XMVectorSet(0.95f, 5.83f, -14.48f, 0.0f);
        float[] vecAt = DxMath.XMVectorSet(0.90f, 5.44f, -13.56f, 0.0f);
        g_Camera.SetViewParams(vecEye, vecAt);
        float[] vecEyeL = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
        float[] vecAtL = DxMath.XMVectorSet(0.0f, -0.5f, 1.0f, 0.0f);
        g_LCamera.SetViewParams(vecEyeL, vecAtL);

        samplePointCmp = ZP.zp_sampler_create(ZP.ZP_FILTER_NEAREST, ZP.ZP_FILTER_NEAREST, ZP.ZP_MIP_NEAREST, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, 1.0f, ZP.ZP_COMPARE_LESS_EQUAL);
        samplePoint = ZP.zp_sampler_create(ZP.ZP_FILTER_NEAREST, ZP.ZP_FILTER_NEAREST, ZP.ZP_MIP_NEAREST, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, 1.0f, -1);
        sampleLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, 1.0f, -1);

        sceneVS = ZP.zp_shader_load(dir + "/shaders/ContactHardeningShadows11.vert.zps");
        scenePS = ZP.zp_shader_load(dir + "/shaders/ContactHardeningShadows11.frag.zps");
        smVS = ZP.zp_shader_load(dir + "/shaders/ContactHardeningShadows11SM.vert.zps");

        if (ZP.zp_caps_timer_queries())
        {
            shadowQuery = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            sceneQuery = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
        }

        return shadowTexture != 0 && cbShadow != 0 && cbScene != 0 && samplePointCmp != 0 && samplePoint != 0 && sampleLinear != 0 && sceneVS != 0 && scenePS != 0 && smVS != 0;
    }

    static void OnD3D11DestroyDevice()
    {
        g_SceneMesh.Destroy();
        g_Poles.Destroy();
        foreach (KeyValuePair<int, int> pair in shadowPipelines)
            ZP.zp_pipeline_destroy(pair.Value);
        foreach (KeyValuePair<int, int> pair in scenePipelines)
            ZP.zp_pipeline_destroy(pair.Value);
        if (shadowTexture != 0) ZP.zp_texture_destroy(shadowTexture);
        if (cbShadow != 0) ZP.zp_buffer_destroy(cbShadow);
        if (cbScene != 0) ZP.zp_buffer_destroy(cbScene);
        if (samplePointCmp != 0) ZP.zp_sampler_destroy(samplePointCmp);
        if (samplePoint != 0) ZP.zp_sampler_destroy(samplePoint);
        if (sampleLinear != 0) ZP.zp_sampler_destroy(sampleLinear);
        if (sceneVS != 0) ZP.zp_shader_destroy(sceneVS);
        if (scenePS != 0) ZP.zp_shader_destroy(scenePS);
        if (smVS != 0) ZP.zp_shader_destroy(smVS);
        if (shadowQuery != 0) ZP.zp_query_destroy(shadowQuery);
        if (sceneQuery != 0) ZP.zp_query_destroy(sceneQuery);
    }

    static void FillConstants(int[] cb, float[] worldViewProjection, float[] viewProjLight, float[] vLightDir)
    {
        float[] transposed = DxMath.XMMatrixTranspose(worldViewProjection);
        for (int i = 0; i < 16; i++)
            cb[i] = Bits(transposed[i]);
        transposed = DxMath.XMMatrixTranspose(viewProjLight);
        for (int i = 0; i < 16; i++)
            cb[16 + i] = Bits(transposed[i]);
        cb[32] = Bits(g_fShadowMapWidth);
        cb[33] = Bits(g_fShadowMapHeight);
        cb[34] = Bits(1.0f / g_fShadowMapWidth);
        cb[35] = Bits(1.0f / g_fShadowMapHeight);
        cb[36] = Bits(vLightDir[0]);
        cb[37] = Bits(vLightDir[1]);
        cb[38] = Bits(vLightDir[2]);
        cb[39] = Bits(0.0f);
        cb[40] = Bits(g_fSunWidth);
        cb[41] = 0;
        cb[42] = 0;
        cb[43] = 0;
    }

    static void RenderShadowMap(float[][] mViewProjLight, float[][] vLightDir)
    {
        float[] up = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        float[] vLight = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
        float[] vLightLookAt4d = DxMath.XMVectorSet(0.0f, -0.5f, 1.0f, 0.0f);
        vLightLookAt4d = DxMath.XMVectorAdd(vLight, vLightLookAt4d);
        vLight = DxMath.XMVector4Transform(vLight, g_LCamera.GetWorldMatrix());
        vLightLookAt4d = DxMath.XMVector4Transform(vLightLookAt4d, g_LCamera.GetWorldMatrix());
        float[] mProj = DxMath.XMMatrixOrthographicOffCenterLH(-8.5f, 9.0f, -15.0f, 11.0f, -20.0f, 20.0f);
        float[] vLight3d = DxMath.XMVectorSet(vLight[0], vLight[1], vLight[2], 0.0f);
        float[] vLightLookAt3d = DxMath.XMVectorSet(vLightLookAt4d[0], vLightLookAt4d[1], vLightLookAt4d[2], 0.0f);
        vLightDir[0] = DxMath.XMVectorSubtract(vLightLookAt3d, vLight3d);

        float[] mView = DxMath.XMMatrixLookAtLH(vLight3d, vLightLookAt3d, up);

        mViewProjLight[0] = DxMath.XMMatrixMultiply(mView, mProj);

        int[] cb = new int[CB_FLOATS];
        FillConstants(cb, mViewProjLight[0], mViewProjLight[0], new float[] { 0.0f, 0.0f, 0.0f, 0.0f });
        cb[36] = 0;
        cb[37] = 0;
        cb[38] = 0;
        cb[40] = 0;
        ZP.zp_buffer_update_i32(cbShadow, 0, cb, CB_FLOATS);

        MakePipelines(g_Poles);
        if (failed)
        {
            return;
        }

        if (shadowQuery != 0) ZP.zp_query_begin(shadowQuery);
        ZP.zp_pass_begin();
        ZP.zp_pass_depth(shadowTexture, 0, 0, ZP.ZP_LOAD_CLEAR, ZP.ZP_STORE_STORE, 1.0f, 0);
        ZP.zp_pass_open();
        ZP.zp_viewport(0.0f, 0.0f, g_fShadowMapWidth, g_fShadowMapHeight, 0.0f, 1.0f);
        ZP.zp_bind_uniform_buffer(0, cbShadow, 0, CB_FLOATS * 4);
        g_Poles.Render(shadowPipelines, -1, sampleLinear, false);
        ZP.zp_pass_close();
        if (shadowQuery != 0) ZP.zp_query_end(shadowQuery);
    }

    static void OnD3D11FrameRender()
    {
        float[][] mViewProjLight = new float [1][];
        float[][] vLightDir = new float [1][];
        vLightDir[0] = new float[4];

        RenderShadowMap(mViewProjLight, vLightDir);
        if (failed)
        {
            return;
        }

        float[] mView = g_Camera.GetViewMatrix();
        float[] mProj = g_Camera.GetProjMatrix();
        float[] mWorldViewProjection = DxMath.XMMatrixMultiply(mView, mProj);

        int[] cb = new int[CB_FLOATS];
        FillConstants(cb, mWorldViewProjection, mViewProjLight[0], vLightDir[0]);
        ZP.zp_buffer_update_i32(cbScene, 0, cb, CB_FLOATS);

        MakePipelines(g_SceneMesh);
        if (failed)
        {
            return;
        }

        if (sceneQuery != 0) ZP.zp_query_begin(sceneQuery);
        ZP.zp_pass_window(0.0f, 0.25f, 0.25f, 0.55f, 1.0f);
        ZP.zp_pass_open();
        ZP.zp_bind_uniform_buffer(0, cbScene, 0, CB_FLOATS * 4);
        ZP.zp_bind_texture(1, shadowTexture, samplePoint);
        ZP.zp_bind_texture(2, shadowTexture, samplePointCmp);
        g_SceneMesh.Render(scenePipelines, 0, sampleLinear, true);
        g_Poles.Render(scenePipelines, 0, sampleLinear, true);
        ZP.zp_pass_close();
        if (sceneQuery != 0) ZP.zp_query_end(sceneQuery);
    }

    static void CollectTimes()
    {
        if (shadowQuery != 0)
        {
            double ns = ZP.zp_query_result(shadowQuery, true);
            if (ns >= 0.0)
            {
                shadowNs += ns;
                shadowSamples++;
            }
        }
        if (sceneQuery != 0)
        {
            double ns = ZP.zp_query_result(sceneQuery, true);
            if (ns >= 0.0)
            {
                sceneNs += ns;
                sceneSamples++;
            }
        }
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        float fixedStep = -1.0f;
        string shot = null;
        float lightYaw = 0.0f;
        float lightPitch = 0.0f;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) fixedStep = float.Parse(args[++i]);
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
            else if (args[i] == "sunwidth" && i + 1 < args.Length) SetSunWidth(int.Parse(args[++i]));
            else if (args[i] == "lightyaw" && i + 1 < args.Length) lightYaw = float.Parse(args[++i]);
            else if (args[i] == "lightpitch" && i + 1 < args.Length) lightPitch = float.Parse(args[++i]);
        }
        g_Camera = new FirstPersonCamera();
        g_LCamera = new ModelViewerCamera();
        g_Camera.SetRotateButtons(true, false, false, false);
        g_LCamera.SetButtonMasks(ModelViewerCamera.MOUSE_RIGHT_BUTTON, 0, 0);

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "Contact Hardening Shadows - Direct3D 11", 800, 600, false))
        {
            Console.WriteLine("ContactHardeningShadows11: " + Error());
            return 1;
        }
        if (!ZP.zp_caps_base_vertex())
        {
            Console.WriteLine("SKIP: ContactHardeningShadows11: this backend cannot draw with a base vertex, which the mesh subsets need.");
            ZP.zp_close();
            return 0;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        if (!OnD3D11CreateDevice(dir))
        {
            Console.WriteLine("ContactHardeningShadows11: " + Error());
            ZP.zp_close();
            return 1;
        }

        int width = ZP.zp_width();
        int height = ZP.zp_height();
        float fAspectRatio = (float)width / (float)height;
        g_Camera.SetProjParams(DxMath.XM_PI / 4, fAspectRatio, 0.5f, 100.0f);
        g_LCamera.SetProjParams(DxMath.XM_PI / 4, fAspectRatio, 10.0f, 100.0f);
        g_LCamera.SetWindow(width, height);

        if (lightYaw != 0.0f || lightPitch != 0.0f)
        {
            float[] q = DxMath.XMQuaternionRotationRollPitchYawFromVector(DxMath.XMVectorSet(lightPitch * DxMath.XM_PI / 180.0f, lightYaw * DxMath.XM_PI / 180.0f, 0.0f, 0.0f));
            g_LCamera.SetWorldQuat(q);
        }

        double lastTime = ZP.zp_time();
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            HandleControls();
            ZP.zp_frame_begin();

            double now = ZP.zp_time();
            float fElapsedTime = fixedStep >= 0.0f ? fixedStep : (frames > 0 ? 1.0f / 60.0f : (float)(now - lastTime));
            lastTime = now;

            g_LCamera.Poll();
            g_Camera.FrameMove(fElapsedTime);
            g_LCamera.FrameMove();

            OnD3D11FrameRender();
            if (failed)
            {
                Console.WriteLine("ContactHardeningShadows11: " + Error());
                status = 1;
                ZP.zp_frame_end();
                break;
            }

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("ContactHardeningShadows11: " + Error());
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

        if (frames > 0 && status == 0 && shadowSamples > 0)
        {
            Console.WriteLine($"GPU time of the shadow pass: {shadowNs / shadowSamples / 1000000.0:F3} ms per frame ({shadowSamples} frames)");
            Console.WriteLine($"GPU time of the scene pass: {sceneNs / sceneSamples / 1000000.0:F3} ms per frame ({sceneSamples} frames)");
        }

        OnD3D11DestroyDevice();
        ZP.zp_close();
        return status;
    }
}
