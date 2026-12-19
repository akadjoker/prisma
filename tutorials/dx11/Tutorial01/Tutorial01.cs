// Ported from DirectX SDK Samples Tutorial01.cpp (MIT, Microsoft): Direct3D 11 basics, a window cleared to midnight blue.
// Run: prisma_cs run --lib bindings/zenc/ZPrisma.cs tutorials/dx11/Tutorial01/Tutorial01.cs <gl|vulkan|d3d12> [frames N] [--shot file.png]

static class Tutorial01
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
        if (!ZP.zp_open(driverType, "Direct3D 11 Tutorial 1: Direct3D 11 Basics", 800, 600, false))
        {
            Console.WriteLine("Tutorial01: " + Error());
            return 1;
        }

        int frame = 0;
        int status = 0;
        while (!ZP.zp_should_close())
        {
            ZP.zp_frame_begin();

            ZP.zp_pass_window(0.098039225f, 0.098039225f, 0.439215720f, 1.0f, 1.0f);
            ZP.zp_pass_open();
            ZP.zp_pass_close();

            frame++;
            if (frames > 0 && frame >= frames)
            {
                if (shot != null && !ZP.zp_screenshot(shot))
                {
                    Console.WriteLine("Tutorial01: " + Error());
                    status = 1;
                }
                ZP.zp_set_should_close(true);
            }
            ZP.zp_frame_end();
            ZP.zp_present();
        }

        ZP.zp_close();
        return status;
    }
}
