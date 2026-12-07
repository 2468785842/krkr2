
#pragma once
class tTVPScreen {
public:
    tTVPScreen();
    static int GetWidth();
    static int GetHeight();
    //	static void GetDesktopRect( RECT& r );
    static int GetDesktopLeft();
    static int GetDesktopTop();
    static int GetDesktopWidth();
    static int GetDesktopHeight();
};

