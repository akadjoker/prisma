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
    ArcBall worldArcBall = new ArcBall();
    float[] world = DxMath.XMMatrixIdentity();
    float[] modelRot = DxMath.XMMatrixIdentity();
    float[] modelLastRot = DxMath.XMMatrixIdentity();
    float[] modelCenter = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    int rotateModelButtonMask = MOUSE_LEFT_BUTTON;
    bool rotatingModel = false;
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
        worldArcBall.SetWindow(width, height, 0.9f);
        viewArcBall.SetWindow(width, height, 0.9f);
    }

    public void SetButtonMasks(int newRotateModelButtonMask, int newZoomButtonMask, int newRotateCameraButtonMask)
    {
        rotateModelButtonMask = newRotateModelButtonMask;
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

    public float[] GetWorldMatrix()
    {
        return world;
    }

    public void SetWorldQuat(float[] q)
    {
        worldArcBall.SetQuatNow(q);
        dragSinceLastUpdate = true;
    }

    public void Poll()
    {
        int x = (int)ZP.zp_mouse_x();
        int y = (int)ZP.zp_mouse_y();

        bool modelDown = false;
        if ((rotateModelButtonMask & MOUSE_LEFT_BUTTON) != 0 && ZP.zp_mouse_down(0)) modelDown = true;
        if ((rotateModelButtonMask & MOUSE_RIGHT_BUTTON) != 0 && ZP.zp_mouse_down(1)) modelDown = true;
        if ((rotateModelButtonMask & MOUSE_MIDDLE_BUTTON) != 0 && ZP.zp_mouse_down(2)) modelDown = true;
        if (modelDown && !rotatingModel)
        {
            worldArcBall.OnBegin(x, y);
            dragSinceLastUpdate = true;
        }
        if (x != lastX || y != lastY)
        {
            worldArcBall.OnMove(x, y);
        }
        if (!modelDown && rotatingModel)
        {
            worldArcBall.OnEnd();
            dragSinceLastUpdate = true;
        }
        rotatingModel = modelDown;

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
        world = DxMath.XMMatrixIdentity();
        modelRot = DxMath.XMMatrixIdentity();
        modelLastRot = DxMath.XMMatrixIdentity();
        worldArcBall.Reset();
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

        float[] invView = DxMath.XMMatrixInverse(view);
        invView[12] = 0.0f;
        invView[13] = 0.0f;
        invView[14] = 0.0f;

        float[] modelLastRotInv = DxMath.XMMatrixInverse(modelLastRot);
        float[] modelRot0 = worldArcBall.GetRotationMatrix();
        float[] delta = DxMath.XMMatrixMultiply(DxMath.XMMatrixMultiply(DxMath.XMMatrixMultiply(view, modelLastRotInv), modelRot0), invView);
        float[] newModelRot = DxMath.XMMatrixMultiply(modelRot, delta);

        modelLastRot = modelRot0;

        float[] xBasis = DxMath.XMVector3Normalize(DxMath.XMVectorSet(newModelRot[0], newModelRot[1], newModelRot[2], newModelRot[3]));
        float[] yBasis = DxMath.XMVector3Cross(DxMath.XMVectorSet(newModelRot[8], newModelRot[9], newModelRot[10], newModelRot[11]), xBasis);
        yBasis = DxMath.XMVector3Normalize(yBasis);
        float[] zBasis = DxMath.XMVector3Cross(xBasis, yBasis);
        for (int i = 0; i < 3; i++)
        {
            newModelRot[i] = xBasis[i];
            newModelRot[4 + i] = yBasis[i];
            newModelRot[8 + i] = zBasis[i];
            newModelRot[12 + i] = lookAt[i];
        }
        modelRot = newModelRot;

        float[] trans = DxMath.XMMatrixTranslation(-modelCenter[0], -modelCenter[1], -modelCenter[2]);
        world = DxMath.XMMatrixMultiply(trans, newModelRot);
    }
}

class FirstPersonCamera
{
    public const int MOUSE_LEFT_BUTTON = 1;
    public const int MOUSE_MIDDLE_BUTTON = 2;
    public const int MOUSE_RIGHT_BUTTON = 4;

    float[] view = DxMath.XMMatrixIdentity();
    float[] proj = DxMath.XMMatrixIdentity();
    float[] cameraWorld = new float[16];
    float[] eye = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] lookAt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] defaultEye = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] defaultLookAt = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float cameraYawAngle = 0.0f;
    float cameraPitchAngle = 0.0f;
    float[] keyboardDirection = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] velocity = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float[] velocityDrag = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
    float dragTimer = 0.0f;
    float totalDragTimeToZero = 0.25f;
    float mouseDeltaX = 0.0f;
    float mouseDeltaY = 0.0f;
    float rotVelocityX = 0.0f;
    float rotVelocityY = 0.0f;
    float framesToSmoothMouseData = 2.0f;
    int lastMouseX = 0;
    int lastMouseY = 0;
    float fov = 0.0f;
    float aspect = 0.0f;
    float nearPlane = 0.0f;
    float farPlane = 1.0f;
    float rotationScaler = 0.01f;
    float moveScaler = 5.0f;
    int currentButtonMask = 0;
    int activeButtonMask = 7;
    bool rotateWithoutButtonDown = false;
    bool movementDrag = false;
    bool invertPitch = false;
    bool enablePositionMovement = true;
    bool enableYAxisMovement = true;
    bool clipToBoundary = false;
    float[] minBoundary = DxMath.XMVectorSet(-1.0f, -1.0f, -1.0f, 0.0f);
    float[] maxBoundary = DxMath.XMVectorSet(1.0f, 1.0f, 1.0f, 0.0f);
    public bool Active = true;

    public FirstPersonCamera()
    {
        SetViewParams(DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f), DxMath.XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f));
        SetProjParams(DxMath.XM_PI / 4, 1.0f, 1.0f, 1000.0f);
        lastMouseX = (int)ZP.zp_mouse_x();
        lastMouseY = (int)ZP.zp_mouse_y();
    }

    public void SetViewParams(float[] eyePt, float[] lookatPt)
    {
        eye = DxMath.XMVectorSet(eyePt[0], eyePt[1], eyePt[2], 0.0f);
        defaultEye = eye;
        lookAt = DxMath.XMVectorSet(lookatPt[0], lookatPt[1], lookatPt[2], 0.0f);
        defaultLookAt = lookAt;

        view = DxMath.XMMatrixLookAtLH(eyePt, lookatPt, DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
        float[] invView = DxMath.XMMatrixInverse(view);

        float[] zBasis = DxMath.XMMatrixRow(invView, 2);
        cameraYawAngle = MathF.Atan2(zBasis[0], zBasis[2]);
        float len = MathF.Sqrt(zBasis[2] * zBasis[2] + zBasis[0] * zBasis[0]);
        cameraPitchAngle = -MathF.Atan2(zBasis[1], len);
    }

    public void SetProjParams(float newFov, float newAspect, float newNearPlane, float newFarPlane)
    {
        fov = newFov;
        aspect = newAspect;
        nearPlane = newNearPlane;
        farPlane = newFarPlane;
        proj = DxMath.XMMatrixPerspectiveFovLH(newFov, newAspect, newNearPlane, newFarPlane);
    }

    public void SetRotateButtons(bool left, bool middle, bool right, bool newRotateWithoutButtonDown)
    {
        activeButtonMask = (left ? MOUSE_LEFT_BUTTON : 0) | (middle ? MOUSE_MIDDLE_BUTTON : 0) | (right ? MOUSE_RIGHT_BUTTON : 0);
        rotateWithoutButtonDown = newRotateWithoutButtonDown;
    }

    public void SetDrag(bool newMovementDrag, float newTotalDragTimeToZero)
    {
        movementDrag = newMovementDrag;
        totalDragTimeToZero = newTotalDragTimeToZero;
    }

    public void SetEnableYAxisMovement(bool enable)
    {
        enableYAxisMovement = enable;
    }

    public void SetClipToBoundary(bool clip, float[] min, float[] max)
    {
        clipToBoundary = clip;
        if (min != null) minBoundary = min;
        if (max != null) maxBoundary = max;
    }

    public void SetScalers(float newRotationScaler, float newMoveScaler)
    {
        rotationScaler = newRotationScaler;
        moveScaler = newMoveScaler;
    }

    public float[] GetViewMatrix()
    {
        return view;
    }

    public float[] GetProjMatrix()
    {
        return proj;
    }

    public float[] GetWorldMatrix()
    {
        return cameraWorld;
    }

    public float[] GetEyePt()
    {
        return DxMath.XMVectorSet(cameraWorld[12], cameraWorld[13], cameraWorld[14], 0.0f);
    }

    public float[] GetLookAtPt()
    {
        return lookAt;
    }

    public void SetEnablePositionMovement(bool enable)
    {
        enablePositionMovement = enable;
    }

    public float GetNearClip()
    {
        return nearPlane;
    }

    public float GetFarClip()
    {
        return farPlane;
    }

    bool KeyDown(int a, int b)
    {
        return Active && (ZP.zp_key_down(a) || (b != 0 && ZP.zp_key_down(b)));
    }

    void UpdateMouseDelta()
    {
        int curX = (int)ZP.zp_mouse_x();
        int curY = (int)ZP.zp_mouse_y();
        int deltaX = curX - lastMouseX;
        int deltaY = curY - lastMouseY;
        lastMouseX = curX;
        lastMouseY = curY;

        float percentOfNew = 1.0f / framesToSmoothMouseData;
        float percentOfOld = 1.0f - percentOfNew;
        mouseDeltaX = mouseDeltaX * percentOfOld + deltaX * percentOfNew;
        mouseDeltaY = mouseDeltaY * percentOfOld + deltaY * percentOfNew;

        rotVelocityX = mouseDeltaX * rotationScaler;
        rotVelocityY = mouseDeltaY * rotationScaler;
    }

    void GetInput(bool getKeyboardInput, bool getMouseInput)
    {
        keyboardDirection = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
        if (getKeyboardInput)
        {
            if (KeyDown(Keys.KEY_UP, Keys.KEY_W) || KeyDown(328, 0)) keyboardDirection[2] += 1.0f;
            if (KeyDown(Keys.KEY_DOWN, Keys.KEY_S) || KeyDown(322, 0)) keyboardDirection[2] -= 1.0f;
            if (enableYAxisMovement)
            {
                if (KeyDown(Keys.KEY_PAGE_UP, Keys.KEY_E) || KeyDown(329, 0)) keyboardDirection[1] += 1.0f;
                if (KeyDown(Keys.KEY_PAGE_DOWN, Keys.KEY_Q) || KeyDown(323, 0)) keyboardDirection[1] -= 1.0f;
            }
            if (KeyDown(Keys.KEY_RIGHT, Keys.KEY_D) || KeyDown(326, 0)) keyboardDirection[0] += 1.0f;
            if (KeyDown(Keys.KEY_LEFT, Keys.KEY_A) || KeyDown(324, 0)) keyboardDirection[0] -= 1.0f;
        }
        if (getMouseInput)
        {
            UpdateMouseDelta();
        }
    }

    void UpdateVelocity(float elapsedTime)
    {
        rotVelocityX = mouseDeltaX * rotationScaler;
        rotVelocityY = mouseDeltaY * rotationScaler;

        float[] accel = DxMath.XMVector3Normalize(keyboardDirection);
        accel = DxMath.XMVectorMultiply(accel, DxMath.XMVectorSet(moveScaler, moveScaler, moveScaler, moveScaler));

        if (movementDrag)
        {
            if (DxMath.XMVector3LengthSq(accel)[0] > 0)
            {
                velocity = accel;
                dragTimer = totalDragTimeToZero;
                velocityDrag = DxMath.XMVectorDivide(accel, DxMath.XMVectorSet(dragTimer, dragTimer, dragTimer, dragTimer));
            }
            else
            {
                if (dragTimer > 0)
                {
                    velocity = DxMath.XMVectorSubtract(velocity, DxMath.XMVectorMultiply(velocityDrag, DxMath.XMVectorSet(elapsedTime, elapsedTime, elapsedTime, elapsedTime)));
                    dragTimer -= elapsedTime;
                }
                else
                {
                    velocity = DxMath.XMVectorSet(0.0f, 0.0f, 0.0f, 0.0f);
                }
            }
        }
        else
        {
            velocity = accel;
        }
    }

    public void Reset()
    {
        SetViewParams(defaultEye, defaultLookAt);
    }

    public void FrameMove(float elapsedTime)
    {
        int buttons = 0;
        if (Active)
        {
            if (ZP.zp_mouse_down(0)) buttons |= MOUSE_LEFT_BUTTON;
            if (ZP.zp_mouse_down(2)) buttons |= MOUSE_MIDDLE_BUTTON;
            if (ZP.zp_mouse_down(1)) buttons |= MOUSE_RIGHT_BUTTON;
        }
        currentButtonMask = buttons;

        if (KeyDown(Keys.KEY_HOME, 0))
        {
            Reset();
        }

        GetInput(enablePositionMovement, (activeButtonMask & currentButtonMask) != 0 || rotateWithoutButtonDown);

        UpdateVelocity(elapsedTime);

        float[] posDelta = DxMath.XMVectorMultiply(velocity, DxMath.XMVectorSet(elapsedTime, elapsedTime, elapsedTime, elapsedTime));

        if ((activeButtonMask & currentButtonMask) != 0 || rotateWithoutButtonDown)
        {
            float yawDelta = rotVelocityX;
            float pitchDelta = rotVelocityY;

            if (invertPitch)
                pitchDelta = -pitchDelta;

            cameraPitchAngle += pitchDelta;
            cameraYawAngle += yawDelta;

            cameraPitchAngle = MathF.Max(-DxMath.XM_PI / 2.0f, cameraPitchAngle);
            cameraPitchAngle = MathF.Min(DxMath.XM_PI / 2.0f, cameraPitchAngle);
        }

        float[] cameraRot = DxMath.XMMatrixRotationRollPitchYaw(cameraPitchAngle, cameraYawAngle, 0);

        float[] worldUp = DxMath.XMVector3TransformCoord(DxMath.XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), cameraRot);
        float[] worldAhead = DxMath.XMVector3TransformCoord(DxMath.XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), cameraRot);

        if (!enableYAxisMovement)
        {
            cameraRot = DxMath.XMMatrixRotationRollPitchYaw(0.0f, cameraYawAngle, 0.0f);
        }
        float[] posDeltaWorld = DxMath.XMVector3TransformCoord(posDelta, cameraRot);

        float[] newEye = DxMath.XMVectorAdd(eye, posDeltaWorld);
        if (clipToBoundary)
            newEye = DxMath.XMVectorClamp(newEye, minBoundary, maxBoundary);
        eye = DxMath.XMVectorSet(newEye[0], newEye[1], newEye[2], 0.0f);

        float[] newLookAt = DxMath.XMVectorAdd(newEye, worldAhead);
        lookAt = DxMath.XMVectorSet(newLookAt[0], newLookAt[1], newLookAt[2], 0.0f);

        view = DxMath.XMMatrixLookAtLH(newEye, newLookAt, worldUp);
        cameraWorld = DxMath.XMMatrixInverse(view);
    }
}
