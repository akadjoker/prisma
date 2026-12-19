// Ported from DXUTgui.cpp (MIT, Microsoft): the keyboard behaviour of the DXUT controls the tutorials use
// (CDXUTSlider::HandleKeyboard and SetValueInternal, CDXUTCheckBox::HandleKeyboard, CDXUTComboBox::OnHotkey). A control is always the focused one, so
// its keys act at any time. A held key repeats as Windows repeats WM_KEYDOWN (half a second, then 30 times a second).

static class Keys
{
    public const int KEY_SPACE = 32;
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
        if (ZP.zp_key_released(Keys.KEY_SPACE))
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
