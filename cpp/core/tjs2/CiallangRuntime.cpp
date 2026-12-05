#include "CiallangRuntime.h"
#include "tjsError.h"
#include "tjsException.h"
#include "tjsNative.h"
#include "tjsArray.h"
#include "tjsScriptBlock.h"

#include <cial/Engine.hpp>
#include <cial/Storage.hpp>
#include <types/Array.hpp>
#include <types/Class.hpp>
#include <types/Dictionary.hpp>
#include <types/Property.hpp>
#include <common/UTF16.hpp>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>

namespace TJS {
    namespace {
        using cial::Value;
        using Handle = cial::VM::Handle<Value>;
        class ScriptObject;
        class HostObject;

        // 故障所在源码行文本：Ret/VM 异常消息里补"哪一行、哪一列、写了什么"，
        // 否则只有 file:line 无法判断具体表达式。
        template <typename Fault>
        std::string faultSourceText(const Fault &fault) {
            if(fault.snapshot == nullptr)
                return {};
            const auto &bytes = fault.snapshot->buffer();
            const std::string_view text{
                reinterpret_cast<const char *>(bytes.data()), bytes.size()
            };
            size_t lineStart = 0;
            for(std::uint32_t line = 0; line < fault.line; ++line) {
                const auto nl = text.find('\n', lineStart);
                if(nl == std::string_view::npos)
                    return {};
                lineStart = nl + 1;
            }
            auto lineEnd = text.find('\n', lineStart);
            if(lineEnd == std::string_view::npos)
                lineEnd = text.size();
            while(lineEnd > lineStart &&
                  (text[lineEnd - 1] == '\r' || text[lineEnd - 1] == ' '))
                --lineEnd;
            std::string lineText{ text.substr(lineStart, lineEnd - lineStart) };
            return fmt::format("{}:{}:{}", fault.source, fault.line + 1,
                               lineText);
        }

        std::string utf8(const ttstr &text) {
            return cial::Common::fromUtf16(
                std::u16string_view(text.c_str(), text.GetLen()));
        }

        ttstr utf16(const std::string &text) {
            const auto wide = cial::Common::toUtf16(text);
            return ttstr(wide.c_str(), static_cast<tjs_int>(wide.size()));
        }

        class HostSerializationStorage final
            : public cial::SerializationStorage {
            struct CloseText {
                template <typename Stream>
                void operator()(Stream *stream) const {
                    if(stream)
                        stream->Destruct();
                }
            };

        public:
            std::string readBinary(std::string_view name,
                                   std::string_view mode) override {
                if(!TJSCreateBinaryStreamForRead)
                    throw std::runtime_error(
                        "Binary storage reader is not installed");
                std::unique_ptr<tTJSBinaryStream> stream(
                    TJSCreateBinaryStreamForRead(utf16(std::string(name)),
                                                 utf16(std::string(mode))));
                if(!stream)
                    throw std::runtime_error("Cannot open binary storage");
                std::string bytes;
                char buffer[65536];
                while(const auto count = stream->Read(buffer, sizeof(buffer)))
                    bytes.append(buffer, count);
                return bytes;
            }
            void writeBinary(std::string_view name, std::string_view mode,
                             std::string_view bytes) override {
                if(!TJSCreateBinaryStreamForWrite)
                    throw std::runtime_error(
                        "Binary storage writer is not installed");
                std::unique_ptr<tTJSBinaryStream> stream(
                    TJSCreateBinaryStreamForWrite(utf16(std::string(name)),
                                                  utf16(std::string(mode))));
                if(!stream)
                    throw std::runtime_error("Cannot open binary storage");
                while(!bytes.empty()) {
                    const auto count = static_cast<tjs_uint>(
                        std::min<size_t>(bytes.size(), 65536));
                    stream->WriteBuffer(bytes.data(), count);
                    bytes.remove_prefix(count);
                }
            }
            std::string readText(std::string_view name,
                                 std::string_view mode) override {
                if(!TJSCreateTextStreamForRead)
                    throw std::runtime_error(
                        "Text storage reader is not installed");
                std::unique_ptr<iTJSTextReadStream, CloseText> stream(
                    TJSCreateTextStreamForRead(utf16(std::string(name)),
                                               utf16(std::string(mode))));
                if(!stream)
                    throw std::runtime_error("Cannot open text storage");
                ttstr text;
                stream->Read(text, 0);
                return utf8(text);
            }
            void writeText(std::string_view name, std::string_view mode,
                           std::string_view text) override {
                if(!TJSCreateTextStreamForWrite)
                    throw std::runtime_error(
                        "Text storage writer is not installed");
                std::unique_ptr<iTJSTextWriteStream, CloseText> stream(
                    TJSCreateTextStreamForWrite(utf16(std::string(name)),
                                                utf16(std::string(mode))));
                if(!stream)
                    throw std::runtime_error("Cannot open text storage");
                stream->Write(utf16(std::string(text)));
            }
        };

        // Scripts.execStorage/evalStorage 的文本读取：走宿主文本流，保留存储
        // 搜索路径与读取模式（存档栞用 "o<偏移>" 跳过缩略图），BOM/UTF-16 由
        // 流解码。没有 reader 时 Ciallang 只认明文文件、非空 mode 直接抛错，
        // 读档因此在 restore 前就失败。
        class HostTextStorageReader final : public cial::TextStorageReader {
            struct CloseText {
                void operator()(iTJSTextReadStream *stream) const {
                    if(stream)
                        stream->Destruct();
                }
            };

        public:
            cial::TextStorage read(std::string_view name, std::string_view mode,
                                   std::string_view /*from*/) override {
                if(!TJSCreateTextStreamForRead)
                    throw std::runtime_error(
                        "Text storage reader is not installed");
                const std::string storage(name);
                std::unique_ptr<iTJSTextReadStream, CloseText> stream(
                    TJSCreateTextStreamForRead(utf16(storage),
                                               utf16(std::string(mode))));
                if(!stream)
                    throw std::runtime_error("Cannot open text storage: " +
                                             storage);
                ttstr text;
                stream->Read(text, 0);
                return { storage, utf8(text) };
            }
        };

        // 宿主调用参数缓冲：脚本→原生调用每次都会把参数转成 tTJSVariant
        // 再取指针， 逐次 new 两个 vector
        // 在真实游戏里是稳定的分配热点。这里按嵌套深度复用
        // 线程局部缓冲（宿主调用可以重入：宿主→脚本→宿主）。
        class ArgBuffers {
        public:
            ArgBuffers() {
                auto &slots = stack();
                if(depth() == slots.size())
                    slots.emplace_back();
                index = depth();
                ++depth();
            }
            ~ArgBuffers() { --depth(); }

            ArgBuffers(const ArgBuffers &) = delete;
            ArgBuffers &operator=(const ArgBuffers &) = delete;

            void reserve(size_t count) {
                auto &s = slot();
                // 复用槽：不清理会把上一次调用的参数留在前面，实参整体错位。
                s.values.clear();
                s.pointers.clear();
                s.values.reserve(count);
                s.pointers.reserve(count);
            }
            void pushBack(tTJSVariant value) {
                auto &s = slot();
                s.values.push_back(std::move(value));
            }
            void seal() {
                auto &s = slot();
                s.pointers.clear();
                s.pointers.reserve(s.values.size());
                for(auto &value : s.values)
                    s.pointers.push_back(&value);
            }
            [[nodiscard]] tTJSVariant **data() {
                return slot().pointers.data();
            }

        private:
            struct Slot {
                std::vector<tTJSVariant> values;
                std::vector<tTJSVariant *> pointers;
            };
            static std::vector<Slot> &stack() {
                static thread_local std::vector<Slot> slots;
                return slots;
            }
            static size_t &depth() {
                static thread_local size_t level = 0;
                return level;
            }

            // 用下标而不是指针：嵌套调用时 stack() 可能扩容，指针会失效。
            Slot &slot() { return stack()[index]; }

            size_t index{};
        };

        // Own the SDK components explicitly so native inheritance adapters can
        // access the active receiver without exposing VM types to C++17
        // callers.
        // GC 池是固定大小的节点链（512 B/节点），耗尽时 VM 只能抛错。
        // 真实游戏在快进时会短时间内创建大量短命对象，32 MB 会在第 1
        // 章中途耗尽。 默认 256 MiB，并允许用 CIAL_GC_NODES
        // 按进程调整（调试/估算用）。
        size_t GCPoolNodes() {
            if(const char *value = std::getenv("CIAL_GC_NODES")) {
                const long long parsed = std::strtoll(value, nullptr, 10);
                if(parsed > 4096 && parsed < (1LL << 26))
                    return static_cast<size_t>(parsed);
            }
            return 524288; // 256 MiB
        }

        struct VMOwner {
            cial::Runtime runtime_{ static_cast<cial::u32>(GCPoolNodes()) };
            cial::Context context_{ runtime_ };
            cial::vm::VMState state_{ context_ };
            cial::VM vm_{ &state_ };
            VMOwner() {
                context_.setSerializationStorage(
                    std::make_shared<HostSerializationStorage>());
                cial::stdlib::registerStandardLibrary(context_);
                cial::stdlib::registerScriptsLib(
                    context_, &state_, {},
                    std::make_shared<HostTextStorageReader>());
            }
            cial::Runtime &runtime() { return runtime_; }
            cial::Context &context() { return context_; }
            cial::VM &vm() { return vm_; }
            Handle execute(const std::string &text,
                           cial::Common::Result &diagnostics,
                           const std::string &name, bool expression,
                           const Value &receiver) {
                cial::Common::SourceFile source;
                source.setSourceName(name);
                source.load(diagnostics, text);
                return vm_.execute(source, diagnostics, expression, receiver);
            }
        };

        struct State : std::enable_shared_from_this<State> {
            std::unique_ptr<VMOwner> engine = std::make_unique<VMOwner>();
            std::map<cial::Object *, ScriptObject *> scripts;
            std::map<std::pair<iTJSDispatch2 *, iTJSDispatch2 *>, HostObject *>
                hosts;
            bool closing = false;
            tTJS *owner = nullptr;

            cial::Runtime &rt() { return engine->runtime(); }
            cial::Atom atom(const tjs_char *name) {
                return rt().atomTable.intern(cial::String(utf8(ttstr(name))));
            }
            ttstr name(cial::Atom key) {
                return utf16(rt().atomTable.get(key)->str->toStdStr());
            }
            Value fromHost(const tTJSVariant &value);
            tTJSVariant toHost(const Value &value);
            // 宿主异常 → 脚本可 catch 的 Exception 实例（保留 message）。
            Value hostException(const ttstr &message);
            void shutdown();
            [[noreturn]] void raise(const Value &value,
                                    const ttstr &fallbackName,
                                    const std::string &fallbackSource);
            Value initializeNative(const tTJSVariant &klass,
                                   cial::DataObject *instance, size_t count,
                                   const Value *args);
        };

        void check(tjs_error error, const char *context = nullptr) {
            if(TJS_FAILED(error)) {
                std::string message =
                    "TJS dispatch failed: " + std::to_string(error);
                if(context) {
                    message += " in ";
                    message += context;
                }
                throw std::runtime_error(message);
            }
        }

        // 宿主原生代码抛出的 TJS 异常（类型转换失败、TVPThrowExceptionMessage
        // 等）在 TJS2 里是可被脚本 catch 的异常。这里转成 Ciallang 的脚本异常，
        // 否则它会穿过 VM 直接落到宿主边界：脚本的 catch 与
        // System.exceptionHandler 都看不到，真实游戏里表现为剧情静默停住。
        [[noreturn]] void throwHostException(State &state, const eTJS &error) {
            throw cial::vm::ScriptExceptionCarrier{ state.hostException(
                error.getMessage()) };
        }

        // A GC-owned wrapper retains the complete TJS closure, including
        // ObjThis. The cache is weak: only live wrappers remain in it.
        class HostObject final : public cial::ClassObject {
        public:
            State &state;
            tTJSVariant closure;
            // 换绑（incontextof）产生的副本不参与 state.hosts 缓存：那套缓存
            // 以 (Object, ObjThis) 为键持有唯一包装，副本若也 erase 会把原
            // 包装从缓存里踢掉。
            bool cached{ true };

            HostObject(State &owner, const tTJSVariant &value,
                       cial::ClassMeta *metadata, bool cacheEntry = true) :
                cial::ClassObject(metadata, &owner.rt()), state(owner),
                closure(value), cached(cacheEntry) {}
            cial::TypeId typeId() const noexcept override {
                return cial::TypeId::Object;
            }
            ~HostObject() noexcept override {
                if(!cached)
                    return;
                state.hosts.erase({ closure.AsObjectNoAddRef(),
                                    closure.AsObjectThisNoAddRef() });
            }
            iTJSDispatch2 *object() const { return closure.AsObjectNoAddRef(); }
            iTJSDispatch2 *receiver() const {
                auto *self = closure.AsObjectThisNoAddRef();
                return self ? self : object();
            }
            // invalidate obj / obj isvalid 的宿主转发。native Layer 在 TJS2
            // 里由 iTJSDispatch2::Invalidate 从父层摘除并置为无效；Ciallang
            // 的宿主包装 不是 DataObject，必须显式转发，否则 KAG 的
            // _update/clearLayers 回收 旧层时完全 no-op，旧层会继续留在
            // kag.fore.base/back.base 下参与合成。
            bool invalidate() override {
                // 直接以宿主对象自身作为 objthis：closure 的 ObjThis 可能来自
                // 容器/成员读取（children[i] 等），用它会让 Invalidate 作用到
                // 容器而不是元素，元素本身仍挂在父层并继续参与合成。
                auto *target = object();
                if(!target)
                    return false;
                try {
                    return target->Invalidate(0, nullptr, nullptr, target) ==
                        TJS_S_TRUE;
                } catch(...) {
                    return false;
                }
            }
            [[nodiscard]] bool isValid() const noexcept override {
                auto *target = object();
                if(!target)
                    return false;
                try {
                    return TJSIsObjectValid(
                        target->IsValid(0, nullptr, nullptr,
                                        const_cast<iTJSDispatch2 *>(target)));
                } catch(...) {
                    // 未实现 IsValid 的宿主对象按旧行为视为有效。
                    return true;
                }
            }
            // Native members read through a class object (`super.fullScreen`,
            // `super.enabled`) target the *instance*: native property getters
            // do NativeInstanceSupport(GETINSTANCE) on objthis and return
            // TJS_E_NATIVECLASSCRASH for a bare class object. When this wrapper
            // represents a class and the VM is executing a script instance,
            // dispatch on that instance's host proxy instead.
            // Owns a temporary receiver proxy for the duration of one dispatch.
            // Kept as a nested type so getProp/setProp/hasProp/call share one
            // ownership rule; an early or duplicated Release here is a
            // use-after-free because the same pointer may be stored in a
            // returned closure's ObjThis.
            struct ReceiverGuard {
                iTJSDispatch2 *value;
                bool owned;
                ReceiverGuard(iTJSDispatch2 *target, bool isOwned) :
                    value(target), owned(isOwned) {}
                ~ReceiverGuard() {
                    if(owned && value)
                        value->Release();
                }
            };
            iTJSDispatch2 *memberReceiver(bool &owned) const {
                owned = false;
                if(auto *self = closure.AsObjectThisNoAddRef();
                   self && self != object())
                    return self;
                if(dynamic_cast<tTJSNativeClass *>(
                       closure.AsObjectNoAddRef())) {
                    auto *frame = state.engine->state_.curFrame();
                    // Only a script *instance* can carry a native instance;
                    // class-level reads keep the native class object. The
                    // returned proxy performs its own liveness check on every
                    // dispatch, so no extra type test is needed here.
                    if(frame && frame->thisData &&
                       frame->thisData->nativeBase()) {
                        auto value = const_cast<State &>(state).toHost(
                            Value(frame->thisData));
                        if(auto *proxy = value.AsObjectNoAddRef()) {
                            proxy->AddRef();
                            owned = true;
                            return proxy;
                        }
                    }
                    // 调用点的 this 是宿主包装（脚本从 TJS 回调进入时 this 不是
                    // DataObject）也要落到该 this：KAG 的 LayerEx.tjs
                    // 在图层方法里 用
                    // `global.Layer.operateRect(...)`，接收者缺失时原生方法
                    // 直接 -1008。只接受能转成真实 Object 的接收者：只有
                    // ObjThis 的闭包会被 TJS 拒绝转换成 Object。
                    if(frame && frame->thisObj.isObject() &&
                       !frame->thisObj.isNull()) {
                        auto value =
                            const_cast<State &>(state).toHost(frame->thisObj);
                        if(auto *proxy = value.AsObjectNoAddRef();
                           proxy && proxy != object()) {
                            proxy->AddRef();
                            owned = true;
                            return proxy;
                        }
                    }
                }
                return object();
            }
            Value getProp(cial::Atom key) override {
                if(meta && key == meta->className) {
                    auto *frame = state.engine->state_.curFrame();
                    auto *instance = frame ? frame->thisData : nullptr;
                    if(!instance)
                        throw std::runtime_error("Native base constructor "
                                                 "requires a script instance");
                    auto constructor = state.rt().create<cial::NativeFunction>(
                        [owner = &state,
                         klass = closure](cial::VM *, const Value &,
                                          size_t count, Value *args) {
                            // KAG caches this constructor on the class. Bind
                            // the actual caller at invocation, never the
                            // instance which first read super.<native
                            // constructor>.
                            auto *caller = owner->engine->state_.curFrame();
                            auto *target = caller ? caller->thisData : nullptr;
                            if(!target)
                                throw std::runtime_error(
                                    "Native base constructor requires a script "
                                    "instance");
                            return owner->initializeNative(klass, target, count,
                                                           args);
                        });
                    return Value(constructor.get());
                }
                const auto member = state.name(key);
                tTJSVariant result;
                bool owned = false;
                auto *target = memberReceiver(owned);
                // TJS2 的类上下文语义：在**类对象**上读成员（`global.Layer.
                // operateRect`）时，闭包的 ObjThis 是调用点的 this，而不是类
                // 对象本身。KAG 的 LayerEx.tjs 依赖它把原生方法作用到当前图层；
                // 丢掉接收者会让原生方法里的 TJS_GET_NATIVE_INSTANCE 返回
                // -1008。
                tTJSVariant contextReceiver;
                if(target && dynamic_cast<tTJSNativeClass *>(target) &&
                   !owned) {
                    auto *frame = state.engine->state_.curFrame();
                    if(frame && frame->thisObj.isObject() &&
                       !frame->thisObj.isNull()) {
                        contextReceiver = state.toHost(frame->thisObj);
                        if(auto *receiver =
                               contextReceiver.AsObjectNoAddRef()) {
                            target = receiver;
                        }
                    }
                }
                // Hold the temporary proxy for the whole body: the closure
                // returned below may be rebound to it, and a Release before
                // that binding (or a second Release after it) is a
                // use-after-free.
                const ReceiverGuard receiverGuard{ target, owned };
                tjs_error status;
                try {
                    status = object()->PropGet(0, member.c_str(), nullptr,
                                               &result, target);
                } catch(eTJS &error) {
                    throwHostException(state, error);
                }
                // TJS2 属性读取未命中返回 void；KAG 用
                // typeof global.Layer.copyRaster == "undefined"
                // 探测原生类成员， 这里抛异常会中断整段脚本。
                if(status == TJS_E_MEMBERNOTFOUND)
                    return {};
                if(TJS_FAILED(status)) {
                    std::string context = "HostObject::getProp ";
                    context += utf8(member);
                    context += " object=" +
                        std::to_string(
                                   reinterpret_cast<std::uintptr_t>(object()));
                    context += " receiver=" +
                        std::to_string(reinterpret_cast<std::uintptr_t>(
                            receiver()));
                    check(status, context.c_str());
                }
                // Rebind only when this read substituted the receiving instance
                // for a native class object (`super.fullScreen`,
                // `super.setZoom`). Plain data reads — `children[i]` returning
                // a MenuItem, dictionary lookups — legitimately produce
                // closures without ObjThis; binding those to the container
                // would make the next member access resolve a native instance
                // on the wrong object (`item.index` then fails converting an
                // object to Integer).
                if(owned && result.Type() == tvtObject &&
                   !result.AsObjectThisNoAddRef())
                    result.ChangeClosureObjThis(target);
                Handle converted(&state.rt(), state.fromHost(result));
                if(converted->isObject() && !converted->isNull() &&
                   converted->requireObject()->typeId() ==
                       cial::TypeId::Function &&
                   !dynamic_cast<tTJSNativeClass *>(target)) {
                    auto *function = static_cast<cial::Function *>(
                        converted->requireObject());
                    if(!function->thisObj) {
                        // Forwarded calls use GPropC + CallOmit, so there is no
                        // separate call-site receiver. Preserve the host object
                        // on the extracted script method; keep explicit
                        // bindings.
                        Handle receiverValue(
                            &state.rt(),
                            state.fromHost(tTJSVariant(target, target)));
                        auto bound =
                            state.rt().create<cial::Function>(function->meta);
                        bound->thisObj = receiverValue->requireObject();
                        return Value(bound.get());
                    }
                }
                return *converted;
            }
            void setProp(cial::Atom key, const Value &value) override {
                const auto member = state.name(key);
                auto converted = state.toHost(value);
                bool owned = false;
                auto *target = memberReceiver(owned);
                const ReceiverGuard receiverGuard{ target, owned };
                tjs_error status;
                try {
                    status = object()->PropSet(TJS_MEMBERENSURE, member.c_str(),
                                               nullptr, &converted, target);
                } catch(eTJS &error) {
                    throwHostException(state, error);
                }
                if(TJS_FAILED(status)) {
                    std::string context = "HostObject::setProp ";
                    context += utf8(member);
                    context += " type=";
                    context += std::to_string(converted.Type());
                    context += " object=" +
                        std::to_string(
                                   reinterpret_cast<std::uintptr_t>(object()));
                    context += " receiver=" +
                        std::to_string(reinterpret_cast<std::uintptr_t>(
                            receiver()));
                    check(status, context.c_str());
                }
            }
            bool hasProp(cial::Atom key) const override {
                const auto member = state.name(key);
                tTJSVariant ignored;
                bool owned = false;
                auto *target = memberReceiver(owned);
                const ReceiverGuard receiverGuard{ target, owned };
                const auto result = object()->PropGet(
                    TJS_IGNOREPROP, member.c_str(), nullptr, &ignored, target);
                if(result == TJS_E_MEMBERNOTFOUND)
                    return false;
                check(result);
                return true;
            }
            bool delProp(cial::Atom key) override {
                const auto member = state.name(key);
                const auto result = object()->DeleteMember(0, member.c_str(),
                                                           nullptr, receiver());
                if(result == TJS_E_MEMBERNOTFOUND)
                    return false;
                check(result);
                return true;
            }
            bool instanceOf(cial::Atom key) override {
                const auto type = state.name(key);
                return object()->IsInstanceOf(0, nullptr, nullptr, type.c_str(),
                                              receiver()) == TJS_S_TRUE;
            }
            void call(cial::vm::VMState &vm, cial::u32 result,
                      size_t count) override {
                ArgBuffers buffers;
                auto *source = vm.curFrame()->getArgs(count);
                buffers.reserve(count);
                for(size_t i = 0; i < count; ++i)
                    buffers.pushBack(state.toHost(source[i]));
                buffers.seal();
                // A script constructor may invoke a native base by bare name
                // (`WaveSoundBuffer(owner)` in BGM.tjs) instead of
                // `super.WaveSoundBuffer()`. TJS2 runs that as FuncCall with
                // the current instance as objthis, registering the native
                // instance and its members on that object. Creating a new
                // object instead would leave the derived instance without a
                // native base and fail the derived-constructor base check.
                // Ciallang lowers new X(...) and X(...) to the same call
                // opcode, so the VM cannot tell them apart. Narrow to the one
                // case the language needs: the callee is a direct native base
                // of the constructor's own class. new Layer(win, this) must not
                // take this path — Layer is only an indirect ancestor there,
                // and joining a layer to itself throws.
                auto *nativeClass = dynamic_cast<tTJSNativeClass *>(object());
                auto *frame = vm.curFrame();
                auto *instance = frame ? frame->thisData : nullptr;
                if(nativeClass && instance && frame->funcMeta) {
                    const auto nativeName =
                        state.atom(nativeClass->getClassName().c_str());
                    const auto *owner = frame->funcMeta->ownerClass;
                    const bool directBase = owner &&
                        std::ranges::find(owner->extends, nativeName) !=
                            owner->extends.end();
                    // super.<native ancestor>(...)：TJS2 在派生实例上就地初始化
                    // 原生基类。VM 不能从 callee 区分 new，故由 IR 在 super
                    // 调用前 发射
                    // MarkSuperCall；这里只对标记调用走祖先就地初始化。
                    bool nativeAncestor = false;
                    if(vm.isSuperCtorCall()) {
                        auto walk = [&](auto &&self,
                                        const cial::ClassObject *klass,
                                        int depth) -> void {
                            if(!klass || !klass->meta || depth > 16 ||
                               nativeAncestor)
                                return;
                            for(const cial::Atom parent :
                                klass->meta->extends) {
                                if(parent == nativeName) {
                                    nativeAncestor = true;
                                    return;
                                }
                                const cial::Value base =
                                    vm.resolveGlobalBase(parent, vm.getPC());
                                if(!base.isObject() || base.isNull())
                                    continue;
                                if(auto *parentClass =
                                       dynamic_cast<cial::ClassObject *>(
                                           base.requireObject()))
                                    self(self, parentClass, depth + 1);
                            }
                        };
                        walk(walk, instance->klass(), 0);
                    }
                    if(directBase || nativeAncestor) {
                        vm.regRef(static_cast<cial::u16>(result)) =
                            state.initializeNative(closure, instance, count,
                                                   source);
                        return;
                    }
                }
                tTJSVariant returned;
                tjs_error status;
                bool ownedReceiver = false;
                auto *callReceiver = memberReceiver(ownedReceiver);
                // 裸调一个从图象层取出的原生方法（KAG 的
                // `cp = layer.stretchCopy; cp(...)`、`(global.Layer.stretchCopy
                // incontextof target)(...)` 之外的形态）没有闭包 ObjThis：
                // TJS2 用调用点当前的 this 作接收者，否则 native 方法里的
                // TJS_GET_NATIVE_INSTANCE 拿不到图层实例，直接 -1008。
                tTJSVariant fallbackReceiver;
                if(!callReceiver) {
                    auto *frame = vm.curFrame();
                    if(frame && frame->thisObj.isObject() &&
                       !frame->thisObj.isNull()) {
                        fallbackReceiver = state.toHost(frame->thisObj);
                        callReceiver = fallbackReceiver.AsObjectNoAddRef();
                    }
                }
                const ReceiverGuard receiverGuard{ callReceiver,
                                                   ownedReceiver };
                bool constructing = false;
                try {
                    constructing = object()->IsInstanceOf(
                                       0, nullptr, nullptr, TJS_W("Class"),
                                       callReceiver) == TJS_S_TRUE;
                    if(constructing) {
                        iTJSDispatch2 *instance = nullptr;
                        status =
                            object()->CreateNew(0, nullptr, nullptr, &instance,
                                                static_cast<tjs_int>(count),
                                                buffers.data(), callReceiver);
                        if(TJS_SUCCEEDED(status) && instance) {
                            returned = tTJSVariant(instance, instance);
                            instance->Release();
                        }
                    } else {
                        status =
                            object()->FuncCall(0, nullptr, nullptr, &returned,
                                               static_cast<tjs_int>(count),
                                               buffers.data(), callReceiver);
                    }
                } catch(eTJS &error) {
                    throwHostException(state, error);
                }
                if(TJS_FAILED(status)) {
                    // 失败消息带上调用形态、实参个数与被调/接收者身份：
                    // 真实游戏里只有 "HostObject::call"
                    // 无法定位是哪个原生方法失败。
                    std::string context = "HostObject::call";
                    context += constructing ? " CreateNew" : " FuncCall";
                    context += " argc=" + std::to_string(count);
                    const auto describe = [&context](const char *role,
                                                     iTJSDispatch2 *target) {
                        if(!target) {
                            context += std::string(" ") + role + "=<none>";
                            return;
                        }
                        context += std::string(" ") + role + "=" +
                            std::to_string(reinterpret_cast<std::uintptr_t>(
                                static_cast<void *>(target)));
                        static const tjs_char *kProbeClasses[] = {
                            TJS_W("Layer"),       TJS_W("Bitmap"),
                            TJS_W("Font"),        TJS_W("Window"),
                            TJS_W("Function"),    TJS_W("Class"),
                            TJS_W("LayerExDraw"), TJS_W("MotionPlayer")
                        };
                        for(const auto *probe : kProbeClasses) {
                            if(target->IsInstanceOf(0, nullptr, nullptr, probe,
                                                    target) == TJS_S_TRUE)
                                context +=
                                    std::string("/") + utf8(ttstr(probe));
                        }
                        tTJSVariant className;
                        if(TJS_SUCCEEDED(target->ClassInstanceInfo(
                               TJS_CII_GET, 0, &className)) &&
                           className.Type() == tvtString)
                            context += " class=" + utf8(ttstr(className));
                    };
                    describe("obj", object());
                    describe("self", callReceiver);
                    describe("objthis", closure.AsObjectThisNoAddRef());
                    // 脚本侧调用栈：没有它只能看到 TJS 侧被调者，无法定位是
                    // 哪一行脚本用错接收者调了原生方法。
                    {
                        int depth = 0;
                        for(auto *frame = vm.curFrame(); frame && depth < 12;
                            frame = frame->closure) {
                            context += "\n    frame";
                            context += std::to_string(depth++);
                            if(frame->funcMeta &&
                               frame->funcMeta->name != cial::ATOM_INVALID)
                                context += " " +
                                    utf8(state.name(frame->funcMeta->name));
                            else
                                context += " <top>";
                            if(frame->chunk) {
                                if(!frame->chunk->sourceName().empty())
                                    context +=
                                        " @" + frame->chunk->sourceName();
                                const auto line =
                                    frame->chunk->lineAtBc(frame->pc);
                                if(line)
                                    context += ":" +
                                        std::to_string((*line).start().line +
                                                       1);
                            }
                        }
                    }
                    check(status, context.c_str());
                }
                vm.regRef(static_cast<cial::u16>(result)) =
                    state.fromHost(returned);
            }
        };

        class ScriptNativeProperty final : public tTJSDispatch {
            std::shared_ptr<State> state;
            cial::Atom key;

        public:
            ScriptNativeProperty(std::shared_ptr<State> owner,
                                 cial::Atom name) :
                state(std::move(owner)), key(name) {}
            tjs_error PropGet(tjs_uint32, const tjs_char *name, tjs_uint32 *,
                              tTJSVariant *result,
                              iTJSDispatch2 *self) override {
                if(name)
                    return TJS_E_MEMBERNOTFOUND;
                if(state->closing || !self)
                    return TJS_E_INVALIDOBJECT;
                Handle receiver(&state->rt(),
                                state->fromHost(tTJSVariant(self, self)));
                auto *object = receiver->requireObject();
                const auto native = state->engine->context().findNativeMember(
                    object->nativeTypeKey(), key);
                Value value;
                if(native.getter) {
                    value = native.getter(*receiver);
                } else if(native.accessor.getter) {
                    auto getter = state->rt().create<cial::NativeFunction>(
                        *native.accessor.getter);
                    getter->setThisObj(*receiver);
                    value = state->engine->vm().callValue(Value(getter.get()),
                                                          0, nullptr);
                } else {
                    value = object->getProp(key);
                }
                Handle kept(&state->rt(), value);
                if(result)
                    *result = state->toHost(*kept);
                return TJS_S_OK;
            }
            tjs_error PropSet(tjs_uint32, const tjs_char *name, tjs_uint32 *,
                              const tTJSVariant *input,
                              iTJSDispatch2 *self) override {
                if(name)
                    return TJS_E_MEMBERNOTFOUND;
                if(state->closing || !self)
                    return TJS_E_INVALIDOBJECT;
                if(!input)
                    return TJS_E_INVALIDPARAM;
                Handle receiver(&state->rt(),
                                state->fromHost(tTJSVariant(self, self)));
                Handle value(&state->rt(), state->fromHost(*input));
                receiver->requireObject()->setProp(key, *value);
                return TJS_S_OK;
            }
        };

        // The host sees a normal dispatch object; a Handle keeps its script
        // value alive until the last host reference is released or the engine
        // shuts down.
        class ScriptObject final : public tTJSCustomObject {
        public:
            std::shared_ptr<State> state;
            std::optional<Handle> root;
            cial::Object *identity;
            bool installingNative = false;

            ScriptObject(std::shared_ptr<State> owner, const Value &value) :
                state(std::move(owner)),
                root(std::in_place, &state->rt(), value),
                identity(value.requireObject()) {
                // This is a host reference to a GC-owned value, not a second
                // owner of its script finalizer. Releasing a temporary proxy
                // must not finalize a value which the VM still holds.
                tTJSVariant noFinalizer(TJS_W(""));
                tTJSCustomObject::ClassInstanceInfo(TJS_CII_SET_FINALIZE, 0,
                                                    &noFinalizer);
                state->scripts.emplace(identity, this);
            }
            ~ScriptObject() override { state->scripts.erase(identity); }

            tjs_error ClassInstanceInfo(tjs_uint32 flag, tjs_uint num,
                                        tTJSVariant *result) override {
                if(flag != TJS_CII_GET)
                    return tTJSCustomObject::ClassInstanceInfo(flag, num,
                                                               result);
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                auto *instance = dynamic_cast<cial::DataObject *>(identity);
                if(!instance)
                    return tTJSCustomObject::ClassInstanceInfo(flag, num,
                                                               result);
                // Scripts.getClassNames needs the complete derived-to-base
                // chain before the native constructor runs: KAG locates and
                // invokes that constructor through these names.
                std::vector<cial::Atom> names;
                std::set<const cial::ClassMeta *> visited;
                auto &vm = state->engine->state_;
                auto collect = [&](const cial::ClassObject *klass,
                                   auto &self) -> void {
                    if(!klass || !klass->meta ||
                       !visited.insert(klass->meta).second)
                        return;
                    names.push_back(klass->meta->className);
                    for(const auto parent : klass->meta->extends) {
                        const auto base = vm.resolveGlobalBase(
                            parent, vm.curFrame() ? vm.getPC() : 0);
                        if(base.isObject() && !base.isNull())
                            self(dynamic_cast<cial::ClassObject *>(
                                     base.requireObject()),
                                 self);
                    }
                };
                collect(instance->klass(), collect);
                if(num >= names.size())
                    return TJS_E_FAIL;
                if(result)
                    *result = state->name(names[num]);
                return TJS_S_OK;
            }

            bool active() const { return root.has_value() && !state->closing; }
            const Value &value() const { return *root->operator->(); }
            std::optional<Value> findMember(const tjs_char *name) {
                const auto key = state->atom(name);
                // Match VM member reads: native members precede object slots.
                const auto native = state->engine->context().findNativeMember(
                    identity->nativeTypeKey(), key);
                if(native.getter)
                    return native.getter(value());
                if(native.accessor.getter) {
                    auto getter = state->rt().create<cial::NativeFunction>(
                        *native.accessor.getter);
                    getter->setThisObj(value());
                    return state->engine->vm().callValue(Value(getter.get()), 0,
                                                         nullptr);
                }
                if(native.method) {
                    auto method = state->rt().create<cial::NativeFunction>(
                        *native.method);
                    method->setThisObj(value());
                    return Value(method.get());
                }
                if(identity->hasProp(key))
                    return identity->getProp(key);
                if(identity->typeId() == cial::TypeId::Class) {
                    auto *klass = static_cast<cial::ClassObject *>(identity);
                    if(auto *meta = cial::findClassMethod(state->engine->state_,
                                                          klass->meta, key)) {
                        return Value(
                            state->rt().create<cial::Function>(meta).get());
                    }
                }
                return std::nullopt;
            }
            Value member(const tjs_char *name) {
                return name ? findMember(name).value_or(Value{}) : value();
            }
            tjs_error PropGet(tjs_uint32 flags, const tjs_char *name,
                              tjs_uint32 *, tTJSVariant *result,
                              iTJSDispatch2 *) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                if(!name)
                    return TJS_E_INVALIDTYPE;
                if(flags & TJS_IGNOREPROP) {
                    const auto key = state->atom(name);
                    const auto native =
                        state->engine->context().findNativeMember(
                            identity->nativeTypeKey(), key);
                    if(native.getter || native.accessor.getter) {
                        if(result) {
                            auto *property =
                                new ScriptNativeProperty(state, key);
                            *result = tTJSVariant(property);
                            property->Release();
                        }
                        return TJS_S_OK;
                    }
                }
                auto found = findMember(name);
                if(!found)
                    return TJS_E_MEMBERNOTFOUND;
                auto current = *found;
                if(!(flags & TJS_IGNOREPROP) && current.isObject() &&
                   !current.isNull() &&
                   current.requireObject()->typeId() ==
                       cial::TypeId::Property) {
                    auto *property =
                        static_cast<cial::Property *>(current.requireObject());
                    if(!property->propMeta->getFunc)
                        return TJS_E_ACCESSDENYED;
                    auto fn = state->rt().create<cial::Function>(
                        property->propMeta->getFunc);
                    fn->thisObj = property->thisObj;
                    current = state->engine->vm().callValue(Value(fn.get()), 0,
                                                            nullptr);
                }
                if(result)
                    *result = state->toHost(current);
                return TJS_S_OK;
            }
            tjs_error PropSet(tjs_uint32 flags, const tjs_char *name,
                              tjs_uint32 *, const tTJSVariant *input,
                              iTJSDispatch2 *) override {
                if(installingNative)
                    return tTJSCustomObject::PropSet(flags, name, nullptr,
                                                     input, this);
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                // TJS probes an existing object as a property setter before
                // replacing its slot. Ordinary script objects have no default
                // setter; INVALIDTYPE lets TJS continue with substitution.
                if(!name)
                    return TJS_E_INVALIDTYPE;
                if(!input)
                    return TJS_E_INVALIDPARAM;
                const auto key = state->atom(name);
                if(!(flags & TJS_MEMBERENSURE) && !identity->hasProp(key))
                    return TJS_E_MEMBERNOTFOUND;
                identity->setProp(key, state->fromHost(*input));
                if(auto *array = dynamic_cast<cial::Array *>(identity); array &&
                   array->isClassObject && !(flags & TJS_STATICMEMBER) &&
                   input->Type() == tvtObject && input->AsObjectNoAddRef() &&
                   input->AsObjectNoAddRef()->IsInstanceOf(
                       0, nullptr, nullptr, TJS_W("Function"),
                       input->AsObjectThisNoAddRef()) == TJS_S_TRUE) {
                    // Native plugins attach instance methods to the Array
                    // class. Dispatch them through its type registry for new
                    // arrays.
                    state->engine->context().registerMethod(
                        array->nativeTypeKey(), cial::String(utf8(ttstr(name))),
                        [owner = state.get(),
                         callable = *input](cial::VM *, const Value &self,
                                            size_t count, Value *args) {
                            std::vector<tTJSVariant> values;
                            std::vector<tTJSVariant *> pointers;
                            values.reserve(count);
                            pointers.reserve(count);
                            for(size_t i = 0; i < count; ++i)
                                values.push_back(owner->toHost(args[i]));
                            for(auto &arg : values)
                                pointers.push_back(&arg);
                            auto receiver = owner->toHost(self);
                            tTJSVariant returned;
                            check(callable.AsObjectClosureNoAddRef().FuncCall(
                                      0, nullptr, nullptr, &returned,
                                      static_cast<tjs_int>(count),
                                      pointers.data(),
                                      receiver.AsObjectNoAddRef()),
                                  "Array attached method");
                            return owner->fromHost(returned);
                        });
                }
                return TJS_S_OK;
            }
            tjs_error PropGetByNum(tjs_uint32 flags, tjs_int number,
                                   tTJSVariant *result,
                                   iTJSDispatch2 *self) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                if(auto *array = dynamic_cast<cial::Array *>(identity)) {
                    const auto size =
                        static_cast<tjs_int64>(array->elements.size());
                    const auto index = number < 0 ? size + number : number;
                    if(result)
                        *result = index < 0 || index >= size
                            ? tTJSVariant()
                            : state->toHost(array->elements[index]);
                    return TJS_S_OK;
                }
                return tTJSCustomObject::PropGetByNum(flags, number, result,
                                                      self);
            }
            // 原生插件用 iTJSDispatch2::IsValid 探测脚本对象的成员
            // （CSVParser::parse 先确认 doLine 存在再逐行回调）。脚本对象的
            // 成员由 Ciallang 身份对象持有，宿主侧 tTJSCustomObject 的默认实现
            // 只查自身 _props，会把所有脚本方法误判为缺失，回调被静默跳过。
            tjs_error IsValid(tjs_uint32, const tjs_char *name, tjs_uint32 *,
                              iTJSDispatch2 *) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                if(!name)
                    return TJS_S_TRUE;
                if(findMember(name))
                    return TJS_S_TRUE;
                return TJS_E_MEMBERNOTFOUND;
            }
            tjs_error IsValidByNum(tjs_uint32 flags, tjs_int number,
                                   iTJSDispatch2 *self) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                if(auto *array = dynamic_cast<cial::Array *>(identity)) {
                    const auto size =
                        static_cast<tjs_int64>(array->elements.size());
                    const auto index = number < 0 ? size + number : number;
                    return index >= 0 && index < size ? TJS_S_TRUE
                                                      : TJS_E_MEMBERNOTFOUND;
                }
                return tTJSCustomObject::IsValidByNum(flags, number, self);
            }
            tjs_error PropSetByNum(tjs_uint32 flags, tjs_int number,
                                   const tTJSVariant *input,
                                   iTJSDispatch2 *self) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                if(!input)
                    return TJS_E_INVALIDPARAM;
                if(auto *array = dynamic_cast<cial::Array *>(identity)) {
                    const auto size =
                        static_cast<tjs_int64>(array->elements.size());
                    const auto index = number < 0 ? size + number : number;
                    if(index < 0)
                        return TJS_E_INVALIDPARAM;
                    Handle value(&state->rt(), state->fromHost(*input));
                    if(index >= size)
                        array->elements.resize(static_cast<size_t>(index) + 1);
                    array->elements[index] = *value;
                    return TJS_S_OK;
                }
                return tTJSCustomObject::PropSetByNum(flags, number, input,
                                                      self);
            }
            tjs_error PropSetByVS(tjs_uint32 flags, tTJSVariantString *name,
                                  const tTJSVariant *input,
                                  iTJSDispatch2 *self) override {
                return PropSet(flags, name->operator const tjs_char *(),
                               nullptr, input, self);
            }
            tjs_error FuncCall(tjs_uint32, const tjs_char *name, tjs_uint32 *,
                               tTJSVariant *result, tjs_int count,
                               tTJSVariant **args,
                               iTJSDispatch2 *self) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                auto found =
                    name ? findMember(name) : std::optional<Value>(value());
                if(!found)
                    return TJS_E_MEMBERNOTFOUND;
                Handle callable(&state->rt(), *found);
                // Inherited native methods retain their original TJS closure.
                // VM::callValue accepts script/native SDK functions, whereas a
                // HostObject is a dispatch adapter with its own call protocol.
                if(callable->isObject() && !callable->isNull()) {
                    if(auto *host = dynamic_cast<HostObject *>(
                           callable->requireObject())) {
                        try {
                            return host->closure.AsObjectClosureNoAddRef()
                                .FuncCall(0, nullptr, nullptr, result, count,
                                          args, self ? self : host->receiver());
                        } catch(eTJS &error) {
                            throwHostException(*state, error);
                        }
                    }
                }
                std::vector<Handle> roots;
                std::vector<Value> values;
                for(tjs_int i = 0; i < count; ++i) {
                    roots.emplace_back(&state->rt(), state->fromHost(*args[i]));
                    values.push_back(*roots.back());
                }
                const auto receiver =
                    self ? state->fromHost(tTJSVariant(self, self)) : value();
                // A direct dispatch call can supply an instance for a method
                // obtained from its class (the TJS native-method contract).
                // Ordinary exported closures pass this proxy as self and keep
                // the receiver captured by the VM member read.
                if(self && self != this && callable->isObject() &&
                   !callable->isNull()) {
                    auto *object = callable->requireObject();
                    if(object->typeId() == cial::TypeId::NativeFunction) {
                        auto method = state->rt().create<cial::NativeFunction>(
                            *static_cast<cial::NativeFunction *>(object));
                        method->setThisObj(receiver);
                        callable = Handle(&state->rt(), Value(method.get()));
                    } else if(object->typeId() == cial::TypeId::Function) {
                        // Explicit receiver wins over the caller's this for
                        // script methods too. Clone instead of assigning
                        // thisObj: the stored Function is shared by every
                        // holder of that member, so mutating it would bind
                        // every other instances.
                        auto method = state->rt().create<cial::Function>(
                            static_cast<cial::Function *>(object)->meta);
                        method->thisObj = receiver.requireObject();
                        callable = Handle(&state->rt(), Value(method.get()));
                    }
                }
                // 宿主发起的脚本调用（定时器、事件回调）没有外层
                // Runtime::Execute：脚本异常必须以 eTJSScriptException 的形式
                // 交还宿主，否则 ScriptExceptionCarrier 会穿过引擎的
                // TVP_CATCH_AND_SHOW_SCRIPT_EXCEPTION，既不进
                // System.exceptionHandler 也不写日志，游戏表现为静默停住。
                Handle returned(&state->rt(), Value{});
                try {
                    returned = Handle(
                        &state->rt(),
                        state->engine->vm().callValue(*callable, values.size(),
                                                      values.data(), receiver));
                } catch(const cial::vm::ScriptExceptionCarrier &error) {
                    const auto *frame = state->engine->state_.curFrame();
                    state->raise(error.value,
                                 frame && frame->chunk
                                     ? utf16(frame->chunk->sourceName())
                                     : ttstr(),
                                 std::string{});
                } catch(eTJS &error) {
                    throwHostException(*state, error);
                }
                if(result)
                    *result = state->toHost(*returned);
                return TJS_S_OK;
            }
            tjs_error DeleteMember(tjs_uint32, const tjs_char *name,
                                   tjs_uint32 *, iTJSDispatch2 *) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                if(!name)
                    return TJS_E_INVALIDPARAM;
                return identity->delProp(state->atom(name))
                    ? TJS_S_OK
                    : TJS_E_MEMBERNOTFOUND;
            }
            tjs_error IsInstanceOf(tjs_uint32, const tjs_char *memberName,
                                   tjs_uint32 *, const tjs_char *className,
                                   iTJSDispatch2 *) override {
                if(!active())
                    return TJS_E_INVALIDOBJECT;
                const auto object = member(memberName);
                return object.isObject() && !object.isNull() &&
                        object.requireObject()->instanceOf(
                            state->atom(className))
                    ? TJS_S_TRUE
                    : TJS_S_FALSE;
            }
        };

        class NativeFacet final : public cial::Object {
            State &state;
            ScriptObject *proxy;

        public:
            NativeFacet(State &owner, ScriptObject *object) :
                state(owner), proxy(object) {
                proxy->AddRef();
            }
            ~NativeFacet() noexcept override { proxy->Release(); }
            Value getProp(cial::Atom key) override {
                const auto name = state.name(key);
                tTJSVariant result;
                const auto status = proxy->tTJSCustomObject::PropGet(
                    0, name.c_str(), nullptr, &result, proxy);
                // 类对象上定义的成员（KAG 的 `Layer.fillOperateRect =
                // function...`） 从实例读取时，TJS2 会把闭包的 ObjThis
                // 绑到该实例；基类的 PropGet 只在 objthis
                // 已给定时才绑定，这里补上，否则调用时 没有接收者，原生方法里的
                // TJS_GET_NATIVE_INSTANCE 直接 -1008。
                if(result.Type() == tvtObject && !result.AsObjectThisNoAddRef())
                    result.ChangeClosureObjThis(proxy);
                if(TJS_FAILED(status)) {
                    std::string context = "NativeFacet::getProp ";
                    context += utf8(name);
                    context += " proxy=" +
                        std::to_string(reinterpret_cast<std::uintptr_t>(proxy));
                    check(status, context.c_str());
                }
                return state.fromHost(result);
            }
            void setProp(cial::Atom key, const Value &value) override {
                const auto name = state.name(key);
                auto input = state.toHost(value);
                const auto status = proxy->tTJSCustomObject::PropSet(
                    0, name.c_str(), nullptr, &input, proxy);
                if(TJS_FAILED(status)) {
                    std::string context = "NativeFacet::setProp ";
                    context += utf8(name);
                    context += " proxy=" +
                        std::to_string(reinterpret_cast<std::uintptr_t>(proxy));
                    check(status, context.c_str());
                }
            }
            bool hasProp(cial::Atom key) const override {
                const auto name = state.name(key);
                tTJSVariant ignored;
                const auto status = proxy->tTJSCustomObject::PropGet(
                    TJS_IGNOREPROP, name.c_str(), nullptr, &ignored, proxy);
                if(status == TJS_E_MEMBERNOTFOUND)
                    return false;
                if(TJS_FAILED(status)) {
                    std::string context = "NativeFacet::hasProp ";
                    context += utf8(name);
                    context += " proxy=" +
                        std::to_string(reinterpret_cast<std::uintptr_t>(proxy));
                    check(status, context.c_str());
                }
                return true;
            }
            bool delProp(cial::Atom key) override {
                const auto name = state.name(key);
                const auto status = proxy->tTJSCustomObject::DeleteMember(
                    0, name.c_str(), nullptr, proxy);
                if(status == TJS_E_MEMBERNOTFOUND)
                    return false;
                if(TJS_FAILED(status)) {
                    std::string context = "NativeFacet::delProp ";
                    context += utf8(name);
                    context += " proxy=" +
                        std::to_string(reinterpret_cast<std::uintptr_t>(proxy));
                    check(status, context.c_str());
                }
                return true;
            }
            bool instanceOf(cial::Atom key) override {
                const auto name = state.name(key);
                return proxy->tTJSCustomObject::IsInstanceOf(
                           0, nullptr, nullptr, name.c_str(), proxy) ==
                    TJS_S_TRUE;
            }
            void call(cial::vm::VMState &, cial::u32, size_t) override {
                throw std::runtime_error(
                    "A native instance member facet is not callable");
            }
            // 脚本类继承 native 类时（KAG 的 EnvGraphicLayer/KAGLayer 等），
            // 原生实例挂在 proxy 上而不是 DataObject 上。DataObject::invalidate
            // 在脚本 finalize 后调用这里，转发到宿主 Invalidate 才能让 native
            // Layer 从父层摘除；isvalid 也以宿主对象状态为准。
            bool invalidate() override {
                try {
                    return proxy->Invalidate(0, nullptr, nullptr, proxy) ==
                        TJS_S_TRUE;
                } catch(...) {
                    return false;
                }
            }
            [[nodiscard]] bool isValid() const noexcept override {
                try {
                    return TJSIsObjectValid(
                        proxy->IsValid(0, nullptr, nullptr, proxy));
                } catch(...) {
                    return true;
                }
            }
        };

        Value State::initializeNative(const tTJSVariant &klass,
                                      cial::DataObject *instance, size_t count,
                                      const Value *args) {
            auto *nativeClass =
                dynamic_cast<tTJSNativeClass *>(klass.AsObjectNoAddRef());
            if(!nativeClass)
                throw std::runtime_error("Invalid native superclass");
            auto reference = toHost(Value(instance));
            auto *proxy =
                dynamic_cast<ScriptObject *>(reference.AsObjectNoAddRef());
            if(!proxy)
                throw std::runtime_error("Invalid native instance dispatch");
            struct Installing {
                ScriptObject &proxy;
                explicit Installing(ScriptObject &p) : proxy(p) {
                    proxy.installingNative = true;
                }
                ~Installing() { proxy.installingNative = false; }
            } installing(*proxy);
            check(nativeClass->FuncCall(0, nullptr, nullptr, nullptr, 0,
                                        nullptr, proxy));
            auto facet = rt().create<NativeFacet>(*this, proxy);
            instance->setNativeBase(facet.get());
            auto base = fromHost(klass);
            instance->setSuperClass(
                atom(nativeClass->getClassName().c_str()),
                dynamic_cast<cial::ClassObject *>(base.requireObject()));
            std::vector<tTJSVariant> values;
            std::vector<tTJSVariant *> pointers;
            values.reserve(count);
            for(size_t i = 0; i < count; ++i)
                values.push_back(toHost(args[i]));
            for(auto &arg : values)
                pointers.push_back(&arg);
            check(nativeClass->FuncCall(
                0, nativeClass->getClassName().c_str(), nullptr, nullptr,
                static_cast<tjs_int>(count), pointers.data(), proxy));
            return Value(instance);
        }

        Value State::fromHost(const tTJSVariant &value) {
            switch(value.Type()) {
                case tvtVoid:
                    return {};
                case tvtInteger:
                    return Value(cial::Integer(value.AsInteger()));
                case tvtReal:
                    return Value(cial::Real(value.AsReal()));
                case tvtString:
                    return Value(cial::String(utf8(ttstr(value))));
                case tvtOctet: {
                    const auto *octet = value.AsOctetNoAddRef();
                    return Value(
                        cial::Octet(octet->GetData(), octet->GetLength()));
                }
                case tvtObject: {
                    auto *object = value.AsObjectNoAddRef();
                    if(!object)
                        return Value(static_cast<cial::Object *>(nullptr));
                    if(auto *script = dynamic_cast<ScriptObject *>(object)) {
                        if(script->state.get() != this || !script->active())
                            throw std::runtime_error(
                                "Script object belongs to an inactive runtime");
                        // A host-held closure may carry an ObjThis that differs
                        // from the object itself (`this.handler =
                        // with_target`). Handing back the bare script function
                        // would drop that receiver, so bind a copy: mutating
                        // the shared Function::thisObj would leak the receiver
                        // into every other instance holding the same closure.
                        const auto source = script->value();
                        auto *boundTo = value.AsObjectThisNoAddRef();
                        if(boundTo && boundTo != object && source.isObject() &&
                           !source.isNull() &&
                           source.requireObject()->typeId() ==
                               cial::TypeId::Function) {
                            Handle receiverRoot(
                                &rt(), fromHost(tTJSVariant(boundTo, boundTo)));
                            auto *original = static_cast<cial::Function *>(
                                source.requireObject());
                            auto bound =
                                rt().create<cial::Function>(original->meta);
                            bound->thisObj = receiverRoot->requireObject();
                            return Value(bound.get());
                        }
                        return source;
                    }
                    const auto key =
                        std::make_pair(object, value.AsObjectThisNoAddRef());
                    if(auto it = hosts.find(key); it != hosts.end())
                        return Value(it->second);
                    std::optional<cial::RootGuard<cial::ClassMeta>> metadata;
                    if(auto *klass = dynamic_cast<tTJSNativeClass *>(object))
                        metadata.emplace(rt().create<cial::ClassMeta>(
                            atom(klass->getClassName().c_str()), 0));
                    auto wrapped = rt().create<HostObject>(
                        *this, value, metadata ? metadata->get() : nullptr);
                    hosts.emplace(key, wrapped.get());
                    return Value(wrapped.get());
                }
            }
            throw std::runtime_error("Unsupported host value");
        }

        Value State::hostException(const ttstr &message) {
            iTJSDispatch2 *global =
                owner ? owner->GetGlobalNoAddRef() : nullptr;
            tTJSVariant klass;
            if(global &&
               TJS_SUCCEEDED(global->PropGet(0, TJS_W("Exception"), nullptr,
                                             &klass, global))) {
                if(auto *klassObject = klass.AsObjectNoAddRef()) {
                    tTJSVariant text(message);
                    tTJSVariant *args[] = { &text };
                    iTJSDispatch2 *instance = nullptr;
                    if(TJS_SUCCEEDED(klassObject->CreateNew(
                           0, nullptr, nullptr, &instance, 1, args,
                           klass.AsObjectThisNoAddRef())) &&
                       instance) {
                        tTJSVariant variant(instance, instance);
                        instance->Release();
                        // 宿主异常不带脚本位置；把 VM 记录的调用链与出错行挂到
                        // trace 上，KAG 的报错信息（dm +
                        // e.trace）才能定位到行。
                        const auto fault = engine->state_.fault();
                        std::string traceText;
                        for(const auto &frame : fault.frames) {
                            traceText += "\n  ";
                            traceText += frame.function.empty()
                                ? "<anonymous>"
                                : frame.function;
                            if(!frame.source.empty()) {
                                traceText += " @ " + frame.source;
                                if(frame.hasLocation && frame.line > 0)
                                    traceText +=
                                        ":" + std::to_string(frame.line);
                            }
                        }
                        if(fault.truncated)
                            traceText += "\n  ... (truncated)";
                        if(const auto lineText = faultSourceText(fault);
                           !lineText.empty())
                            traceText += "\n  source: " + lineText;
                        if(!traceText.empty()) {
                            tTJSVariant traceValue(utf16(traceText));
                            instance->PropSet(TJS_MEMBERENSURE, TJS_W("trace"),
                                              nullptr, &traceValue, instance);
                        }
                        return fromHost(variant);
                    }
                }
            }
            // 没有 Exception 类时退化成字符串：仍可 catch，只是没有 message。
            return Value(cial::String(utf8(message)));
        }

        tTJSVariant State::toHost(const Value &value) {
            if(value.isVoid())
                return {};
            if(value.isInteger())
                return tTJSVariant(
                    static_cast<tjs_int64>(value.asInteger().unwrap()));
            if(value.isReal())
                return tTJSVariant(
                    static_cast<tjs_real>(value.asReal().unwrap().value()));
            if(value.isString())
                return tTJSVariant(
                    utf16(value.asString().unwrap()->toStdStr()));
            if(value.isOctet()) {
                const auto *octet = value.asOctet().unwrap();
                return tTJSVariant(octet->getData(), octet->getSize());
            }
            if(value.isNull())
                return tTJSVariant(static_cast<iTJSDispatch2 *>(nullptr));
            auto *object = value.requireObject();
            if(auto *host = dynamic_cast<HostObject *>(object))
                return host->closure;
            if(auto it = scripts.find(object); it != scripts.end())
                return tTJSVariant(it->second, it->second);
            auto *proxy = new ScriptObject(shared_from_this(), value);
            tTJSVariant returned(proxy, proxy);
            proxy->Release();
            return returned;
        }

        struct ReleaseBlock {
            void operator()(tTJSScriptBlock *block) const { block->Release(); }
        };

        [[noreturn]] void State::raise(const Value &value,
                                       const ttstr &fallbackName,
                                       const std::string &fallbackSource) {
            const auto fault = engine->state_.fault();
            auto source = fallbackSource;
            auto name = fallbackName.IsEmpty() ? ttstr(TJS_W("<script>"))
                                               : fallbackName;
            if(fault.valid && !fault.source.empty())
                name = utf16(fault.source);
            if(fault.snapshot) {
                const auto &bytes = fault.snapshot->buffer();
                source.assign(reinterpret_cast<const char *>(bytes.data()),
                              bytes.size());
            } else if(fault.valid && source.empty()) {
                source.assign(static_cast<size_t>(fault.line), '\n');
            }
            std::unique_ptr<tTJSScriptBlock, ReleaseBlock> block(
                tTJSScriptBlock::CreateDiagnostic(owner, utf16(source), name));
            const auto line =
                fault.valid ? static_cast<tjs_int>(fault.line) : 0;
            const auto position = block->LineToSrcPos(line);
            auto thrown = toHost(value);
            ttstr message(TJS_W("Ciallang script exception"));
            if(thrown.Type() != tvtObject) {
                message = ttstr(thrown);
            } else if(auto *object = thrown.AsObjectNoAddRef()) {
                tTJSVariant detail;
                if(TJS_SUCCEEDED(
                       object->PropGet(0, TJS_W("message"), nullptr, &detail,
                                       thrown.AsObjectThisNoAddRef())))
                    message = ttstr(detail);
            }
            // 异常对象自身的文本常常只说明「不可调用」，脚本位置也可能退化到
            // 顶层。把 VM 保存的调用链快照附在消息后，宿主的 ShowException 与
            // 日志才能指出真正出错的脚本帧。
            std::string stackText;
            if(!fault.frames.empty()) {
                for(const auto &frame : fault.frames) {
                    stackText += "\n  ";
                    stackText +=
                        frame.function.empty() ? "<anonymous>" : frame.function;
                    if(!frame.source.empty()) {
                        stackText += " @ " + frame.source;
                        if(frame.hasLocation && frame.line > 0)
                            stackText += ":" + std::to_string(frame.line);
                    }
                }
                if(fault.truncated)
                    stackText += "\n  ... (truncated)";
                message = utf16(utf8(message) + "\n[stack]" + stackText);
            }
            if(const auto lineText = faultSourceText(fault); !lineText.empty())
                message = utf16(utf8(message) + "\n  source: " + lineText);
            // 统一挂 TJS2 Exception 的 message/trace/cause/file/line：
            // trace/file/line 只在脚本未显式赋值时补齐，绝不覆盖脚本自己的值。
            if(thrown.Type() == tvtObject) {
                if(auto *object = thrown.AsObjectNoAddRef()) {
                    auto *self = thrown.AsObjectThisNoAddRef();
                    auto setIfEmpty = [&](const tjs_char *name,
                                          const tTJSVariant &value) {
                        tTJSVariant existing;
                        if(TJS_SUCCEEDED(object->PropGet(0, name, nullptr,
                                                         &existing, self)) &&
                           existing.Type() != tvtVoid)
                            return;
                        object->PropSet(TJS_MEMBERENSURE, name, nullptr,
                                        const_cast<tTJSVariant *>(&value),
                                        self);
                    };
                    tTJSVariant traceValue(utf16(stackText));
                    setIfEmpty(TJS_W("trace"), traceValue);
                    if(!fault.source.empty()) {
                        tTJSVariant fileValue(utf16(fault.source));
                        setIfEmpty(TJS_W("file"), fileValue);
                    }
                    if(fault.valid && fault.line > 0) {
                        tTJSVariant lineValue(
                            static_cast<tjs_int>(fault.line + 1));
                        setIfEmpty(TJS_W("line"), lineValue);
                    }
                }
            }
            throw eTJSScriptException(message, block.get(), position, thrown);
        }

        void State::shutdown() {
            if(closing)
                return;
            closing = true;
            std::vector<ScriptObject *> snapshot;
            for(auto [object, proxy] : scripts) {
                proxy->AddRef();
                snapshot.push_back(proxy);
            }
            for(auto *proxy : snapshot) {
                proxy->Clear();
                proxy->root.reset();
            }
            engine.reset();
            for(auto *proxy : snapshot)
                proxy->Release();
        }

        // Use the same streams, encoding modes and virtual paths as TJS2's
        // Array.load/save (tjsArray.cpp), including XP3 and file:// storages.
        // `(orig incontextof lay)(...)` on a bridged native method: the VM
        // cannot clone a HostObject itself, so it asks this hook. Returning a
        // fresh HostObject whose TJS closure carries the new ObjThis keeps the
        // original method object (and every other holder of it) untouched.
        void installHostObjectHooks(State &state) {
            state.engine->runtime().hostEnumMembersHook =
                [&state](cial::Object *source,
                         const cial::Runtime::MemberVisitor &visit) {
                    auto *host = dynamic_cast<HostObject *>(source);
                    if(!host)
                        return false;
                    class Callback final : public tTJSDispatch {
                        State &state;
                        const cial::Runtime::MemberVisitor &visit;

                    public:
                        Callback(State &owner,
                                 const cial::Runtime::MemberVisitor &visitor) :
                            state(owner), visit(visitor) {}
                        tjs_error FuncCall(tjs_uint32, const tjs_char *,
                                           tjs_uint32 *, tTJSVariant *result,
                                           tjs_int count, tTJSVariant **args,
                                           iTJSDispatch2 *) override {
                            if(count != 3)
                                return TJS_E_BADPARAMCOUNT;
                            if(!(tjs_int(*args[1]) & TJS_HIDDENMEMBER)) {
                                Handle value(&state.rt(),
                                             state.fromHost(*args[2]));
                                visit(state.atom(ttstr(*args[0]).c_str()),
                                      *value);
                            }
                            if(result)
                                *result = tjs_int(1);
                            return TJS_S_OK;
                        }
                    } callback(state, visit);
                    tTJSVariantClosure closure(&callback, nullptr);
                    check(host->object()->EnumMembers(TJS_IGNOREPROP, &closure,
                                                      host->receiver()),
                          "HostObject::EnumMembers");
                    return true;
                };
            state.engine->runtime().hostArrayAssignHook =
                [&state](cial::Object *source, cial::Array *destination) {
                    auto *host = dynamic_cast<HostObject *>(source);
                    if(!host)
                        return false;
                    iTJSNativeInstance *native = nullptr;
                    const auto status = host->object()->NativeInstanceSupport(
                        TJS_NIS_GETINSTANCE, TJSGetArrayClassID(), &native);
                    if(TJS_FAILED(status) || !native)
                        return false;
                    const auto *array = static_cast<tTJSArrayNI *>(native);
                    destination->elements.reserve(array->Items.size());
                    for(const auto &item : array->Items)
                        destination->elements.push_back(state.fromHost(item));
                    return true;
                };
            state.engine->runtime().hostRebindHook =
                [](cial::Object *callable,
                   cial::Object *newThis) -> cial::Object * {
                auto *host = dynamic_cast<HostObject *>(callable);
                if(!host || !newThis)
                    return nullptr;
                // The VM supplies a Ciallang object, not a TJS dispatch
                // proxy. Export it before binding the host closure.
                auto receiver = host->state.toHost(Value(newThis));
                auto closure = host->closure;
                closure.ChangeClosureObjThis(receiver.AsObjectNoAddRef());
                return host->state.rt()
                    .create<HostObject>(host->state, closure, nullptr,
                                        /*cacheEntry=*/false)
                    .get();
            };
        }

        void installArrayTextStorage(State &state) {
            state.engine->context()
                .nativeType<cial::Array>()
                .method(
                    cial::String("load"),
                    [&state](cial::VM *, const Value &self, size_t count,
                             Value *args) {
                        if(count < 1)
                            throw std::runtime_error(
                                "Array.load expects a filename");
                        auto *array =
                            dynamic_cast<cial::Array *>(self.requireObject());
                        if(!array)
                            throw std::runtime_error(
                                "Array.load expects an array");
                        const ttstr name(state.toHost(args[0]));
                        const ttstr mode = count > 1 && !args[1].isVoid()
                            ? ttstr(state.toHost(args[1]))
                            : ttstr();
                        auto *stream = TJSCreateTextStreamForRead(name, mode);
                        try {
                            array->elements.clear();
                            ttstr content;
                            stream->Read(content, 0);
                            const auto *start = content.c_str();
                            const auto *cursor = start;
                            while(*cursor) {
                                if(*cursor == TJS_W('\r') ||
                                   *cursor == TJS_W('\n')) {
                                    array->elements.emplace_back(cial::String(
                                        utf8(ttstr(start,
                                                   static_cast<tjs_int>(
                                                       cursor - start)))));
                                    const auto first = *cursor++;
                                    if(first == TJS_W('\r') &&
                                       *cursor == TJS_W('\n'))
                                        ++cursor;
                                    start = cursor;
                                } else
                                    ++cursor;
                            }
                            if(cursor != start)
                                array->elements.emplace_back(cial::String(
                                    utf8(ttstr(start,
                                               static_cast<tjs_int>(cursor -
                                                                    start)))));
                        } catch(...) {
                            stream->Destruct();
                            throw;
                        }
                        stream->Destruct();
                        return self;
                    })
                .method(
                    cial::String("save"),
                    [&state](cial::VM *, const Value &self, size_t count,
                             Value *args) {
                        if(count < 1)
                            throw std::runtime_error(
                                "Array.save expects a filename");
                        auto *array =
                            dynamic_cast<cial::Array *>(self.requireObject());
                        if(!array)
                            throw std::runtime_error(
                                "Array.save expects an array");
                        const ttstr name(state.toHost(args[0]));
                        const ttstr mode = count > 1 && !args[1].isVoid()
                            ? ttstr(state.toHost(args[1]))
                            : ttstr();
                        auto *stream = TJSCreateTextStreamForWrite(name, mode);
                        try {
#ifdef TJS_TEXT_OUT_CRLF
                            const ttstr newline(TJS_W("\r\n"));
#else
                            const ttstr newline(TJS_W("\n"));
#endif
                            for(const auto &item : array->elements) {
                                if(item.isString() || item.isInteger() ||
                                   item.isReal())
                                    stream->Write(ttstr(state.toHost(item)));
                                stream->Write(newline);
                            }
                        } catch(...) {
                            stream->Destruct();
                            throw;
                        }
                        stream->Destruct();
                        return self;
                    });
        }

        class Runtime final : public CiallangRuntime {
            std::shared_ptr<State> state = std::make_shared<State>();
            ScriptObject *global;

        public:
            Runtime(tTJS *owner, iTJSDispatch2 *nativeGlobal) {
                state->owner = owner;
                installArrayTextStorage(*state);
                installHostObjectHooks(*state);
                global = new ScriptObject(
                    state, Value(state->engine->context().global()));
                class Import final : public tTJSDispatch {
                public:
                    State &state;
                    explicit Import(State &owner) : state(owner) {}
                    tjs_error FuncCall(tjs_uint32, const tjs_char *,
                                       tjs_uint32 *, tTJSVariant *result,
                                       tjs_int count, tTJSVariant **args,
                                       iTJSDispatch2 *) override {
                        if(count != 3)
                            return TJS_E_BADPARAMCOUNT;
                        const auto name = utf8(ttstr(*args[0]));
                        if(name != "Array" && name != "Dictionary" &&
                           name != "Math" && name != "Date" && name != "RegExp")
                            state.engine->context().registerGlobal(
                                cial::String(name), state.fromHost(*args[2]));
                        if(result)
                            *result = tjs_int(1);
                        return TJS_S_OK;
                    }
                } importer(*state);
                tTJSVariantClosure callback(&importer, nullptr);
                check(nativeGlobal->EnumMembers(TJS_IGNOREPROP, &callback,
                                                nativeGlobal));
            }
            ~Runtime() override {
                Shutdown();
                global->Release();
            }
            tTJSCustomObject *Global() override {
                global->AddRef();
                return global;
            }
            void Shutdown() override {
                // CIAL_GC_DUMP：关停前按脚本类名统计仍存活的实例（定位长跑里
                // 哪些对象在滞留），与 CIAL_GC_STATS 的分配期统计互补。
                if(const char *path = std::getenv("CIAL_GC_DUMP");
                   path != nullptr && *path != '\0') {
                    if(FILE *file = std::fopen(path, "a")) {
                        state->engine->context().rt().debugDumpLiveClasses(
                            file);
                        std::fclose(file);
                    }
                }
                state->shutdown();
            }
            void SetPPValue(const tjs_char *name, tjs_int32 value) override {
                state->engine->context().pp().setVar(
                    cial::String(utf8(ttstr(name))), value);
            }
            void Collect() override {
                state->rt().markSweep.collect(
                    [&] { state->rt().collectAllMark(); });
            }
            void Execute(const ttstr &source, tTJSVariant *result,
                         iTJSDispatch2 *context, const ttstr &name,
                         tjs_int offset, bool expression) override {
                try {
                    if(offset < 0)
                        throw std::runtime_error("Negative script line offset");
                    cial::Common::Result diagnostics;
                    auto code = std::string(static_cast<size_t>(offset), '\n') +
                        utf8(source);
                    const auto receiver = context
                        ? state->fromHost(tTJSVariant(context, context))
                        : Value{};
                    auto returned = state->engine->execute(
                        code, diagnostics,
                        name.IsEmpty() ? "<script>" : utf8(name), expression,
                        receiver);
                    if(diagnostics.isFailed()) {
                        std::string message;
                        for(const auto &entry : diagnostics.messages()) {
                            if(!entry.source().empty())
                                message += entry.source();
                            if(entry.hasLocation()) {
                                message +=
                                    ":" +
                                    std::to_string(
                                        entry.location().start().line + 1) +
                                    ":" +
                                    std::to_string(
                                        entry.location().start().column + 1);
                            }
                            message += ": " + entry.message() + "\n";
                        }
                        throw std::runtime_error(message);
                    }
                    if(result)
                        *result = state->toHost(*returned);
                } catch(const cial::vm::ScriptExceptionCarrier &error) {
#ifdef CIAL_RET_DIAGNOSTICS
                    // Temporary diagnostics: KAG's exception handler can mask
                    // the original failure with a second dispatch exception.
                    const auto failures = cial::RetDebug::dumpFailures();
                    if(!failures.empty())
                        std::fprintf(stderr, "[CIAL_RET_DIAGNOSTICS] %s\n%s",
                                     utf8(name).c_str(), failures.c_str());
#endif
                    state->raise(
                        error.value, name,
                        std::string(static_cast<size_t>(offset), '\n') +
                            utf8(source));
                } catch(const std::exception &error) {
#ifdef CIAL_RET_DIAGNOSTICS
                    const auto failures = cial::RetDebug::dumpFailures();
                    std::fprintf(stderr, "[CIAL_RET_DIAGNOSTICS] %s: %s\n%s",
                                 utf8(name).c_str(), error.what(),
                                 failures.c_str());
#endif
                    // 运行时异常（属性缺失、不可索引等）本身不带位置；VM 已在
                    // 抛出前记录 fault，这里补文件名与行号，否则宿主只显示一句
                    // 纯文本，无法定位脚本。嵌套闭包场景下顶层位置常是无效的
                    // `@line(1)`，因此同时输出 fault 保存的调用链快照。
                    std::string message = "Ciallang: " + utf8(name);
                    const auto fault = state->engine->state_.fault();
                    if(fault.valid && fault.line > 0) {
                        message += ":" + std::to_string(fault.line);
                        if(!fault.source.empty()) {
                            message += " (" + fault.source + ")";
                        }
                    }
                    message += ": ";
                    message += error.what();
                    if(!fault.frames.empty()) {
                        message += "\n[stack]";
                        for(const auto &frame : fault.frames) {
                            message += "\n  ";
                            message += frame.function.empty() ? "<anonymous>"
                                                              : frame.function;
                            if(!frame.source.empty()) {
                                message += " @ " + frame.source;
                                if(frame.hasLocation && frame.line > 0)
                                    message += ":" + std::to_string(frame.line);
                            }
                        }
                        if(fault.truncated)
                            message += "\n  ... (truncated)";
                    }
                    if(const auto lineText = faultSourceText(fault);
                       !lineText.empty())
                        message += "\n  source: " + lineText;
                    TJS_eTJSError(utf16(message));
                }
            }
        };
    } // namespace

    namespace {
        std::map<tTJS *, std::unique_ptr<CiallangRuntime>> runtimes;
    }
    CiallangRuntime *AttachCiallangRuntime(tTJS *engine,
                                           iTJSDispatch2 *global) {
        auto runtime = std::make_unique<Runtime>(engine, global);
        auto *result = runtime.get();
        runtimes.emplace(engine, std::move(runtime));
        return result;
    }
    CiallangRuntime *FindCiallangRuntime(tTJS *engine) {
        const auto it = runtimes.find(engine);
        return it == runtimes.end() ? nullptr : it->second.get();
    }
    void ReleaseCiallangRuntime(tTJS *engine) { runtimes.erase(engine); }
} // namespace TJS
