//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// KAG Parser Utility Class
//---------------------------------------------------------------------------

#pragma once
//---------------------------------------------------------------------------

#define TVP_KAGPARSER_EX_CLASSNAME TJS_W("KAGParser")

#include "../common/KagImageHint.h"
#include "tjs.h"
#include "tjsNative.h"
#include "tjsArray.h"
#include "StorageImpl.h"
#include "MsgIntf.h"
#include "CharacterSet.h"
#include "TransIntf.h"
#include "tjsHashSearch.h"
#include <vector>

using namespace TJS;
/*[*/
//---------------------------------------------------------------------------
// KAG Parser debug level
//---------------------------------------------------------------------------
enum tTVPKAGDebugLevel {
    tkdlNone, // none is reported
    tkdlSimple, // simple report
    tkdlVerbose // complete report ( verbose )
};
/*]*/

//---------------------------------------------------------------------------
// tTVPCharHolder
//---------------------------------------------------------------------------
class tTVPCharHolder {
    tjs_char *Buffer;
    size_t BufferSize;

public:
    tTVPCharHolder() : Buffer(nullptr), BufferSize(0) {}

    ~tTVPCharHolder() { Clear(); }

    tTVPCharHolder(const tTVPCharHolder &ref) : Buffer(nullptr), BufferSize(0) {
        operator=(ref);
    }

    void Clear() {
        if(Buffer)
            delete[] Buffer, Buffer = nullptr;
        BufferSize = 0;
    }

    void operator=(const tTVPCharHolder &ref) {
        Clear();
        BufferSize = ref.BufferSize;
        Buffer = new tjs_char[BufferSize];
        memcpy(Buffer, ref.Buffer, BufferSize * sizeof(tjs_char));
    }

    void operator=(const tjs_char *ref) {
        Clear();
        if(ref) {
            BufferSize = TJS_strlen(ref) + 1;
            Buffer = new tjs_char[BufferSize];
            memcpy(Buffer, ref, BufferSize * sizeof(tjs_char));
        }
    }

    operator const tjs_char *() const { return Buffer; }

    operator tjs_char *() { return Buffer; }
};
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTVPScenarioCacheItem : Scenario Cache Item
//---------------------------------------------------------------------------
class tTVPScenarioCacheItem {
public:
    struct tLine {
        const tjs_char *Start;
        tjs_int Length;
    };

private:
    tTVPCharHolder Buffer;
    tLine *Lines;
    tjs_int LineCount;

public:
    struct tLabelCacheData {
        tjs_int Line;
        tjs_int Count;

        tLabelCacheData(tjs_int line, tjs_int count) {
            Line = line;
            Count = count;
        }
    };

public:
    typedef tTJSHashTable<ttstr, tLabelCacheData> tLabelCacheHash;

private:
    tLabelCacheHash LabelCache; // Label cache
    std::vector<ttstr> LabelAliases;
    bool LabelCached; // whether the label is cached

    tjs_int RefCount;

public:
    tTVPScenarioCacheItem(const ttstr &name, bool istring);

protected:
    ~tTVPScenarioCacheItem();

public:
    void AddRef();

    void Release();

private:
    void LoadScenario(const ttstr &name, bool isstring);
    // load file or string to buffer
public:
    const ttstr &GetLabelAliasFromLine(tjs_int line) const {
        return LabelAliases[line];
    }

    void EnsureLabelCache();

    tLine *GetLines() const { return Lines; }

    tjs_int GetLineCount() const { return LineCount; }

    const tLabelCacheHash &GetLabelCache() const { return LabelCache; }
};
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// tTJSNI_KAGParser
//---------------------------------------------------------------------------
class tTJSNI_KAGParser : public tTJSNativeInstance {
    typedef tTJSNativeInstance inherited;

public:
    tTJSNI_KAGParser();

    tjs_error Construct(tjs_int numparams, tTJSVariant **param,
                        iTJSDispatch2 *tjs_obj) override;

    void Invalidate() override;

private:
    iTJSDispatch2 *Owner; // owner object

    iTJSDispatch2 *DicClear; // Dictionary.Clear method pointer
    iTJSDispatch2 *DicAssign; // Dictionary
    iTJSDispatch2 *DicObj; // DictionaryObject

    // Ordered names stored into DicObj for the current element (tag name plus
    // each attribute name). KAG scripts read this as "taglist"; the KAGEx
    // environment decides whether to materialise a layer object by checking
    // taglist.count > 1, so a tag element without it is silently dropped.
    iTJSDispatch2 *TagList;
    iTJSDispatch2 *TagListPush; // Array.push method pointer

    void SetDicMember(const ttstr &name, const tTJSVariant &value);
    void AttachTagList();

    iTJSDispatch2 *Macros; // Macro Dictionary Object
    // KAGParserEx parameter macros: name -> array of alternating
    // parameter name / value pairs that get spliced into a tag.
    iTJSDispatch2 *ParamMacros;
    iTJSDispatch2 *PendingParamMacro; // array being collected for @pmacro

    std::vector<iTJSDispatch2 *> MacroArgs; // Macro arguments
    tjs_uint MacroArgStackDepth;
    tjs_uint MacroArgStackBase;

    struct tCallStackData {
        ttstr Storage; // caller storage
        ttstr Label; // caller nearest label
        tjs_int Offset; // line offset from the label
        ttstr OrgLineStr; // original line string
        ttstr LineBuffer; // line string (if alive)
        tjs_int Pos;
        bool LineBufferUsing; // whether LineBuffer is used or not
        tjs_uint MacroArgStackBase;
        tjs_uint MacroArgStackDepth;
        std::vector<tjs_int> ExcludeLevelStack;
        std::vector<bool> IfLevelExecutedStack;
        tjs_int ExcludeLevel;
        tjs_int IfLevel;

        tCallStackData(const ttstr &storage, const ttstr &label, tjs_int offset,
                       const ttstr &orglinestr, const ttstr &linebuffer,
                       tjs_int pos, bool linebufferusing,
                       tjs_uint macroargstackbase, tjs_uint macroargstackdepth,
                       const std::vector<tjs_int> &excludelevelstack,
                       tjs_int excludelevel,
                       const std::vector<bool> &iflevelexecutedstack,
                       tjs_int iflevel) :
            Storage(storage), Label(label), Offset(offset),
            OrgLineStr(orglinestr), LineBuffer(linebuffer), Pos(pos),
            LineBufferUsing(linebufferusing),
            MacroArgStackBase(macroargstackbase),
            MacroArgStackDepth(macroargstackdepth),
            ExcludeLevelStack(excludelevelstack), ExcludeLevel(excludelevel),
            IfLevelExecutedStack(iflevelexecutedstack), IfLevel(iflevel) {}
    };

    std::vector<tCallStackData> CallStack;

    std::shared_ptr<krkr::kag::ImageHint> imageHint;
    void ObserveImageTag(const ttstr &tag, tjs_int start) noexcept;
    tTVPScenarioCacheItem *Scenario;
    tTVPScenarioCacheItem::tLine *Lines; // is copied from Scenario
    tjs_int LineCount; // is copied from Scenario

    ttstr StorageName;
    ttstr StorageShortName;

    tjs_int CurLine; // current processing line
    tjs_int CurPos; // current processing position ( column )
    const tjs_char *CurLineStr; // current line string
    ttstr LineBuffer; // line buffer ( if any macro/emb was expanded )
    bool LineBufferUsing;
    ttstr CurLabel; // Current Label
    ttstr CurPage; // Current Page Name
    tjs_int TagLine; // line number of previous tag

    tTVPKAGDebugLevel DebugLevel; // debugging log level
    bool ProcessSpecialTags; // whether to process special tags
    // KAGParserEx extension: allow a tag to continue on the next lines.
    // A line ending in a lone backslash continues at the next line, which
    // must start with ';'.
    bool MultiLineTagEnabled;
    bool IgnoreCR; // CR is not interpreted as [r] tag when this is
                   // true
    bool RecordingMacro; // recording a macro
    ttstr RecordingMacroStr; // recording macro content
    ttstr RecordingMacroName; // recording macro's name

    tTJSVariant ValueVariant;

    tjs_int ExcludeLevel;
    tjs_int IfLevel;

    std::vector<tjs_int> ExcludeLevelStack;
    std::vector<bool> IfLevelExecutedStack;

    bool Interrupted;

public:
    void operator=(const tTJSNI_KAGParser &ref);

    iTJSDispatch2 *Store();

    void Restore(iTJSDispatch2 *dic);

    void Clear(); // clear all states

private:
    void ClearBuffer(); // clear internal buffer

    void Rewind(); // set current position to first

    void BreakConditionAndMacro(); // break condition state and macro
                                   // expansion

public:
    void LoadScenario(const ttstr &name);

    const ttstr &GetStorageName() const { return StorageName; }

    void GoToLabel(const ttstr &name); // search label and set current position
    void GoToStorageAndLabel(const ttstr &storage, const ttstr &label);

    void CallLabel(const ttstr &name);

private:
    bool SkipCommentOrLabel(); // skip comment or label and go to next line

    void PushMacroArgs(iTJSDispatch2 *args);

public:
    void PopMacroArgs();

private:
    void ClearMacroArgs();

    void PopMacroArgsTo(tjs_uint base);

    void FindNearestLabel(tjs_int start, tjs_int &labelline, ttstr &labelname);

    void PushCallStack();

    void PopCallStack(const ttstr &storage, const ttstr &label);

    void StoreIntStackToDic(iTJSDispatch2 *dic, std::vector<tjs_int> &stack,
                            const tjs_char *membername);

    void StoreBoolStackToDic(iTJSDispatch2 *dic, std::vector<bool> &stack,
                             const tjs_char *membername);

    void RestoreIntStackFromStr(std::vector<tjs_int> &stack, const ttstr &str);

    void RestoreBoolStackFromStr(std::vector<bool> &stack, const ttstr &str);

public:
    void ClearCallStack();

    void Interrupt() {
        imageHint.reset();
        Interrupted = true;
    };

    void ResetInterrupt() { Interrupted = false; };

private:
    iTJSDispatch2 *_GetNextTag();

public:
    iTJSDispatch2 *GetNextTag();

    const ttstr &GetCurLabel() const { return CurLabel; }

    tjs_int GetCurLine() const { return CurLine; }

    tjs_int GetCurPos() const { return CurPos; }

    const tjs_char *GetCurLineStr() const { return CurLineStr; }

    void SetProcessSpecialTags(bool b) { ProcessSpecialTags = b; }

    bool GetProcessSpecialTags() const { return ProcessSpecialTags; }

    void SetMultiLineTagEnabled(bool b) { MultiLineTagEnabled = b; }

    bool GetMultiLineTagEnabled() const { return MultiLineTagEnabled; }

    void SetIgnoreCR(bool b) { IgnoreCR = b; }

    bool GetIgnoreCR() const { return IgnoreCR; }

    void SetDebugLevel(tTVPKAGDebugLevel level) { DebugLevel = level; }

    tTVPKAGDebugLevel GetDebugLevel() const { return DebugLevel; }

    iTJSDispatch2 *GetMacrosNoAddRef() const { return Macros; }

    iTJSDispatch2 *GetMacroTopNoAddRef() const;
    // get current macro argument (parameters)

    tjs_int GetCallStackDepth() const { return CallStack.size(); }

    void Assign(const tTJSNI_KAGParser &ref) { operator=(ref); }
};

extern iTJSDispatch2 *TVPCreateNativeClass_KAGParser();
