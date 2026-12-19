// Ported from DirectX SDK Samples xnacollision.cpp (MIT, Microsoft): the frustum of a perspective projection matrix.

static class XnaCollision
{
    // returns { RightSlope, LeftSlope, TopSlope, BottomSlope, Near, Far }; the origin is (0, 0, 0) and the orientation the identity
    public static float[] ComputeFrustumFromProjection(float[] projection)
    {
        float[][] homogenousPoints = new float[][] {
            DxMath.XMVectorSet(1.0f, 0.0f, 1.0f, 1.0f),
            DxMath.XMVectorSet(-1.0f, 0.0f, 1.0f, 1.0f),
            DxMath.XMVectorSet(0.0f, 1.0f, 1.0f, 1.0f),
            DxMath.XMVectorSet(0.0f, -1.0f, 1.0f, 1.0f),
            DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f),
            DxMath.XMVectorSet(0.0f, 0.0f, 1.0f, 1.0f)
        };

        float[] matInverse = DxMath.XMMatrixInverse(projection);

        float[][] points = new float [6][];
        for (int i = 0; i < 6; i++)
        {
            points[i] = DxMath.XMVector4Transform(homogenousPoints[i], matInverse);
        }

        for (int i = 0; i < 4; i++)
        {
            points[i] = DxMath.XMVectorMultiply(points[i], DxMath.XMVectorReciprocal(DxMath.XMVectorSplatZ(points[i])));
        }

        float[] frustum = new float[6];
        frustum[0] = points[0][0];
        frustum[1] = points[1][0];
        frustum[2] = points[2][1];
        frustum[3] = points[3][1];

        points[4] = DxMath.XMVectorMultiply(points[4], DxMath.XMVectorReciprocal(DxMath.XMVectorSplatW(points[4])));
        points[5] = DxMath.XMVectorMultiply(points[5], DxMath.XMVectorReciprocal(DxMath.XMVectorSplatW(points[5])));

        frustum[4] = points[4][2];
        frustum[5] = points[5][2];
        return frustum;
    }
}
