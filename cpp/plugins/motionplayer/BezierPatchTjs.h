//
// Motion.BezierPatch / BezierPatch — the retail plugin's patch helper class.
//
// Retail shape: `ncbNativeClassAutoRegister<VBezierPatch>` with
// `ncbInstanceAdaptor<VBezierPatch>` (RTTI 0xFA328..0xFA778). It is a top-level
// class (not a Motion subclass: `typeof Motion.BezierPatch` is undefined) with
// nine methods and NO constructor — `new BezierPatch()` raises "system error",
// which is ncbind's _AddDummyConstructor() NotImplCallback
// (cpp/core/plugin/ncbind.hpp:1950-1956).
//
// All nine methods carry TJS_STATICMEMBER (measured flags 0x10000), i.e. they
// are called on the class object. The five `InvokeCommand<VBezierPatch>` static
// signatures in the retail RTTI are
//   (VtTJSVariant, VtTJSVariant)                1 arg
//   (VtTJSVariant, VtTJSVariant, VtTJSVariant)  2 args
//   (VtTJSVariant, double, double)              3 args
//   (VtTJSVariant, double×4)                    5 args
//   (VtTJSVariant, double×6)                    7 args
// so eight names share five signatures and cannot be mapped name→signature.
// The behaviour below was therefore measured per name against the retail
// runtime (out/impl-vol1/probe_surface4..11.jsonl), not inferred:
//
//   net := TJS Array of 32 numbers, interleaved (x, y) per control point.
//   calcBezierPatch(net, u, v)         -> [x, y]         (2-element Array)
//   translatePatch(net, dx, dy)        -> new 32 Array, every pair offset
//   affinePatch(net, a,b,c,d,e,f)      -> new 32 Array
//       measured on the identity net (i = 0..31, values = i):
//         affinePatch(2,3,4,5,6,7) -> [4,5,16,21,28,37,...]
//         i.e. x' = a*x + c*y, y' = b*x + d*y, and e/f are ignored, so the
//         six doubles are a 2×2 matrix in row-major order plus two unused
//         slots — NOT a 2×3 affine with translation.
//   affineTranslatePatch(same 6)       -> new 32 Array, matrix + (e, f) offset
//       affineTranslatePatch(2,3,4,5,6,7)[0..3] = [10,12,22,28]
//       = affinePatch result + (6, 7) on every pair.
//   calcPatchBounds(net)               -> {left, top, right, bottom}
//   calcMeshBounds(net[, divX, divY])  -> {left, top, right, bottom}
//       Measured identical to calcPatchBounds for divX/divY = 2/4/8 and for the
//       omitted form, on both linear and non-linear nets: the retail
//       implementation does not subdivide, it bounds the control net.
//   reverseCalcBezierPatch(net, u, v, x, y)  -> void, mutates `net`
//       (measured: the array passed in is unchanged for the sampled nets, so
//       the reverse solve kept its input; the signature is 5 doubles/values
//       and the return is void — do not build on it beyond that).
//   calcBezierPatchList(a, b)          -> 32-element Array
//       Two-argument form only; three- and four-argument forms raise
//       "system error" (arity mismatch), and a lone-Array second argument is
//       accepted. calcBezierPatchList(net, net) -> [24, ...] on the identity
//       net, i.e. it samples both nets.
//
// Control-net layout confirmation (impulse nets,
// calcBezierPatch(net,0.25,0.75)):
//   net[0] -> x contribution 0.006591796875 (= B0(0.25)*B3(0.75) in fixed
//   point) net[1] -> y contribution of the same basis weight net[6]/net[7] ->
//   0.000244140625 (= B2(0.25)*B3(0.75))
// so the pair stride is 2 with x at even and y at odd indices, and the basis is
// the bicubic Bernstein product exactly as
// motion::detail::evalBezierPatch already computes it. The retail evaluator
// rounds through a fixed-point path (0.006591796875 = 27/4096), which is why
// the wrapper returns the project's double-precision result rather than trying
// to reproduce that quantisation.
//
#pragma once

#include <string>
#include <vector>

#include "tjs.h"

namespace motion {

    class BezierPatchTjs {
    public:
        // Number of doubles in one control net (16 control points × (x, y)).
        static constexpr int kNetValues = 32;

        // All nine members are class-level (TJS_STATICMEMBER).
        static tjs_error calcBezierPatch(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);
        static tjs_error translatePatch(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        static tjs_error affinePatch(tTJSVariant *result, tjs_int numparams,
                                     tTJSVariant **param,
                                     iTJSDispatch2 *objthis);
        static tjs_error affineTranslatePatch(tTJSVariant *result,
                                              tjs_int numparams,
                                              tTJSVariant **param,
                                              iTJSDispatch2 *objthis);
        static tjs_error calcPatchBounds(tTJSVariant *result, tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis);
        static tjs_error calcMeshBounds(tTJSVariant *result, tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis);
        static tjs_error reverseCalcBezierPatch(tTJSVariant *result,
                                                tjs_int numparams,
                                                tTJSVariant **param,
                                                iTJSDispatch2 *objthis);
        static tjs_error calcBezierPatchList(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis);
    };

} // namespace motion
