#include "ClipboardIntf.h"

namespace {
    ITVPClipboardBackend *g_clipboardBackend = nullptr;
}

void TVPSetClipboardBackend(ITVPClipboardBackend *backend) {
    g_clipboardBackend = backend;
}

ITVPClipboardBackend *TVPGetClipboardBackend() { return g_clipboardBackend; }

bool TVPClipboardHasFormat(tTVPClipboardFormat format) {
    if(format != cbfText || !g_clipboardBackend)
        return false;
    return g_clipboardBackend->hasText();
}

void TVPClipboardSetText(const ttstr &text) {
    if(!g_clipboardBackend)
        return;
    g_clipboardBackend->setText(text.AsStdString());
}

bool TVPClipboardGetText(ttstr &text) {
    if(!g_clipboardBackend)
        return false;
    std::string utf8;
    if(!g_clipboardBackend->getText(utf8))
        return false;
    text = ttstr(utf8);
    return true;
}
