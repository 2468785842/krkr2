#include "ActivityDialogs.h"
#include "AndroidActivity.h"

#include <android/log.h>

namespace krkr::android {
    namespace {
        using launch::DialogTransfer;

        // Use the same UTF-8 bytes as stdio. NewStringUTF uses Modified UTF-8
        // and would break supplementary characters in filenames and captions.
        DialogTransfer Post(std::string_view frame) {
            try {
                ActivityCall call;
                if(!call)
                    return DialogTransfer::Closed;
                auto *env = call.Environment();
                auto method = call.Method("postDialogFrame", "([B)I");
                const auto length = static_cast<jsize>(frame.size());
                auto data = env->NewByteArray(length);
                call.Check();
                if(!data)
                    return DialogTransfer::Closed;
                env->SetByteArrayRegion(
                    data, 0, length,
                    reinterpret_cast<const jbyte *>(frame.data()));
                call.Check();
                const auto status =
                    env->CallIntMethod(call.Activity(), method, data);
                call.Check();
                if(status == 1)
                    return DialogTransfer::Accepted;
                if(status == 0)
                    return DialogTransfer::Busy;
            } catch(const std::exception &error) {
                __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
            }
            return DialogTransfer::Closed;
        }

        DialogTransfer Poll(std::string &frame) {
            try {
                ActivityCall call;
                if(!call)
                    return DialogTransfer::Closed;
                auto *env = call.Environment();
                auto method = call.Method("pollDialogCommand", "()[B");
                auto data = static_cast<jbyteArray>(
                    env->CallObjectMethod(call.Activity(), method));
                call.Check();
                if(!data)
                    return DialogTransfer::Busy;
                const auto length = env->GetArrayLength(data);
                if(length <= 0 || length > 64 * 1024)
                    return DialogTransfer::Closed;
                frame.resize(length);
                env->GetByteArrayRegion(
                    data, 0, length, reinterpret_cast<jbyte *>(frame.data()));
                call.Check();
                return DialogTransfer::Accepted;
            } catch(const std::exception &error) {
                __android_log_write(ANDROID_LOG_ERROR, "KrKr2", error.what());
                return DialogTransfer::Closed;
            }
        }
    } // namespace

    launch::DialogEndpoint ActivityDialogs() { return { Post, Poll }; }
} // namespace krkr::android
