// Ported from DXUT.cpp (MIT, Microsoft): DXUT creates an R8G8B8A8_UNORM_SRGB back buffer (DXUTApplyDefaultDeviceSettings) and
// the tutorials do not change it. The prisma window is UNORM, so the scene is drawn into an RGBA8_SRGB target with a D24S8
// depth-stencil target, and a full-screen pass writes the sRGB bytes of that target to the window.

class SrgbTarget
{
    int color = 0;
    int depth = 0;
    int sampler = 0;
    int pipeline = 0;
    int vertexShader = 0;
    int fragmentShader = 0;
    int width = 0;
    int height = 0;

    public static void PipelineTargets()
    {
        ZP.zp_pipeline_target_color(0, ZP.ZP_FORMAT_RGBA8_SRGB);
        ZP.zp_pipeline_target_depth(ZP.ZP_FORMAT_DEPTH24_STENCIL8);
    }

    bool CreateTargets()
    {
        width = ZP.zp_width();
        height = ZP.zp_height();
        color = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_RGBA8_SRGB, width, height, 1, 1, 1, ZP.ZP_TEXTURE_RENDER_TARGET | ZP.ZP_TEXTURE_SAMPLED);
        depth = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_DEPTH24_STENCIL8, width, height, 1, 1, 1, ZP.ZP_TEXTURE_RENDER_TARGET);
        return color != 0 && depth != 0;
    }

    void DestroyTargets()
    {
        if (color != 0)
        {
            ZP.zp_texture_destroy(color);
            color = 0;
        }
        if (depth != 0)
        {
            ZP.zp_texture_destroy(depth);
            depth = 0;
        }
    }

    public bool Create(string dir)
    {
        vertexShader = ZP.zp_shader_load(dir + "/../common/shaders/SrgbCopy.vert.zps");
        fragmentShader = ZP.zp_shader_load(dir + "/../common/shaders/SrgbCopy.frag.zps");
        sampler = ZP.zp_sampler_create(ZP.ZP_FILTER_NEAREST, ZP.ZP_FILTER_NEAREST, ZP.ZP_MIP_NONE, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, 1.0f, -1);
        if (vertexShader == 0 || fragmentShader == 0 || sampler == 0)
        {
            return false;
        }
        ZP.zp_pipeline_begin(vertexShader, fragmentShader);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_NONE, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_ALWAYS);
        ZP.zp_pipeline_targets_window();
        pipeline = ZP.zp_pipeline_make("SrgbCopy");
        if (pipeline == 0)
        {
            return false;
        }
        return CreateTargets();
    }

    public bool BeginPass(float r, float g, float b, float a)
    {
        if (width != ZP.zp_width() || height != ZP.zp_height())
        {
            DestroyTargets();
            if (!CreateTargets())
            {
                return false;
            }
        }
        ZP.zp_pass_begin();
        ZP.zp_pass_color(0, color, 0, 0, ZP.ZP_LOAD_CLEAR, ZP.ZP_STORE_STORE, r, g, b, a);
        ZP.zp_pass_depth(depth, 0, 0, ZP.ZP_LOAD_CLEAR, ZP.ZP_STORE_DISCARD, 1.0f, 0);
        ZP.zp_pass_open();
        return true;
    }

    public void CopyToWindow()
    {
        ZP.zp_pass_window(0.0f, 0.0f, 0.0f, 1.0f, 1.0f);
        ZP.zp_pass_open();
        ZP.zp_bind_pipeline(pipeline);
        ZP.zp_bind_texture(0, color, sampler);
        ZP.zp_draw(3, 0, 1, 0);
        ZP.zp_pass_close();
    }

    public void Destroy()
    {
        DestroyTargets();
        if (pipeline != 0) ZP.zp_pipeline_destroy(pipeline);
        if (sampler != 0) ZP.zp_sampler_destroy(sampler);
        if (vertexShader != 0) ZP.zp_shader_destroy(vertexShader);
        if (fragmentShader != 0) ZP.zp_shader_destroy(fragmentShader);
    }
}
