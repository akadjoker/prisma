import ZPrisma;

static class Clamp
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

    static int failures = 0;

    static void Check(bool ok, string what)
    {
        Console.WriteLine((ok ? "ok   " : "FAIL ") + what);
        if (!ok)
        {
            failures++;
        }
    }

    public static int Main(string[] args)
    {
        int driverType = ZP.ZP_DRIVER_OPENGL;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "gl") driverType = ZP.ZP_DRIVER_OPENGL;
            else if (args[i] == "vulkan") driverType = ZP.ZP_DRIVER_VULKAN;
            else if (args[i] == "d3d12") driverType = ZP.ZP_DRIVER_D3D12;
        }

        ZP.zp_set_headless(true);
        if (!ZP.zp_open(driverType, "clamp", 64, 64, false))
        {
            Console.WriteLine("clamp: " + Error());
            return 1;
        }

        ZP.zp_frame_begin();
        ZP.zp_pass_window(0.0f, 0.0f, 0.0f, 1.0f, 1.0f);
        ZP.zp_pass_open();
        ZP.zp_pass_close();
        ZP.zp_frame_end();
        ZP.zp_present();

        int buffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_STORAGE, ZP.ZP_UPDATE_DYNAMIC, 0, 64 * 4);
        Check(buffer != 0, "buffer created " + Error());

        float[] fill = new float[64];
        for (int i = 0; i < 64; i++) fill[i] = 100.0f + i;
        ZP.zp_buffer_update_f32(buffer, 0, fill, 64);

        float[] four = new float[4];
        for (int i = 0; i < 4; i++) four[i] = 1.0f + i;
        ZP.zp_buffer_update_f32(buffer, 0, four, 100000);
        float[] back = new float[64];
        bool ok = ZP.zp_read_buffer_f32(buffer, 0, back, 64, 64);
        Check(ok, "read back the buffer " + Error());
        Check(back[0] == 1.0f && back[3] == 4.0f, "update with count 100000 wrote the 4 floats of the array");
        Check(back[4] == 104.0f && back[5] == 105.0f, "the floats after the array are untouched");

        float[] head = new float[8];
        float[] pad = new float[8];
        for (int i = 0; i < 8; i++) pad[i] = -7.0f;
        ok = ZP.zp_read_buffer_f32(buffer, 0, head, 64, 64);
        Check(ok, "read_buffer_f32 count 64 into float[8] " + Error());
        Check(head[0] == 1.0f && head[3] == 4.0f && head[7] == 107.0f, "the first 8 values arrived");
        bool padOk = true;
        for (int i = 0; i < 8; i++) padOk = padOk && pad[i] == -7.0f;
        Check(padOk, "the array after the destination is untouched");

        int texture = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_RGBA8, 4, 4, 1, 1, 1, ZP.ZP_TEXTURE_SAMPLED | ZP.ZP_TEXTURE_RENDER_TARGET);
        Check(texture != 0, "texture created " + Error());
        byte[] pixels = new byte[64];
        for (int i = 0; i < 64; i++) pixels[i] = (byte)(i + 1);
        ZP.zp_texture_update(texture, 0, 0, pixels, 64);

        byte[] small = new byte[16];
        byte[] smallPad = new byte[16];
        for (int i = 0; i < 16; i++) smallPad[i] = 9;
        ok = ZP.zp_read_pixels(texture, 0, 0, 4, 4, small, 100000);
        Check(!ok, "read_pixels 4x4 into byte[16] with capacity 100000 is refused: " + Error());
        bool smallOk = true;
        for (int i = 0; i < 16; i++) smallOk = smallOk && small[i] == 0 && smallPad[i] == 9;
        Check(smallOk, "nothing was written to the arrays");
        ok = ZP.zp_read_pixels(texture, 0, 0, 2, 2, small, 100000);
        Check(ok, "read_pixels 2x2 into byte[16] with capacity 100000");
        Check(small[0] == 1 && small[4] == 5 && small[8] == 17 && small[15] == 24, "the 2x2 pixels arrived");
        bool smallPadOk = true;
        for (int i = 0; i < 16; i++) smallPadOk = smallPadOk && smallPad[i] == 9;
        Check(smallPadOk, "the array after the destination is untouched");

        float[] none = null;
        ZP.zp_buffer_update_f32(buffer, 0, none, 4);
        Check(Error().Length > 0, "null array: count 0, refused: " + Error());

        ZP.zp_texture_destroy(texture);
        ZP.zp_buffer_destroy(buffer);
        ZP.zp_close();
        Console.WriteLine(failures == 0 ? "clamp: all ok" : "clamp: failures " + failures);
        return failures;
    }
}
