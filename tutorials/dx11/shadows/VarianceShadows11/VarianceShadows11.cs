// Ported from DirectX SDK Samples VarianceShadows11.cpp and VarianceShadowsManager.cpp (MIT, Microsoft): variance shadow maps.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs
//      --lib tutorials/dx11/common/SdkMesh.cs --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs
//      --lib tutorials/dx11/common/SrgbTarget.cs --lib tutorials/dx11/common/XnaCollision.cs
//      tutorials/dx11/shadows/VarianceShadows11/VarianceShadows11.cs <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]
//      [scene powerplant|testscene] [visualize 0|1] [depthformat 32|16] [size N] [blur N] [blend 0|1] [blendamount V]
//      [filter aniso16|aniso8|aniso4|aniso2|linear|point] [texelsnap 0|1] [fit scene|cascades] [nearfar scene|zeroone|aabb]
//      [select map|interval] [cascades 1-8] [camera 0-9] [partitions a,b,c,d,e,f,g,h]

class CascadeConfig
{
    public int m_nCascadeLevels = 3;
    public int m_ShadowBufferFormat = 0;
    public int m_iBufferSize = 1024;
}

class VarianceShadowsManager
{
    public const int MAX_CASCADES = 8;
    public const int MAXIMUM_BLUR_LEVELS = 7;

    public const int CASCADE_FORMAT_R32G32_FLOAT = 0;
    public const int CASCADE_FORMAT_R16G16_FLOAT = 1;

    public const int FIT_TO_CASCADES = 0;
    public const int FIT_TO_SCENE = 1;

    public const int FIT_NEARFAR_ZERO_ONE = 0;
    public const int FIT_NEARFAR_AABB = 1;
    public const int FIT_NEARFAR_SCENE_AABB = 2;

    public const int CASCADE_SELECTION_MAP = 0;
    public const int CASCADE_SELECTION_INTERVAL = 1;

    public const int SHADOW_FILTER_ANISOTROPIC_16 = 0;
    public const int SHADOW_FILTER_ANISOTROPIC_8 = 1;
    public const int SHADOW_FILTER_ANISOTROPIC_4 = 2;
    public const int SHADOW_FILTER_ANISOTROPIC_2 = 3;
    public const int SHADOW_FILTER_LINEAR = 4;
    public const int SHADOW_FILTER_POINT = 5;

    public const int EYE_CAMERA = 0;
    public const int LIGHT_CAMERA = 1;
    public const int ORTHO_CAMERA1 = 2;

    const int CB_FLOATS = 148;

    public int m_iCascadePartitionsMax = 100;
    public float[] m_fCascadePartitionsFrustum = new float[MAX_CASCADES];
    public int[] m_iCascadePartitionsZeroToOne = new int[MAX_CASCADES];
    public int m_iShadowBlurSize = 3;
    public int m_iBlurBetweenCascades = 0;
    public float m_fBlurBetweenCascadesAmount = 0.0f;

    public bool m_bMoveLightTexelSize = true;
    public int m_eSelectedCamera = EYE_CAMERA;
    public int m_eSelectedCascadesFit = FIT_TO_SCENE;
    public int m_eSelectedNearFarFit = FIT_NEARFAR_SCENE_AABB;
    public int m_eSelectedCascadeSelection = CASCADE_SELECTION_MAP;
    public int m_eShadowFilter = SHADOW_FILTER_ANISOTROPIC_16;

    public bool Failed = false;
    public double ShadowNs = 0.0;
    public int ShadowSamples = 0;
    public double BlurNs = 0.0;
    public int BlurSamples = 0;
    public double SceneNs = 0.0;
    public int SceneSamples = 0;

    float[] m_vSceneAABBMin;
    float[] m_vSceneAABBMax;
    float[][] m_matShadowProj = new float [MAX_CASCADES][];
    float[] m_matShadowView;
    CascadeConfig m_CopyOfCascadeConfig = new CascadeConfig();
    CascadeConfig m_pCascadeConfig;

    string dir;
    int shadowVS = 0;
    int shadowPS = 0;
    int quadVS = 0;
    int blurXPS = 0;
    int blurYPS = 0;
    int sceneVS = 0;
    int scenePS = 0;
    Dictionary<int, int> shadowPipelines = new Dictionary<int, int>();
    Dictionary<int, int> blurXPipelines = new Dictionary<int, int>();
    Dictionary<int, int> blurYPipelines = new Dictionary<int, int>();
    Dictionary<int, Dictionary<int, int>> scenePipelines = new Dictionary<int, Dictionary<int, int>>();
    int m_pCascadedShadowMapVarianceTextureArray = 0;
    int m_pCascadedShadowMapTempBlurTexture = 0;
    int m_pTemporaryShadowDepthBufferTexture = 0;
    bool m_bClearVarianceTextures = true;
    int m_pcbGlobalConstantBuffer = 0;
    int[] m_pcbShadowCascade = new int[MAX_CASCADES];
    int[] m_pcbBlurLayer = new int[MAX_CASCADES + 1];
    int m_pSamLinear = 0;
    int[] m_pSamShadow = new int[6];
    int m_pSamShadowPoint = 0;

    FirstPersonCamera m_pViewerCamera;
    FirstPersonCamera m_pLightCamera;
    int shadowQuery = 0;
    int blurQuery = 0;
    int sceneQuery = 0;

    public float[] GetSceneAABBMin()
    {
        return m_vSceneAABBMin;
    }

    public float[] GetSceneAABBMax()
    {
        return m_vSceneAABBMax;
    }

    public VarianceShadowsManager()
    {
        for (int index = 0; index < MAX_CASCADES; ++index)
        {
            m_matShadowProj[index] = DxMath.XMMatrixIdentity();
        }
        m_matShadowView = DxMath.XMMatrixIdentity();
    }

    static int ColorFormat(int shadowBufferFormat)
    {
        if (shadowBufferFormat == CASCADE_FORMAT_R16G16_FLOAT)
        {
            return ZP.ZP_FORMAT_RG16F;
        }
        return ZP.ZP_FORMAT_RG32F;
    }

    public bool Init(string shaderDir, SdkMesh pMesh, FirstPersonCamera pViewerCamera, FirstPersonCamera pLightCamera, CascadeConfig pCascadeConfig)
    {
        dir = shaderDir;
        m_CopyOfCascadeConfig.m_nCascadeLevels = pCascadeConfig.m_nCascadeLevels;
        m_CopyOfCascadeConfig.m_ShadowBufferFormat = pCascadeConfig.m_ShadowBufferFormat;
        m_CopyOfCascadeConfig.m_iBufferSize = 0;
        m_pCascadeConfig = pCascadeConfig;

        float[] vMeshMin;
        float[] vMeshMax;

        m_vSceneAABBMin = DxMath.XMVectorSet(float.MaxValue, float.MaxValue, float.MaxValue, float.MaxValue);
        m_vSceneAABBMax = DxMath.XMVectorSet(-float.MaxValue, -float.MaxValue, -float.MaxValue, -float.MaxValue);
        for (int i = 0; i < pMesh.GetNumMeshes(); ++i)
        {
            SdkMeshEntry msh = pMesh.GetMesh(i);
            vMeshMin = DxMath.XMVectorSet(msh.BoundingBoxCenter[0] - msh.BoundingBoxExtents[0],
                                          msh.BoundingBoxCenter[1] - msh.BoundingBoxExtents[1],
                                          msh.BoundingBoxCenter[2] - msh.BoundingBoxExtents[2],
                                          1.0f);

            vMeshMax = DxMath.XMVectorSet(msh.BoundingBoxCenter[0] + msh.BoundingBoxExtents[0],
                                          msh.BoundingBoxCenter[1] + msh.BoundingBoxExtents[1],
                                          msh.BoundingBoxCenter[2] + msh.BoundingBoxExtents[2],
                                          1.0f);

            m_vSceneAABBMin = DxMath.XMVectorMin(vMeshMin, m_vSceneAABBMin);
            m_vSceneAABBMax = DxMath.XMVectorMax(vMeshMax, m_vSceneAABBMax);
        }

        m_pViewerCamera = pViewerCamera;
        m_pLightCamera = pLightCamera;

        if (shadowVS == 0)
        {
            shadowVS = ZP.zp_shader_load(dir + "/shaders/RenderVarianceShadow.vert.zps");
            shadowPS = ZP.zp_shader_load(dir + "/shaders/RenderVarianceShadow.frag.zps");
            quadVS = ZP.zp_shader_load(dir + "/shaders/2DQuadShaders.vert.zps");
            blurXPS = ZP.zp_shader_load(dir + "/shaders/2DQuadBlurX.frag.zps");
            blurYPS = ZP.zp_shader_load(dir + "/shaders/2DQuadBlurY.frag.zps");
            sceneVS = ZP.zp_shader_load(dir + "/shaders/RenderVarianceScene.vert.zps");
            scenePS = ZP.zp_shader_load(dir + "/shaders/RenderVarianceScene.frag.zps");
            if (shadowVS == 0 || shadowPS == 0 || quadVS == 0 || blurXPS == 0 || blurYPS == 0 || sceneVS == 0 || scenePS == 0)
            {
                return false;
            }
        }

        m_pcbGlobalConstantBuffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, CB_FLOATS * 4);
        for (int index = 0; index < MAX_CASCADES; ++index)
        {
            m_pcbShadowCascade[index] = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 64);
        }
        for (int index = 0; index <= MAX_CASCADES; ++index)
        {
            m_pcbBlurLayer[index] = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_DYNAMIC, ZP.ZP_INDEX_U16, 16);
            int[] layer = new int[] { index < MAX_CASCADES ? index : 0, 0, 0, 0 };
            ZP.zp_buffer_update_i32(m_pcbBlurLayer[index], 0, layer, 4);
        }
        if (ZP.zp_caps_timer_queries())
        {
            shadowQuery = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            blurQuery = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
            sceneQuery = ZP.zp_query_create(ZP.ZP_QUERY_TIME);
        }
        return m_pcbGlobalConstantBuffer != 0;
    }

    void DestroyPipelines(Dictionary<int, int> pipelines)
    {
        foreach (KeyValuePair<int, int> entry in pipelines)
        {
            ZP.zp_pipeline_destroy(entry.Value);
        }
        pipelines.Clear();
    }

    void DestroyShadowPipelines()
    {
        DestroyPipelines(shadowPipelines);
        DestroyPipelines(blurXPipelines);
        DestroyPipelines(blurYPipelines);
    }

    public void DestroyAndDeallocateShadowResources()
    {
        DestroyShadowPipelines();
        foreach (KeyValuePair<int, Dictionary<int, int>> variant in scenePipelines)
        {
            foreach (KeyValuePair<int, int> entry in variant.Value)
            {
                ZP.zp_pipeline_destroy(entry.Value);
            }
        }
        scenePipelines.Clear();

        DestroySamplers();
        DestroyTextures();

        if (m_pcbGlobalConstantBuffer != 0) ZP.zp_buffer_destroy(m_pcbGlobalConstantBuffer);
        m_pcbGlobalConstantBuffer = 0;
        for (int index = 0; index < MAX_CASCADES; ++index)
        {
            if (m_pcbShadowCascade[index] != 0) ZP.zp_buffer_destroy(m_pcbShadowCascade[index]);
            m_pcbShadowCascade[index] = 0;
        }
        for (int index = 0; index <= MAX_CASCADES; ++index)
        {
            if (m_pcbBlurLayer[index] != 0) ZP.zp_buffer_destroy(m_pcbBlurLayer[index]);
            m_pcbBlurLayer[index] = 0;
        }
        if (shadowQuery != 0) ZP.zp_query_destroy(shadowQuery);
        if (blurQuery != 0) ZP.zp_query_destroy(blurQuery);
        if (sceneQuery != 0) ZP.zp_query_destroy(sceneQuery);
        shadowQuery = 0;
        blurQuery = 0;
        sceneQuery = 0;

        if (shadowVS != 0) ZP.zp_shader_destroy(shadowVS);
        if (shadowPS != 0) ZP.zp_shader_destroy(shadowPS);
        if (quadVS != 0) ZP.zp_shader_destroy(quadVS);
        if (blurXPS != 0) ZP.zp_shader_destroy(blurXPS);
        if (blurYPS != 0) ZP.zp_shader_destroy(blurYPS);
        if (sceneVS != 0) ZP.zp_shader_destroy(sceneVS);
        if (scenePS != 0) ZP.zp_shader_destroy(scenePS);
        shadowVS = 0;
        shadowPS = 0;
        quadVS = 0;
        blurXPS = 0;
        blurYPS = 0;
        sceneVS = 0;
        scenePS = 0;
    }

    void DestroySamplers()
    {
        if (m_pSamLinear != 0) ZP.zp_sampler_destroy(m_pSamLinear);
        m_pSamLinear = 0;
        for (int index = 0; index < 6; ++index)
        {
            if (m_pSamShadow[index] != 0) ZP.zp_sampler_destroy(m_pSamShadow[index]);
            m_pSamShadow[index] = 0;
        }
        m_pSamShadowPoint = 0;
    }

    void DestroyTextures()
    {
        if (m_pCascadedShadowMapVarianceTextureArray != 0) ZP.zp_texture_destroy(m_pCascadedShadowMapVarianceTextureArray);
        if (m_pCascadedShadowMapTempBlurTexture != 0) ZP.zp_texture_destroy(m_pCascadedShadowMapTempBlurTexture);
        if (m_pTemporaryShadowDepthBufferTexture != 0) ZP.zp_texture_destroy(m_pTemporaryShadowDepthBufferTexture);
        m_pCascadedShadowMapVarianceTextureArray = 0;
        m_pCascadedShadowMapTempBlurTexture = 0;
        m_pTemporaryShadowDepthBufferTexture = 0;
    }

    int MakeShadowPipeline(int stride)
    {
        ZP.zp_pipeline_begin(shadowVS, shadowPS);
        ZP.zp_pipeline_vertex_buffer(0, stride, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_NONE, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        ZP.zp_pipeline_depth_bias(0.0f, 1.0f);
        ZP.zp_pipeline_target_color(0, ColorFormat(m_CopyOfCascadeConfig.m_ShadowBufferFormat));
        ZP.zp_pipeline_target_depth(ZP.ZP_FORMAT_DEPTH32F);
        return ZP.zp_pipeline_make("VSM Shadow");
    }

    Dictionary<int, int> GetShadowPipelines(SdkMesh mesh)
    {
        List<int> strides = mesh.GetVertexStrides();
        for (int i = 0; i < strides.Count; i++)
        {
            if (!shadowPipelines.ContainsKey(strides[i]))
            {
                int pipeline = MakeShadowPipeline(strides[i]);
                if (pipeline == 0)
                {
                    Failed = true;
                }
                shadowPipelines[strides[i]] = pipeline;
            }
        }
        return shadowPipelines;
    }

    int GetBlurPipeline(bool horizontal, int kernelSize)
    {
        Dictionary<int, int> pipelines = horizontal ? blurXPipelines : blurYPipelines;
        if (!pipelines.ContainsKey(kernelSize))
        {
            ZP.zp_pipeline_begin(quadVS, horizontal ? blurXPS : blurYPS);
            ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLE_STRIP);
            ZP.zp_pipeline_raster(ZP.ZP_CULL_NONE, ZP.ZP_FRONT_CW, false);
            ZP.zp_pipeline_depth(false, false, ZP.ZP_COMPARE_ALWAYS);
            ZP.zp_pipeline_specialization_int(0, kernelSize);
            ZP.zp_pipeline_target_color(0, ColorFormat(m_CopyOfCascadeConfig.m_ShadowBufferFormat));
            int pipeline = ZP.zp_pipeline_make(horizontal ? "VSM Blur X" : "VSM Blur Y");
            if (pipeline == 0)
            {
                Failed = true;
            }
            pipelines[kernelSize] = pipeline;
        }
        return pipelines[kernelSize];
    }

    int MakeScenePipeline(int stride, int cascadeCount, int blend, int interval)
    {
        ZP.zp_pipeline_begin(sceneVS, scenePS);
        ZP.zp_pipeline_vertex_buffer(0, stride, ZP.ZP_STEP_VERTEX);
        ZP.zp_pipeline_attribute(0, ZP.ZP_VERTEX_FLOAT3, 0, 0);
        ZP.zp_pipeline_attribute(1, ZP.ZP_VERTEX_FLOAT3, 12, 0);
        ZP.zp_pipeline_attribute(2, ZP.ZP_VERTEX_FLOAT2, 24, 0);
        ZP.zp_pipeline_topology(ZP.ZP_TOPOLOGY_TRIANGLES);
        ZP.zp_pipeline_raster(ZP.ZP_CULL_NONE, ZP.ZP_FRONT_CW, false);
        ZP.zp_pipeline_depth(true, true, ZP.ZP_COMPARE_LESS);
        ZP.zp_pipeline_specialization_int(0, cascadeCount);
        ZP.zp_pipeline_specialization_int(1, blend);
        ZP.zp_pipeline_specialization_int(2, interval);
        SrgbTarget.PipelineTargets();
        return ZP.zp_pipeline_make("VSM Scene");
    }

    Dictionary<int, int> GetScenePipelines(SdkMesh mesh, int cascadeCount, int blend, int interval)
    {
        int variant = ((cascadeCount - 1) * 2 + blend) * 2 + interval;
        if (!scenePipelines.ContainsKey(variant))
        {
            scenePipelines[variant] = new Dictionary<int, int>();
        }
        Dictionary<int, int> pipelines = scenePipelines[variant];
        List<int> strides = mesh.GetVertexStrides();
        for (int i = 0; i < strides.Count; i++)
        {
            if (!pipelines.ContainsKey(strides[i]))
            {
                int pipeline = MakeScenePipeline(strides[i], cascadeCount, blend, interval);
                if (pipeline == 0)
                {
                    Failed = true;
                }
                pipelines[strides[i]] = pipeline;
            }
        }
        return pipelines;
    }

    int ShadowSampler(int filter, int anisotropy)
    {
        int minMag = filter == SHADOW_FILTER_POINT ? ZP.ZP_FILTER_NEAREST : ZP.ZP_FILTER_LINEAR;
        int mip = filter == SHADOW_FILTER_POINT ? ZP.ZP_MIP_NEAREST : ZP.ZP_MIP_LINEAR;
        return ZP.zp_sampler_create(minMag, minMag, mip, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, ZP.ZP_ADDRESS_CLAMP, (float)anisotropy, -1);
    }

    bool ReleaseAndAllocateNewShadowResources()
    {
        if (m_CopyOfCascadeConfig.m_nCascadeLevels != m_pCascadeConfig.m_nCascadeLevels || m_CopyOfCascadeConfig.m_ShadowBufferFormat != m_pCascadeConfig.m_ShadowBufferFormat || m_CopyOfCascadeConfig.m_iBufferSize != m_pCascadeConfig.m_iBufferSize)
        {
            m_CopyOfCascadeConfig.m_nCascadeLevels = m_pCascadeConfig.m_nCascadeLevels;
            m_CopyOfCascadeConfig.m_ShadowBufferFormat = m_pCascadeConfig.m_ShadowBufferFormat;
            m_CopyOfCascadeConfig.m_iBufferSize = m_pCascadeConfig.m_iBufferSize;

            DestroySamplers();

            m_pSamLinear = ZP.zp_sampler_create(ZP.ZP_FILTER_LINEAR, ZP.ZP_FILTER_LINEAR, ZP.ZP_MIP_LINEAR, ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, ZP.ZP_ADDRESS_REPEAT, 1.0f, -1);
            m_pSamShadow[SHADOW_FILTER_ANISOTROPIC_16] = ShadowSampler(SHADOW_FILTER_ANISOTROPIC_16, 16);
            m_pSamShadow[SHADOW_FILTER_ANISOTROPIC_8] = ShadowSampler(SHADOW_FILTER_ANISOTROPIC_8, 8);
            m_pSamShadow[SHADOW_FILTER_ANISOTROPIC_4] = ShadowSampler(SHADOW_FILTER_ANISOTROPIC_4, 4);
            m_pSamShadow[SHADOW_FILTER_ANISOTROPIC_2] = ShadowSampler(SHADOW_FILTER_ANISOTROPIC_2, 2);
            m_pSamShadow[SHADOW_FILTER_LINEAR] = ShadowSampler(SHADOW_FILTER_LINEAR, 1);
            m_pSamShadow[SHADOW_FILTER_POINT] = ShadowSampler(SHADOW_FILTER_POINT, 1);
            m_pSamShadowPoint = m_pSamShadow[SHADOW_FILTER_POINT];

            DestroyTextures();
            DestroyShadowPipelines();

            int format = ColorFormat(m_CopyOfCascadeConfig.m_ShadowBufferFormat);
            int size = m_CopyOfCascadeConfig.m_iBufferSize;
            m_pCascadedShadowMapVarianceTextureArray = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D_ARRAY, format, size, size, m_CopyOfCascadeConfig.m_nCascadeLevels, 1, 1,
                                                                            ZP.ZP_TEXTURE_RENDER_TARGET | ZP.ZP_TEXTURE_SAMPLED);
            m_pCascadedShadowMapTempBlurTexture = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D_ARRAY, format, size, size, 1, 1, 1,
                                                                       ZP.ZP_TEXTURE_RENDER_TARGET | ZP.ZP_TEXTURE_SAMPLED);
            m_pTemporaryShadowDepthBufferTexture = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_DEPTH32F, size, size, 1, 1, 1, ZP.ZP_TEXTURE_RENDER_TARGET);
            m_bClearVarianceTextures = true;
            if (m_pCascadedShadowMapVarianceTextureArray == 0 || m_pCascadedShadowMapTempBlurTexture == 0 || m_pTemporaryShadowDepthBufferTexture == 0 || m_pSamLinear == 0)
            {
                return false;
            }
            for (int index = 0; index < 6; ++index)
            {
                if (m_pSamShadow[index] == 0)
                {
                    return false;
                }
            }
        }
        return true;
    }

    void CreateFrustumPointsFromCascadeInterval(float fCascadeIntervalBegin, float fCascadeIntervalEnd, float[] vProjection, float[][] pvCornerPointsWorld)
    {
        float[] vViewFrust = XnaCollision.ComputeFrustumFromProjection(vProjection);
        vViewFrust[4] = fCascadeIntervalBegin;
        vViewFrust[5] = fCascadeIntervalEnd;

        float[] vRightTop = DxMath.XMVectorSet(vViewFrust[0], vViewFrust[2], 1.0f, 1.0f);
        float[] vLeftBottom = DxMath.XMVectorSet(vViewFrust[1], vViewFrust[3], 1.0f, 1.0f);
        float[] vNear = DxMath.XMVectorSet(vViewFrust[4], vViewFrust[4], vViewFrust[4], 1.0f);
        float[] vFar = DxMath.XMVectorSet(vViewFrust[5], vViewFrust[5], vViewFrust[5], 1.0f);
        float[] vRightTopNear = DxMath.XMVectorMultiply(vRightTop, vNear);
        float[] vRightTopFar = DxMath.XMVectorMultiply(vRightTop, vFar);
        float[] vLeftBottomNear = DxMath.XMVectorMultiply(vLeftBottom, vNear);
        float[] vLeftBottomFar = DxMath.XMVectorMultiply(vLeftBottom, vFar);

        pvCornerPointsWorld[0] = vRightTopNear;
        pvCornerPointsWorld[1] = DxMath.XMVectorSelect(vRightTopNear, vLeftBottomNear, 1, 0, 0, 0);
        pvCornerPointsWorld[2] = vLeftBottomNear;
        pvCornerPointsWorld[3] = DxMath.XMVectorSelect(vRightTopNear, vLeftBottomNear, 0, 1, 0, 0);

        pvCornerPointsWorld[4] = vRightTopFar;
        pvCornerPointsWorld[5] = DxMath.XMVectorSelect(vRightTopFar, vLeftBottomFar, 1, 0, 0, 0);
        pvCornerPointsWorld[6] = vLeftBottomFar;
        pvCornerPointsWorld[7] = DxMath.XMVectorSelect(vRightTopFar, vLeftBottomFar, 0, 1, 0, 0);
    }

    void ComputeNearAndFar(float[] nearFar, float[] vLightCameraOrthographicMin, float[] vLightCameraOrthographicMax, float[][] pvPointsInCameraView)
    {
        nearFar[0] = float.MaxValue;
        nearFar[1] = -float.MaxValue;

        float[][][] trianglePt = new float [16][][];
        bool[] triangleCulled = new bool[16];
        for (int i = 0; i < 16; i++)
        {
            trianglePt[i] = new float [3][];
        }
        int iTriangleCnt = 1;

        trianglePt[0][0] = pvPointsInCameraView[0];
        trianglePt[0][1] = pvPointsInCameraView[1];
        trianglePt[0][2] = pvPointsInCameraView[2];
        triangleCulled[0] = false;

        int[] iAABBTriIndexes = new int[] {
            0, 1, 2, 1, 2, 3,
            4, 5, 6, 5, 6, 7,
            0, 2, 4, 2, 4, 6,
            1, 3, 5, 3, 5, 7,
            0, 1, 4, 1, 4, 5,
            2, 3, 6, 3, 6, 7
        };

        int[] iPointPassesCollision = new int[3];

        float fLightCameraOrthographicMinX = vLightCameraOrthographicMin[0];
        float fLightCameraOrthographicMaxX = vLightCameraOrthographicMax[0];
        float fLightCameraOrthographicMinY = vLightCameraOrthographicMin[1];
        float fLightCameraOrthographicMaxY = vLightCameraOrthographicMax[1];

        for (int AABBTriIter = 0; AABBTriIter < 12; ++AABBTriIter)
        {
            trianglePt[0][0] = pvPointsInCameraView[iAABBTriIndexes[AABBTriIter * 3 + 0]];
            trianglePt[0][1] = pvPointsInCameraView[iAABBTriIndexes[AABBTriIter * 3 + 1]];
            trianglePt[0][2] = pvPointsInCameraView[iAABBTriIndexes[AABBTriIter * 3 + 2]];
            iTriangleCnt = 1;
            triangleCulled[0] = false;

            for (int frustumPlaneIter = 0; frustumPlaneIter < 4; ++frustumPlaneIter)
            {
                float fEdge;
                int iComponent;

                if (frustumPlaneIter == 0)
                {
                    fEdge = fLightCameraOrthographicMinX;
                    iComponent = 0;
                }
                else if (frustumPlaneIter == 1)
                {
                    fEdge = fLightCameraOrthographicMaxX;
                    iComponent = 0;
                }
                else if (frustumPlaneIter == 2)
                {
                    fEdge = fLightCameraOrthographicMinY;
                    iComponent = 1;
                }
                else
                {
                    fEdge = fLightCameraOrthographicMaxY;
                    iComponent = 1;
                }

                for (int triIter = 0; triIter < iTriangleCnt; ++triIter)
                {
                    if (!triangleCulled[triIter])
                    {
                        int iInsideVertCount = 0;
                        float[] tempOrder;

                        if (frustumPlaneIter == 0)
                        {
                            for (int triPtIter = 0; triPtIter < 3; ++triPtIter)
                            {
                                if (trianglePt[triIter][triPtIter][0] > vLightCameraOrthographicMin[0])
                                {
                                    iPointPassesCollision[triPtIter] = 1;
                                }
                                else
                                {
                                    iPointPassesCollision[triPtIter] = 0;
                                }
                                iInsideVertCount += iPointPassesCollision[triPtIter];
                            }
                        }
                        else if (frustumPlaneIter == 1)
                        {
                            for (int triPtIter = 0; triPtIter < 3; ++triPtIter)
                            {
                                if (trianglePt[triIter][triPtIter][0] < vLightCameraOrthographicMax[0])
                                {
                                    iPointPassesCollision[triPtIter] = 1;
                                }
                                else
                                {
                                    iPointPassesCollision[triPtIter] = 0;
                                }
                                iInsideVertCount += iPointPassesCollision[triPtIter];
                            }
                        }
                        else if (frustumPlaneIter == 2)
                        {
                            for (int triPtIter = 0; triPtIter < 3; ++triPtIter)
                            {
                                if (trianglePt[triIter][triPtIter][1] > vLightCameraOrthographicMin[1])
                                {
                                    iPointPassesCollision[triPtIter] = 1;
                                }
                                else
                                {
                                    iPointPassesCollision[triPtIter] = 0;
                                }
                                iInsideVertCount += iPointPassesCollision[triPtIter];
                            }
                        }
                        else
                        {
                            for (int triPtIter = 0; triPtIter < 3; ++triPtIter)
                            {
                                if (trianglePt[triIter][triPtIter][1] < vLightCameraOrthographicMax[1])
                                {
                                    iPointPassesCollision[triPtIter] = 1;
                                }
                                else
                                {
                                    iPointPassesCollision[triPtIter] = 0;
                                }
                                iInsideVertCount += iPointPassesCollision[triPtIter];
                            }
                        }

                        if (iPointPassesCollision[1] != 0 && iPointPassesCollision[0] == 0)
                        {
                            tempOrder = trianglePt[triIter][0];
                            trianglePt[triIter][0] = trianglePt[triIter][1];
                            trianglePt[triIter][1] = tempOrder;
                            iPointPassesCollision[0] = 1;
                            iPointPassesCollision[1] = 0;
                        }
                        if (iPointPassesCollision[2] != 0 && iPointPassesCollision[1] == 0)
                        {
                            tempOrder = trianglePt[triIter][1];
                            trianglePt[triIter][1] = trianglePt[triIter][2];
                            trianglePt[triIter][2] = tempOrder;
                            iPointPassesCollision[1] = 1;
                            iPointPassesCollision[2] = 0;
                        }
                        if (iPointPassesCollision[1] != 0 && iPointPassesCollision[0] == 0)
                        {
                            tempOrder = trianglePt[triIter][0];
                            trianglePt[triIter][0] = trianglePt[triIter][1];
                            trianglePt[triIter][1] = tempOrder;
                            iPointPassesCollision[0] = 1;
                            iPointPassesCollision[1] = 0;
                        }

                        if (iInsideVertCount == 0)
                        {
                            triangleCulled[triIter] = true;
                        }
                        else if (iInsideVertCount == 1)
                        {
                            triangleCulled[triIter] = false;

                            float[] vVert0ToVert1 = DxMath.XMVectorSubtract(trianglePt[triIter][1], trianglePt[triIter][0]);
                            float[] vVert0ToVert2 = DxMath.XMVectorSubtract(trianglePt[triIter][2], trianglePt[triIter][0]);

                            float fHitPointTimeRatio = fEdge - trianglePt[triIter][0][iComponent];
                            float fDistanceAlongVector01 = fHitPointTimeRatio / vVert0ToVert1[iComponent];
                            float fDistanceAlongVector02 = fHitPointTimeRatio / vVert0ToVert2[iComponent];
                            vVert0ToVert1 = DxMath.XMVectorMultiply(vVert0ToVert1, DxMath.XMVectorSet(fDistanceAlongVector01, fDistanceAlongVector01, fDistanceAlongVector01, fDistanceAlongVector01));
                            vVert0ToVert1 = DxMath.XMVectorAdd(vVert0ToVert1, trianglePt[triIter][0]);
                            vVert0ToVert2 = DxMath.XMVectorMultiply(vVert0ToVert2, DxMath.XMVectorSet(fDistanceAlongVector02, fDistanceAlongVector02, fDistanceAlongVector02, fDistanceAlongVector02));
                            vVert0ToVert2 = DxMath.XMVectorAdd(vVert0ToVert2, trianglePt[triIter][0]);

                            trianglePt[triIter][1] = vVert0ToVert2;
                            trianglePt[triIter][2] = vVert0ToVert1;
                        }
                        else if (iInsideVertCount == 2)
                        {
                            trianglePt[iTriangleCnt][0] = trianglePt[triIter + 1][0];
                            trianglePt[iTriangleCnt][1] = trianglePt[triIter + 1][1];
                            trianglePt[iTriangleCnt][2] = trianglePt[triIter + 1][2];
                            triangleCulled[iTriangleCnt] = triangleCulled[triIter + 1];

                            triangleCulled[triIter] = false;
                            triangleCulled[triIter + 1] = false;

                            float[] vVert2ToVert0 = DxMath.XMVectorSubtract(trianglePt[triIter][0], trianglePt[triIter][2]);
                            float[] vVert2ToVert1 = DxMath.XMVectorSubtract(trianglePt[triIter][1], trianglePt[triIter][2]);

                            float fHitPointTime_2_0 = fEdge - trianglePt[triIter][2][iComponent];
                            float fDistanceAlongVector_2_0 = fHitPointTime_2_0 / vVert2ToVert0[iComponent];
                            vVert2ToVert0 = DxMath.XMVectorMultiply(vVert2ToVert0, DxMath.XMVectorSet(fDistanceAlongVector_2_0, fDistanceAlongVector_2_0, fDistanceAlongVector_2_0, fDistanceAlongVector_2_0));
                            vVert2ToVert0 = DxMath.XMVectorAdd(vVert2ToVert0, trianglePt[triIter][2]);

                            trianglePt[triIter + 1][0] = trianglePt[triIter][0];
                            trianglePt[triIter + 1][1] = trianglePt[triIter][1];
                            trianglePt[triIter + 1][2] = vVert2ToVert0;

                            float fHitPointTime_2_1 = fEdge - trianglePt[triIter][2][iComponent];
                            float fDistanceAlongVector_2_1 = fHitPointTime_2_1 / vVert2ToVert1[iComponent];
                            vVert2ToVert1 = DxMath.XMVectorMultiply(vVert2ToVert1, DxMath.XMVectorSet(fDistanceAlongVector_2_1, fDistanceAlongVector_2_1, fDistanceAlongVector_2_1, fDistanceAlongVector_2_1));
                            vVert2ToVert1 = DxMath.XMVectorAdd(vVert2ToVert1, trianglePt[triIter][2]);
                            trianglePt[triIter][0] = trianglePt[triIter + 1][1];
                            trianglePt[triIter][1] = trianglePt[triIter + 1][2];
                            trianglePt[triIter][2] = vVert2ToVert1;
                            ++iTriangleCnt;
                            ++triIter;
                        }
                        else
                        {
                            triangleCulled[triIter] = false;
                        }
                    }
                }
            }
            for (int index = 0; index < iTriangleCnt; ++index)
            {
                if (!triangleCulled[index])
                {
                    for (int vertind = 0; vertind < 3; ++vertind)
                    {
                        float fTriangleCoordZ = trianglePt[index][vertind][2];
                        if (nearFar[0] > fTriangleCoordZ)
                        {
                            nearFar[0] = fTriangleCoordZ;
                        }
                        if (nearFar[1] < fTriangleCoordZ)
                        {
                            nearFar[1] = fTriangleCoordZ;
                        }
                    }
                }
            }
        }
    }

    void CreateAABBPoints(float[][] vAABBPoints, float[] vCenter, float[] vExtents)
    {
        float[][] vExtentsMap = new float[][] {
            DxMath.XMVectorSet(1.0f, 1.0f, -1.0f, 1.0f),
            DxMath.XMVectorSet(-1.0f, 1.0f, -1.0f, 1.0f),
            DxMath.XMVectorSet(1.0f, -1.0f, -1.0f, 1.0f),
            DxMath.XMVectorSet(-1.0f, -1.0f, -1.0f, 1.0f),
            DxMath.XMVectorSet(1.0f, 1.0f, 1.0f, 1.0f),
            DxMath.XMVectorSet(-1.0f, 1.0f, 1.0f, 1.0f),
            DxMath.XMVectorSet(1.0f, -1.0f, 1.0f, 1.0f),
            DxMath.XMVectorSet(-1.0f, -1.0f, 1.0f, 1.0f)
        };

        for (int index = 0; index < 8; ++index)
        {
            vAABBPoints[index] = DxMath.XMVectorMultiplyAdd(vExtentsMap[index], vExtents, vCenter);
        }
    }

    public bool InitFrame(SdkMesh mesh)
    {
        if (!ReleaseAndAllocateNewShadowResources())
        {
            return false;
        }

        float[] matViewCameraProjection = m_pViewerCamera.GetProjMatrix();
        float[] matViewCameraView = m_pViewerCamera.GetViewMatrix();
        float[] matLightCameraView = m_pLightCamera.GetViewMatrix();

        float[] matInverseViewCamera = DxMath.XMMatrixInverse(matViewCameraView);

        float[] g_vHalfVector = DxMath.XMVectorSet(0.5f, 0.5f, 0.5f, 0.5f);
        float[] vSceneCenter = DxMath.XMVectorAdd(m_vSceneAABBMin, m_vSceneAABBMax);
        vSceneCenter = DxMath.XMVectorMultiply(vSceneCenter, g_vHalfVector);
        float[] vSceneExtents = DxMath.XMVectorSubtract(m_vSceneAABBMax, m_vSceneAABBMin);
        vSceneExtents = DxMath.XMVectorMultiply(vSceneExtents, g_vHalfVector);

        float[][] vSceneAABBPointsLightSpace = new float [8][];
        CreateAABBPoints(vSceneAABBPointsLightSpace, vSceneCenter, vSceneExtents);
        for (int index = 0; index < 8; ++index)
        {
            vSceneAABBPointsLightSpace[index] = DxMath.XMVector4Transform(vSceneAABBPointsLightSpace[index], matLightCameraView);
        }

        float fFrustumIntervalBegin;
        float fFrustumIntervalEnd;
        float[] vLightCameraOrthographicMin;
        float[] vLightCameraOrthographicMax;
        float fCameraNearFarRange = m_pViewerCamera.GetFarClip() - m_pViewerCamera.GetNearClip();

        float[] g_vFLTMAX = DxMath.XMVectorSet(float.MaxValue, float.MaxValue, float.MaxValue, float.MaxValue);
        float[] g_vFLTMIN = DxMath.XMVectorSet(-float.MaxValue, -float.MaxValue, -float.MaxValue, -float.MaxValue);
        float[] vWorldUnitsPerTexel = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);

        for (int iCascadeIndex = 0; iCascadeIndex < m_CopyOfCascadeConfig.m_nCascadeLevels; ++iCascadeIndex)
        {
            if (m_eSelectedCascadesFit == FIT_TO_CASCADES)
            {
                if (iCascadeIndex == 0) fFrustumIntervalBegin = 0.0f;
                else fFrustumIntervalBegin = (float)m_iCascadePartitionsZeroToOne[iCascadeIndex - 1];
            }
            else
            {
                fFrustumIntervalBegin = 0.0f;
            }

            fFrustumIntervalEnd = (float)m_iCascadePartitionsZeroToOne[iCascadeIndex];
            fFrustumIntervalBegin /= (float)m_iCascadePartitionsMax;
            fFrustumIntervalEnd /= (float)m_iCascadePartitionsMax;
            fFrustumIntervalBegin = fFrustumIntervalBegin * fCameraNearFarRange;
            fFrustumIntervalEnd = fFrustumIntervalEnd * fCameraNearFarRange;
            float[][] vFrustumPoints = new float [8][];

            CreateFrustumPointsFromCascadeInterval(fFrustumIntervalBegin, fFrustumIntervalEnd, matViewCameraProjection, vFrustumPoints);

            vLightCameraOrthographicMin = g_vFLTMAX;
            vLightCameraOrthographicMax = g_vFLTMIN;

            float[] vTempTranslatedCornerPoint;
            for (int icpIndex = 0; icpIndex < 8; ++icpIndex)
            {
                vFrustumPoints[icpIndex] = DxMath.XMVector4Transform(vFrustumPoints[icpIndex], matInverseViewCamera);
                vTempTranslatedCornerPoint = DxMath.XMVector4Transform(vFrustumPoints[icpIndex], matLightCameraView);
                vLightCameraOrthographicMin = DxMath.XMVectorMin(vTempTranslatedCornerPoint, vLightCameraOrthographicMin);
                vLightCameraOrthographicMax = DxMath.XMVectorMax(vTempTranslatedCornerPoint, vLightCameraOrthographicMax);
            }

            if (m_eSelectedCascadesFit == FIT_TO_SCENE)
            {
                float[] vDiagonal = DxMath.XMVectorSubtract(vFrustumPoints[0], vFrustumPoints[6]);
                vDiagonal = DxMath.XMVector3Length(vDiagonal);

                float fCascadeBound = vDiagonal[0];

                float[] vBoarderOffset = DxMath.XMVectorMultiply(DxMath.XMVectorSubtract(vDiagonal,
                                                                                         DxMath.XMVectorSubtract(vLightCameraOrthographicMax, vLightCameraOrthographicMin)),
                                                                 g_vHalfVector);
                vBoarderOffset = DxMath.XMVectorMultiply(vBoarderOffset, DxMath.XMVectorSet(1.0f, 1.0f, 0.0f, 0.0f));

                vLightCameraOrthographicMax = DxMath.XMVectorAdd(vLightCameraOrthographicMax, vBoarderOffset);
                vLightCameraOrthographicMin = DxMath.XMVectorSubtract(vLightCameraOrthographicMin, vBoarderOffset);

                float fWorldUnitsPerTexel = fCascadeBound / (float)m_CopyOfCascadeConfig.m_iBufferSize;
                vWorldUnitsPerTexel = DxMath.XMVectorSet(fWorldUnitsPerTexel, fWorldUnitsPerTexel, 0.0f, 0.0f);
            }
            else if (m_eSelectedCascadesFit == FIT_TO_CASCADES)
            {
                float fScaleDuetoBlureAMT = ((float)(m_iShadowBlurSize * 2 + 1) / (float)m_CopyOfCascadeConfig.m_iBufferSize);
                float[] vScaleDuetoBlureAMT = DxMath.XMVectorSet(fScaleDuetoBlureAMT, fScaleDuetoBlureAMT, 0.0f, 0.0f);

                float fNormalizeByBufferSize = (1.0f / (float)m_CopyOfCascadeConfig.m_iBufferSize);
                float[] vNormalizeByBufferSize = DxMath.XMVectorSet(fNormalizeByBufferSize, fNormalizeByBufferSize, 0.0f, 0.0f);

                float[] vBoarderOffset = DxMath.XMVectorSubtract(vLightCameraOrthographicMax, vLightCameraOrthographicMin);
                vBoarderOffset = DxMath.XMVectorMultiply(vBoarderOffset, g_vHalfVector);
                vBoarderOffset = DxMath.XMVectorMultiply(vBoarderOffset, vScaleDuetoBlureAMT);
                vLightCameraOrthographicMax = DxMath.XMVectorAdd(vLightCameraOrthographicMax, vBoarderOffset);
                vLightCameraOrthographicMin = DxMath.XMVectorSubtract(vLightCameraOrthographicMin, vBoarderOffset);

                vWorldUnitsPerTexel = DxMath.XMVectorSubtract(vLightCameraOrthographicMax, vLightCameraOrthographicMin);
                vWorldUnitsPerTexel = DxMath.XMVectorMultiply(vWorldUnitsPerTexel, vNormalizeByBufferSize);
            }
            if (m_bMoveLightTexelSize)
            {
                vLightCameraOrthographicMin = DxMath.XMVectorDivide(vLightCameraOrthographicMin, vWorldUnitsPerTexel);
                vLightCameraOrthographicMin = DxMath.XMVectorFloor(vLightCameraOrthographicMin);
                vLightCameraOrthographicMin = DxMath.XMVectorMultiply(vLightCameraOrthographicMin, vWorldUnitsPerTexel);

                vLightCameraOrthographicMax = DxMath.XMVectorDivide(vLightCameraOrthographicMax, vWorldUnitsPerTexel);
                vLightCameraOrthographicMax = DxMath.XMVectorFloor(vLightCameraOrthographicMax);
                vLightCameraOrthographicMax = DxMath.XMVectorMultiply(vLightCameraOrthographicMax, vWorldUnitsPerTexel);
            }

            float fNearPlane = 0.0f;
            float fFarPlane = 10000.0f;

            if (m_eSelectedNearFarFit == FIT_NEARFAR_AABB)
            {
                float[] vLightSpaceSceneAABBminValue = g_vFLTMAX;
                float[] vLightSpaceSceneAABBmaxValue = g_vFLTMIN;
                for (int index = 0; index < 8; ++index)
                {
                    vLightSpaceSceneAABBminValue = DxMath.XMVectorMin(vSceneAABBPointsLightSpace[index], vLightSpaceSceneAABBminValue);
                    vLightSpaceSceneAABBmaxValue = DxMath.XMVectorMax(vSceneAABBPointsLightSpace[index], vLightSpaceSceneAABBmaxValue);
                }

                fNearPlane = vLightSpaceSceneAABBminValue[2];
                fFarPlane = vLightSpaceSceneAABBmaxValue[2];
            }
            else if (m_eSelectedNearFarFit == FIT_NEARFAR_SCENE_AABB)
            {
                float[] nearFar = new float[2];
                ComputeNearAndFar(nearFar, vLightCameraOrthographicMin, vLightCameraOrthographicMax, vSceneAABBPointsLightSpace);
                fNearPlane = nearFar[0];
                fFarPlane = nearFar[1];
            }

            m_matShadowProj[iCascadeIndex] = DxMath.XMMatrixOrthographicOffCenterLH(
                vLightCameraOrthographicMin[0],
                vLightCameraOrthographicMax[0],
                vLightCameraOrthographicMin[1],
                vLightCameraOrthographicMax[1],
                fNearPlane, fFarPlane);

            m_fCascadePartitionsFrustum[iCascadeIndex] = fFrustumIntervalEnd;
        }
        m_matShadowView = m_pLightCamera.GetViewMatrix();

        return true;
    }

    public bool PrepareShadowConstants()
    {
        float[] data = new float[16];
        for (int currentCascade = 0; currentCascade < m_CopyOfCascadeConfig.m_nCascadeLevels; ++currentCascade)
        {
            float[] dxmatWorldViewProjection = DxMath.XMMatrixMultiply(m_matShadowView, m_matShadowProj[currentCascade]);
            float[] transposed = DxMath.XMMatrixTranspose(dxmatWorldViewProjection);
            for (int i = 0; i < 16; i++)
            {
                data[i] = transposed[i];
            }
            ZP.zp_buffer_update_f32(m_pcbShadowCascade[currentCascade], 0, data, 16);
        }
        return true;
    }

    public void RenderShadowsForAllCascades(SdkMesh pMesh)
    {
        Dictionary<int, int> pipelines = GetShadowPipelines(pMesh);
        int size = m_CopyOfCascadeConfig.m_iBufferSize;
        int kernelSize = 0;
        int blurX = 0;
        int blurY = 0;
        if (m_iShadowBlurSize > 1)
        {
            int iKernelShader = m_iShadowBlurSize / 2 - 1;
            kernelSize = 3 + 2 * iKernelShader;
            blurX = GetBlurPipeline(true, kernelSize);
            blurY = GetBlurPipeline(false, kernelSize);
        }
        if (Failed)
        {
            return;
        }

        if (shadowQuery != 0) ZP.zp_query_begin(shadowQuery);
        for (int iCurrentCascade = 0; iCurrentCascade < m_CopyOfCascadeConfig.m_nCascadeLevels; ++iCurrentCascade)
        {
            ZP.zp_pass_begin();
            ZP.zp_pass_color(0, m_pCascadedShadowMapVarianceTextureArray, 0, iCurrentCascade, m_bClearVarianceTextures ? ZP.ZP_LOAD_CLEAR : ZP.ZP_LOAD_LOAD, ZP.ZP_STORE_STORE, 0.0f, 0.0f, 0.0f, 0.0f);
            ZP.zp_pass_depth(m_pTemporaryShadowDepthBufferTexture, 0, 0, ZP.ZP_LOAD_CLEAR, ZP.ZP_STORE_DISCARD, 1.0f, 0);
            ZP.zp_pass_open();
            ZP.zp_viewport(0.0f, 0.0f, (float)size, (float)size, 0.0f, 1.0f);
            ZP.zp_bind_uniform_buffer(0, m_pcbShadowCascade[iCurrentCascade], 0, 64);
            pMesh.Render(pipelines, 0, m_pSamLinear, false);
            ZP.zp_pass_close();
        }
        m_bClearVarianceTextures = false;
        if (shadowQuery != 0) ZP.zp_query_end(shadowQuery);

        if (blurQuery != 0) ZP.zp_query_begin(blurQuery);
        if (m_iShadowBlurSize > 1)
        {
            for (int iCurrentCascade = 0; iCurrentCascade < m_CopyOfCascadeConfig.m_nCascadeLevels; ++iCurrentCascade)
            {
                ZP.zp_pass_begin();
                ZP.zp_pass_color(0, m_pCascadedShadowMapTempBlurTexture, 0, 0, ZP.ZP_LOAD_DONT_CARE, ZP.ZP_STORE_STORE, 0.0f, 0.0f, 0.0f, 0.0f);
                ZP.zp_pass_open();
                ZP.zp_viewport(0.0f, 0.0f, (float)size, (float)size, 0.0f, 1.0f);
                ZP.zp_bind_pipeline(blurX);
                ZP.zp_bind_uniform_buffer(2, m_pcbBlurLayer[iCurrentCascade], 0, 16);
                ZP.zp_bind_texture(5, m_pCascadedShadowMapVarianceTextureArray, m_pSamShadowPoint);
                ZP.zp_draw(4, 0, 1, 0);
                ZP.zp_pass_close();

                ZP.zp_pass_begin();
                ZP.zp_pass_color(0, m_pCascadedShadowMapVarianceTextureArray, 0, iCurrentCascade, ZP.ZP_LOAD_DONT_CARE, ZP.ZP_STORE_STORE, 0.0f, 0.0f, 0.0f, 0.0f);
                ZP.zp_pass_open();
                ZP.zp_viewport(0.0f, 0.0f, (float)size, (float)size, 0.0f, 1.0f);
                ZP.zp_bind_pipeline(blurY);
                ZP.zp_bind_uniform_buffer(2, m_pcbBlurLayer[MAX_CASCADES], 0, 16);
                ZP.zp_bind_texture(5, m_pCascadedShadowMapTempBlurTexture, m_pSamShadowPoint);
                ZP.zp_draw(4, 0, 1, 0);
                ZP.zp_pass_close();
            }
        }
        if (blurQuery != 0) ZP.zp_query_end(blurQuery);
    }

    static int Bits(float v)
    {
        return BitConverter.SingleToInt32Bits(v);
    }

    public void RenderScene(SrgbTarget srgbTarget, SdkMesh pMesh, FirstPersonCamera pActiveCamera, bool bVisualize)
    {
        float[] dxmatCameraProj = pActiveCamera.GetProjMatrix();
        float[] dxmatCameraView = pActiveCamera.GetViewMatrix();

        if (m_eSelectedCamera >= ORTHO_CAMERA1)
        {
            dxmatCameraProj = m_matShadowProj[m_eSelectedCamera - 2];
            dxmatCameraView = m_matShadowView;
        }

        float[] dxmatWorldViewProjection = DxMath.XMMatrixMultiply(dxmatCameraView, dxmatCameraProj);

        int[] cb = new int[CB_FLOATS];
        float[] transposed = DxMath.XMMatrixTranspose(dxmatWorldViewProjection);
        for (int i = 0; i < 16; i++)
            cb[i] = Bits(transposed[i]);
        float[] dxmatIdentity = DxMath.XMMatrixIdentity();
        transposed = DxMath.XMMatrixTranspose(dxmatIdentity);
        for (int i = 0; i < 16; i++)
            cb[16 + i] = Bits(transposed[i]);
        transposed = DxMath.XMMatrixTranspose(dxmatCameraView);
        for (int i = 0; i < 16; i++)
            cb[32 + i] = Bits(transposed[i]);
        transposed = DxMath.XMMatrixTranspose(m_matShadowView);
        for (int i = 0; i < 16; i++)
            cb[48 + i] = Bits(transposed[i]);

        // prisma reads render targets with v = 0 at the bottom, so the shadow matrix keeps y instead of flipping it
        float[] dxmatTextureScale = DxMath.XMMatrixScaling(0.5f, 0.5f, 1.0f);
        float[] dxmatTextureTranslation = DxMath.XMMatrixTranslation(0.5f, 0.5f, 0.0f);

        for (int index = 0; index < m_CopyOfCascadeConfig.m_nCascadeLevels; ++index)
        {
            float[] mShadowTexture = DxMath.XMMatrixMultiply(DxMath.XMMatrixMultiply(m_matShadowProj[index], dxmatTextureScale), dxmatTextureTranslation);
            cb[96 + index * 4] = Bits(mShadowTexture[0]);
            cb[96 + index * 4 + 1] = Bits(mShadowTexture[5]);
            cb[96 + index * 4 + 2] = Bits(mShadowTexture[10]);
            cb[96 + index * 4 + 3] = Bits(1.0f);

            cb[64 + index * 4] = Bits(mShadowTexture[12]);
            cb[64 + index * 4 + 1] = Bits(mShadowTexture[13]);
            cb[64 + index * 4 + 2] = Bits(mShadowTexture[14]);
            cb[64 + index * 4 + 3] = Bits(0.0f);
        }

        cb[128] = m_CopyOfCascadeConfig.m_nCascadeLevels;
        cb[129] = bVisualize ? 1 : 0;
        cb[130] = Bits(1.0f / (float)m_pCascadeConfig.m_iBufferSize);
        cb[131] = Bits((float)(m_pCascadeConfig.m_iBufferSize - 1.0f) / (float)m_pCascadeConfig.m_iBufferSize);
        cb[132] = Bits(m_fBlurBetweenCascadesAmount);
        cb[133] = Bits(1.0f / (float)m_CopyOfCascadeConfig.m_iBufferSize);
        cb[134] = Bits(1.0f / (float)m_CopyOfCascadeConfig.m_iBufferSize / m_CopyOfCascadeConfig.m_nCascadeLevels);

        for (int index = 0; index < MAX_CASCADES; ++index)
        {
            cb[136 + index] = Bits(m_fCascadePartitionsFrustum[index]);
        }

        float[] ep = m_pLightCamera.GetEyePt();
        float[] lp = m_pLightCamera.GetLookAtPt();
        ep = DxMath.XMVectorSubtract(ep, lp);
        ep = DxMath.XMVector3Normalize(ep);

        cb[144] = Bits(ep[0]);
        cb[145] = Bits(ep[1]);
        cb[146] = Bits(ep[2]);
        cb[147] = Bits(1.0f);
        ZP.zp_buffer_update_i32(m_pcbGlobalConstantBuffer, 0, cb, CB_FLOATS);

        Dictionary<int, int> pipelines = GetScenePipelines(pMesh, m_CopyOfCascadeConfig.m_nCascadeLevels, m_iBlurBetweenCascades, m_eSelectedCascadeSelection);
        if (Failed)
        {
            return;
        }

        if (sceneQuery != 0) ZP.zp_query_begin(sceneQuery);
        srgbTarget.BeginPass(0.0f, 0.25f, 0.25f, 0.55f);
        ZP.zp_bind_uniform_buffer(0, m_pcbGlobalConstantBuffer, 0, CB_FLOATS * 4);
        ZP.zp_bind_texture(5, m_pCascadedShadowMapVarianceTextureArray, m_pSamShadow[m_eShadowFilter]);
        pMesh.Render(pipelines, 0, m_pSamLinear, true);
        ZP.zp_pass_close();
        srgbTarget.CopyToWindow();
        if (sceneQuery != 0) ZP.zp_query_end(sceneQuery);
    }

    public void CollectTimes()
    {
        if (shadowQuery != 0)
        {
            double ns = ZP.zp_query_result(shadowQuery, true);
            if (ns >= 0.0)
            {
                ShadowNs += ns;
                ShadowSamples++;
            }
        }
        if (blurQuery != 0)
        {
            double ns = ZP.zp_query_result(blurQuery, true);
            if (ns >= 0.0)
            {
                BlurNs += ns;
                BlurSamples++;
            }
        }
        if (sceneQuery != 0)
        {
            double ns = ZP.zp_query_result(sceneQuery, true);
            if (ns >= 0.0)
            {
                SceneNs += ns;
                SceneSamples++;
            }
        }
    }
}

static class VarianceShadows11
{
    static VarianceShadowsManager g_VarianceShadow = new VarianceShadowsManager();
    static FirstPersonCamera g_ViewerCamera;
    static FirstPersonCamera g_LightCamera;
    static FirstPersonCamera g_pActiveCamera;

    static CascadeConfig g_CascadeConfig = new CascadeConfig();
    static SdkMesh g_MeshPowerPlant = new SdkMesh();
    static SdkMesh g_MeshTestScene = new SdkMesh();
    static SdkMesh g_pSelectedMesh;

    static bool g_bVisualizeCascades = false;
    static bool g_bMoveLightTexelSize = true;
    static float g_fAspectRatio = 1.0f;
    static int iSaveLastCascadeValue = 100;
    static int pendingBufferSize = 1024;

    static ComboBox g_DepthBufferFormatCombo = new ComboBox(2, 0, Keys.KEY_B);
    static ComboBox g_CameraSelectCombo = new ComboBox(2 + 3, 0, Keys.KEY_M);
    static ComboBox g_SceneSelectCombo = new ComboBox(2, 0, Keys.KEY_N);
    static ComboBox g_ShadowFilterSelectCombo = new ComboBox(6, 0, Keys.KEY_Y);
    static ComboBox g_FitToCascadesCombo = new ComboBox(2, 0, Keys.KEY_F);
    static ComboBox g_FitToNearFarCombo = new ComboBox(3, 0, Keys.KEY_G);
    static ComboBox g_CascadeSelectionCombo = new ComboBox(2, 0, Keys.KEY_I);
    static ComboBox g_CascadeLevelsCombo = new ComboBox(8, 2, Keys.KEY_K);
    static CheckBox g_VisualizeBox = new CheckBox(false);
    static CheckBox g_TexelBox = new CheckBox(true);
    static CheckBox g_BlendBox = new CheckBox(false);

    static int[] depthFormatData = new int[] { VarianceShadowsManager.CASCADE_FORMAT_R32G32_FLOAT, VarianceShadowsManager.CASCADE_FORMAT_R16G16_FLOAT };
    static int[] fitData = new int[] { VarianceShadowsManager.FIT_TO_SCENE, VarianceShadowsManager.FIT_TO_CASCADES };
    static int[] nearFarData = new int[] { VarianceShadowsManager.FIT_NEARFAR_SCENE_AABB, VarianceShadowsManager.FIT_NEARFAR_ZERO_ONE, VarianceShadowsManager.FIT_NEARFAR_AABB };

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

    static int IndexOf(int[] data, int value)
    {
        for (int i = 0; i < data.Length; i++)
        {
            if (data[i] == value) return i;
        }
        return 0;
    }

    static void InitApp()
    {
        g_CascadeConfig.m_nCascadeLevels = 3;
        g_CascadeConfig.m_iBufferSize = 1024;

        g_VarianceShadow.m_iCascadePartitionsZeroToOne[0] = 5;
        g_VarianceShadow.m_iCascadePartitionsZeroToOne[1] = 15;
        g_VarianceShadow.m_iCascadePartitionsZeroToOne[2] = 60;
        g_VarianceShadow.m_iCascadePartitionsZeroToOne[3] = 100;
        g_VarianceShadow.m_iCascadePartitionsZeroToOne[4] = 100;
        g_VarianceShadow.m_iCascadePartitionsZeroToOne[5] = 100;
        g_VarianceShadow.m_iCascadePartitionsZeroToOne[6] = 100;
        g_VarianceShadow.m_iCascadePartitionsZeroToOne[7] = 100;

        g_VarianceShadow.m_iCascadePartitionsMax = 100;

        g_CascadeConfig.m_ShadowBufferFormat = depthFormatData[g_DepthBufferFormatCombo.Selected];

        g_VarianceShadow.m_bMoveLightTexelSize = g_bMoveLightTexelSize;
        g_VarianceShadow.m_eSelectedCascadesFit = VarianceShadowsManager.FIT_TO_SCENE;
        g_VarianceShadow.m_eSelectedNearFarFit = VarianceShadowsManager.FIT_NEARFAR_SCENE_AABB;
        g_VarianceShadow.m_eSelectedCascadeSelection = VarianceShadowsManager.CASCADE_SELECTION_MAP;
        g_CascadeLevelsCombo.Selected = g_CascadeConfig.m_nCascadeLevels - 1;
    }

    static void SelectCamera()
    {
        g_VarianceShadow.m_eSelectedCamera = g_CameraSelectCombo.Selected;
        if (g_VarianceShadow.m_eSelectedCamera < 1)
        {
            g_pActiveCamera = g_ViewerCamera;
        }
        else
        {
            g_pActiveCamera = g_LightCamera;
        }
        g_ViewerCamera.Active = g_pActiveCamera == g_ViewerCamera;
        g_LightCamera.Active = g_pActiveCamera == g_LightCamera;
    }

    static void UpdateViewerCameraNearFar()
    {
        float[] vMeshExtents = DxMath.XMVectorSubtract(g_VarianceShadow.GetSceneAABBMax(), g_VarianceShadow.GetSceneAABBMin());
        float[] vMeshLength = DxMath.XMVector3Length(vMeshExtents);
        float fMeshLength = vMeshLength[0];
        g_ViewerCamera.SetProjParams(DxMath.XM_PI / 4, g_fAspectRatio, 0.05f, fMeshLength);
    }

    static bool CreateD3DComponents(string shaderDir)
    {
        g_ViewerCamera = new FirstPersonCamera();
        g_LightCamera = new FirstPersonCamera();

        float[] vecEye = DxMath.XMVectorSet(100.0f, 5.0f, 5.0f, 0.0f);
        float[] vecAt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
        float[] vMin = DxMath.XMVectorSet(-1000.0f, -1000.0f, -1000.0f, 0.0f);
        float[] vMax = DxMath.XMVectorSet(1000.0f, 1000.0f, 1000.0f, 0.0f);

        g_ViewerCamera.SetViewParams(vecEye, vecAt);
        g_ViewerCamera.SetRotateButtons(true, false, false, false);
        g_ViewerCamera.SetScalers(0.01f, 10.0f);
        g_ViewerCamera.SetDrag(true, 0.25f);
        g_ViewerCamera.SetEnableYAxisMovement(true);
        g_ViewerCamera.SetClipToBoundary(true, vMin, vMax);
        g_ViewerCamera.FrameMove(0);

        vecEye = DxMath.XMVectorSet(-320.0f, 300.0f, -220.3f, 0.0f);
        vecAt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);

        g_LightCamera.SetViewParams(vecEye, vecAt);
        g_LightCamera.SetRotateButtons(true, false, false, false);
        g_LightCamera.SetScalers(0.01f, 50.0f);
        g_LightCamera.SetDrag(true, 0.25f);
        g_LightCamera.SetEnableYAxisMovement(true);
        g_LightCamera.SetClipToBoundary(true, vMin, vMax);
        g_LightCamera.SetProjParams(DxMath.XM_PI / 4, 1.0f, 0.1f, 1000.0f);
        g_LightCamera.FrameMove(0);

        g_pActiveCamera = g_ViewerCamera;
        return g_VarianceShadow.Init(shaderDir, g_pSelectedMesh, g_ViewerCamera, g_LightCamera, g_CascadeConfig);
    }

    static void DestroyD3DComponents()
    {
        g_VarianceShadow.DestroyAndDeallocateShadowResources();
    }

    static void OnCascadeSelect()
    {
        int levels = g_CascadeConfig.m_nCascadeLevels;
        if (g_CascadeSelectionCombo.Selected == VarianceShadowsManager.CASCADE_SELECTION_MAP)
        {
            g_VarianceShadow.m_iCascadePartitionsZeroToOne[levels - 1] = iSaveLastCascadeValue;
        }
        else
        {
            iSaveLastCascadeValue = g_VarianceShadow.m_iCascadePartitionsZeroToOne[levels - 1];
            g_VarianceShadow.m_iCascadePartitionsZeroToOne[levels - 1] = 100;
        }
        g_VarianceShadow.m_eSelectedCascadeSelection = g_CascadeSelectionCombo.Selected;
        Console.WriteLine($"L{levels}: {g_VarianceShadow.m_iCascadePartitionsZeroToOne[levels - 1]}");
    }

    static void OnPartition(int ind, int move)
    {
        for (int index = 0; index < ind; ++index)
        {
            int sVal = g_VarianceShadow.m_iCascadePartitionsZeroToOne[index];
            if (move < sVal)
            {
                g_VarianceShadow.m_iCascadePartitionsZeroToOne[index] = move;
            }
        }
        for (int index = ind; index < VarianceShadowsManager.MAX_CASCADES; ++index)
        {
            int sVal = g_VarianceShadow.m_iCascadePartitionsZeroToOne[index];
            if (move >= sVal)
            {
                g_VarianceShadow.m_iCascadePartitionsZeroToOne[index] = move;
            }
        }
    }

    static void OnCascadeLevels()
    {
        int ind = 1 + g_CascadeLevelsCombo.Selected;
        g_CascadeConfig.m_nCascadeLevels = ind;
        int value = 32 * (pendingBufferSize / 32);
        int max = 8192 / g_CascadeConfig.m_nCascadeLevels;
        if (value > max)
        {
            value = max;
            pendingBufferSize = value;
            g_CascadeConfig.m_iBufferSize = value;
            Console.WriteLine($"Texture Size: {value}");
        }

        int selected = g_CameraSelectCombo.Selected;
        g_CameraSelectCombo.Count = 2 + g_CascadeConfig.m_nCascadeLevels;
        if (selected - 1 >= ind)
        {
            selected = ind + 1;
        }
        g_CameraSelectCombo.Selected = selected;

        SelectCamera();
    }

    static void OnSelectedScene(string shaderDir)
    {
        DestroyD3DComponents();
        g_pSelectedMesh = g_SceneSelectCombo.Selected == 0 ? g_MeshPowerPlant : g_MeshTestScene;
        CreateD3DComponents(shaderDir);
        UpdateViewerCameraNearFar();
        SelectCamera();
    }

    static int Step(int key)
    {
        if (Keys.Down(key))
        {
            return ZP.zp_key_down(Keys.KEY_LEFT_SHIFT) ? -1 : 1;
        }
        return 0;
    }

    static void HandleControls(string shaderDir)
    {
        if (g_VisualizeBox.HandleKeyboardKey(Keys.KEY_V))
        {
            g_bVisualizeCascades = g_VisualizeBox.Checked;
            Console.WriteLine(g_bVisualizeCascades ? "Visualize Cascades: on" : "Visualize Cascades: off");
        }

        if (g_DepthBufferFormatCombo.HandleKeyboard())
        {
            g_CascadeConfig.m_ShadowBufferFormat = depthFormatData[g_DepthBufferFormatCombo.Selected];
            Console.WriteLine(g_DepthBufferFormatCombo.Selected == 0 ? "32 bit Buffer" : "16 bit Buffer");
        }

        int sizeStep = Step(Keys.KEY_T);
        if (sizeStep != 0)
        {
            int value = 32 * ((pendingBufferSize / 32) + sizeStep);
            if (value < 32) value = 32;
            if (value > 32 * 128) value = 32 * 128;
            int max = 8192 / g_CascadeConfig.m_nCascadeLevels;
            if (value > max) value = max;
            pendingBufferSize = value;
            Console.WriteLine($"Texture Size: {value}");
        }
        if (!ZP.zp_key_down(Keys.KEY_T) && g_CascadeConfig.m_iBufferSize != pendingBufferSize)
        {
            g_CascadeConfig.m_iBufferSize = pendingBufferSize;
        }

        int blurStep = Step(Keys.KEY_P);
        if (blurStep != 0)
        {
            int slider = g_VarianceShadow.m_iShadowBlurSize / 2 + 1 + blurStep;
            if (slider < 1) slider = 1;
            if (slider > 7) slider = 7;
            g_VarianceShadow.m_iShadowBlurSize = slider * 2 - 1;
            Console.WriteLine($"Shadow Blur: {g_VarianceShadow.m_iShadowBlurSize}");
        }

        if (g_BlendBox.HandleKeyboardKey(Keys.KEY_C))
        {
            g_VarianceShadow.m_iBlurBetweenCascades = g_BlendBox.Checked ? 1 : 0;
            Console.WriteLine(g_BlendBox.Checked ? "Cascade Blur: on" : "Cascade Blur: off");
        }
        int blendStep = Step(Keys.KEY_X);
        if (blendStep != 0)
        {
            int slider = (int)(g_VarianceShadow.m_fBlurBetweenCascadesAmount * 200.0f + 0.5f) + blendStep;
            if (slider < 0) slider = 0;
            if (slider > 100) slider = 100;
            g_VarianceShadow.m_fBlurBetweenCascadesAmount = (float)slider * 0.005f;
            Console.WriteLine($"Cascade Blur {g_VarianceShadow.m_fBlurBetweenCascadesAmount:F3}");
        }

        if (g_SceneSelectCombo.HandleKeyboard())
        {
            Console.WriteLine(g_SceneSelectCombo.Selected == 0 ? "Power Plant" : "Test Scene");
            OnSelectedScene(shaderDir);
        }

        if (g_ShadowFilterSelectCombo.HandleKeyboard())
        {
            g_VarianceShadow.m_eShadowFilter = g_ShadowFilterSelectCombo.Selected;
            Console.WriteLine(FilterName(g_ShadowFilterSelectCombo.Selected));
        }

        if (g_CameraSelectCombo.HandleKeyboard())
        {
            SelectCamera();
            Console.WriteLine(g_CameraSelectCombo.Selected == 0 ? "Eye Camera" : (g_CameraSelectCombo.Selected == 1 ? "Light Camera" : $"Cascade Cam {g_CameraSelectCombo.Selected - 1}"));
        }

        if (g_TexelBox.HandleKeyboardKey(Keys.KEY_L))
        {
            g_bMoveLightTexelSize = g_TexelBox.Checked;
            g_VarianceShadow.m_bMoveLightTexelSize = g_bMoveLightTexelSize;
            Console.WriteLine(g_bMoveLightTexelSize ? "Fit Light to Texels: on" : "Fit Light to Texels: off");
        }
        if (g_FitToCascadesCombo.HandleKeyboard())
        {
            g_VarianceShadow.m_eSelectedCascadesFit = fitData[g_FitToCascadesCombo.Selected];
            Console.WriteLine(g_FitToCascadesCombo.Selected == 0 ? "Fit Scene" : "Fit Cascades");
        }
        if (g_FitToNearFarCombo.HandleKeyboard())
        {
            g_VarianceShadow.m_eSelectedNearFarFit = nearFarData[g_FitToNearFarCombo.Selected];
            Console.WriteLine(g_FitToNearFarCombo.Selected == 0 ? "AABB/Scene NearFar" : (g_FitToNearFarCombo.Selected == 1 ? "0:1 NearFar" : "AABB NearFar"));
        }
        if (g_CascadeSelectionCombo.HandleKeyboard())
        {
            OnCascadeSelect();
            Console.WriteLine(g_CascadeSelectionCombo.Selected == 0 ? "Map Selection" : "Interval Selection");
        }
        if (g_CascadeLevelsCombo.HandleKeyboard())
        {
            OnCascadeLevels();
            Console.WriteLine($"{g_CascadeLevelsCombo.Selected + 1} Level(s)");
        }

        int[] partitionKeys = new int[] { Keys.KEY_1, Keys.KEY_2, Keys.KEY_3, Keys.KEY_4, Keys.KEY_5, Keys.KEY_6, Keys.KEY_7, Keys.KEY_8 };
        for (int index = 0; index < g_CascadeConfig.m_nCascadeLevels; ++index)
        {
            int partitionStep = Step(partitionKeys[index]);
            if (partitionStep != 0)
            {
                int move = g_VarianceShadow.m_iCascadePartitionsZeroToOne[index] + partitionStep;
                if (move < 0) move = 0;
                if (move > 100) move = 100;
                g_VarianceShadow.m_iCascadePartitionsZeroToOne[index] = move;
                OnPartition(index, move);
                Console.WriteLine($"L{index + 1}: {g_VarianceShadow.m_iCascadePartitionsZeroToOne[index]}");
            }
        }
    }

    static string FilterName(int filter)
    {
        if (filter == 0) return "Anisotropic 16x";
        if (filter == 1) return "Anisotropic 8x";
        if (filter == 2) return "Anisotropic 4x";
        if (filter == 3) return "Anisotropic 2x";
        if (filter == 4) return "Linear";
        return "Point";
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        int frames = 0;
        float fixedStep = -1.0f;
        string shot = null;
        string sceneArg = "powerplant";
        string fitArg = "scene";
        string nearFarArg = "scene";
        string selectArg = "map";
        string filterArg = "aniso16";
        string partitionsArg = null;
        int cameraArg = 0;
        InitApp();
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "frames" && i + 1 < args.Length) frames = int.Parse(args[++i]);
            else if (args[i] == "time" && i + 1 < args.Length) fixedStep = float.Parse(args[++i]);
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
            else if (args[i] == "scene" && i + 1 < args.Length) sceneArg = args[++i];
            else if (args[i] == "visualize" && i + 1 < args.Length) g_bVisualizeCascades = int.Parse(args[++i]) != 0;
            else if (args[i] == "depthformat" && i + 1 < args.Length)
            {
                int bits = int.Parse(args[++i]);
                g_DepthBufferFormatCombo.Selected = bits == 16 ? 1 : 0;
                g_CascadeConfig.m_ShadowBufferFormat = depthFormatData[g_DepthBufferFormatCombo.Selected];
            }
            else if (args[i] == "size" && i + 1 < args.Length)
            {
                g_CascadeConfig.m_iBufferSize = int.Parse(args[++i]);
                pendingBufferSize = g_CascadeConfig.m_iBufferSize;
            }
            else if (args[i] == "blur" && i + 1 < args.Length) g_VarianceShadow.m_iShadowBlurSize = int.Parse(args[++i]);
            else if (args[i] == "blend" && i + 1 < args.Length) g_VarianceShadow.m_iBlurBetweenCascades = int.Parse(args[++i]);
            else if (args[i] == "blendamount" && i + 1 < args.Length) g_VarianceShadow.m_fBlurBetweenCascadesAmount = float.Parse(args[++i]);
            else if (args[i] == "filter" && i + 1 < args.Length) filterArg = args[++i];
            else if (args[i] == "texelsnap" && i + 1 < args.Length) g_bMoveLightTexelSize = int.Parse(args[++i]) != 0;
            else if (args[i] == "fit" && i + 1 < args.Length) fitArg = args[++i];
            else if (args[i] == "nearfar" && i + 1 < args.Length) nearFarArg = args[++i];
            else if (args[i] == "select" && i + 1 < args.Length) selectArg = args[++i];
            else if (args[i] == "cascades" && i + 1 < args.Length)
            {
                g_CascadeConfig.m_nCascadeLevels = int.Parse(args[++i]);
                g_CascadeLevelsCombo.Selected = g_CascadeConfig.m_nCascadeLevels - 1;
            }
            else if (args[i] == "camera" && i + 1 < args.Length) cameraArg = int.Parse(args[++i]);
            else if (args[i] == "partitions" && i + 1 < args.Length) partitionsArg = args[++i];
        }
        if (g_CascadeConfig.m_nCascadeLevels < 1 || g_CascadeConfig.m_nCascadeLevels > VarianceShadowsManager.MAX_CASCADES)
        {
            Console.WriteLine("VarianceShadows11: cascades must be 1 to 8");
            return 1;
        }
        if (g_VarianceShadow.m_iShadowBlurSize < 1 || g_VarianceShadow.m_iShadowBlurSize > 13 || g_VarianceShadow.m_iShadowBlurSize % 2 == 0)
        {
            Console.WriteLine("VarianceShadows11: blur must be an odd number from 1 to 13");
            return 1;
        }
        if (partitionsArg != null)
        {
            string[] parts = partitionsArg.Split(',');
            for (int i = 0; i < parts.Length && i < VarianceShadowsManager.MAX_CASCADES; i++)
            {
                g_VarianceShadow.m_iCascadePartitionsZeroToOne[i] = int.Parse(parts[i]);
            }
        }
        g_CameraSelectCombo.Count = 2 + g_CascadeConfig.m_nCascadeLevels;
        if (cameraArg >= g_CameraSelectCombo.Count)
        {
            cameraArg = g_CameraSelectCombo.Count - 1;
        }
        g_CameraSelectCombo.Selected = cameraArg;
        g_SceneSelectCombo.Selected = sceneArg == "testscene" ? 1 : 0;
        g_FitToCascadesCombo.Selected = fitArg == "cascades" ? 1 : 0;
        g_VarianceShadow.m_eSelectedCascadesFit = fitData[g_FitToCascadesCombo.Selected];
        g_FitToNearFarCombo.Selected = nearFarArg == "zeroone" ? 1 : (nearFarArg == "aabb" ? 2 : 0);
        g_VarianceShadow.m_eSelectedNearFarFit = nearFarData[g_FitToNearFarCombo.Selected];
        g_CascadeSelectionCombo.Selected = selectArg == "interval" ? 1 : 0;
        g_VarianceShadow.m_eSelectedCascadeSelection = g_CascadeSelectionCombo.Selected;
        g_ShadowFilterSelectCombo.Selected = filterArg == "aniso8" ? 1 : (filterArg == "aniso4" ? 2 : (filterArg == "aniso2" ? 3 : (filterArg == "linear" ? 4 : (filterArg == "point" ? 5 : 0))));
        g_VarianceShadow.m_eShadowFilter = g_ShadowFilterSelectCombo.Selected;
        g_VisualizeBox.Checked = g_bVisualizeCascades;
        g_VarianceShadow.m_bMoveLightTexelSize = g_bMoveLightTexelSize;
        g_TexelBox.Checked = g_bMoveLightTexelSize;
        g_BlendBox.Checked = g_VarianceShadow.m_iBlurBetweenCascades != 0;
        int maxSize = 8192 / g_CascadeConfig.m_nCascadeLevels;
        if (g_CascadeConfig.m_iBufferSize > maxSize)
        {
            g_CascadeConfig.m_iBufferSize = maxSize;
            pendingBufferSize = maxSize;
        }

        ZP.zp_set_headless(frames > 0);
        if (!ZP.zp_open(driverType, "VarianceShadows11", 800, 600, false))
        {
            Console.WriteLine("VarianceShadows11: " + Error());
            return 1;
        }
        if (!ZP.zp_caps_base_vertex())
        {
            Console.WriteLine("SKIP: VarianceShadows11: this backend cannot draw with a base vertex, which the mesh subsets need.");
            ZP.zp_close();
            return 0;
        }
        if (!ZP.zp_caps_float_linear_filtering())
        {
            Console.WriteLine("SKIP: VarianceShadows11: this backend cannot filter float textures, which the shadow maps need.");
            ZP.zp_close();
            return 0;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        SrgbTarget srgbTarget = new SrgbTarget();
        if (!srgbTarget.Create(dir + "/.."))
        {
            Console.WriteLine("VarianceShadows11: " + Error());
            ZP.zp_close();
            return 1;
        }

        if (!g_MeshPowerPlant.Create(dir + "/../../media/powerplant/powerplant.sdkmesh") || !g_MeshTestScene.Create(dir + "/../../media/ShadowColumns/testscene.sdkmesh"))
        {
            Console.WriteLine("VarianceShadows11: cannot load the meshes");
            ZP.zp_close();
            return 1;
        }
        g_pSelectedMesh = g_SceneSelectCombo.Selected == 0 ? g_MeshPowerPlant : g_MeshTestScene;
        if (!CreateD3DComponents(dir))
        {
            Console.WriteLine("VarianceShadows11: " + Error());
            ZP.zp_close();
            return 1;
        }
        g_fAspectRatio = (float)ZP.zp_width() / (float)ZP.zp_height();
        UpdateViewerCameraNearFar();
        SelectCamera();

        double lastTime = ZP.zp_time();
        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            HandleControls(dir);
            ZP.zp_frame_begin();

            double now = ZP.zp_time();
            float fElapsedTime = fixedStep >= 0.0f ? fixedStep : (frames > 0 ? 1.0f / 60.0f : (float)(now - lastTime));
            lastTime = now;

            g_LightCamera.FrameMove(fElapsedTime);
            g_ViewerCamera.FrameMove(fElapsedTime);

            if (!g_VarianceShadow.InitFrame(g_pSelectedMesh))
            {
                Console.WriteLine("VarianceShadows11: " + Error());
                status = 1;
                ZP.zp_frame_end();
                break;
            }
            g_VarianceShadow.PrepareShadowConstants();
            g_VarianceShadow.RenderShadowsForAllCascades(g_pSelectedMesh);
            g_VarianceShadow.RenderScene(srgbTarget, g_pSelectedMesh, g_pActiveCamera, g_bVisualizeCascades);
            if (g_VarianceShadow.Failed)
            {
                Console.WriteLine("VarianceShadows11: " + Error());
                status = 1;
                ZP.zp_frame_end();
                break;
            }

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("VarianceShadows11: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();

            if (frames > 0 && frame > 1)
            {
                g_VarianceShadow.CollectTimes();
            }
        }

        if (frames > 0 && status == 0 && g_VarianceShadow.ShadowSamples > 0)
        {
            Console.WriteLine($"GPU time of the shadow pass: {g_VarianceShadow.ShadowNs / g_VarianceShadow.ShadowSamples / 1000000.0:F3} ms per frame ({g_VarianceShadow.ShadowSamples} frames)");
            Console.WriteLine($"GPU time of the blur passes: {g_VarianceShadow.BlurNs / g_VarianceShadow.BlurSamples / 1000000.0:F3} ms per frame ({g_VarianceShadow.BlurSamples} frames)");
            Console.WriteLine($"GPU time of the scene pass: {g_VarianceShadow.SceneNs / g_VarianceShadow.SceneSamples / 1000000.0:F3} ms per frame ({g_VarianceShadow.SceneSamples} frames)");
        }

        DestroyD3DComponents();
        g_MeshPowerPlant.Destroy();
        g_MeshTestScene.Destroy();
        srgbTarget.Destroy();
        ZP.zp_close();
        return status;
    }
}
