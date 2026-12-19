// Ported from DirectXMath (MIT, Microsoft).
// A matrix is float[16], row-major, as XMMATRIX is; a vector is float[4].

static class DxMath
{
    public const float XM_PI = 3.141592654f;
    public const float XM_2PI = 6.283185307f;
    public const float XM_1DIV2PI = 0.159154943f;
    public const float XM_PIDIV2 = 1.570796327f;
    public const float XM_PIDIV4 = 0.785398163f;
    // returns { sin, cos }
    public static float[] XMScalarSinCos(float value)
    {
        float quotient = XM_1DIV2PI * value;
        if (value >= 0.0f)
        {
            quotient = (float)((int)(quotient + 0.5f));
        }
        else
        {
            quotient = (float)((int)(quotient - 0.5f));
        }
        float y = value - XM_2PI * quotient;

        float sign;
        if (y > XM_PIDIV2)
        {
            y = XM_PI - y;
            sign = -1.0f;
        }
        else if (y < -XM_PIDIV2)
        {
            y = -XM_PI - y;
            sign = -1.0f;
        }
        else
        {
            sign = 1.0f;
        }

        float y2 = y * y;
        float[] r = new float[2];
        r[0] = (((((-2.3889859e-08f * y2 + 2.7525562e-06f) * y2 - 0.00019840874f) * y2 + 0.0083333310f) * y2 - 0.16666667f) * y2 + 1.0f) * y;
        float p = ((((-2.6051615e-07f * y2 + 2.4760495e-05f) * y2 - 0.0013888378f) * y2 + 0.041666638f) * y2 - 0.5f) * y2 + 1.0f;
        r[1] = sign * p;
        return r;
    }

    public static float[] XMVectorSet(float x, float y, float z, float w)
    {
        float[] v = new float[4];
        v[0] = x;
        v[1] = y;
        v[2] = z;
        v[3] = w;
        return v;
    }
    public static float[] XMVector3Dot(float[] a, float[] b)
    {
        float value = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        return XMVectorSet(value, value, value, value);
    }
    public static float[] XMVector3Cross(float[] v1, float[] v2)
    {
        return XMVectorSet((v1[1] * v2[2]) - (v1[2] * v2[1]),
                           (v1[2] * v2[0]) - (v1[0] * v2[2]),
                           (v1[0] * v2[1]) - (v1[1] * v2[0]),
                           0.0f);
    }
    public static float[] XMVector3Normalize(float[] v)
    {
        float lengthSq = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        float length = MathF.Sqrt(lengthSq);
        if (length > 0)
        {
            length = 1.0f / length;
        }
        return XMVectorSet(v[0] * length, v[1] * length, v[2] * length, v[3] * length);
    }
    public static float[] XMVector3Transform(float[] v, float[] m)
    {
        float x = v[0];
        float y = v[1];
        float z = v[2];
        return XMVectorSet(x * m[0] + (y * m[4] + (z * m[8] + m[12])),
                           x * m[1] + (y * m[5] + (z * m[9] + m[13])),
                           x * m[2] + (y * m[6] + (z * m[10] + m[14])),
                           x * m[3] + (y * m[7] + (z * m[11] + m[15])));
    }

    public static float[] XMMatrixIdentity()
    {
        float[] m = new float[16];
        m[0] = 1.0f;
        m[5] = 1.0f;
        m[10] = 1.0f;
        m[15] = 1.0f;
        return m;
    }
    public static float[] XMMatrixMultiply(float[] m1, float[] m2)
    {
        float[] r = new float[16];
        for (int i = 0; i < 4; i++)
        {
            float x = m1[i * 4];
            float y = m1[i * 4 + 1];
            float z = m1[i * 4 + 2];
            float w = m1[i * 4 + 3];
            r[i * 4] = (m2[0] * x) + (m2[4] * y) + (m2[8] * z) + (m2[12] * w);
            r[i * 4 + 1] = (m2[1] * x) + (m2[5] * y) + (m2[9] * z) + (m2[13] * w);
            r[i * 4 + 2] = (m2[2] * x) + (m2[6] * y) + (m2[10] * z) + (m2[14] * w);
            r[i * 4 + 3] = (m2[3] * x) + (m2[7] * y) + (m2[11] * z) + (m2[15] * w);
        }
        return r;
    }
    public static float[] XMMatrixTranspose(float[] m)
    {
        float[] r = new float[16];
        for (int i = 0; i < 4; i++)
        {
            for (int j = 0; j < 4; j++)
            {
                r[i * 4 + j] = m[j * 4 + i];
            }
        }
        return r;
    }
    public static float[] XMMatrixTranslation(float offsetX, float offsetY, float offsetZ)
    {
        float[] m = XMMatrixIdentity();
        m[12] = offsetX;
        m[13] = offsetY;
        m[14] = offsetZ;
        return m;
    }
    public static float[] XMMatrixTranslationFromVector(float[] offset)
    {
        return XMMatrixTranslation(offset[0], offset[1], offset[2]);
    }
    public static float[] XMMatrixScaling(float scaleX, float scaleY, float scaleZ)
    {
        float[] m = new float[16];
        m[0] = scaleX;
        m[5] = scaleY;
        m[10] = scaleZ;
        m[15] = 1.0f;
        return m;
    }
    public static float[] XMMatrixRotationX(float angle)
    {
        float[] sc = XMScalarSinCos(angle);
        float[] m = XMMatrixIdentity();
        m[5] = sc[1];
        m[6] = sc[0];
        m[9] = -sc[0];
        m[10] = sc[1];
        return m;
    }
    public static float[] XMMatrixRotationY(float angle)
    {
        float[] sc = XMScalarSinCos(angle);
        float[] m = XMMatrixIdentity();
        m[0] = sc[1];
        m[2] = -sc[0];
        m[8] = sc[0];
        m[10] = sc[1];
        return m;
    }
    public static float[] XMMatrixRotationZ(float angle)
    {
        float[] sc = XMScalarSinCos(angle);
        float[] m = XMMatrixIdentity();
        m[0] = sc[1];
        m[1] = sc[0];
        m[4] = -sc[0];
        m[5] = sc[1];
        return m;
    }
    public static float[] XMMatrixLookToLH(float[] eyePosition, float[] eyeDirection, float[] upDirection)
    {
        float[] r2 = XMVector3Normalize(eyeDirection);
        float[] r0 = XMVector3Normalize(XMVector3Cross(upDirection, r2));
        float[] r1 = XMVector3Cross(r2, r0);
        float[] negEye = XMVectorSet(-eyePosition[0], -eyePosition[1], -eyePosition[2], -eyePosition[3]);
        float[] d0 = XMVector3Dot(r0, negEye);
        float[] d1 = XMVector3Dot(r1, negEye);
        float[] d2 = XMVector3Dot(r2, negEye);

        float[] m = new float[16];
        m[0] = r0[0];
        m[1] = r0[1];
        m[2] = r0[2];
        m[3] = d0[3];
        m[4] = r1[0];
        m[5] = r1[1];
        m[6] = r1[2];
        m[7] = d1[3];
        m[8] = r2[0];
        m[9] = r2[1];
        m[10] = r2[2];
        m[11] = d2[3];
        m[15] = 1.0f;
        return XMMatrixTranspose(m);
    }
    public static float[] XMMatrixLookAtLH(float[] eyePosition, float[] focusPosition, float[] upDirection)
    {
        float[] eyeDirection = XMVectorSet(focusPosition[0] - eyePosition[0], focusPosition[1] - eyePosition[1],
                                           focusPosition[2] - eyePosition[2], focusPosition[3] - eyePosition[3]);
        return XMMatrixLookToLH(eyePosition, eyeDirection, upDirection);
    }
    public static float[] XMMatrixPerspectiveFovLH(float fovAngleY, float aspectRatio, float nearZ, float farZ)
    {
        float[] sc = XMScalarSinCos(0.5f * fovAngleY);
        float height = sc[1] / sc[0];
        float width = height / aspectRatio;
        float fRange = farZ / (farZ - nearZ);

        float[] m = new float[16];
        m[0] = width;
        m[5] = height;
        m[10] = fRange;
        m[11] = 1.0f;
        m[14] = -fRange * nearZ;
        return m;
    }
}
