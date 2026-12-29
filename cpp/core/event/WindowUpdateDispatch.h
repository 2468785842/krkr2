#pragma once

class iTVPWindow;

// 仅在同一轮派发中第二次进入这个窗口的 UpdateContent 时成立。
bool TVPIsRepeatedWindowUpdate(const iTVPWindow *window);
