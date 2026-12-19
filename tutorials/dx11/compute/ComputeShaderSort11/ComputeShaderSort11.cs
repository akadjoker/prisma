// Ported from DirectX SDK Samples ComputeShaderSort11.cpp (MIT, Microsoft): bitonic sort in compute shaders.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs tutorials/dx11/compute/ComputeShaderSort11/ComputeShaderSort11.cs
//      <gl|vulkan|d3d12> [seed N]

static class ComputeShaderSort11
{
    const int NUM_ELEMENTS = 512 * 512;
    const int BITONIC_BLOCK_SIZE = 512;
    const int TRANSPOSE_BLOCK_SIZE = 16;
    const int MATRIX_WIDTH = BITONIC_BLOCK_SIZE;
    const int MATRIX_HEIGHT = NUM_ELEMENTS / BITONIC_BLOCK_SIZE;

    static uint randSeed = 1;
    static int constantsCount = 0;
    static int constantsStride = 16;
    static int[] constantsData;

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

    static int Rand()
    {
        randSeed = randSeed * 214013u + 2531011u;
        return (int)((randSeed >> 16) & 0x7fff);
    }

    static uint SampleRand()
    {
        int a = Rand();
        int b = Rand();
        int c = Rand();
        return (uint)(a * b + c);
    }

    static int SetConstants(uint iLevel, uint iLevelMask, uint iWidth, uint iHeight)
    {
        int at = constantsCount * (constantsStride / 4);
        constantsData[at] = (int)iLevel;
        constantsData[at + 1] = (int)iLevelMask;
        constantsData[at + 2] = (int)iWidth;
        constantsData[at + 3] = (int)iHeight;
        return constantsCount++ * constantsStride;
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "seed" && i + 1 < args.Length) randSeed = uint.Parse(args[++i]);
        }

        uint[] data = new uint[NUM_ELEMENTS];
        for (int i = 0; i < NUM_ELEMENTS; i++)
        {
            data[i] = SampleRand();
        }

        ZP.zp_set_headless(true);
        if (!ZP.zp_open(driverType, "ComputeShaderSort11", 64, 64, false))
        {
            Console.WriteLine("Failed to create the device.  Exiting.");
            Console.WriteLine("ComputeShaderSort11: " + Error());
            return 1;
        }
        if (!ZP.zp_caps_compute() || ZP.zp_caps_max_compute_invocations() < BITONIC_BLOCK_SIZE)
        {
            Console.WriteLine("SKIP: ComputeShaderSort11: this backend has no compute shaders with 512 invocations per group.");
            ZP.zp_close();
            return 0;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        int bitonicShader = ZP.zp_shader_load(dir + "/shaders/BitonicSort.comp.zps");
        int transposeShader = ZP.zp_shader_load(dir + "/shaders/MatrixTranspose.comp.zps");
        if (bitonicShader == 0 || transposeShader == 0)
        {
            Console.WriteLine("Failed to create resources.  Exiting.");
            Console.WriteLine("ComputeShaderSort11: " + Error());
            ZP.zp_close();
            return 1;
        }
        ZP.zp_compute_pipeline_begin(bitonicShader);
        int bitonicPipeline = ZP.zp_compute_pipeline_make("BitonicSort");
        ZP.zp_compute_pipeline_begin(transposeShader);
        int transposePipeline = ZP.zp_compute_pipeline_make("MatrixTranspose");

        int bufferSize = NUM_ELEMENTS * 4;
        int buffer1 = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, bufferSize);
        int buffer2 = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, bufferSize);
        if (bitonicPipeline == 0 || transposePipeline == 0 || buffer1 == 0 || buffer2 == 0)
        {
            Console.WriteLine("Failed to create resources.  Exiting.");
            Console.WriteLine("ComputeShaderSort11: " + Error());
            ZP.zp_close();
            return 1;
        }

        int alignment = ZP.zp_caps_uniform_buffer_offset_alignment();
        constantsStride = alignment > 16 ? alignment : 16;
        constantsData = new int[64 * constantsStride / 4];

        Console.WriteLine($"Sorting {NUM_ELEMENTS} Elements");

        Console.WriteLine("Starting GPU Bitonic Sort...");

        int[] steps = new int[64 * 8];
        int stepCount = 0;

        for (uint level = 2; level <= BITONIC_BLOCK_SIZE; level = level * 2)
        {
            int offset = SetConstants(level, level, MATRIX_HEIGHT, MATRIX_WIDTH);
            steps[stepCount * 8] = 0;
            steps[stepCount * 8 + 1] = offset;
            steps[stepCount * 8 + 2] = 1;
            steps[stepCount * 8 + 3] = 1;
            steps[stepCount * 8 + 4] = NUM_ELEMENTS / BITONIC_BLOCK_SIZE;
            steps[stepCount * 8 + 5] = 1;
            stepCount++;
        }

        for (uint level = BITONIC_BLOCK_SIZE * 2; level <= NUM_ELEMENTS; level = level * 2)
        {
            int offset1 = SetConstants(level / BITONIC_BLOCK_SIZE, (level & ~(uint)NUM_ELEMENTS) / BITONIC_BLOCK_SIZE, MATRIX_WIDTH, MATRIX_HEIGHT);

            steps[stepCount * 8] = 1;
            steps[stepCount * 8 + 1] = offset1;
            steps[stepCount * 8 + 2] = 1;
            steps[stepCount * 8 + 3] = 2;
            steps[stepCount * 8 + 4] = MATRIX_WIDTH / TRANSPOSE_BLOCK_SIZE;
            steps[stepCount * 8 + 5] = MATRIX_HEIGHT / TRANSPOSE_BLOCK_SIZE;
            stepCount++;

            steps[stepCount * 8] = 0;
            steps[stepCount * 8 + 1] = offset1;
            steps[stepCount * 8 + 2] = 2;
            steps[stepCount * 8 + 3] = 2;
            steps[stepCount * 8 + 4] = NUM_ELEMENTS / BITONIC_BLOCK_SIZE;
            steps[stepCount * 8 + 5] = 1;
            stepCount++;

            int offset2 = SetConstants(BITONIC_BLOCK_SIZE, level, MATRIX_HEIGHT, MATRIX_WIDTH);

            steps[stepCount * 8] = 1;
            steps[stepCount * 8 + 1] = offset2;
            steps[stepCount * 8 + 2] = 2;
            steps[stepCount * 8 + 3] = 1;
            steps[stepCount * 8 + 4] = MATRIX_HEIGHT / TRANSPOSE_BLOCK_SIZE;
            steps[stepCount * 8 + 5] = MATRIX_WIDTH / TRANSPOSE_BLOCK_SIZE;
            stepCount++;

            steps[stepCount * 8] = 0;
            steps[stepCount * 8 + 1] = offset2;
            steps[stepCount * 8 + 2] = 1;
            steps[stepCount * 8 + 3] = 1;
            steps[stepCount * 8 + 4] = NUM_ELEMENTS / BITONIC_BLOCK_SIZE;
            steps[stepCount * 8 + 5] = 1;
            stepCount++;
        }

        int cb = ZP.zp_buffer_create(ZP.ZP_BUFFER_UNIFORM, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, constantsCount * constantsStride);
        if (cb == 0)
        {
            Console.WriteLine("Failed to create resources.  Exiting.");
            Console.WriteLine("ComputeShaderSort11: " + Error());
            ZP.zp_close();
            return 1;
        }
        ZP.zp_buffer_update_i32(cb, 0, constantsData, constantsCount * constantsStride / 4);

        int[] upload = new int[NUM_ELEMENTS];
        for (int i = 0; i < NUM_ELEMENTS; i++)
        {
            upload[i] = (int)data[i];
        }
        ZP.zp_buffer_update_i32(buffer1, 0, upload, NUM_ELEMENTS);

        int timeQuery = ZP.zp_caps_timer_queries() ? ZP.zp_query_create(ZP.ZP_QUERY_TIME) : 0;

        ZP.zp_frame_begin();
        if (timeQuery != 0) ZP.zp_query_begin(timeQuery);
        ZP.zp_compute_begin();
        for (int s = 0; s < stepCount; s++)
        {
            int kind = steps[s * 8];
            int inBuffer = steps[s * 8 + 2] == 1 ? buffer1 : buffer2;
            int outBuffer = steps[s * 8 + 3] == 1 ? buffer1 : buffer2;
            ZP.zp_bind_uniform_buffer(0, cb, steps[s * 8 + 1], 16);
            if (kind == 0)
            {
                ZP.zp_bind_pipeline(bitonicPipeline);
                ZP.zp_bind_storage_buffer(1, outBuffer, 0, bufferSize);
            }
            else
            {
                ZP.zp_bind_pipeline(transposePipeline);
                ZP.zp_bind_storage_buffer(0, inBuffer, 0, bufferSize);
                ZP.zp_bind_storage_buffer(1, outBuffer, 0, bufferSize);
            }
            ZP.zp_dispatch(steps[s * 8 + 4], steps[s * 8 + 5], 1);
        }
        ZP.zp_compute_end();
        if (timeQuery != 0) ZP.zp_query_end(timeQuery);
        ZP.zp_frame_end();
        ZP.zp_present();

        int[] readback = new int[NUM_ELEMENTS];
        bool read = ZP.zp_read_buffer_i32(buffer1, 0, readback, NUM_ELEMENTS, NUM_ELEMENTS);
        if (!read)
        {
            Console.WriteLine("ComputeShaderSort11: " + Error());
            ZP.zp_close();
            return 1;
        }
        Console.WriteLine("...GPU Bitonic Sort Finished");

        Console.WriteLine("Starting CPU Sort...");
        Array.Sort(data);
        Console.WriteLine("...CPU Sort Finished");

        bool bComparisonSucceeded = true;
        for (int i = 0; i < NUM_ELEMENTS; ++i)
        {
            if (data[i] != (uint)readback[i])
            {
                bComparisonSucceeded = false;
                break;
            }
        }
        Console.WriteLine("Comparison " + (bComparisonSucceeded ? "Succeeded" : "FAILED"));

        if (timeQuery != 0)
        {
            double ns = ZP.zp_query_result(timeQuery, true);
            if (ns >= 0.0)
            {
                Console.WriteLine($"GPU time of the sort ({stepCount} dispatches): {ns / 1000000.0:F3} ms");
            }
            ZP.zp_query_destroy(timeQuery);
        }

        ZP.zp_buffer_destroy(cb);
        ZP.zp_buffer_destroy(buffer2);
        ZP.zp_buffer_destroy(buffer1);
        ZP.zp_pipeline_destroy(transposePipeline);
        ZP.zp_pipeline_destroy(bitonicPipeline);
        ZP.zp_shader_destroy(transposeShader);
        ZP.zp_shader_destroy(bitonicShader);
        ZP.zp_close();

        Console.WriteLine(bComparisonSucceeded ? "PASS: ComputeShaderSort11" : "FAIL: ComputeShaderSort11");
        return bComparisonSucceeded ? 0 : 1;
    }
}
