//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// KAG Parser Utility Class
//---------------------------------------------------------------------------

#include "KAGParserEx.h"
#include "KagImageLookahead.h"
#include "EventIntf.h"
#include "ScriptMgnIntf.h"
#include "tjsDictionary.h"
#include "utils/DebugIntf.h"
#include "TextStream.h"

namespace TJS {
    ttstr TJSMapGlobalStringMap(const ttstr &string);
}

//---------------------------------------------------------------------------
/*
  KAG System (Kirikiri Adventure Game System) is an application script
  for TVP(Kirikiri), providing core system for Adventure Game/Visual
  Novel. KAG has a simple tag-based mark-up language ("scenario
  file"). Version under 2.x of KAG is slow since the parser is written
  in TJS1. KAG 3.x uses TVP's internal KAG parser written in C++ in
  this unit, will acquire speed in compensation for ability of
  customizing.
*/
//---------------------------------------------------------------------------
// #define TJS_strchr			wcschr
// #define TJS_strcmp			wcscmp
// #define TJS_strncpy			wcsncpy_s

const tjs_char *TVPKAGNoLine = TJS_W("Readed scenario file %1 is empty.");
const tjs_char *TVPKAGCannotOmmitFirstLabelName =
    TJS_W("Can not ommit first label name in scenario.");
// const tjs_char* TVPInternalError = TJS_W("内部エラーが発生しました:
// at %1 line %2");
const tjs_char *TVPKAGMalformedSaveData =
    TJS_W("Malformed savedata, data may damaged.");
const tjs_char *TVPKAGLabelNotFound =
    TJS_W("Label %2 not found in scenario file %1.");
const tjs_char *TVPLabelOrScriptInMacro =
    TJS_W("Label in macro 'iscript' is illegal.");
const tjs_char *TVPKAGInlineScriptNotEnd =
    TJS_W("Matched [endscript] or @endscript not found.");
const tjs_char *TVPKAGSyntaxError =
    TJS_W("Syntax error.'[' match to ']', \" match to \", 'macro' march to "
          "'endmacro'. Notice space and newline.");
const tjs_char *TVPKAGCallStackUnderflow =
    TJS_W("'return' is not matched to any 'call' ( 'return' is "
          "unexpected )");
const tjs_char *TVPKAGReturnLostSync =
    TJS_W("Lost return position due to the scenario file changed.");
const tjs_char *TVPKAGSpecifyKAGParser =
    TJS_W("Please specify KAGParser object.");
const tjs_char *TVPUnknownMacroName = TJS_W("Unknown macro \"%1\"");

#define TVPThrowInternalError                                                  \
    TVPThrowExceptionMessage(TVPInternalError, __FILE__, __LINE__)

#undef TJS_NATIVE_SET_ClassID
#define TJS_NATIVE_SET_ClassID ClassID_KAGParser = TJS_NCM_CLASSID;
static tjs_int32 ClassID_KAGParser = -1;

//---------------------------------------------------------------------------
// tTVPScenarioCacheItem : Scenario Cache Item
//---------------------------------------------------------------------------
tTVPScenarioCacheItem::tTVPScenarioCacheItem(const ttstr &name, bool isstring) {
    RefCount = 1;
    Lines = nullptr;
    LineCount = 0;
    LabelCached = false;
    try {
        LoadScenario(name, isstring);
    } catch(...) {
        delete[] Lines;
        throw;
    }
}

//---------------------------------------------------------------------------
tTVPScenarioCacheItem::~tTVPScenarioCacheItem() { delete[] Lines; }

//---------------------------------------------------------------------------
void tTVPScenarioCacheItem::AddRef() { RefCount++; }

//---------------------------------------------------------------------------
void tTVPScenarioCacheItem::Release() {
    if(RefCount == 1)
        delete this;
    else
        --RefCount;
}

//---------------------------------------------------------------------------
void tTVPScenarioCacheItem::LoadScenario(const ttstr &name, bool isstring) {
    // load scenario from file or string to buffer

    if(isstring) {
        // when onScenarioLoad returns string;
        // assumes the string is scenario
        Buffer = name.c_str();
    } else {
        // else load from file

        iTJSTextReadStream *stream = nullptr;

        try {
            stream = TVPCreateTextStreamForRead(name, TJS_W(""));
            ttstr tmp;
            if(stream) {
                stream->Read(tmp, 0);
            }
            Buffer = tmp.c_str();
        } catch(...) {
            if(stream)
                stream->Destruct();
            throw;
        }
        if(stream)
            stream->Destruct();
    }

    tjs_char *buffer_p = Buffer;

    // pass1: count lines
    tjs_int count = 0;
    tjs_char *ls = buffer_p;
    tjs_char *p = buffer_p;
    while(*p) {
        if(*p == TJS_W('\r') || *p == TJS_W('\n')) {
            count++;
            if(*p == TJS_W('\r') && p[1] == TJS_W('\n'))
                p++;
            p++;
            ls = p;
        } else {
            p++;
        }
    }

    if(p != ls) {
        count++;
    }

    if(count == 0)
        TVPThrowExceptionMessage(TVPKAGNoLine, name);

    Lines = new tLine[count];
    LineCount = count;

    // pass2: split lines
    count = 0;
    ls = buffer_p;
    while(*ls == '\t')
        ls++; // skip leading tabs
    p = ls;
    while(*p) {
        if(*p == TJS_W('\r') || *p == TJS_W('\n')) {
            Lines[count].Start = ls;
            Lines[count].Length = p - ls;
            count++;
            tjs_char *rp = p;
            if(*p == TJS_W('\r') && p[1] == TJS_W('\n'))
                p++;
            p++;
            ls = p;
            while(*ls == '\t')
                ls++; // skip leading tabs
            p = ls;
            *rp = 0; // end line with nullptr terminater
        } else {
            p++;
        }
    }

    if(p != ls) {
        Lines[count].Start = ls;
        Lines[count].Length = p - ls;
        count++;
    }

    LineCount = count;
    // tab-only last line will not be counted in pass2, thus makes
    // pass2 counted lines are lesser than pass1 lines.
}

//---------------------------------------------------------------------------
void tTVPScenarioCacheItem::EnsureLabelCache() {
    // construct label cache
    if(!LabelCached) {
        // make label cache
        LabelAliases.resize(LineCount);
        ttstr prevlabel;
        const tjs_char *p;
        const tjs_char *vl;
        tjs_int i;
        for(i = 0; i < LineCount; i++) {
            if(Lines[i].Length >= 2 && Lines[i].Start[0] == TJS_W('*')) {
                p = Lines[i].Start;
                vl = TJS_strchr(p, TJS_W('|'));
                ttstr label;
                if(vl) {
                    // page name found
                    label = ttstr(p, vl - p);
                } else {
                    label = p;
                }

                if(!label.c_str()[1]) {
                    if(prevlabel.IsEmpty())
                        TVPThrowExceptionMessage(
                            TVPKAGCannotOmmitFirstLabelName);
                    label = prevlabel;
                }

                prevlabel = label;

                tLabelCacheData *data = LabelCache.Find(label);
                if(data) {
                    // previous label name found (duplicated label)
                    data->Count++;
                    label = label + TJS_W(":") + ttstr(data->Count);
                }

                LabelCache.Add(label, tLabelCacheData(i, 1));
                LabelAliases[i] = label;
            }
        }

        LabelCached = true;
    }
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTVPScenarioCache
//---------------------------------------------------------------------------
#define TVP_SCENARIO_MAX_CACHE_SIZE 8
typedef tTJSRefHolder<tTVPScenarioCacheItem> tTVPScenarioCacheItemHolder;
typedef tTJSHashCache<ttstr, tTVPScenarioCacheItemHolder, tTJSHashFunc<ttstr>,
                      (TVP_SCENARIO_MAX_CACHE_SIZE * 2)>
    tTVPScenarioCache;
tTVPScenarioCache TVPScenarioCache(TVP_SCENARIO_MAX_CACHE_SIZE);

//---------------------------------------------------------------------------
void TVPClearScnearioCache() { TVPScenarioCache.Clear(); }

//---------------------------------------------------------------------------
struct tTVPClearScenarioCacheCallback : public tTVPCompactEventCallbackIntf {
    void OnCompact(tjs_int level) override {
        if(level >= TVP_COMPACT_LEVEL_DEACTIVATE) {
            // clear the scenario cache
#ifndef _DEBUG
            TVPClearScnearioCache();
#endif
        }
    }
} static TVPClearScenarioCacheCallback;

static bool TVPClearScenarioCacheCallbackInit = false;

//---------------------------------------------------------------------------
tTVPScenarioCacheItem *TVPGetScenario(const ttstr &storagename, bool isstring) {
    // compact interface initialization
    if(!TVPClearScenarioCacheCallbackInit) {
        TVPAddCompactEventHook(&TVPClearScenarioCacheCallback);
        TVPClearScenarioCacheCallbackInit = true;
    }

    if(isstring) {
        // we do not cache when the string is passed as a scenario
        return new tTVPScenarioCacheItem(storagename, true);
    }

    // make hash and search over cache
    tjs_uint32 hash = tTVPScenarioCache::MakeHash(storagename);

    tTVPScenarioCacheItemHolder *ptr =
        TVPScenarioCache.FindAndTouchWithHash(storagename, hash);
    if(ptr) {
        // found in the cache
        return ptr->GetObject();
    }

    // not found in the cache
    tTVPScenarioCacheItem *item = new tTVPScenarioCacheItem(storagename, false);
    try {
        // push into scenario cache hash
        tTVPScenarioCacheItemHolder holder(item);
        TVPScenarioCache.AddWithHash(storagename, hash, holder);
    } catch(...) {
        item->Release();
        throw;
    }

    return item;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTJSNI_KAGParser : KAGParser TJS native instance
//---------------------------------------------------------------------------
// KAGParser is implemented as a TJS native class/object
tTJSNI_KAGParser::tTJSNI_KAGParser() {
    Owner = nullptr;
    Scenario = nullptr;
    Lines = nullptr;
    CurLineStr = nullptr;
    ProcessSpecialTags = true;
    MultiLineTagEnabled = false;
    IgnoreCR = false;
    DicClear = nullptr;
    DicAssign = nullptr;
    DicObj = nullptr;
    TagList = nullptr;
    TagListPush = nullptr;
    Macros = nullptr;
    RecordingMacro = false;
    DebugLevel = tkdlSimple;
    Interrupted = false;
    MacroArgStackDepth = 0;
    MacroArgStackBase = 0;

    // retrieve DictClear method and DictObj object
    iTJSDispatch2 *dictclass;
    DicObj = TJSCreateDictionaryObject(&dictclass);
    Macros = TJSCreateDictionaryObject();
    ParamMacros = TJSCreateDictionaryObject();
    PendingParamMacro = nullptr;
    TagList = TJSCreateArrayObject();
    try {
        // retrieve clear method from dictclass
        tTJSVariant val;
        tjs_error er;

        er = dictclass->PropGet(0, TJS_W("clear"), nullptr, &val, dictclass);
        if(TJS_FAILED(er))
            TVPThrowInternalError;
        DicClear = val.AsObject();

        er = dictclass->PropGet(0, TJS_W("assign"), nullptr, &val, dictclass);
        if(TJS_FAILED(er))
            TVPThrowInternalError;
        DicAssign = val.AsObject();

        // Array 类取引擎内置的原生类，而不是在脚本里求值 "Array"：脚本后端的
        // Array 方法是脚本侧实现，只认自己的数组实例，收到这里传进去的宿主数组
        // （TagList 由 TJSCreateArrayObject
        // 创建）会直接报类型错。原生类方法两个 后端都能作用在宿主数组上。
        iTJSDispatch2 *arrayclass = nullptr;
        iTJSDispatch2 *arrayprobe = TJSCreateArrayObject(&arrayclass);
        arrayprobe->Release();
        er = arrayclass->PropGet(0, TJS_W("push"), nullptr, &val, arrayclass);
        if(TJS_FAILED(er))
            TVPThrowInternalError;
        TagListPush = val.AsObject();

    } catch(...) {
        dictclass->Release();
        DicObj->Release();
        Macros->Release();
        ParamMacros->Release();
        TagList->Release();
        if(DicClear)
            DicClear->Release();
        if(DicAssign)
            DicAssign->Release();
        if(TagListPush)
            TagListPush->Release();
        throw;
    }

    dictclass->Release();
}

//---------------------------------------------------------------------------
tjs_error tTJSNI_KAGParser::Construct(tjs_int numparams, tTJSVariant **param,
                                      iTJSDispatch2 *tjs_obj) {
    tjs_error hr = inherited::Construct(numparams, param, tjs_obj);
    if(TJS_FAILED(hr))
        return hr;

    Owner = tjs_obj;

    return TJS_S_OK;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::Invalidate() {
    // invalidate this object

    // release objects
    if(DicAssign)
        DicAssign->Release();
    if(DicClear)
        DicClear->Release();
    if(DicObj)
        DicObj->Release();
    if(Macros)
        Macros->Release();
    if(ParamMacros)
        ParamMacros->Release();
    if(PendingParamMacro)
        PendingParamMacro->Release();
    if(TagListPush)
        TagListPush->Release();
    if(TagList)
        TagList->Release();

    ClearMacroArgs();
    ClearBuffer();

    Owner = nullptr;

    inherited::Invalidate();
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::operator=(const tTJSNI_KAGParser &ref) {
    imageHint.reset();
    // copy Macros
    {
        tTJSVariant src(ref.Macros, ref.Macros);
        tTJSVariant *psrc = &src;
        DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1, &psrc, Macros);
    }

    // copy MacroArgs
    {
        ClearMacroArgs();

        for(tjs_uint i = 0; i < ref.MacroArgStackDepth; i++) {
            iTJSDispatch2 *dic = TJSCreateDictionaryObject();
            iTJSDispatch2 *isrc = ref.MacroArgs[i];
            tTJSVariant src(isrc, isrc);
            tTJSVariant *psrc = &src;
            DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1, &psrc, dic);
            MacroArgs.push_back(dic);
        }
        MacroArgStackDepth = ref.MacroArgStackDepth;
    }
    MacroArgStackBase = ref.MacroArgStackBase;

    // copy CallStack
    CallStack = ref.CallStack;

    // copy StorageName, StorageShortName
    StorageName = ref.StorageName;
    StorageShortName = ref.StorageShortName;

    // copy Scenario
    if(Scenario != ref.Scenario) {
        if(Scenario)
            Scenario->Release(), Scenario = nullptr, Lines = nullptr,
                                 CurLineStr = nullptr;
        Scenario = ref.Scenario;
        Lines = ref.Lines;
        LineCount = ref.LineCount;
        if(Scenario)
            Scenario->AddRef();
    }

    // copy CurStorage, CurLine, CurPos
    CurLine = ref.CurLine;
    CurPos = ref.CurPos;

    // copy CurLineStr, LineBuffer, LineBufferUsing
    CurLineStr = ref.CurLineStr;
    LineBuffer = ref.LineBuffer;
    LineBufferUsing = ref.LineBufferUsing;

    // copy CurLabel, CurPage, TagLine
    CurLabel = ref.CurLabel;
    CurPage = ref.CurPage;
    TagLine = ref.TagLine;

    // copy DebugLebel, IgnoreCR
    DebugLevel = ref.DebugLevel;
    IgnoreCR = ref.IgnoreCR;

    // copy RecordingMacro, RecordingMacroStr, RecordingMacroName
    RecordingMacro = ref.RecordingMacro;
    RecordingMacroStr = ref.RecordingMacroStr;
    RecordingMacroName = ref.RecordingMacroName;

    // copy ExcludeLevel, IfLevel
    ExcludeLevel = ref.ExcludeLevel;
    IfLevel = ref.IfLevel;
    ExcludeLevelStack = ref.ExcludeLevelStack;
    IfLevelExecutedStack = ref.IfLevelExecutedStack;
}

//---------------------------------------------------------------------------
iTJSDispatch2 *tTJSNI_KAGParser::Store() {
    // store current status into newly created dictionary object
    // and return the dictionary object.
    iTJSDispatch2 *dic = TJSCreateDictionaryObject();
    try {
        tTJSVariant val;

        // create and assign macro dictionary
        {
            iTJSDispatch2 *dsp;

            dsp = TJSCreateDictionaryObject();
            tTJSVariant tmp(dsp, dsp);
            dsp->Release();
            dic->PropSet(TJS_MEMBERENSURE, TJS_W("macros"), nullptr, &tmp, dic);

            tTJSVariant src(Macros, Macros);
            tTJSVariant *psrc = &src;
            DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1, &psrc, dsp);
        }

        // create and assign macro arguments
        {
            iTJSDispatch2 *dsp;
            dsp = TJSCreateArrayObject();
            tTJSVariant tmp(dsp, dsp);
            dsp->Release();
            dic->PropSet(TJS_MEMBERENSURE, TJS_W("macroArgs"), nullptr, &tmp,
                         dic);

            for(tjs_uint i = 0; i < MacroArgStackDepth; i++) {
                iTJSDispatch2 *dic;
                dic = TJSCreateDictionaryObject();
                tTJSVariant tmp(dic, dic);
                dic->Release();
                dsp->PropSetByNum(TJS_MEMBERENSURE, i, &tmp, dsp);

                iTJSDispatch2 *isrc = MacroArgs[i];
                tTJSVariant src(isrc, isrc);
                tTJSVariant *psrc = &src;
                DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1, &psrc,
                                    dic);
            }
        }

        // create call stack array and copy call stack status
        {
            iTJSDispatch2 *dsp;
            dsp = TJSCreateArrayObject();
            tTJSVariant tmp(dsp, dsp);
            dsp->Release();
            dic->PropSet(TJS_MEMBERENSURE, TJS_W("callStack"), nullptr, &tmp,
                         dic);

            std::vector<tCallStackData>::iterator i;
            for(i = CallStack.begin(); i != CallStack.end(); i++) {
                iTJSDispatch2 *dic;
                dic = TJSCreateDictionaryObject();
                tTJSVariant tmp(dic, dic);
                dic->Release();
                dsp->PropSetByNum(TJS_MEMBERENSURE, i - CallStack.begin(), &tmp,
                                  dsp);

                tTJSVariant val;
                val = i->Storage;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("storage"), nullptr, &val,
                             dic);
                val = i->Label;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("label"), nullptr, &val,
                             dic);
                val = i->Offset;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("offset"), nullptr, &val,
                             dic);
                val = i->OrgLineStr;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("orgLineStr"), nullptr,
                             &val, dic);
                val = i->LineBuffer;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("lineBuffer"), nullptr,
                             &val, dic);
                val = i->Pos;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("pos"), nullptr, &val,
                             dic);
                val = (tjs_int)i->LineBufferUsing;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("lineBufferUsing"),
                             nullptr, &val, dic);
                val = (tjs_int)i->MacroArgStackBase;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("macroArgStackBase"),
                             nullptr, &val, dic);
                val = (tjs_int)i->MacroArgStackDepth;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("macroArgStackDepth"),
                             nullptr, &val, dic);
                val = i->ExcludeLevel;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("ExcludeLevel"), nullptr,
                             &val, dic);
                val = (tjs_int)i->IfLevel;
                dic->PropSet(TJS_MEMBERENSURE, TJS_W("IfLevel"), nullptr, &val,
                             dic);

                StoreIntStackToDic(dic, i->ExcludeLevelStack,
                                   TJS_W("ExcludeLevelStack"));
                StoreBoolStackToDic(dic, i->IfLevelExecutedStack,
                                    TJS_W("IfLevelExecutedStack"));
            }
        }

        // store StorageName, StorageShortName ( Buffer is not stored
        // )
        val = StorageName;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("storageName"), nullptr, &val,
                     dic);
        val = StorageShortName;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("storageShortName"), nullptr, &val,
                     dic);

        // ( Lines and LineCount are not stored )

        // store CurStorage, CurLine, CurPos
        val = CurLine;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("curLine"), nullptr, &val, dic);
        val = CurPos;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("curPos"), nullptr, &val, dic);

        // ( CurLineStr is not stored )

        // LineBuffer, LineBufferUsing
        val = LineBuffer;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("lineBuffer"), nullptr, &val, dic);
        val = (tjs_int)LineBufferUsing;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("lineBufferUsing"), nullptr, &val,
                     dic);

        // store CurLabel ( CurPage TagLine is not stored )
        val = CurLabel;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("curLabel"), nullptr, &val, dic);

        // ( DebugLebel and IgnoreCR are not stored )

        // ( RecordingMacro, RecordingMacroStr, RecordingMacroName are
        // not stored)

        // ExcludeLevel, IfLevel, ExcludeLevelStack,
        // IfLevelExecutedStack
        val = ExcludeLevel;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("ExcludeLevel"), nullptr, &val,
                     dic);
        val = IfLevel;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("IfLevel"), nullptr, &val, dic);
        StoreIntStackToDic(dic, ExcludeLevelStack, TJS_W("ExcludeLevelStack"));
        StoreBoolStackToDic(dic, IfLevelExecutedStack,
                            TJS_W("IfLevelExecutedStack"));

        // store MacroArgStackBase, MacroArgStackDepth
        val = (tjs_int)MacroArgStackBase;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("macroArgStackBase"), nullptr,
                     &val, dic);

        val = (tjs_int)MacroArgStackDepth;
        dic->PropSet(TJS_MEMBERENSURE, TJS_W("macroArgStackDepth"), nullptr,
                     &val, dic);

    } catch(...) {
        dic->Release();
        throw;
    }
    return dic;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::StoreIntStackToDic(iTJSDispatch2 *dic,
                                          std::vector<tjs_int> &stack,
                                          const tjs_char *membername) {
    ttstr stack_str;
    const static tjs_char hex[] = TJS_W("0123456789abcdef");
    tjs_char *p = stack_str.AllocBuffer(stack.size() * 8);
    for(int v : stack) {
        p[0] = hex[(v >> 28) & 0x000f];
        p[1] = hex[(v >> 24) & 0x000f];
        p[2] = hex[(v >> 20) & 0x000f];
        p[3] = hex[(v >> 16) & 0x000f];
        p[4] = hex[(v >> 12) & 0x000f];
        p[5] = hex[(v >> 8) & 0x000f];
        p[6] = hex[(v >> 4) & 0x000f];
        p[7] = hex[(v >> 0) & 0x000f];
        p += 8;
    }
    *p = '\0';
    stack_str.FixLen();
    tTJSVariant val;
    val = stack_str;
    dic->PropSet(TJS_MEMBERENSURE, membername, nullptr, &val, dic);
}

void tTJSNI_KAGParser::RestoreIntStackFromStr(std::vector<tjs_int> &stack,
                                              const ttstr &str) {
    stack.clear();
    tjs_int len = str.length() / 8;
    for(tjs_int i = 0; i < len; ++i) {
        stack.push_back((((str[i + 0] <= '9') ? (str[i + 0] - '0')
                                              : (str[i + 0] - 'a' + 10))
                         << 28) |
                        (((str[i + 1] <= '9') ? (str[i + 1] - '0')
                                              : (str[i + 1] - 'a' + 10))
                         << 24) |
                        (((str[i + 2] <= '9') ? (str[i + 2] - '0')
                                              : (str[i + 2] - 'a' + 10))
                         << 20) |
                        (((str[i + 3] <= '9') ? (str[i + 3] - '0')
                                              : (str[i + 3] - 'a' + 10))
                         << 16) |
                        (((str[i + 4] <= '9') ? (str[i + 4] - '0')
                                              : (str[i + 4] - 'a' + 10))
                         << 12) |
                        (((str[i + 5] <= '9') ? (str[i + 5] - '0')
                                              : (str[i + 5] - 'a' + 10))
                         << 8) |
                        (((str[i + 6] <= '9') ? (str[i + 6] - '0')
                                              : (str[i + 6] - 'a' + 10))
                         << 4) |
                        (((str[i + 7] <= '9') ? (str[i + 7] - '0')
                                              : (str[i + 7] - 'a' + 10))
                         << 0));
    }
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::RestoreBoolStackFromStr(std::vector<bool> &stack,
                                               const ttstr &str) {
    stack.clear();
    tjs_int len = str.length();
    for(tjs_int i = 0; i < len; ++i) {
        stack.push_back(str[i] == '1');
    }
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::StoreBoolStackToDic(iTJSDispatch2 *dic,
                                           std::vector<bool> &stack,
                                           const tjs_char *membername) {
    ttstr stack_str;
    const static tjs_char bit[] = TJS_W("01");
    tjs_char *p = stack_str.AllocBuffer(stack.size());
    for(std::vector<bool>::iterator it = stack.begin(); it != stack.end();
        ++it) {
        *p = bit[(tjs_int)(*it)];
        ++p;
    }
    *p = '\0';
    stack_str.FixLen();
    tTJSVariant val;
    val = stack_str;
    dic->PropSet(TJS_MEMBERENSURE, membername, nullptr, &val, dic);
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::Restore(iTJSDispatch2 *dic) {
    imageHint.reset();
    // restore status from "dic"
    tTJSVariant val;
    //	tjs_error er;

    // restore macros
    {
        val.Clear();
        dic->PropGet(0, TJS_W("macros"), nullptr, &val, dic);
        if(val.Type() != tvtVoid) {
            tTJSVariant *psrc = &val;
            DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1, &psrc, Macros);
        }
    }

    {
        // restore macro args
        MacroArgStackDepth = 0;

        val.Clear();
        dic->PropGet(0, TJS_W("macroArgs"), nullptr, &val, dic);
        if(val.Type() != tvtVoid) {
            tTJSVariantClosure clo = val.AsObjectClosureNoAddRef();
            tTJSVariant v;
            tjs_int count = 0;
            clo.PropGet(0, TJS_W("count"), nullptr, &v, nullptr);
            count = v;

            ClearMacroArgs();

            val.Clear();
            dic->PropGet(0, TJS_W("macroArgStackDepth"), nullptr, &val, dic);
            if(val.Type() != tvtVoid)
                MacroArgStackDepth = (tjs_uint)(tjs_int)val;

            for(tjs_int i = 0; i < count; i++) {
                iTJSDispatch2 *dsp = TJSCreateDictionaryObject();
                tTJSVariant val(dsp, dsp);
                dsp->Release();

                clo.PropGetByNum(0, i, &v, nullptr);
                tTJSVariant *psrc = &v;
                DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1, &psrc,
                                    dsp);

                dsp->AddRef();
                MacroArgs.push_back(dsp);
            }
        }

        if(MacroArgStackDepth != MacroArgs.size())
            TVPThrowExceptionMessage(TVPKAGMalformedSaveData);

        MacroArgStackBase =
            MacroArgs.size(); // later reset to MacroArgStackBase

        // restore call stack
        val.Clear();
        dic->PropGet(0, TJS_W("callStack"), nullptr, &val, dic);
        if(val.Type() != tvtVoid) {
            tTJSVariantClosure clo = val.AsObjectClosureNoAddRef();
            tTJSVariant v;
            tjs_int count = 0;
            clo.PropGet(0, TJS_W("count"), nullptr, &v, nullptr);
            count = v;

            CallStack.clear();

            for(tjs_int i = 0; i < count; i++) {
                ttstr Storage;
                ttstr Label;
                tjs_int Offset;
                ttstr OrgLineStr;
                ttstr LineBuffer;
                tjs_int Pos;
                bool LineBufferUsing;
                tjs_uint MacroArgStackBase;
                tjs_uint MacroArgStackDepth;
                tjs_int ExcludeLevel;
                tjs_int IfLevel;
                std::vector<tjs_int> ExcludeLevelStack;
                std::vector<bool> IfLevelExecutedStack;

                tTJSVariant val;

                clo.PropGetByNum(0, i, &v, nullptr);
                tTJSVariantClosure dic = v.AsObjectClosureNoAddRef();
                dic.PropGet(0, TJS_W("storage"), nullptr, &val, nullptr);
                Storage = val;
                dic.PropGet(0, TJS_W("label"), nullptr, &val, nullptr);
                Label = val;
                dic.PropGet(0, TJS_W("offset"), nullptr, &val, nullptr);
                Offset = val;
                dic.PropGet(0, TJS_W("orgLineStr"), nullptr, &val, nullptr);
                OrgLineStr = val;
                dic.PropGet(0, TJS_W("lineBuffer"), nullptr, &val, nullptr);
                LineBuffer = val;
                dic.PropGet(0, TJS_W("pos"), nullptr, &val, nullptr);
                Pos = val;
                dic.PropGet(0, TJS_W("lineBufferUsing"), nullptr, &val,
                            nullptr);
                LineBufferUsing = 0 != (tjs_int)val;
                dic.PropGet(0, TJS_W("macroArgStackBase"), nullptr, &val,
                            nullptr);
                MacroArgStackBase = (tjs_int)val;
                dic.PropGet(0, TJS_W("macroArgStackDepth"), nullptr, &val,
                            nullptr);
                MacroArgStackDepth = (tjs_int)val;
                dic.PropGet(0, TJS_W("ExcludeLevel"), nullptr, &val, nullptr);
                ExcludeLevel = val;
                dic.PropGet(0, TJS_W("IfLevel"), nullptr, &val, nullptr);
                IfLevel = val;

                ttstr stack_str;
                dic.PropGet(0, TJS_W("ExcludeLevelStack"), nullptr, &val,
                            nullptr);
                stack_str = val;
                RestoreIntStackFromStr(ExcludeLevelStack, stack_str);

                dic.PropGet(0, TJS_W("IfLevelExecutedStack"), nullptr, &val,
                            nullptr);
                stack_str = val;
                RestoreBoolStackFromStr(IfLevelExecutedStack, stack_str);

                CallStack.push_back(tCallStackData(
                    Storage, Label, Offset, OrgLineStr, LineBuffer, Pos,
                    LineBufferUsing, MacroArgStackBase, MacroArgStackDepth,
                    ExcludeLevelStack, ExcludeLevel, IfLevelExecutedStack,
                    IfLevel));
            }
        }

        // restore StorageName, StorageShortName, CurStorage, CurLabel
        val.Clear();
        dic->PropGet(0, TJS_W("storageName"), nullptr, &val, dic);
        if(val.Type() != tvtVoid)
            StorageName = val;
        val.Clear();
        dic->PropGet(0, TJS_W("storageShortName"), nullptr, &val, dic);
        if(val.Type() != tvtVoid)
            StorageShortName = val;
        val.Clear();
        dic->PropGet(0, TJS_W("curLabel"), nullptr, &val, dic);
        if(val.Type() != tvtVoid)
            CurLabel = val;

        // load scenario
        ttstr storage = StorageName, label = CurLabel;
        ClearBuffer(); // ensure re-loading the scenario
        LoadScenario(storage);
        GoToLabel(label);

        // ExcludeLevel, IfLevel
        val.Clear();
        dic->PropGet(0, TJS_W("ExcludeLevel"), nullptr, &val, dic);
        if(val.Type() != tvtVoid)
            ExcludeLevel = (tjs_int)val;
        val.Clear();
        dic->PropGet(0, TJS_W("IfLevel"), nullptr, &val, dic);
        if(val.Type() != tvtVoid)
            IfLevel = (tjs_int)val;

        // ExcludeLevelStack, IfLevelExecutedStack
        val.Clear();
        dic->PropGet(0, TJS_W("ExcludeLevelStack"), nullptr, &val, dic);
        if(val.Type() != tvtVoid) {
            ttstr stack_str;
            stack_str = val;
            RestoreIntStackFromStr(ExcludeLevelStack, stack_str);
        }

        val.Clear();
        dic->PropGet(0, TJS_W("IfLevelExecutedStack"), nullptr, &val, dic);
        if(val.Type() != tvtVoid) {
            ttstr stack_str;
            stack_str = val;
            RestoreBoolStackFromStr(IfLevelExecutedStack, stack_str);
        }

        // restore MacroArgStackBase
        val.Clear();
        dic->PropGet(0, TJS_W("macroArgStackBase"), nullptr, &val, dic);
        if(val.Type() != tvtVoid)
            MacroArgStackBase = (tjs_uint)(tjs_int)val;
    }
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::LoadScenario(const ttstr &name) {
    // load scenario to buffer

    BreakConditionAndMacro();

    if(StorageName == name) {
        // avoid re-loading
        Rewind();
    } else {
        ClearBuffer();

        // fire onScenarioLoad
        tTJSVariant param = name;
        tTJSVariant *pparam = &param;
        tTJSVariant result;
        static ttstr funcname(TJSMapGlobalStringMap(TJS_W("onScenarioLoad")));
        tjs_error status =
            Owner->FuncCall(0, funcname.c_str(), funcname.GetHint(), &result, 1,
                            &pparam, Owner);

        if(status == TJS_S_OK && result.Type() == tvtString) {
            // when onScenarioLoad returns string;
            // assumes the string is scenario
            Scenario = TVPGetScenario(ttstr(result), true);
        } else {
            // else load from file
            Scenario = TVPGetScenario(name, false);
        }

        Lines = Scenario->GetLines();
        LineCount = Scenario->GetLineCount();

        Rewind();

        StorageName = name;
        StorageShortName = TVPExtractStorageName(name);

        if(DebugLevel >= tkdlSimple) {
            static ttstr hr(
                TJS_W("========================================")
                    TJS_W("========================================"));
            TVPAddLog(hr);
            TVPAddLog(TJS_W("Scenario loaded : ") + name);
        }
    }

    if(Owner) {
        tTJSVariant param = StorageName;
        tTJSVariant *pparam = &param;
        static ttstr funcname(TJSMapGlobalStringMap(TJS_W("onScenarioLoaded")));
        Owner->FuncCall(0, funcname.c_str(), funcname.GetHint(), nullptr, 1,
                        &pparam, Owner);
    }
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::Clear() {
    // clear all states
    TVPClearScnearioCache(); // also invalidates the scenario cache
    ClearBuffer();
    ClearMacroArgs();
    ClearCallStack();
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::ClearBuffer() {
    // clear internal buffer
    if(Scenario)
        Scenario->Release(), Scenario = nullptr, Lines = nullptr,
                             CurLineStr = nullptr;
    StorageName.Clear();
    StorageShortName.Clear();
    BreakConditionAndMacro();
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::Rewind() {
    // set current position to first
    CurLine = 0;
    CurPos = 0;
    CurLineStr = Lines[0].Start;
    LineBufferUsing = false;
    BreakConditionAndMacro();
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::BreakConditionAndMacro() {
    imageHint.reset();
    // break condition state and macro recording
    RecordingMacro = false;
    ExcludeLevel = -1;
    ExcludeLevelStack.clear();
    IfLevelExecutedStack.clear();
    IfLevel = 0;
    PopMacroArgsTo(MacroArgStackBase);
    // clear macro argument down to current base stack position
}

//---------------------------------------------------------------------------
static bool inline TVPIsWS(tjs_char ch) {
    // is white space ?
    return (ch == TJS_W(' ') || ch == TJS_W('\t'));
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::GoToLabel(const ttstr &name) {
    // search label and set current position
    // parameter "name" must start with '*'
    if(name.IsEmpty())
        return;

    Scenario->EnsureLabelCache();

    tTVPScenarioCacheItem::tLabelCacheData *newline;

    newline = Scenario->GetLabelCache().Find(name);

    if(newline) {
        // found the label in cache
        const tjs_char *vl;
        vl = TJS_strchr(Lines[newline->Line].Start, TJS_W('|'));

        CurLabel = Scenario->GetLabelAliasFromLine(newline->Line);
        if(vl)
            CurPage = vl + 1;
        else
            CurPage.Clear();
        CurLine = newline->Line;
        CurPos = 0;
        LineBufferUsing = false;
    } else {
        // not found
        TVPThrowExceptionMessage(TVPKAGLabelNotFound, StorageName, name);
    }

    if(DebugLevel >= tkdlSimple) {
        static ttstr hr(TJS_W("- - - - - - - - - - - - - - - - - - - - ")
                            TJS_W("- - - - - - - - - - - - - - - - - - - - "));
        TVPAddLog(hr);
        TVPAddLog(StorageShortName + TJS_W(" : jumped to : ") + name);
    }

    BreakConditionAndMacro();
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::GoToStorageAndLabel(const ttstr &storage,
                                           const ttstr &label) {
    if(!storage.IsEmpty())
        LoadScenario(storage);
    if(!label.IsEmpty())
        GoToLabel(label);
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::CallLabel(const ttstr &name) {
    PushCallStack();
    GoToLabel(name);
}

//---------------------------------------------------------------------------
bool tTJSNI_KAGParser::SkipCommentOrLabel() {
    // skip comment or label, and go to next line.
    // fire OnScript event if [script] thru [endscript] ( or @script
    // thru
    // @endscript ) is found.
    Scenario->EnsureLabelCache();

    CurPos = 0;
    if(CurLine >= LineCount)
        return false;
    for(; CurLine < LineCount; CurLine++) {
        if(!Lines)
            return false; // in this loop, Lines can be nullptr when
                          // onScript does so.

        const tjs_char *p = Lines[CurLine].Start;

        if(p[0] == TJS_W(';'))
            continue; // comment

        if(p[0] == TJS_W('*')) {
            // label
            if(RecordingMacro)
                TVPThrowExceptionMessage(TVPLabelOrScriptInMacro);

            tjs_char *vl = TJS_strchr(const_cast<tjs_char *>(p), TJS_W('|'));
            bool pagename;
            if(vl) {
                CurLabel = Scenario->GetLabelAliasFromLine(CurLine);
                CurPage = ttstr(vl + 1);
                pagename = true;
            } else {
                CurLabel = Scenario->GetLabelAliasFromLine(CurLine);
                CurPage.Clear();
                pagename = false;
            }

            // fire onLabel callback event
            if(Owner) {
                tTJSVariant param[2];
                param[0] = CurLabel;
                if(pagename)
                    param[1] = CurPage;
                tTJSVariant *pparam[2] = { param, param + 1 };
                static ttstr onLabel_name(
                    TJSMapGlobalStringMap(TJS_W("onLabel")));
                Owner->FuncCall(0, onLabel_name.c_str(), onLabel_name.GetHint(),
                                nullptr, 2, pparam, Owner);
            }

            continue;
        }

        if((p[0] == TJS_W('[') &&
            (!TJS_strcmp(p, TJS_W("[iscript]")) ||
             !TJS_strcmp(p, TJS_W("[iscript]\\")))) ||
           (p[0] == TJS_W('@') && (!TJS_strcmp(p, TJS_W("@iscript"))))) {
            // inline TJS script
            if(RecordingMacro)
                TVPThrowExceptionMessage(TVPLabelOrScriptInMacro);

            ttstr script;
            CurLine++;

            tjs_int script_start = CurLine;

            for(; CurLine < LineCount; CurLine++) {
                p = Lines[CurLine].Start;
                if((p[0] == TJS_W('[') &&
                    (!TJS_strcmp(p, TJS_W("[endscript]")) ||
                     !TJS_strcmp(p, TJS_W("[endscript]\\")))) ||
                   (p[0] == TJS_W('@') &&
                    (!TJS_strcmp(p, TJS_W("@endscript"))))) {
                    break;
                }

                if(ExcludeLevel == -1) {
                    script += p;
                    script += TJS_W("\r\n");
                }
            }

            if(CurLine == LineCount)
                TVPThrowExceptionMessage(TVPKAGInlineScriptNotEnd);

            // fire onScript callback event
            if(ExcludeLevel == -1) {
                if(Owner) {
                    tTJSVariant param[3] = { script, StorageShortName,
                                             script_start };
                    tTJSVariant *pparam[3] = { param, param + 1, param + 2 };
                    static ttstr onScript_name(
                        TJSMapGlobalStringMap(TJS_W("onScript")));
                    Owner->FuncCall(0, onScript_name.c_str(),
                                    onScript_name.GetHint(), nullptr, 3, pparam,
                                    Owner);
                }
            }

            continue;
        }

        break;
    }

    if(CurLine >= LineCount)
        return false;

    CurLineStr = Lines[CurLine].Start;
    LineBufferUsing = false;

    if(DebugLevel >= tkdlVerbose) {
        TVPAddLog(StorageShortName + TJS_W(" : ") + CurLineStr);
    }

    return true;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::PushMacroArgs(iTJSDispatch2 *args) {
    iTJSDispatch2 *dsp;
    if(MacroArgs.size() > MacroArgStackDepth) {
        dsp = MacroArgs[MacroArgStackDepth];
    } else {
        if(MacroArgStackDepth > MacroArgs.size())
            TVPThrowInternalError;
        dsp = TJSCreateDictionaryObject();
        MacroArgs.push_back(dsp);
    }
    MacroArgStackDepth++;

    // copy arguments from args to dsp
    tTJSVariant src(args, args);
    tTJSVariant *psrc = &src;
    DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1, &psrc, dsp);
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::PopMacroArgs() {
    if(MacroArgStackDepth == 0)
        TVPThrowExceptionMessage(TVPKAGSyntaxError);
    MacroArgStackDepth--;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::ClearMacroArgs() {
    for(auto &MacroArg : MacroArgs) {
        MacroArg->Release();
    }
    MacroArgs.clear();
    MacroArgStackDepth = 0;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::PopMacroArgsTo(tjs_uint base) {
    MacroArgStackDepth = base;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::FindNearestLabel(tjs_int start, tjs_int &labelline,
                                        ttstr &labelname) {
    // find nearest label which be pleced before "start".
    // "labelline" is to be the label's line number (0-based), and
    // "labelname" is to be its label name.
    // "labelline" will be -1 and "labelname" be empty if the label is
    // not found.
    Scenario->EnsureLabelCache();

    start--;
    while(start >= 0) {
        if(Lines[start].Start[0] == TJS_W('*')) {
            // label found
            labelname = Scenario->GetLabelAliasFromLine(start);
            break;
        }
        start--;
    }
    labelline = start;
    if(labelline == -1)
        labelname.Clear();
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::PushCallStack() {
    // push current position information
    if(DebugLevel >= tkdlVerbose) {
        TVPAddLog(StorageShortName +
                  TJS_W(" : call stack depth before calling : ") +
                  ttstr((int)CallStack.size()));
    }

    tjs_int labelline;
    ttstr labelname;
    FindNearestLabel(CurLine, labelline, labelname);
    if(labelline < 0)
        labelline = 0;

    const tjs_char *curline_content;
    if(Lines && CurLine < LineCount)
        curline_content = Lines[CurLine].Start;
    else
        curline_content = TJS_W("");

    CallStack.push_back(
        tCallStackData(StorageName, labelname, CurLine - labelline,
                       curline_content, LineBuffer, CurPos, LineBufferUsing,
                       MacroArgStackBase, MacroArgStackDepth, ExcludeLevelStack,
                       ExcludeLevel, IfLevelExecutedStack, IfLevel));
    MacroArgStackBase = MacroArgStackDepth;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::PopCallStack(const ttstr &storage, const ttstr &label) {
    imageHint.reset();
    // pop call stack information
    if(CallStack.size() == 0)
        TVPThrowExceptionMessage(TVPKAGCallStackUnderflow);

    // pop macro argument information
    tCallStackData &data = CallStack.back();
    MacroArgStackBase =
        data.MacroArgStackDepth; // later reset to MacroArgStackBase
    PopMacroArgsTo(data.MacroArgStackDepth);

    // goto label or previous position
    if(!storage.IsEmpty() || !label.IsEmpty()) {
        // return to specified position
        GoToStorageAndLabel(storage, label);
    } else {
        // return to previous calling position
        LoadScenario(data.Storage);
        if(!data.Label.IsEmpty())
            GoToLabel(data.Label);
        CurLine += data.Offset;
        if(CurLine > LineCount)
            TVPThrowExceptionMessage(TVPKAGReturnLostSync);
        /* CurLine == LineCount is OK (at end of file) */
        if(CurLine < LineCount)
            if(data.OrgLineStr !=
               Lines[CurLine].Start) // check original line information
                TVPThrowExceptionMessage(TVPKAGReturnLostSync);
        if(data.LineBufferUsing) {
            LineBuffer = data.LineBuffer;
            CurLineStr = LineBuffer.c_str();
            LineBufferUsing = true;
        } else {
            if(CurLine < LineCount) {
                CurLineStr = Lines[CurLine].Start;
                LineBufferUsing = false;
            }
        }
        CurPos = data.Pos;

        ExcludeLevelStack = data.ExcludeLevelStack;
        ExcludeLevel = data.ExcludeLevel;
        IfLevelExecutedStack = data.IfLevelExecutedStack;
        IfLevel = data.IfLevel;

        if(DebugLevel >= tkdlSimple) {
            ttstr label;
            if(data.Label.IsEmpty())
                label = TJS_W("(start)");
            else
                label = data.Label;
            TVPAddLog(StorageShortName + TJS_W(" : returned to : ") + label +
                      TJS_W(" line offset ") + ttstr(data.Offset));
        }
    }

    // reset MacroArgStackBase
    MacroArgStackBase = data.MacroArgStackBase;

    // pop casll stack
    CallStack.pop_back();

    // call function back
    if(Owner) {
        static ttstr onAfterReturn_name(TJS_W("onAfterReturn"));
        Owner->FuncCall(0, onAfterReturn_name.c_str(),
                        onAfterReturn_name.GetHint(), nullptr, 0, nullptr,
                        Owner);
    }

    if(DebugLevel >= tkdlVerbose) {
        TVPAddLog(StorageShortName +
                  TJS_W(" : call stack depth after returning : ") +
                  ttstr((int)CallStack.size()));
    }
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::ClearCallStack() {
    CallStack.clear();
    PopMacroArgsTo(MacroArgStackBase = 0); // macro arguments are also cleared
}

//---------------------------------------------------------------------------
//---------------------------------------------------------------------------
void tTJSNI_KAGParser::SetDicMember(const ttstr &name,
                                    const tTJSVariant &value) {
    DicObj->PropSetByVS(TJS_MEMBERENSURE, name.AsVariantStringNoAddRef(),
                        &value, DicObj);
    if(PendingParamMacro && name != TJS_W("name") && name != TJS_W("tagname")) {
        tTJSVariant key(name);
        tTJSVariant copy(value);
        tTJSVariant *pair[2] = { &key, &copy };
        TagListPush->FuncCall(0, nullptr, nullptr, nullptr, 2, pair,
                              PendingParamMacro);
    }
    tTJSVariant pushed(name);
    tTJSVariant *args[1] = { &pushed };
    TagListPush->FuncCall(0, nullptr, nullptr, nullptr, 1, args, TagList);
}
//---------------------------------------------------------------------------
void tTJSNI_KAGParser::AttachTagList() {
    // KAG scripts inspect elm.taglist to tell an element that carries
    // parameters from a bare tag name; without it the KAGEx environment
    // refuses to create its layer objects.
    // 隐藏成员：脚本枚举标签属性（for-in、Dictionary.assign、Array.assign）
    // 时不该看见它，否则属性列表里多出一项，按"名称/值成对"遍历的脚本会错位。
    static ttstr taglist_name(TJSMapGlobalStringMap(TJS_W("taglist")));
    tTJSVariant value(TagList, TagList);
    DicObj->PropSetByVS(TJS_MEMBERENSURE | TJS_HIDDENMEMBER,
                        taglist_name.AsVariantStringNoAddRef(), &value, DicObj);
}
//---------------------------------------------------------------------------
iTJSDispatch2 *tTJSNI_KAGParser::_GetNextTag() {
// get next tag and return information dictionary object.
// return nullptr if the tag not found.
// normal characters are interpreted as a "ch" tag.
// CR code is interpreted as a "r" tag.
// returned tag's line number is stored to TagLine.
// tag paremeters are stored into return value.
// tag name is also stored into return value, naemd "__tag".

// pretty a nasty code.
parse_start:

    if(CurLine >= LineCount)
        return nullptr;
    if(!Lines)
        return nullptr;

    static ttstr __tag_name(TJSMapGlobalStringMap(TJS_W("tagname")));
    static ttstr __eol_name(TJSMapGlobalStringMap(TJS_W("eol")));
    static ttstr __storage_name(TJSMapGlobalStringMap(TJS_W("storage")));
    static ttstr __target_name(TJSMapGlobalStringMap(TJS_W("target")));
    static ttstr __exp_name(TJSMapGlobalStringMap(TJS_W("exp")));

    while(true) {
        DicClear->FuncCall(0, nullptr, nullptr, nullptr, 0, nullptr, DicObj);
        // clear dictionary object
        TagList->Release();
        TagList = TJSCreateArrayObject();

        if(Interrupted) {
            // interrupt current parsing
            // return as "interrupted" tag
            static tTJSVariant r_val(TJS_W("interrupt"));
            SetDicMember(__tag_name, r_val);
            Interrupted = false;
            AttachTagList();
            DicObj->AddRef();
            return DicObj;
        }

        if(CurLine >= LineCount)
            break; // all of scenario was decoded

        tjs_int tagstartpos = CurPos;

        if(!LineBufferUsing && CurPos == 0)
            if(!SkipCommentOrLabel())
                return nullptr;

        if(!IgnoreCR) {
            if((CurLineStr[CurPos] == TJS_W('\\') &&
                CurLineStr[CurPos + 1] == 0) ||
               (CurLineStr[CurPos] == 0 && CurPos >= 3 &&
                CurLineStr[CurPos - 3] == TJS_W('[') &&
                CurLineStr[CurPos - 2] ==
                    TJS_W('p') && // for line ending with [p]
                CurLineStr[CurPos - 1] == TJS_W(']'))) {
                // line ended with '\\'
                CurLine++;
                CurPos = 0;
                LineBufferUsing = false;
                continue;
            }

            if(CurLineStr[CurPos] == 0) {
                // line ended ...
                TagLine = CurLine;
                static tTJSVariant r_val(TJS_W("r"));
                static tTJSVariant true_val(TJS_W("true"));
                SetDicMember(__tag_name, r_val);
                SetDicMember(__eol_name, true_val);
                if(RecordingMacro)
                    RecordingMacroStr += TJS_W("[r eol=true]");
                CurLine++;
                CurPos = 0;
                LineBufferUsing = false;
                if(!RecordingMacro && ExcludeLevel == -1) {
                    AttachTagList();
                    DicObj->AddRef();
                    return DicObj;
                }
                continue;
            }
        }

        tjs_char ldelim; // last delimiter

        if(!LineBufferUsing && CurPos == 0 && CurLineStr[0] == TJS_W('@')) {
            // line command mode
            ldelim = 0; // tag last delimiter is a nullptr terminater
        } else {
            if(CurLineStr[CurPos] != TJS_W('[') ||
               CurLineStr[CurPos] == TJS_W('[') &&
                   CurLineStr[CurPos + 1] == TJS_W('[')) {
                // normal character
                tjs_char ch = CurLineStr[CurPos];
                TagLine = CurLine;

                if(ch == 0) {
                    // line ended
                    CurLine++;
                    CurPos = 0;
                    LineBufferUsing = false;
                    continue;
                } else if(ch == TJS_W('\t')) {
                    CurPos++;
                    continue;
                } else if(ch != TJS_W('\n')) {
                    static tTJSVariant tag_val(TJS_W("ch"));
                    SetDicMember(__tag_name, tag_val);
                    tTJSVariant ch_val(ttstr(CurLineStr + CurPos, 1));
                    static ttstr text_name(
                        TJSMapGlobalStringMap(TJS_W("text")));
                    SetDicMember(text_name, ch_val);

                    if(RecordingMacro) {
                        if(ch == TJS_W('['))
                            RecordingMacroStr += TJS_W("[[");
                        else
                            RecordingMacroStr += ch;
                    }
                } else {
                    // \n  ( reline )
                    static tTJSVariant r_val(TJS_W("r"));
                    SetDicMember(__tag_name, r_val);
                    if(RecordingMacro)
                        RecordingMacroStr += TJS_W("[r]");
                }

                if(CurLineStr[CurPos] == TJS_W('['))
                    CurPos++;
                CurPos++;

                if(!RecordingMacro && ExcludeLevel == -1) {
                    AttachTagList();
                    DicObj->AddRef();
                    return DicObj;
                }
                continue;
            }

            ldelim = TJS_W(']');
        }

        // a tag
        bool condition = true;
        TagLine = CurLine;
        tjs_int tagstart = CurPos;
        CurPos++;

        if(CurLineStr[CurPos] == 0)
            TVPThrowExceptionMessage(TVPKAGSyntaxError);

        // tag name
        while(TVPIsWS(CurLineStr[CurPos]))
            CurPos++;
        if(CurLineStr[CurPos] == 0)
            TVPThrowExceptionMessage(TVPKAGSyntaxError);
        const tjs_char *tagnamestart = CurLineStr + CurPos;
        while(CurLineStr[CurPos] && !TVPIsWS(CurLineStr[CurPos]) &&
              CurLineStr[CurPos] != ldelim)
            CurPos++;

        if(tagnamestart == CurLineStr + CurPos)
            TVPThrowExceptionMessage(TVPKAGSyntaxError);

        ttstr tagname(tagnamestart, CurLineStr + CurPos - tagnamestart);
        tagname.ToLowerCase();
        {

            tTJSVariant tag_val(tagname);
            SetDicMember(__tag_name, tag_val);
        }

        // check special control tags
        enum tSpecialTags {
            tag_other,
            tag_if,
            tag_else,
            tag_elsif,
            tag_ignore,
            tag_endif,
            tag_endignore,
            tag_emb,
            tag_macro,
            tag_endmacro,
            tag_macropop,
            tag_erasemacro,
            tag_pmacro,
            tag_erasepmacro,
            tag_jump,
            tag_call,
            tag_return
        } tagkind;
        static bool tag_checker_init = false;
        static tTJSHashTable<ttstr, tjs_int> special_tags_hash;
        if(!tag_checker_init) {
            tag_checker_init = true;
            special_tags_hash.Add(ttstr(TJS_W("if")), (tjs_int)tag_if);
            special_tags_hash.Add(ttstr(TJS_W("ignore")), (tjs_int)tag_ignore);
            special_tags_hash.Add(ttstr(TJS_W("endif")), (tjs_int)tag_endif);
            special_tags_hash.Add(ttstr(TJS_W("endignore")),
                                  (tjs_int)tag_endignore);
            special_tags_hash.Add(ttstr(TJS_W("else")), (tjs_int)tag_else);
            special_tags_hash.Add(ttstr(TJS_W("elsif")), (tjs_int)tag_elsif);
            special_tags_hash.Add(ttstr(TJS_W("emb")), (tjs_int)tag_emb);
            special_tags_hash.Add(ttstr(TJS_W("macro")), (tjs_int)tag_macro);
            special_tags_hash.Add(ttstr(TJS_W("endmacro")),
                                  (tjs_int)tag_endmacro);
            special_tags_hash.Add(ttstr(TJS_W("macropop")),
                                  (tjs_int)tag_macropop);
            special_tags_hash.Add(ttstr(TJS_W("erasemacro")),
                                  (tjs_int)tag_erasemacro);
            special_tags_hash.Add(ttstr(TJS_W("pmacro")), (tjs_int)tag_pmacro);
            special_tags_hash.Add(ttstr(TJS_W("erasepmacro")),
                                  (tjs_int)tag_erasepmacro);
            special_tags_hash.Add(ttstr(TJS_W("jump")), (tjs_int)tag_jump);
            special_tags_hash.Add(ttstr(TJS_W("call")), (tjs_int)tag_call);
            special_tags_hash.Add(ttstr(TJS_W("return")), (tjs_int)tag_return);
        }

        tjs_int *tag = special_tags_hash.Find(tagname);
        if(ProcessSpecialTags)
            tagkind = tag ? (tSpecialTags)*tag : tag_other;
        else
            tagkind = tag_other;

        if(tagkind == tag_macro)
            RecordingMacroName.Clear();

        if(tagkind == tag_pmacro) {
            if(PendingParamMacro)
                PendingParamMacro->Release();
            PendingParamMacro = TJSCreateArrayObject();
        }

        tjs_int multiLine = CurLine;

#define TVP_KAG_STEP_NEXT                                                      \
    if(multiLine > CurLine) {                                                  \
        CurLine = multiLine + 1;                                               \
        CurPos = 0;                                                            \
        LineBufferUsing = false;                                               \
    } else if(ldelim == 0) {                                                   \
        CurLine++;                                                             \
        CurPos = 0;                                                            \
        LineBufferUsing = false;                                               \
    } else {                                                                   \
        CurPos++;                                                              \
    }

        // tag attributes
        while(true) {
            while(TVPIsWS(CurLineStr[CurPos]))
                CurPos++;

            if(CurLineStr[CurPos] == ldelim) {
                // tag ended

                bool ismacro = false;
                ttstr macrocontent;

                if(condition && ExcludeLevel == -1) {
                    if(tagkind == tag_endmacro) {
                        // macro recording ended
                        // endmacro
                        if(!RecordingMacro)
                            TVPThrowExceptionMessage(TVPKAGSyntaxError);
                        RecordingMacro = false;
                        if(DebugLevel >= tkdlVerbose) {
                            TVPAddLog(TJS_W("macro : ") + RecordingMacroName +
                                      TJS_W(" : ") + RecordingMacroStr);
                        }

                        RecordingMacroStr += TJS_W("[macropop]");
                        // ensure macro arguments are to be popped

                        // register macro
                        tTJSVariant macrocontent(RecordingMacroStr);
                        Macros->PropSet(TJS_MEMBERENSURE,
                                        RecordingMacroName.c_str(), nullptr,
                                        &macrocontent, Macros);
                    }

                    // record macro
                    if(RecordingMacro) {
                        if(ldelim != 0) {
                            // normal tag
                            RecordingMacroStr += ttstr(CurLineStr + tagstart,
                                                       CurPos - tagstart + 1);
                        } else {
                            // line command
                            if(CurPos - tagstart >= 1) {
                                RecordingMacroStr += TJS_W("[") +
                                    ttstr(CurLineStr + tagstart + 1,
                                          CurPos - tagstart - 1) +
                                    TJS_W("]");
                            }
                        }

                        TVP_KAG_STEP_NEXT;

                        break; // break
                    }

                    // is macro ?
                    tTJSVariant macroval;
                    ismacro = TJS_SUCCEEDED(Macros->PropGet(
                        0, tagname.c_str(), nullptr, &macroval, Macros));
                    if(ismacro)
                        ismacro = macroval.Type() != tvtVoid;
                    if(ismacro)
                        macrocontent = ttstr(macroval);
                }

                // tag-specific processing
                if(tagkind == tag_other && !ismacro) {
                    // not a control tag

                    TVP_KAG_STEP_NEXT;

                    if(condition && ExcludeLevel == -1) {
                        if(krkr::kag::predictionEnabled && !LineBufferUsing &&
                           ProcessSpecialTags && !RecordingMacro && !IfLevel &&
                           !MacroArgStackDepth && TagLine == multiLine)
                            ObserveImageTag(tagname, tagstart);
                        AttachTagList();
                        DicObj->AddRef();
                        return DicObj;
                    }

                    break;
                }

                // if/ignore
                if(tagkind == tag_if || tagkind == tag_ignore) {
                    IfLevel++;
                    IfLevelExecutedStack.push_back(false);
                    ExcludeLevelStack.push_back(ExcludeLevel);

                    if(ExcludeLevel == -1) {
                        tTJSVariant val;
                        ttstr exp;
                        DicObj->PropGet(0, __exp_name.c_str(),
                                        __exp_name.GetHint(), &val, DicObj);
                        exp = val;
                        if(exp == TJS_W(""))
                            TVPThrowExceptionMessage(TVPKAGSyntaxError);
                        TVPExecuteExpression(exp, Owner, &val);

                        bool cond = val.operator bool();
                        if(tagkind == tag_ignore)
                            cond = !cond;

                        IfLevelExecutedStack.back() = cond;
                        if(!cond) {
                            ExcludeLevel = IfLevel;
                        }
                    }
                }

                // elsif
                if(tagkind == tag_elsif) {
                    if(IfLevelExecutedStack.empty()) {
                        // no preceded if/ignore tag.
                        // should throw an exception?
                    } else if(IfLevelExecutedStack.back()) {
                        ExcludeLevel = IfLevel;
                    } else if(IfLevel == ExcludeLevel) {
                        tTJSVariant val;
                        ttstr exp;
                        DicObj->PropGet(0, __exp_name.c_str(),
                                        __exp_name.GetHint(), &val, DicObj);
                        exp = val;
                        // const std::string s = exp.AsU8String();
                        if(exp == TJS_W(""))
                            TVPThrowExceptionMessage(TVPKAGSyntaxError);
                        TVPExecuteExpression(exp, Owner, &val);

                        bool cond = val.operator bool();
                        if(cond) {
                            IfLevelExecutedStack.back() = true;
                            ExcludeLevel = -1;
                        }
                    }
                }

                // else
                if(tagkind == tag_else) {
                    if(IfLevelExecutedStack.empty()) {
                        // no preceded if/ignore tag.
                        // should throw an exception?
                    } else if(IfLevelExecutedStack.back()) {
                        ExcludeLevel = IfLevel;
                    } else if(IfLevel == ExcludeLevel) {
                        IfLevelExecutedStack.back() = true;
                        ExcludeLevel = -1;
                    }
                }

                // endif/endignore
                if(tagkind == tag_endif || tagkind == tag_endignore) {
                    // endif
                    if(!ExcludeLevelStack.empty()) {
                        ExcludeLevel = ExcludeLevelStack.back();
                        ExcludeLevelStack.pop_back();
                    }
                    if(!IfLevelExecutedStack.empty())
                        IfLevelExecutedStack.pop_back();

                    IfLevel--;
                    if(IfLevel < 0)
                        IfLevel = 0;

                    TVP_KAG_STEP_NEXT;

                    break; // break
                }

                if(condition && ExcludeLevel == -1) {
                    if(tagkind == tag_emb ||
                       (ismacro && tagkind == tag_other)) {
                        // embed string
                        // insert string to current position
                        if(ldelim != 0)
                            CurPos++;

                        if(!ismacro) {
                            // execute expression
                            tTJSVariant val;
                            ttstr exp;
                            DicObj->PropGet(0, __exp_name.c_str(),
                                            __exp_name.GetHint(), &val, DicObj);
                            exp = val;
                            if(exp == TJS_W(""))
                                TVPThrowExceptionMessage(TVPKAGSyntaxError);
                            TVPExecuteExpression(exp, Owner, &val);
                            exp = val;

                            // KAGParserEx allows generated scenario commands.
                            // Attribute values (including &false) are strings.
                            tTJSVariant escapeValue;
                            DicObj->PropGet(0, TJS_W("escape"), nullptr,
                                            &escapeValue, DicObj);
                            const ttstr escapeText(escapeValue);
                            const bool escape = escapeText != TJS_W("false") &&
                                escapeText != TJS_W("0");

                            // count '['
                            const tjs_char *p = exp.c_str();
                            tjs_int r_count = 0;
                            while(*p) {
                                if(escape && *p == TJS_W('['))
                                    r_count++;
                                p++;
                                r_count++;
                            }

                            tjs_int curposlen = TJS_strlen(CurLineStr + CurPos);
                            tjs_int finallen =
                                r_count + tagstartpos + curposlen;

                            if(ldelim == 0 && !IgnoreCR)
                                finallen++;

                            ttstr newbuf;

                            tjs_char *d = newbuf.AllocBuffer(finallen + 1);

                            TJS_strncpy_s(d, finallen + 1, CurLineStr,
                                          tagstartpos);
                            d += tagstartpos;

                            // escape '['
                            p = exp.c_str();
                            while(*p) {
                                if(escape && *p == TJS_W('[')) {
                                    *d = TJS_W('[');
                                    d++;
                                    *d = TJS_W('[');
                                    d++;
                                } else {
                                    *d = *p;
                                    d++;
                                }
                                p++;
                            }

                            TJS_strcpy(d, CurLineStr + CurPos);

                            if(ldelim == 0 && !IgnoreCR) {
                                d += curposlen;
                                *d = TJS_W('\\');
                                d++;
                                *d = 0;
                            }

                            newbuf.FixLen();
                            LineBuffer = newbuf;
                        } else {
                            tjs_int maclen = macrocontent.GetLen();
                            tjs_int curposlen = TJS_strlen(CurLineStr + CurPos);
                            tjs_int finallen = tagstartpos + maclen + curposlen;

                            if(ldelim == 0 && !IgnoreCR)
                                finallen++;

                            ttstr newbuf;
                            tjs_char *d = newbuf.AllocBuffer(finallen + 1);

                            TJS_strncpy_s(d, finallen + 1, CurLineStr,
                                          tagstartpos);
                            d += tagstartpos;
                            TJS_strcpy(d, macrocontent.c_str());
                            d += maclen;
                            TJS_strcpy(d, CurLineStr + CurPos);

                            if(ldelim == 0 && !IgnoreCR) {
                                d += curposlen;
                                *d = TJS_W('\\');
                                d++;
                                *d = 0;
                            }

                            newbuf.FixLen();
                            LineBuffer = newbuf;
                        }

                        CurLineStr = LineBuffer.c_str();
                        CurPos = tagstartpos;

                        LineBufferUsing = true;

                        // push macro arguments
                        if(ismacro)
                            PushMacroArgs(DicObj);

                        break;
                    } else if(tagkind == tag_jump) {
                        // jump tag
                        ttstr attrib_storage;
                        ttstr attrib_target;
                        tTJSVariant val;
                        DicObj->PropGet(0, __storage_name.c_str(),
                                        __storage_name.GetHint(), &val, DicObj);
                        attrib_storage = val;
                        DicObj->PropGet(0, __target_name.c_str(),
                                        __target_name.GetHint(), &val, DicObj);
                        attrib_target = val;

                        // fire onJump event
                        bool process = true;
                        if(Owner) {
                            tTJSVariant param(DicObj, DicObj);
                            tTJSVariant *pparam = &param;
                            static ttstr event_name(
                                TJSMapGlobalStringMap(TJS_W("onJump")));
                            tTJSVariant res;
                            tjs_error er = Owner->FuncCall(
                                0, event_name.c_str(), event_name.GetHint(),
                                &res, 1, &pparam, Owner);
                            if(er == TJS_S_OK)
                                process = res.operator bool();
                        }

                        if(process) {
                            GoToStorageAndLabel(attrib_storage, attrib_target);
                            goto parse_start; // re-start parsing
                        }
                    } else if(tagkind == tag_call) {
                        // call tag
                        ttstr attrib_storage;
                        ttstr attrib_target;
                        tTJSVariant val;
                        DicObj->PropGet(0, __storage_name.c_str(),
                                        __storage_name.GetHint(), &val, DicObj);
                        attrib_storage = val;
                        DicObj->PropGet(0, __target_name.c_str(),
                                        __target_name.GetHint(), &val, DicObj);
                        attrib_target = val;

                        // fire onCall event
                        bool process = true;
                        if(Owner) {
                            tTJSVariant param(DicObj, DicObj);
                            tTJSVariant *pparam = &param;
                            static ttstr event_name(
                                TJSMapGlobalStringMap(TJS_W("onCall")));
                            tTJSVariant res;
                            tjs_error er = Owner->FuncCall(
                                0, event_name.c_str(), event_name.GetHint(),
                                &res, 1, &pparam, Owner);
                            if(er == TJS_S_OK)
                                process = res.operator bool();
                        }

                        if(process) {
                            TVP_KAG_STEP_NEXT;

                            PushCallStack();
                            GoToStorageAndLabel(attrib_storage, attrib_target);
                            goto parse_start;
                        }
                    } else if(tagkind == tag_return) {
                        // return tag
                        ttstr attrib_storage;
                        ttstr attrib_target;
                        tTJSVariant val;
                        DicObj->PropGet(0, __storage_name.c_str(),
                                        __storage_name.GetHint(), &val, DicObj);
                        attrib_storage = val;
                        DicObj->PropGet(0, __target_name.c_str(),
                                        __target_name.GetHint(), &val, DicObj);
                        attrib_target = val;

                        // fire onReturn event
                        bool process = true;
                        if(Owner) {
                            tTJSVariant param(DicObj, DicObj);
                            tTJSVariant *pparam = &param;
                            static ttstr event_name(
                                TJSMapGlobalStringMap(TJS_W("onReturn")));
                            tTJSVariant res;
                            tjs_error er = Owner->FuncCall(
                                0, event_name.c_str(), event_name.GetHint(),
                                &res, 1, &pparam, Owner);
                            if(er == TJS_S_OK)
                                process = res.operator bool();
                        }

                        if(process) {
                            PopCallStack(attrib_storage, attrib_target);
                            goto parse_start;
                        }
                    } else {
                        if(tagkind == tag_macro) {
                            tTJSVariant val;
                            DicObj->PropGet(0, TJS_W("name"), 0, &val, DicObj);
                            RecordingMacroName = val;
                            RecordingMacroName.ToLowerCase();
                            if(RecordingMacroName == TJS_W(""))
                                TVPThrowExceptionMessage(TVPKAGSyntaxError);
                            // missing macro name
                            RecordingMacro = true; // start recording macro
                            RecordingMacroStr.Clear();
                        } else if(tagkind == tag_macropop) {
                            // pop macro arguments
                            PopMacroArgs();
                        } else if(tagkind == tag_erasemacro) {
                            tTJSVariant val;
                            DicObj->PropGet(0, TJS_W("name"), 0, &val, DicObj);
                            ttstr macroname = val;
                            if(TJS_FAILED(Macros->DeleteMember(
                                   0, macroname.c_str(), 0, Macros)))
                                TVPThrowExceptionMessage(TVPUnknownMacroName,
                                                         macroname);
                        } else if(tagkind == tag_pmacro) {
                            tTJSVariant val;
                            DicObj->PropGet(0, TJS_W("name"), 0, &val, DicObj);
                            ttstr macroname = val;
                            if(macroname.IsEmpty() || !PendingParamMacro)
                                TVPThrowExceptionMessage(TVPKAGSyntaxError);
                            tTJSVariant store(PendingParamMacro,
                                              PendingParamMacro);
                            ParamMacros->PropSet(TJS_MEMBERENSURE,
                                                 macroname.c_str(), nullptr,
                                                 &store, ParamMacros);
                        } else if(tagkind == tag_erasepmacro) {
                            tTJSVariant val;
                            DicObj->PropGet(0, TJS_W("name"), 0, &val, DicObj);
                            ttstr macroname = val;
                            if(TJS_FAILED(ParamMacros->DeleteMember(
                                   0, macroname.c_str(), 0, ParamMacros)))
                                TVPThrowExceptionMessage(TVPUnknownMacroName,
                                                         macroname);
                        }
                    }
                }

                TVP_KAG_STEP_NEXT;
                break;
            }

            // KAGParserEx: a tag may continue on the following lines. The
            // current line must end with a lone backslash and the next line
            // must start with ';' (which keeps older parsers treating it as a
            // comment). The joined buffer replaces the line buffer.
            if(MultiLineTagEnabled && CurLineStr[CurPos] == TJS_W('\\') &&
               CurLineStr[CurPos + 1] == 0) {
                if(++multiLine >= LineCount)
                    TVPThrowExceptionMessage(TVPKAGSyntaxError);

                const tjs_int curlen =
                    static_cast<tjs_int>(TJS_strlen(CurLineStr)) - 1;
                const tjs_int nextlen = Lines[multiLine].Length - 1;
                const tjs_char *next = Lines[multiLine].Start;
                if(next[0] != TJS_W(';'))
                    TVPThrowExceptionMessage(TVPKAGSyntaxError);

                ttstr newbuf;
                tjs_char *d = newbuf.AllocBuffer(curlen + nextlen + 1);
                TJS_strncpy(d, CurLineStr, curlen);
                d += curlen;
                TJS_strcpy(d, next + 1);
                newbuf.FixLen();
                LineBuffer = newbuf;
                CurLineStr = LineBuffer.c_str();
                LineBufferUsing = true;
            }

            if(CurLineStr[CurPos] == 0)
                TVPThrowExceptionMessage(TVPKAGSyntaxError);

            // attrib name
            if(CurLineStr[CurPos] == TJS_W('*')) {
                // macro entity all
                if(!RecordingMacro) {
                    iTJSDispatch2 *dsp = GetMacroTopNoAddRef();
                    if(dsp) {
                        // assign macro arguments to current arguments
                        tTJSVariant src(dsp, dsp);
                        tTJSVariant *psrc = &src;
                        DicAssign->FuncCall(0, nullptr, nullptr, nullptr, 1,
                                            &psrc, DicObj);
                    }
                    tTJSVariant tag_val(tagname);
                    SetDicMember(__tag_name, tag_val);
                    // reset tag_name
                }

                CurPos++;
                while(CurLineStr[CurPos] && TVPIsWS(CurLineStr[CurPos]))
                    CurPos++;
                continue;
            }

            const tjs_char *attribnamestart = CurLineStr + CurPos;
            while(CurLineStr[CurPos] && !TVPIsWS(CurLineStr[CurPos]) &&
                  CurLineStr[CurPos] != TJS_W('=') &&
                  CurLineStr[CurPos] != ldelim)
                CurPos++;

            const tjs_char *attribnameend = CurLineStr + CurPos;

            ttstr attribname(attribnamestart, attribnameend - attribnamestart);
            attribname.ToLowerCase();

            // =
            while(TVPIsWS(CurLineStr[CurPos]))
                CurPos++;

            bool entity = false;
            bool macroarg = false;
            ttstr value;

            if(CurLineStr[CurPos] != TJS_W('=')) {
                // arrtibute value omitted
                value = TJS_W("true"); // always true
            } else {
                if(CurLineStr[CurPos] == 0)
                    TVPThrowExceptionMessage(TVPKAGSyntaxError);
                CurPos++;
                if(CurLineStr[CurPos] == 0)
                    TVPThrowExceptionMessage(TVPKAGSyntaxError);
                while(CurLineStr[CurPos] && TVPIsWS(CurLineStr[CurPos]))
                    CurPos++;
                if(CurLineStr[CurPos] == 0)
                    TVPThrowExceptionMessage(TVPKAGSyntaxError);

                // attrib value
                tjs_char vdelim = 0; // value delimiter

                if(CurLineStr[CurPos] == TJS_W('&'))
                    entity = true, CurPos++;
                else if(CurLineStr[CurPos] == TJS_W('%'))
                    macroarg = true, CurPos++;

                if(CurLineStr[CurPos] == TJS_W('\"') ||
                   CurLineStr[CurPos] == TJS_W('\'')) {
                    vdelim = CurLineStr[CurPos];
                    CurPos++;
                }

                const tjs_char *valuestart = CurLineStr + CurPos;

                while(CurLineStr[CurPos] &&
                      (vdelim ? (CurLineStr[CurPos] != vdelim)
                              : (CurLineStr[CurPos] != ldelim &&
                                 !TVPIsWS(CurLineStr[CurPos])))) {
                    if(CurLineStr[CurPos] == TJS_W('`')) {
                        // escaped with '`'
                        CurPos++;
                        if(CurLineStr[CurPos] == 0)
                            TVPThrowExceptionMessage(TVPKAGSyntaxError);
                    }
                    CurPos++;
                }

                if(ldelim != 0 && CurLineStr[CurPos] == 0)
                    TVPThrowExceptionMessage(TVPKAGSyntaxError);
                const tjs_char *valueend = CurLineStr + CurPos;

                if(vdelim)
                    CurPos++;

                // unescape ` character of value
                value = ttstr(valuestart, valueend - valuestart);
                if(valueend != valuestart) {
                    // value has at least one character
                    tjs_char *vp = value.Independ();
                    tjs_char *wvp = vp;

                    if(!entity && *vp == TJS_W('&'))
                        entity = true, vp++;
                    if(!macroarg && *vp == TJS_W('%'))
                        macroarg = true, vp++;

                    while(*vp) {
                        if(*vp == TJS_W('`')) {
                            vp++;
                            if(!*vp)
                                break;
                        }
                        *wvp = *vp;
                        vp++;
                        wvp++;
                    }
                    *wvp = 0;
                    value.FixLen();
                }
            }

            // special attibute processing
            bool store = true;
            if((!RecordingMacro && ExcludeLevel == -1) ||
               tagkind == tag_elsif) {
                // process expression entity or macro argument
                if(entity) {
                    TVPExecuteExpression(value, Owner, &ValueVariant);
                    if(ValueVariant.Type() != tvtVoid)
                        ValueVariant.ToString();
                } else if(macroarg) {
                    iTJSDispatch2 *args = GetMacroTopNoAddRef();
                    if(args) {
                        tjs_char *vp = TJS_strchr(
                            const_cast<tjs_char *>(value.c_str()), TJS_W('|'));

                        if(vp) {
                            ttstr name(value.c_str(), vp - value.c_str());
                            args->PropGet(0, name.c_str(), nullptr,
                                          &ValueVariant, args);
                            if(ValueVariant.Type() == tvtVoid)
                                ValueVariant = ttstr(vp + 1);
                        } else {
                            args->PropGet(0, value.c_str(), nullptr,
                                          &ValueVariant, args);
                        }

                    } else {
                        ValueVariant = value;
                    }
                } else {
                    ValueVariant = value;
                }

                if(attribname == TJS_W("cond")) {
                    // condition

                    tTJSVariant val;
                    TVPExecuteExpression(ttstr(ValueVariant), Owner, &val);
                    condition = val.operator bool();
                    store = false;
                }
            }

            // store value into the dictionary object
            if(store) {
                tTJSVariant pmacro;
                if(TJS_SUCCEEDED(ParamMacros->PropGet(
                       0, attribname.c_str(), nullptr, &pmacro, ParamMacros)) &&
                   pmacro.Type() == tvtObject) {
                    iTJSDispatch2 *list = pmacro.AsObjectNoAddRef();
                    tTJSVariant countvar;
                    list->PropGet(0, TJS_W("count"), nullptr, &countvar, list);
                    const tjs_int count = countvar;
                    for(tjs_int i = 0; i + 1 < count; i += 2) {
                        tTJSVariant key;
                        tTJSVariant value;
                        if(TJS_SUCCEEDED(list->PropGetByNum(TJS_IGNOREPROP, i,
                                                            &key, list)) &&
                           TJS_SUCCEEDED(list->PropGetByNum(
                               TJS_IGNOREPROP, i + 1, &value, list)))
                            SetDicMember(ttstr(key), value);
                    }
                } else {
                    SetDicMember(attribname, ValueVariant);
                }
            }
        }
    }

    return nullptr;
}

//---------------------------------------------------------------------------
void tTJSNI_KAGParser::ObserveImageTag(const ttstr &tag,
                                       tjs_int start) noexcept {
    using namespace krkr::kag;
    if(imageHint && TagLine == imageHint->line && start == imageHint->column &&
       (tag == TJS_W("image") || tag == TJS_W("img"))) {
        imageHint->reached = true;
        return;
    }
    if((tag != TJS_W("p") && tag != TJS_W("l")) || suggestions.size() >= 8)
        return;
    const auto next = AfterWait(Lines, LineCount, TagLine, start);
    if(next.storage.empty())
        return;
    try {
        imageHint = std::make_shared<ImageHint>();
        imageHint->storage.assign(next.storage);
        imageHint->line = next.line;
        imageHint->column = next.column;
        suggestions.emplace_back(imageHint);
    } catch(...) {
        imageHint.reset();
    }
}

iTJSDispatch2 *tTJSNI_KAGParser::GetNextTag() {
    if(imageHint && imageHint->reached)
        imageHint.reset();
    auto *result = _GetNextTag();
    if(imageHint && !imageHint->reached &&
       (!result || TagLine > imageHint->line ||
        (TagLine == imageHint->line && CurPos > imageHint->column)))
        imageHint.reset();
    return result;
}

//---------------------------------------------------------------------------
iTJSDispatch2 *tTJSNI_KAGParser::GetMacroTopNoAddRef() const {
    if(MacroArgStackDepth == 0)
        return nullptr;

    return MacroArgs[MacroArgStackDepth - 1];
}
//---------------------------------------------------------------------------

static iTJSNativeInstance *Create_NI_KAGParser() {
    return new tTJSNI_KAGParser();
}

//---------------------------------------------------------------------------
// tTJSNC_KAGParser : KAGParser TJS native class
//---------------------------------------------------------------------------
iTJSDispatch2 *TVPCreateNativeClass_KAGParser() {
    tTJSNativeClassForPlugin *classobj =
        TJSCreateNativeClassForPlugin(TJS_W("KAGParser"), Create_NI_KAGParser);
    // register native methods/properties
#undef TJS_NCM_REG_THIS
#define TJS_NCM_REG_THIS classobj

    TJS_BEGIN_NATIVE_MEMBERS(KAGParser)
    TJS_DECL_EMPTY_FINALIZE_METHOD
    //----------------------------------------------------------------------
    // constructor/methods
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_CONSTRUCTOR_DECL(/*var.name*/ _this,
                                      /*var.type*/ tTJSNI_KAGParser,
                                      /*TJS class name*/ KAGParser) {
        return TJS_S_OK;
    }
    TJS_END_NATIVE_CONSTRUCTOR_DECL(/*TJS class name*/ KAGParser)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ loadScenario) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;
        _this->LoadScenario(*param[0]);
        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ loadScenario)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ goToLabel) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;
        _this->GoToLabel(*param[0]);
        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ goToLabel)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ callLabel) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;
        _this->CallLabel(*param[0]);
        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ callLabel)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ getNextTag) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);
        //	if(numparams < 0) return TJS_E_BADPARAMCOUNT;
        iTJSDispatch2 *dsp = _this->GetNextTag();
        if(dsp == nullptr) {
            if(result)
                result->Clear(); // return void ( not nullptr )
        } else {
            if(result)
                *result = tTJSVariant(dsp, dsp);
            dsp->Release();
        }

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ getNextTag)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ assign) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        tTJSNI_KAGParser *src = nullptr;
        tTJSVariantClosure clo = param[0]->AsObjectClosureNoAddRef();
        if(clo.Object) {
            if(TJS_FAILED(clo.Object->NativeInstanceSupport(
                   TJS_NIS_GETINSTANCE, ClassID_KAGParser,
                   (iTJSNativeInstance **)&src)))
                TVPThrowExceptionMessage(TVPKAGSpecifyKAGParser);
        } else {
            TVPThrowExceptionMessage(TVPKAGSpecifyKAGParser);
        }

        _this->Assign(*src);

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ assign)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ clear) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        _this->Clear();

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ clear)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ store) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        iTJSDispatch2 *dsp = _this->Store();
        if(result)
            *result = tTJSVariant(dsp, dsp);
        dsp->Release();

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ store)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ restore) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;
        iTJSDispatch2 *dsp = param[0]->AsObjectNoAddRef();

        _this->Restore(dsp);

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ restore)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ clearCallStack) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        _this->ClearCallStack();

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ clearCallStack)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ popMacroArgs) // undoc
    {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        _this->PopMacroArgs();

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ popMacroArgs)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ interrupt) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        _this->Interrupt();

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ interrupt)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ resetInterrupt) {
        TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                                /*var. type*/ tTJSNI_KAGParser);

        _this->ResetInterrupt();

        return TJS_S_OK;
    }
    TJS_END_NATIVE_METHOD_DECL(/*func. name*/ resetInterrupt)
    //----------------------------------------------------------------------

    //---------------------------------------------------------------------------

    //----------------------------------------------------------------------
    // properties
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_PROP_DECL(curLine){
        TJS_BEGIN_NATIVE_PROP_GETTER{ TJS_GET_NATIVE_INSTANCE(
            /*var. name*/ _this, /*var. type*/ tTJSNI_KAGParser);
    *result = _this->GetCurLine();
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(curLine)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(curPos){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = _this->GetCurPos();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(curPos)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(curLineStr){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = ttstr(_this->GetCurLineStr());
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(curLineStr)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(processSpecialTags){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = (tjs_int)_this->GetProcessSpecialTags();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
    _this->SetProcessSpecialTags(param->operator bool());
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(processSpecialTags)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(multiLineTagEnabled){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = (tjs_int)_this->GetMultiLineTagEnabled();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
    _this->SetMultiLineTagEnabled(param->operator bool());
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(multiLineTagEnabled)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(ignoreCR){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = (tjs_int)_this->GetIgnoreCR();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
    _this->SetIgnoreCR(param->operator bool());
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(ignoreCR)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(debugLevel){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = (tjs_int)_this->GetDebugLevel();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
    _this->SetDebugLevel((tTVPKAGDebugLevel)(tjs_int)(*param));
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(debugLevel)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(macros){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
iTJSDispatch2 *macros = _this->GetMacrosNoAddRef();
*result = tTJSVariant(macros, macros);
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(macros)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(macroParams){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
iTJSDispatch2 *params = _this->GetMacroTopNoAddRef();
*result = tTJSVariant(params, params);
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(macroParams)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(mp){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
iTJSDispatch2 *params = _this->GetMacroTopNoAddRef();
*result = tTJSVariant(params, params);
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(mp)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(callStackDepth){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = _this->GetCallStackDepth();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(callStackDepth)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(curStorage){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = _this->GetStorageName();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_BEGIN_NATIVE_PROP_SETTER {
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
    _this->LoadScenario(*param);
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(curStorage)
//----------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(curLabel){ TJS_BEGIN_NATIVE_PROP_GETTER{
    TJS_GET_NATIVE_INSTANCE(/*var. name*/ _this,
                            /*var. type*/ tTJSNI_KAGParser);
*result = _this->GetCurLabel();
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL(curLabel)
//---------------------------------------------------------------------------

//----------------------------------------------------------------------
TJS_END_NATIVE_MEMBERS

return classobj;
}

#undef TJS_NATIVE_CLASSID_NAME
//---------------------------------------------------------------------------
