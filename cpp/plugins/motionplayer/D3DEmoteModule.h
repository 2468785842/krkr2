//
// Reverse-engineered from libkrkr2.so D3DEmoteModule class
// Top-level class registered under emoteplayer.dll
//
#pragma once

#include <limits>

namespace motion {

    class D3DEmoteModule {
    public:
        D3DEmoteModule() = default;

        static void setMaskMode(int v) { _maskMode = v; }
        static int getMaskMode() { return _maskMode; }

        static void setMaskRegionClipping(bool v) { _maskRegionClipping = v; }
        static bool getMaskRegionClipping() { return _maskRegionClipping; }

        static void setMipMapEnabled(bool v) { _mipMapEnabled = v; }
        static bool getMipMapEnabled() { return _mipMapEnabled; }

        static void setAlphaOp(int v) { _alphaOp = v; }
        static int getAlphaOp() { return _alphaOp; }

        static void setProtectTranslucentTextureColor(bool v) {
            _protectTranslucentTextureColor = v;
        }
        static bool getProtectTranslucentTextureColor() {
            return _protectTranslucentTextureColor;
        }

        static void setPixelateDivision(int v) { _pixelateDivision = v; }
        static int getPixelateDivision() { return _pixelateDivision; }

        // Applies to subsequent adaptor allocations. A non-positive axis
        // removes its explicit limit, leaving the renderer's own limit.
        static void setMaxTextureSize(int w, int h) {
            _maxWidth = w;
            _maxHeight = h;
        }

        static bool acceptsTextureSize(int w, int h) {
            return w > 0 && h > 0 &&
                w <= std::numeric_limits<int>::max() / 4 / h &&
                (_maxWidth <= 0 || w <= _maxWidth) &&
                (_maxHeight <= 0 || h <= _maxHeight);
        }

    private:
        inline static int _maxWidth = 0;
        inline static int _maxHeight = 0;
        inline static int _maskMode = 1; // MaskModeAlpha
        inline static bool _maskRegionClipping = false;
        inline static bool _mipMapEnabled = false;
        inline static int _alphaOp = 0;
        inline static bool _protectTranslucentTextureColor = false;
        inline static int _pixelateDivision = 1;
    };

} // namespace motion
