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

    public static float[] XMMatrixOrthographicLH(float viewWidth, float viewHeight, float nearZ, float farZ)
    {
        float fRange = 1.0f / (farZ - nearZ);

        float[] m = new float[16];
        m[0] = 2.0f / viewWidth;
        m[5] = 2.0f / viewHeight;
        m[10] = fRange;
        m[14] = -fRange * nearZ;
        m[15] = 1.0f;
        return m;
    }

    public static float XMConvertToRadians(float degrees)
    {
        return degrees * (XM_PI / 180.0f);
    }
    public static float[] XMVectorAdd(float[] a, float[] b)
    {
        return XMVectorSet(a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]);
    }
    public static float[] XMVectorSubtract(float[] a, float[] b)
    {
        return XMVectorSet(a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]);
    }
    public static float[] XMVectorMultiply(float[] a, float[] b)
    {
        return XMVectorSet(a[0] * b[0], a[1] * b[1], a[2] * b[2], a[3] * b[3]);
    }
    public static float[] XMVectorMultiplyAdd(float[] a, float[] b, float[] c)
    {
        return XMVectorSet(a[0] * b[0] + c[0], a[1] * b[1] + c[1], a[2] * b[2] + c[2], a[3] * b[3] + c[3]);
    }
    public static float[] XMVectorNegativeMultiplySubtract(float[] a, float[] b, float[] c)
    {
        return XMVectorSet(c[0] - (a[0] * b[0]), c[1] - (a[1] * b[1]), c[2] - (a[2] * b[2]), c[3] - (a[3] * b[3]));
    }
    public static float[] XMVectorDivide(float[] a, float[] b)
    {
        return XMVectorSet(a[0] / b[0], a[1] / b[1], a[2] / b[2], a[3] / b[3]);
    }
    public static float[] XMVectorReciprocal(float[] v)
    {
        return XMVectorSet(1.0f / v[0], 1.0f / v[1], 1.0f / v[2], 1.0f / v[3]);
    }
    public static float[] XMVectorSplatX(float[] v)
    {
        return XMVectorSet(v[0], v[0], v[0], v[0]);
    }
    public static float[] XMVectorSplatY(float[] v)
    {
        return XMVectorSet(v[1], v[1], v[1], v[1]);
    }
    public static float[] XMVectorSplatZ(float[] v)
    {
        return XMVectorSet(v[2], v[2], v[2], v[2]);
    }
    public static float[] XMVectorSplatW(float[] v)
    {
        return XMVectorSet(v[3], v[3], v[3], v[3]);
    }
    public static float[] XMVectorPermute(float[] a, float[] b, int x, int y, int z, int w)
    {
        return XMVectorSet(x < 4 ? a[x] : b[x - 4], y < 4 ? a[y] : b[y - 4], z < 4 ? a[z] : b[z - 4], w < 4 ? a[w] : b[w - 4]);
    }
    public static float[] XMVectorSwizzle(float[] v, int x, int y, int z, int w)
    {
        return XMVectorSet(v[x], v[y], v[z], v[w]);
    }
    public static float[] XMVectorSelect(float[] a, float[] b, int c0, int c1, int c2, int c3)
    {
        return XMVectorSet(c0 != 0 ? b[0] : a[0], c1 != 0 ? b[1] : a[1], c2 != 0 ? b[2] : a[2], c3 != 0 ? b[3] : a[3]);
    }
    public static float[] XMVector4Dot(float[] a, float[] b)
    {
        float value = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        return XMVectorSet(value, value, value, value);
    }
    public static float[] XMVector3LengthSq(float[] v)
    {
        return XMVector3Dot(v, v);
    }
    public static float[] XMVector3Length(float[] v)
    {
        float length = MathF.Sqrt(XMVector3LengthSq(v)[0]);
        return XMVectorSet(length, length, length, length);
    }
    public static float[] XMVector3TransformCoord(float[] v, float[] m)
    {
        float[] z = XMVectorSplatZ(v);
        float[] y = XMVectorSplatY(v);
        float[] x = XMVectorSplatX(v);

        float[] result = XMVectorMultiplyAdd(z, XMMatrixRow(m, 2), XMMatrixRow(m, 3));
        result = XMVectorMultiplyAdd(y, XMMatrixRow(m, 1), result);
        result = XMVectorMultiplyAdd(x, XMMatrixRow(m, 0), result);

        float[] w = XMVectorSplatW(result);
        return XMVectorDivide(result, w);
    }
    public static float[] XMMatrixRow(float[] m, int row)
    {
        return XMVectorSet(m[row * 4], m[row * 4 + 1], m[row * 4 + 2], m[row * 4 + 3]);
    }
    public static float[] XMMatrixFromRows(float[] r0, float[] r1, float[] r2, float[] r3)
    {
        float[] m = new float[16];
        for (int i = 0; i < 4; i++)
        {
            m[i] = r0[i];
            m[4 + i] = r1[i];
            m[8 + i] = r2[i];
            m[12 + i] = r3[i];
        }
        return m;
    }
    public static float[] XMQuaternionMultiply(float[] q1, float[] q2)
    {
        return XMVectorSet((q2[3] * q1[0]) + (q2[0] * q1[3]) + (q2[1] * q1[2]) - (q2[2] * q1[1]),
                           (q2[3] * q1[1]) - (q2[0] * q1[2]) + (q2[1] * q1[3]) + (q2[2] * q1[0]),
                           (q2[3] * q1[2]) + (q2[0] * q1[1]) - (q2[1] * q1[0]) + (q2[2] * q1[3]),
                           (q2[3] * q1[3]) - (q2[0] * q1[0]) - (q2[1] * q1[1]) - (q2[2] * q1[2]));
    }
    public static float[] XMQuaternionRotationMatrix(float[] m)
    {
        float[] q = new float[4];
        float r22 = m[10];
        if (r22 <= 0.0f)
        {
            float dif10 = m[5] - m[0];
            float omr22 = 1.0f - r22;
            if (dif10 <= 0.0f)
            {
                float fourXSqr = omr22 - dif10;
                float inv4x = 0.5f / MathF.Sqrt(fourXSqr);
                q[0] = fourXSqr * inv4x;
                q[1] = (m[1] + m[4]) * inv4x;
                q[2] = (m[2] + m[8]) * inv4x;
                q[3] = (m[6] - m[9]) * inv4x;
            }
            else
            {
                float fourYSqr = omr22 + dif10;
                float inv4y = 0.5f / MathF.Sqrt(fourYSqr);
                q[0] = (m[1] + m[4]) * inv4y;
                q[1] = fourYSqr * inv4y;
                q[2] = (m[6] + m[9]) * inv4y;
                q[3] = (m[8] - m[2]) * inv4y;
            }
        }
        else
        {
            float sum10 = m[5] + m[0];
            float opr22 = 1.0f + r22;
            if (sum10 <= 0.0f)
            {
                float fourZSqr = opr22 - sum10;
                float inv4z = 0.5f / MathF.Sqrt(fourZSqr);
                q[0] = (m[2] + m[8]) * inv4z;
                q[1] = (m[6] + m[9]) * inv4z;
                q[2] = fourZSqr * inv4z;
                q[3] = (m[1] - m[4]) * inv4z;
            }
            else
            {
                float fourWSqr = opr22 + sum10;
                float inv4w = 0.5f / MathF.Sqrt(fourWSqr);
                q[0] = (m[6] - m[9]) * inv4w;
                q[1] = (m[8] - m[2]) * inv4w;
                q[2] = (m[1] - m[4]) * inv4w;
                q[3] = fourWSqr * inv4w;
            }
        }
        return q;
    }
    public static float[] XMMatrixRotationQuaternion(float[] quaternion)
    {
        float[] constant1110 = XMVectorSet(1.0f, 1.0f, 1.0f, 0.0f);

        float[] q0 = XMVectorAdd(quaternion, quaternion);
        float[] q1 = XMVectorMultiply(quaternion, q0);

        float[] v0 = XMVectorPermute(q1, constant1110, 1, 0, 0, 7);
        float[] v1 = XMVectorPermute(q1, constant1110, 2, 2, 1, 7);
        float[] r0 = XMVectorSubtract(constant1110, v0);
        r0 = XMVectorSubtract(r0, v1);

        v0 = XMVectorSwizzle(quaternion, 0, 0, 1, 3);
        v1 = XMVectorSwizzle(q0, 2, 1, 2, 3);
        v0 = XMVectorMultiply(v0, v1);

        v1 = XMVectorSplatW(quaternion);
        float[] v2 = XMVectorSwizzle(q0, 1, 2, 0, 3);
        v1 = XMVectorMultiply(v1, v2);

        float[] r1 = XMVectorAdd(v0, v1);
        float[] r2 = XMVectorSubtract(v0, v1);

        v0 = XMVectorPermute(r1, r2, 1, 4, 5, 2);
        v1 = XMVectorPermute(r1, r2, 0, 6, 0, 6);

        return XMMatrixFromRows(XMVectorPermute(r0, v0, 0, 4, 5, 3),
                                XMVectorPermute(r0, v0, 6, 1, 7, 3),
                                XMVectorPermute(r0, v1, 4, 5, 2, 3),
                                XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f));
    }
    public static float[] XMMatrixInverse(float[] m)
    {
        float[] mt = XMMatrixTranspose(m);
        float[] mt0 = XMMatrixRow(mt, 0);
        float[] mt1 = XMMatrixRow(mt, 1);
        float[] mt2 = XMMatrixRow(mt, 2);
        float[] mt3 = XMMatrixRow(mt, 3);

        float[] a0 = XMVectorSwizzle(mt2, 0, 0, 1, 1);
        float[] b0 = XMVectorSwizzle(mt3, 2, 3, 2, 3);
        float[] a1 = XMVectorSwizzle(mt0, 0, 0, 1, 1);
        float[] b1 = XMVectorSwizzle(mt1, 2, 3, 2, 3);
        float[] a2 = XMVectorPermute(mt2, mt0, 0, 2, 4, 6);
        float[] b2 = XMVectorPermute(mt3, mt1, 1, 3, 5, 7);

        float[] d0 = XMVectorMultiply(a0, b0);
        float[] d1 = XMVectorMultiply(a1, b1);
        float[] d2 = XMVectorMultiply(a2, b2);

        a0 = XMVectorSwizzle(mt2, 2, 3, 2, 3);
        b0 = XMVectorSwizzle(mt3, 0, 0, 1, 1);
        a1 = XMVectorSwizzle(mt0, 2, 3, 2, 3);
        b1 = XMVectorSwizzle(mt1, 0, 0, 1, 1);
        a2 = XMVectorPermute(mt2, mt0, 1, 3, 5, 7);
        b2 = XMVectorPermute(mt3, mt1, 0, 2, 4, 6);

        d0 = XMVectorNegativeMultiplySubtract(a0, b0, d0);
        d1 = XMVectorNegativeMultiplySubtract(a1, b1, d1);
        d2 = XMVectorNegativeMultiplySubtract(a2, b2, d2);

        a0 = XMVectorSwizzle(mt1, 1, 2, 0, 1);
        b0 = XMVectorPermute(d0, d2, 5, 1, 3, 0);
        a1 = XMVectorSwizzle(mt0, 2, 0, 1, 0);
        b1 = XMVectorPermute(d0, d2, 3, 5, 1, 2);
        a2 = XMVectorSwizzle(mt3, 1, 2, 0, 1);
        b2 = XMVectorPermute(d1, d2, 7, 1, 3, 0);
        float[] a3 = XMVectorSwizzle(mt2, 2, 0, 1, 0);
        float[] b3 = XMVectorPermute(d1, d2, 3, 7, 1, 2);

        float[] c0 = XMVectorMultiply(a0, b0);
        float[] c2 = XMVectorMultiply(a1, b1);
        float[] c4 = XMVectorMultiply(a2, b2);
        float[] c6 = XMVectorMultiply(a3, b3);

        a0 = XMVectorSwizzle(mt1, 2, 3, 1, 2);
        b0 = XMVectorPermute(d0, d2, 3, 0, 1, 4);
        a1 = XMVectorSwizzle(mt0, 3, 2, 3, 1);
        b1 = XMVectorPermute(d0, d2, 2, 1, 4, 0);
        a2 = XMVectorSwizzle(mt3, 2, 3, 1, 2);
        b2 = XMVectorPermute(d1, d2, 3, 0, 1, 6);
        a3 = XMVectorSwizzle(mt2, 3, 2, 3, 1);
        b3 = XMVectorPermute(d1, d2, 2, 1, 6, 0);

        c0 = XMVectorNegativeMultiplySubtract(a0, b0, c0);
        c2 = XMVectorNegativeMultiplySubtract(a1, b1, c2);
        c4 = XMVectorNegativeMultiplySubtract(a2, b2, c4);
        c6 = XMVectorNegativeMultiplySubtract(a3, b3, c6);

        a0 = XMVectorSwizzle(mt1, 3, 0, 3, 0);
        b0 = XMVectorPermute(d0, d2, 2, 5, 4, 2);
        a1 = XMVectorSwizzle(mt0, 1, 3, 0, 2);
        b1 = XMVectorPermute(d0, d2, 5, 0, 3, 4);
        a2 = XMVectorSwizzle(mt3, 3, 0, 3, 0);
        b2 = XMVectorPermute(d1, d2, 2, 7, 6, 2);
        a3 = XMVectorSwizzle(mt2, 1, 3, 0, 2);
        b3 = XMVectorPermute(d1, d2, 7, 0, 3, 6);

        float[] c1 = XMVectorNegativeMultiplySubtract(a0, b0, c0);
        c0 = XMVectorMultiplyAdd(a0, b0, c0);
        float[] c3 = XMVectorMultiplyAdd(a1, b1, c2);
        c2 = XMVectorNegativeMultiplySubtract(a1, b1, c2);
        float[] c5 = XMVectorNegativeMultiplySubtract(a2, b2, c4);
        c4 = XMVectorMultiplyAdd(a2, b2, c4);
        float[] c7 = XMVectorMultiplyAdd(a3, b3, c6);
        c6 = XMVectorNegativeMultiplySubtract(a3, b3, c6);

        float[] r0 = XMVectorSelect(c0, c1, 0, 1, 0, 1);
        float[] r1 = XMVectorSelect(c2, c3, 0, 1, 0, 1);
        float[] r2 = XMVectorSelect(c4, c5, 0, 1, 0, 1);
        float[] r3 = XMVectorSelect(c6, c7, 0, 1, 0, 1);

        float[] determinant = XMVector4Dot(r0, mt0);
        float[] reciprocal = XMVectorReciprocal(determinant);

        return XMMatrixFromRows(XMVectorMultiply(r0, reciprocal), XMVectorMultiply(r1, reciprocal),
                                XMVectorMultiply(r2, reciprocal), XMVectorMultiply(r3, reciprocal));
    }

    public static float[] XMVector4Transform(float[] v, float[] m)
    {
        float x = (m[0] * v[0]) + (m[4] * v[1]) + (m[8] * v[2]) + (m[12] * v[3]);
        float y = (m[1] * v[0]) + (m[5] * v[1]) + (m[9] * v[2]) + (m[13] * v[3]);
        float z = (m[2] * v[0]) + (m[6] * v[1]) + (m[10] * v[2]) + (m[14] * v[3]);
        float w = (m[3] * v[0]) + (m[7] * v[1]) + (m[11] * v[2]) + (m[15] * v[3]);
        return XMVectorSet(x, y, z, w);
    }
    public static float[] XMVectorMin(float[] a, float[] b)
    {
        return XMVectorSet(a[0] < b[0] ? a[0] : b[0], a[1] < b[1] ? a[1] : b[1], a[2] < b[2] ? a[2] : b[2], a[3] < b[3] ? a[3] : b[3]);
    }
    public static float[] XMVectorMax(float[] a, float[] b)
    {
        return XMVectorSet(a[0] > b[0] ? a[0] : b[0], a[1] > b[1] ? a[1] : b[1], a[2] > b[2] ? a[2] : b[2], a[3] > b[3] ? a[3] : b[3]);
    }
    public static float[] XMVectorFloor(float[] v)
    {
        return XMVectorSet(MathF.Floor(v[0]), MathF.Floor(v[1]), MathF.Floor(v[2]), MathF.Floor(v[3]));
    }
    public static float[] XMVectorClamp(float[] v, float[] min, float[] max)
    {
        float[] result = XMVectorMax(min, v);
        return XMVectorMin(max, result);
    }
    public static float[] XMQuaternionRotationRollPitchYawFromVector(float[] angles)
    {
        float[] sign = XMVectorSet(1.0f, -1.0f, -1.0f, 1.0f);
        float[] halfAngles = XMVectorMultiply(angles, XMVectorSet(0.5f, 0.5f, 0.5f, 0.5f));

        float[] sinAngles = XMVectorSet(MathF.Sin(halfAngles[0]), MathF.Sin(halfAngles[1]), MathF.Sin(halfAngles[2]), MathF.Sin(halfAngles[3]));
        float[] cosAngles = XMVectorSet(MathF.Cos(halfAngles[0]), MathF.Cos(halfAngles[1]), MathF.Cos(halfAngles[2]), MathF.Cos(halfAngles[3]));

        float[] p0 = XMVectorPermute(sinAngles, cosAngles, 0, 4, 4, 4);
        float[] y0 = XMVectorPermute(sinAngles, cosAngles, 5, 1, 5, 5);
        float[] r0 = XMVectorPermute(sinAngles, cosAngles, 6, 6, 2, 6);
        float[] p1 = XMVectorPermute(cosAngles, sinAngles, 0, 4, 4, 4);
        float[] y1 = XMVectorPermute(cosAngles, sinAngles, 5, 1, 5, 5);
        float[] r1 = XMVectorPermute(cosAngles, sinAngles, 6, 6, 2, 6);

        float[] q1 = XMVectorMultiply(p1, sign);
        float[] q0 = XMVectorMultiply(p0, y0);
        q1 = XMVectorMultiply(q1, y1);
        q0 = XMVectorMultiply(q0, r0);
        return XMVectorMultiplyAdd(q1, r1, q0);
    }
    public static float[] XMMatrixRotationRollPitchYaw(float pitch, float yaw, float roll)
    {
        float[] q = XMQuaternionRotationRollPitchYawFromVector(XMVectorSet(pitch, yaw, roll, 0.0f));
        return XMMatrixRotationQuaternion(q);
    }
    public static float[] XMMatrixOrthographicOffCenterLH(float viewLeft, float viewRight, float viewBottom, float viewTop, float nearZ, float farZ)
    {
        float reciprocalWidth = 1.0f / (viewRight - viewLeft);
        float reciprocalHeight = 1.0f / (viewTop - viewBottom);
        float fRange = 1.0f / (farZ - nearZ);

        float[] m = new float[16];
        m[0] = reciprocalWidth + reciprocalWidth;
        m[5] = reciprocalHeight + reciprocalHeight;
        m[10] = fRange;
        m[12] = -(viewLeft + viewRight) * reciprocalWidth;
        m[13] = -(viewTop + viewBottom) * reciprocalHeight;
        m[14] = -fRange * nearZ;
        m[15] = 1.0f;
        return m;
    }
}
