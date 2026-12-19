// Ported from DXUTcamera.cpp (MIT, Microsoft): CD3DArcBall and CModelViewerCamera as the tutorials use them.
// A matrix is float[16] and a vector float[4], as in DxMath. The mouse is read from the window once per frame (Poll),
// where DXUT receives window messages.

class ArcBall
{
    int offsetX = 0;
    int offsetY = 0;
    int width = 0;
    int height = 0;
    float radius = 1.0f;
    float[] qDown = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    float[] qNow = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    bool drag = false;
    float[] downPt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] currentPt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);

    public void Reset()
    {
        qDown = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
        qNow = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
        drag = false;
        radius = 1.0f;
    }

    public void SetWindow(int newWidth, int newHeight, float newRadius)
    {
        width = newWidth;
        height = newHeight;
        radius = newRadius;
    }

    public bool IsBeingDragged()
    {
        return drag;
    }

    public void SetQuatNow(float[] q)
    {
        qNow = q;
    }

    public float[] GetRotationMatrix()
    {
        return DxMath.XMMatrixRotationQuaternion(qNow);
    }

    float[] ScreenToVector(float screenPtX, float screenPtY)
    {
        float x = -(screenPtX - offsetX - width / 2) / (radius * width / 2);
        float y = (screenPtY - offsetY - height / 2) / (radius * height / 2);

        float z = 0.0f;
        float mag = x * x + y * y;

        if (mag > 1.0f)
        {
            float scale = 1.0f / MathF.Sqrt(mag);
            x *= scale;
            y *= scale;
        }
        else
        {
            z = MathF.Sqrt(1.0f - mag);
        }

        return DxMath.XMVectorSet(x, y, z, 0.0f);
    }

    float[] QuatFromBallPoints(float[] from, float[] to)
    {
        float[] dot = DxMath.XMVector3Dot(from, to);
        float[] part = DxMath.XMVector3Cross(from, to);
        return DxMath.XMVectorSet(part[0], part[1], part[2], dot[3]);
    }

    public void OnBegin(int x, int y)
    {
        if (x >= offsetX && x < offsetX + width && y >= offsetY && y < offsetY + height)
        {
            drag = true;
            qDown = qNow;
            downPt = ScreenToVector((float)x, (float)y);
        }
    }

    public void OnMove(int x, int y)
    {
        if (drag)
        {
            float[] curr = ScreenToVector((float)x, (float)y);
            currentPt = curr;
            qNow = DxMath.XMQuaternionMultiply(qDown, QuatFromBallPoints(downPt, curr));
        }
    }

    public void OnEnd()
    {
        drag = false;
    }
}

class ModelViewerCamera
{
    public const int MOUSE_LEFT_BUTTON = 1;
    public const int MOUSE_MIDDLE_BUTTON = 2;
    public const int MOUSE_RIGHT_BUTTON = 4;
    public const int MOUSE_WHEEL = 8;

    ArcBall viewArcBall = new ArcBall();
    float[] view = DxMath.XMMatrixIdentity();
    float[] proj = DxMath.XMMatrixIdentity();
    float[] eye = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] lookAt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float radius = 5.0f;
    float defaultRadius = 5.0f;
    float minRadius = 1.0f;
    float maxRadius = float.MaxValue;
    int wheelDelta = 0;
    int zoomButtonMask = MOUSE_WHEEL;
    int rotateCameraButtonMask = MOUSE_RIGHT_BUTTON;
    bool dragSinceLastUpdate = true;
    bool rotating = false;
    int lastX = 0;
    int lastY = 0;
    float[] defaultEye = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] defaultLookAt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    public int ResetKey = Keys.KEY_HOME;

    public void SetViewParams(float[] eyePt, float[] lookatPt)
    {
        eye = eyePt;
        defaultEye = eyePt;
        lookAt = lookatPt;
        defaultLookAt = lookatPt;

        float[] up = DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        view = DxMath.XMMatrixLookAtLH(eyePt, lookatPt, up);

        float[] rotation = DxMath.XMMatrixLookAtLH(eyePt, lookatPt, up);
        float[] quat = DxMath.XMQuaternionRotationMatrix(rotation);
        viewArcBall.SetQuatNow(quat);

        float[] eyeToPoint = DxMath.XMVectorSubtract(lookatPt, eyePt);
        float len = DxMath.XMVector3Length(eyeToPoint)[0];
        SetRadius(len);

        dragSinceLastUpdate = true;
    }

    public void SetProjParams(float fov, float aspect, float nearPlane, float farPlane)
    {
        proj = DxMath.XMMatrixPerspectiveFovLH(fov, aspect, nearPlane, farPlane);
    }

    public void SetRadius(float newDefaultRadius)
    {
        defaultRadius = newDefaultRadius;
        radius = newDefaultRadius;
        minRadius = 1.0f;
        maxRadius = float.MaxValue;
        dragSinceLastUpdate = true;
    }

    public void SetWindow(int width, int height)
    {
        viewArcBall.SetWindow(width, height, 0.9f);
    }

    public void SetButtonMasks(int rotateModelButtonMask, int newZoomButtonMask, int newRotateCameraButtonMask)
    {
        zoomButtonMask = newZoomButtonMask;
        rotateCameraButtonMask = newRotateCameraButtonMask;
    }

    public float[] GetViewMatrix()
    {
        return view;
    }

    public float[] GetProjMatrix()
    {
        return proj;
    }

    public void Poll()
    {
        int x = (int)ZP.zp_mouse_x();
        int y = (int)ZP.zp_mouse_y();

        bool rotateDown = false;
        if ((rotateCameraButtonMask & MOUSE_LEFT_BUTTON) != 0 && ZP.zp_mouse_down(0)) rotateDown = true;
        if ((rotateCameraButtonMask & MOUSE_RIGHT_BUTTON) != 0 && ZP.zp_mouse_down(1)) rotateDown = true;
        if ((rotateCameraButtonMask & MOUSE_MIDDLE_BUTTON) != 0 && ZP.zp_mouse_down(2)) rotateDown = true;

        if (rotateDown && !rotating)
        {
            viewArcBall.OnBegin(x, y);
            dragSinceLastUpdate = true;
        }
        if (x != lastX || y != lastY)
        {
            viewArcBall.OnMove(x, y);
            dragSinceLastUpdate = true;
        }
        if (!rotateDown && rotating)
        {
            viewArcBall.OnEnd();
            dragSinceLastUpdate = true;
        }
        rotating = rotateDown;
        lastX = x;
        lastY = y;

        float wheel = ZP.zp_mouse_wheel();
        if (wheel != 0.0f)
        {
            wheelDelta += (int)(wheel * 120.0f);
            dragSinceLastUpdate = true;
        }
    }

    public void Reset()
    {
        SetViewParams(defaultEye, defaultLookAt);
        radius = defaultRadius;
        viewArcBall.Reset();
    }

    public void FrameMove()
    {
        if (ResetKey != 0 && ZP.zp_key_down(ResetKey))
        {
            Reset();
        }

        if (!dragSinceLastUpdate)
        {
            return;
        }
        dragSinceLastUpdate = false;

        if (wheelDelta != 0 && zoomButtonMask == MOUSE_WHEEL)
        {
            radius -= wheelDelta * radius * 0.1f / 120.0f;
        }
        radius = MathF.Min(maxRadius, radius);
        radius = MathF.Max(minRadius, radius);
        wheelDelta = 0;

        float[] cameraRot = DxMath.XMMatrixInverse(viewArcBall.GetRotationMatrix());

        float[] worldUp = DxMath.XMVector3TransformCoord(DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), cameraRot);
        float[] worldAhead = DxMath.XMVector3TransformCoord(DxMath.XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), cameraRot);

        float[] radiusVector = DxMath.XMVectorSet(radius, radius, radius, radius);
        eye = DxMath.XMVectorSubtract(lookAt, DxMath.XMVectorMultiply(worldAhead, radiusVector));

        view = DxMath.XMMatrixLookAtLH(eye, lookAt, worldUp);
    }
}
