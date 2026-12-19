// Ported from DXUTgui.cpp (MIT, Microsoft): the keyboard behaviour of the DXUT controls the tutorials use
// (CDXUTSlider::HandleKeyboard and SetValueInternal, CDXUTCheckBox::HandleKeyboard, CDXUTComboBox::OnHotkey). A control is always the focused one, so
// its keys act at any time. A held key repeats as Windows repeats WM_KEYDOWN (half a second, then 30 times a second).

static class Keys
{
    public const int KEY_SPACE = 32;
    public const int KEY_A = 65;
    public const int KEY_B = 66;
    public const int KEY_C = 67;
    public const int KEY_D = 68;
    public const int KEY_E = 69;
    public const int KEY_F = 70;
    public const int KEY_H = 72;
    public const int KEY_I = 73;
    public const int KEY_J = 74;
    public const int KEY_K = 75;
    public const int KEY_L = 76;
    public const int KEY_O = 79;
    public const int KEY_P = 80;
    public const int KEY_T = 84;
    public const int KEY_U = 85;
    public const int KEY_V = 86;
    public const int KEY_W = 87;
    public const int KEY_X = 88;
    public const int KEY_Y = 89;
    public const int KEY_Z = 90;
    public const int KEY_0 = 48;
    public const int KEY_1 = 49;
    public const int KEY_2 = 50;
    public const int KEY_3 = 51;
    public const int KEY_4 = 52;
    public const int KEY_5 = 53;
    public const int KEY_6 = 54;
    public const int KEY_7 = 55;
    public const int KEY_8 = 56;
    public const int KEY_9 = 57;
    public const int KEY_LEFT_SHIFT = 340;
    public const int KEY_G = 71;
    public const int KEY_M = 77;
    public const int KEY_N = 78;
    public const int KEY_Q = 81;
    public const int KEY_R = 82;
    public const int KEY_S = 83;
    public const int KEY_BACKSPACE = 259;
    public const int KEY_UP = 265;
    public const int KEY_DOWN = 264;
    public const int KEY_LEFT = 263;
    public const int KEY_RIGHT = 262;
    public const int KEY_PAGE_UP = 266;
    public const int KEY_PAGE_DOWN = 267;
    public const int KEY_HOME = 268;
    public const int KEY_END = 269;

    static double[] repeatAt = new double[512];

    public static bool Down(int key)
    {
        double now = ZP.zp_time();
        if (ZP.zp_key_pressed(key))
        {
            repeatAt[key] = now + 0.5;
            return true;
        }
        if (ZP.zp_key_down(key) && now >= repeatAt[key])
        {
            repeatAt[key] = repeatAt[key] + 1.0 / 30.0;
            return true;
        }
        return false;
    }
}

class Slider
{
    public int Min;
    public int Max;
    public int Value;

    public Slider(int min, int max, int value)
    {
        Min = min;
        Max = max;
        Value = value;
    }

    bool SetValueInternal(int value)
    {
        value = Math.Max(Min, value);
        value = Math.Min(Max, value);
        if (value == Value)
        {
            return false;
        }
        Value = value;
        return true;
    }

    public bool HandleKeyboard()
    {
        int page = 10 > (Max - Min) / 10 ? 10 : (Max - Min) / 10;
        if (Keys.Down(Keys.KEY_HOME)) return SetValueInternal(Min);
        if (Keys.Down(Keys.KEY_END)) return SetValueInternal(Max);
        if (Keys.Down(Keys.KEY_LEFT) || Keys.Down(Keys.KEY_DOWN)) return SetValueInternal(Value - 1);
        if (Keys.Down(Keys.KEY_RIGHT) || Keys.Down(Keys.KEY_UP)) return SetValueInternal(Value + 1);
        if (Keys.Down(Keys.KEY_PAGE_DOWN)) return SetValueInternal(Value - page);
        if (Keys.Down(Keys.KEY_PAGE_UP)) return SetValueInternal(Value + page);
        return false;
    }
}

class CheckBox
{
    public bool Checked;

    public CheckBox(bool isChecked)
    {
        Checked = isChecked;
    }

    public bool HandleKeyboard()
    {
        return HandleKeyboardKey(Keys.KEY_SPACE);
    }

    public bool HandleKeyboardKey(int key)
    {
        if (ZP.zp_key_released(key))
        {
            Checked = !Checked;
            return true;
        }
        return false;
    }
}

class ComboBox
{
    public int Count;
    public int Selected;
    int hotkey;

    public ComboBox(int count, int selected, int hotkeyCode)
    {
        Count = count;
        Selected = selected;
        hotkey = hotkeyCode;
    }

    public bool HandleKeyboard()
    {
        if (Keys.Down(hotkey))
        {
            Selected++;
            if (Selected >= Count)
            {
                Selected = 0;
            }
            return true;
        }
        return false;
    }
}
