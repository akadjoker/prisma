// Ported from DirectX SDK Samples BasicCompute11.cpp (MIT, Microsoft): array A + array B in a compute shader.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs tutorials/dx11/compute/BasicCompute11/BasicCompute11.cs
//      <gl|vulkan|d3d12> [raw] [double]

static class BasicCompute11
{
    const int NUM_ELEMENTS = 1024;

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
        bool useStructuredBuffers = true;
        bool testDouble = false;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
            else if (args[i] == "raw") useStructuredBuffers = false;
            else if (args[i] == "double") testDouble = true;
        }

        ZP.zp_set_headless(true);
        Console.Write("Creating device...");
        if (!ZP.zp_open(driverType, "BasicCompute11", 64, 64, false))
        {
            Console.WriteLine("BasicCompute11: " + Error());
            return 1;
        }
        Console.WriteLine("done");

        if (!ZP.zp_caps_compute())
        {
            Console.WriteLine("SKIP: BasicCompute11: this backend has no compute shaders.");
            ZP.zp_close();
            return 0;
        }
        if (testDouble)
        {
            Console.WriteLine("SKIP: BasicCompute11: TEST_DOUBLE needs double precision shader ops, and prisma has no capability for them (Caps has no double field), so the double variant cannot be asked for here.");
            ZP.zp_close();
            return 0;
        }

        string dir = Environment.GetEnvironmentVariable("PRISMA_CS_DIR");
        Console.Write("Creating Compute Shader...");
        int computeShader = ZP.zp_shader_load(dir + (useStructuredBuffers ? "/shaders/BasicCompute11.comp.zps" : "/shaders/BasicCompute11Raw.comp.zps"));
        if (computeShader == 0)
        {
            Console.WriteLine("BasicCompute11: " + Error());
            ZP.zp_close();
            return 1;
        }
        ZP.zp_compute_pipeline_begin(computeShader);
        int pipeline = ZP.zp_compute_pipeline_make("BasicCompute11");
        if (pipeline == 0)
        {
            Console.WriteLine("BasicCompute11: " + Error());
            ZP.zp_close();
            return 1;
        }
        Console.WriteLine("done");

        Console.Write("Creating buffers and filling them with initial data...");
        int[] vBuf0 = new int[NUM_ELEMENTS * 2];
        int[] vBuf1 = new int[NUM_ELEMENTS * 2];
        for (int i = 0; i < NUM_ELEMENTS; ++i)
        {
            vBuf0[i * 2] = i;
            vBuf0[i * 2 + 1] = BitConverter.SingleToInt32Bits((float)i);

            vBuf1[i * 2] = i;
            vBuf1[i * 2 + 1] = BitConverter.SingleToInt32Bits((float)i);
        }

        int bufferSize = NUM_ELEMENTS * 8;
        int buf0 = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, bufferSize);
        int buf1 = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, bufferSize);
        int bufResult = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, bufferSize);
        if (buf0 == 0 || buf1 == 0 || bufResult == 0)
        {
            Console.WriteLine("BasicCompute11: " + Error());
            ZP.zp_close();
            return 1;
        }
        ZP.zp_buffer_update_i32(buf0, 0, vBuf0, vBuf0.Length);
        ZP.zp_buffer_update_i32(buf1, 0, vBuf1, vBuf1.Length);
        Console.WriteLine("done");

        int timeQuery = ZP.zp_caps_timer_queries() ? ZP.zp_query_create(ZP.ZP_QUERY_TIME) : 0;

        Console.Write("Running Compute Shader...");
        ZP.zp_frame_begin();
        if (timeQuery != 0) ZP.zp_query_begin(timeQuery);
        ZP.zp_compute_begin();
        ZP.zp_bind_pipeline(pipeline);
        ZP.zp_bind_storage_buffer(0, buf0, 0, bufferSize);
        ZP.zp_bind_storage_buffer(1, buf1, 0, bufferSize);
        ZP.zp_bind_storage_buffer(2, bufResult, 0, bufferSize);
        ZP.zp_dispatch(NUM_ELEMENTS, 1, 1);
        ZP.zp_compute_end();
        if (timeQuery != 0) ZP.zp_query_end(timeQuery);
        ZP.zp_frame_end();
        ZP.zp_present();
        Console.WriteLine("done");

        int[] p = new int[NUM_ELEMENTS * 2];
        if (!ZP.zp_read_buffer_i32(bufResult, 0, p, p.Length, p.Length))
        {
            Console.WriteLine("BasicCompute11: " + Error());
            ZP.zp_close();
            return 1;
        }

        Console.Write("Verifying against CPU result...");
        bool bSuccess = true;
        for (int i = 0; i < NUM_ELEMENTS; ++i)
        {
            float f0 = BitConverter.Int32BitsToSingle(vBuf0[i * 2 + 1]);
            float f1 = BitConverter.Int32BitsToSingle(vBuf1[i * 2 + 1]);
            if (p[i * 2] != vBuf0[i * 2] + vBuf1[i * 2] || BitConverter.Int32BitsToSingle(p[i * 2 + 1]) != f0 + f1)
            {
                Console.WriteLine("failure");
                bSuccess = false;
                break;
            }
        }
        if (bSuccess)
        {
            Console.WriteLine("succeeded");
        }

        if (timeQuery != 0)
        {
            double ns = ZP.zp_query_result(timeQuery, true);
            if (ns >= 0.0)
            {
                Console.WriteLine($"GPU time of the dispatch: {ns / 1000000.0:F3} ms");
            }
            ZP.zp_query_destroy(timeQuery);
        }

        Console.WriteLine("Cleaning up...");
        ZP.zp_buffer_destroy(buf0);
        ZP.zp_buffer_destroy(buf1);
        ZP.zp_buffer_destroy(bufResult);
        ZP.zp_pipeline_destroy(pipeline);
        ZP.zp_shader_destroy(computeShader);
        ZP.zp_close();

        Console.WriteLine(bSuccess ? "PASS: BasicCompute11" : "FAIL: BasicCompute11");
        return bSuccess ? 0 : 1;
    }
}
