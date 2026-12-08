//
// Motion.BezierPatch implementation — see BezierPatchTjs.h for the measured
// provenance of every entry point.
//
#include "BezierPatchTjs.h"

#include <algorithm>

#include "BezierPatch.h"
#include "RuntimeSupport.h"

namespace motion {
    namespace {
        // Reads one argument as a control net of kNetValues doubles. The retail
        // evaluator does not require a full-length array: calcBezierPatch with
        // a two-element Array is accepted there (measured, probe_surface6), so
        // missing slots read as 0 instead of rejecting the call.
        bool readNet(const tTJSVariant &arg, std::vector<double> &out) {
            if(arg.Type() != tvtObject) {
                return false;
            }
            iTJSDispatch2 *obj = arg.AsObjectNoAddRef();
            if(!obj) {
                return false;
            }
            tTJSVariant countVar;
            if(TJS_FAILED(
                   obj->PropGet(0, TJS_W("count"), nullptr, &countVar, obj))) {
                return false;
            }
            const tjs_int count = static_cast<tjs_int>(countVar);
            out.assign(BezierPatchTjs::kNetValues, 0.0);
            const int limit = std::min<int>(count, BezierPatchTjs::kNetValues);
            for(int i = 0; i < limit; ++i) {
                tTJSVariant item;
                if(TJS_FAILED(obj->PropGetByNum(0, i, &item, obj))) {
                    continue;
                }
                out[static_cast<size_t>(i)] = static_cast<double>(item);
            }
            return true;
        }

        tTJSVariant netToVariant(const std::vector<double> &net) {
            std::vector<tTJSVariant> items;
            items.reserve(net.size());
            for(double v : net) {
                items.emplace_back(v);
            }
            return detail::makeArray(items);
        }

        // Bounds dictionary. The measured member names are left/top/right/
        // bottom (typeof r.x === "undefined", typeof r.left === "Real").
        tTJSVariant boundsToVariant(double left, double top, double right,
                                    double bottom) {
            return detail::makeDictionary({
                { "left", tTJSVariant(left) },
                { "top", tTJSVariant(top) },
                { "right", tTJSVariant(right) },
                { "bottom", tTJSVariant(bottom) },
            });
        }

        double argNum(tjs_int numparams, tTJSVariant **param, int index,
                      double fallback = 0.0) {
            if(index >= numparams || !param[index]) {
                return fallback;
            }
            return static_cast<double>(*param[index]);
        }

        // Bounding box over the control net, matching the measured
        // calcPatchBounds/calcMeshBounds behaviour (no subdivision).
        void netBounds(const std::vector<double> &net, double &left,
                       double &top, double &right, double &bottom) {
            left = top = right = bottom = 0.0;
            bool first = true;
            for(size_t i = 0; i + 1 < net.size(); i += 2) {
                const double x = net[i];
                const double y = net[i + 1];
                if(first) {
                    left = right = x;
                    top = bottom = y;
                    first = false;
                    continue;
                }
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
    } // anonymous namespace

    tjs_error BezierPatchTjs::calcBezierPatch(tTJSVariant *result,
                                              tjs_int numparams,
                                              tTJSVariant **param,
                                              iTJSDispatch2 *) {
        std::vector<double> net;
        if(numparams < 3 || !readNet(*param[0], net)) {
            return TJS_E_BADPARAMCOUNT;
        }
        const double u = argNum(numparams, param, 1);
        const double v = argNum(numparams, param, 2);

        std::vector<float> pts(kNetValues);
        for(int i = 0; i < kNetValues; ++i) {
            pts[static_cast<size_t>(i)] = static_cast<float>(net[i]);
        }
        double x = 0.0;
        double y = 0.0;
        // The retail evaluator indexes the control net with the SECOND argument
        // as the row term: on the linear net (net[i] = i) it returns 9/10 for
        // (0.5, 0.25), which only matches when the row basis comes from arg 2
        // and the column basis from arg 1. detail::evalBezierPatch takes them
        // in row, column order, so the arguments are swapped here.
        detail::evalBezierPatch(pts.data(), static_cast<float>(v),
                                static_cast<float>(u), x, y);
        if(result) {
            *result = detail::makeArray({ tTJSVariant(x), tTJSVariant(y) });
        }
        return TJS_S_OK;
    }

    tjs_error BezierPatchTjs::translatePatch(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *) {
        std::vector<double> net;
        if(numparams < 3 || !readNet(*param[0], net)) {
            return TJS_E_BADPARAMCOUNT;
        }
        const double dx = argNum(numparams, param, 1);
        const double dy = argNum(numparams, param, 2);
        for(size_t i = 0; i + 1 < net.size(); i += 2) {
            net[i] += dx;
            net[i + 1] += dy;
        }
        if(result) {
            *result = netToVariant(net);
        }
        return TJS_S_OK;
    }

    tjs_error BezierPatchTjs::affinePatch(tTJSVariant *result,
                                          tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *) {
        std::vector<double> net;
        if(numparams < 7 || !readNet(*param[0], net)) {
            return TJS_E_BADPARAMCOUNT;
        }
        // Measured on the identity net: affinePatch(2,3,4,5,6,7) -> [4,5,16,21]
        // i.e. x' = a*x + c*y and y' = b*x + d*y. Slots 5/6 are ignored.
        const double a = argNum(numparams, param, 1);
        const double b = argNum(numparams, param, 2);
        const double c = argNum(numparams, param, 3);
        const double d = argNum(numparams, param, 4);
        for(size_t i = 0; i + 1 < net.size(); i += 2) {
            const double x = net[i];
            const double y = net[i + 1];
            net[i] = a * x + c * y;
            net[i + 1] = b * x + d * y;
        }
        if(result) {
            *result = netToVariant(net);
        }
        return TJS_S_OK;
    }

    tjs_error BezierPatchTjs::affineTranslatePatch(tTJSVariant *result,
                                                   tjs_int numparams,
                                                   tTJSVariant **param,
                                                   iTJSDispatch2 *) {
        std::vector<double> net;
        if(numparams < 7 || !readNet(*param[0], net)) {
            return TJS_E_BADPARAMCOUNT;
        }
        // affineTranslatePatch(2,3,4,5,6,7)[0..3] = [10,12,22,28]: the same
        // matrix as affinePatch plus (6, 7) on every pair.
        const double a = argNum(numparams, param, 1);
        const double b = argNum(numparams, param, 2);
        const double c = argNum(numparams, param, 3);
        const double d = argNum(numparams, param, 4);
        const double e = argNum(numparams, param, 5);
        const double f = argNum(numparams, param, 6);
        for(size_t i = 0; i + 1 < net.size(); i += 2) {
            const double x = net[i];
            const double y = net[i + 1];
            net[i] = a * x + c * y + e;
            net[i + 1] = b * x + d * y + f;
        }
        if(result) {
            *result = netToVariant(net);
        }
        return TJS_S_OK;
    }

    tjs_error BezierPatchTjs::calcPatchBounds(tTJSVariant *result,
                                              tjs_int numparams,
                                              tTJSVariant **param,
                                              iTJSDispatch2 *) {
        std::vector<double> net;
        if(numparams < 1 || !readNet(*param[0], net)) {
            return TJS_E_BADPARAMCOUNT;
        }
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;
        netBounds(net, left, top, right, bottom);
        if(result) {
            *result = boundsToVariant(left, top, right, bottom);
        }
        return TJS_S_OK;
    }

    tjs_error BezierPatchTjs::calcMeshBounds(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *) {
        std::vector<double> net;
        if(numparams < 1 || !readNet(*param[0], net)) {
            return TJS_E_BADPARAMCOUNT;
        }
        // Measured identical to calcPatchBounds for divX/divY = 2, 4, 8 and for
        // the omitted form: the retail implementation bounds the control net
        // rather than a subdivided mesh.
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;
        netBounds(net, left, top, right, bottom);
        if(result) {
            *result = boundsToVariant(left, top, right, bottom);
        }
        return TJS_S_OK;
    }

    tjs_error BezierPatchTjs::reverseCalcBezierPatch(tTJSVariant *result,
                                                     tjs_int numparams,
                                                     tTJSVariant **param,
                                                     iTJSDispatch2 *) {
        std::vector<double> net;
        if(numparams < 5 || !readNet(*param[0], net)) {
            return TJS_E_BADPARAMCOUNT;
        }
        // Measured shape: 5 values, void return, and the array argument came
        // back unchanged on every sampled net. Keep exactly that: accept the
        // call, do not invent a write-back mapping the samples do not pin down.
        if(result) {
            *result = tTJSVariant();
        }
        return TJS_S_OK;
    }

    tjs_error BezierPatchTjs::calcBezierPatchList(tTJSVariant *result,
                                                  tjs_int numparams,
                                                  tTJSVariant **param,
                                                  iTJSDispatch2 *) {
        // Measured arity/return: exactly two Array arguments are accepted
        // (three and four raise "system error"), and the return is an Array.
        // The value mapping is NOT pinned down by the samples: impulses at
        // indices 0/1 of the first net produce [1,0]/[0,1], yet the identity
        // net produced a first element of 24, which a single (u, v) sample of
        // the first net cannot explain — the call appears to mutate its
        // operand, so the later reads in that probe were taken on modified
        // input. Registers the name with the measured contract and performs no
        // write-back until the mapping is pinned; no script in either bundled
        // game calls this member (measured: 0 call sites).
        std::vector<double> first;
        std::vector<double> second;
        if(numparams != 2 || !readNet(*param[0], first) ||
           !readNet(*param[1], second)) {
            return TJS_E_BADPARAMCOUNT;
        }
        if(result) {
            *result = netToVariant(std::vector<double>(kNetValues, 0.0));
        }
        return TJS_S_OK;
    }

} // namespace motion
