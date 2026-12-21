#include "../../common/ResourceDiagnostics.h"
#include "tjsCommHead.h"

#include "BitmapIntf.h"
#include "RenderManager.h"
#include <utility>
#include "GraphicsLoadThread.h"
#include "ThreadIntf.h"
#include "EventIntf.h"
#include "StorageIntf.h"
#include "../../archive/xp3/XP3Archive.h"
#include "LayerBitmapIntf.h"
#include "MsgIntf.h"
#include "UtilStreams.h"
#include "BitmapBitsAlloc.h"
#include "LayerIntf.h"
#include "Determinism.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

tTVPTmpBitmapImage::tTVPTmpBitmapImage() :
    preload(krkr::resource_stats::pendingBytes) {}
tTVPTmpBitmapImage::~tTVPTmpBitmapImage() {
    if(bmp)
        bmp->Release();
    delete MetaInfo;
}
tTVPImageLoadCommand::tTVPImageLoadCommand(iTJSDispatch2 *owner,
                                           tTJSNI_Bitmap *bmp,
                                           const ttstr &path) :
    owner_(owner), bmp_(bmp), path_(path) {
    if(owner_)
        owner_->AddRef();
}
tTVPImageLoadCommand::~tTVPImageLoadCommand() {
    if(owner_)
        owner_->Release();
}

namespace {
    struct PreloadSkipped {};
} // namespace
static int TVPLoadGraphicAsync_SizeCallback(void *callbackdata, tjs_uint w,
                                            tjs_uint h,
                                            tTVPGraphicPixelFormat fmt) {
    auto *img = (tTVPTmpBitmapImage *)callbackdata;
    if(img->cancelled)
        throw PreloadSkipped{};
    if(img->preload.batch &&
       (!img->bmp || img->bmp->GetWidth() != w || img->bmp->GetHeight() != h) &&
       !img->preload.Reserve(w, h, TVPGetGraphicCacheLimit())) {
        throw PreloadSkipped{};
    }
    if(!img->bmp) {
        img->bmp = new tTVPBitmap(w, h, 32);
    } else if(img->bmp->GetWidth() != w || img->bmp->GetHeight() != h) {
        img->bmp->Release();
        img->bmp = nullptr;
        img->bmp = new tTVPBitmap(w, h, 32);
    }
    switch(fmt) {
        case gpfLuminance:
        case gpfRGB:
            img->bmp->IsOpaque = true;
            break;
        case gpfPalette:
        case gpfRGBA:
            img->bmp->IsOpaque = false;
            break;
    }
    // The PNG decoder has a private stream and a reserved destination.
    // Only the pixel loop may overlap the next request's storage access.
    if(img->beginPixels)
        std::exchange(img->beginPixels, {})();
    return img->bmp->GetPitch();
}
//---------------------------------------------------------------------------
static void *TVPLoadGraphicAsync_ScanLineCallback(void *callbackdata,
                                                  tjs_int y) {
    auto *img = (tTVPTmpBitmapImage *)callbackdata;
    if(y >= 0) {
        if(y < (tjs_int)img->bmp->GetHeight()) {
            return img->bmp->GetScanLine(y);
        } else {
            return nullptr;
        }
    }
    return nullptr; // -1 の時のフラッシュ処理は何もしない
}
//---------------------------------------------------------------------------
// libpng calls this between rows and unwinds its buffers on exceptions.
// Other codecs keep their existing cancellation and cleanup conventions.
static void *PredictionScanLine(void *data, tjs_int y) {
    auto &image = *static_cast<tTVPTmpBitmapImage *>(data);
    if(y >= 0 && (y % 32) == 0 &&
       (image.cancelled || image.preload.batch->Expired()))
        throw PreloadSkipped{};
    return TVPLoadGraphicAsync_ScanLineCallback(data, y);
}

static void TVPLoadGraphicAsync_MetaInfoPushCallback(void *callbackdata,
                                                     const ttstr &name,
                                                     const ttstr &value) {
    auto *img = (tTVPTmpBitmapImage *)callbackdata;

    if(!img->MetaInfo)
        img->MetaInfo = new std::vector<tTVPGraphicMetaInfoPair>();
    img->MetaInfo->emplace_back(name, value);
}
//---------------------------------------------------------------------------

// onLoaded( dic, is_async, is_error, error_mes ); エラーは
// sync ( main thead )
void tTVPAsyncImageLoader::LoadRequest(iTJSDispatch2 *owner, tTJSNI_Bitmap *bmp,
                                       const ttstr &name) {
    // tTVPBaseBitmap* dest = new tTVPBaseBitmap( 32, 32, 32 );
    tTVPBaseBitmap dest(TVPGetInitialBitmap());
    iTJSDispatch2 *metainfo = nullptr;
    ttstr nname = TVPNormalizeStorageName(name);
    if(TVPCheckImageCache(nname, &dest, glmNormal, 0, 0, TVP_clNone,
                          &metainfo)) {
        // キャッシュ内に発見、即座に読込みを完了する
        if(bmp) {
            bmp->CopyFrom(&dest);
            bmp->SetLoading(false);
        }
        if(!owner)
            return;
        tTJSVariant param[4];
        param[0] = tTJSVariant(metainfo, metainfo);
        if(metainfo)
            metainfo->Release();
        param[1] = 0; // false
        param[2] = 0; // false
        param[3] = TJS_W(""); // error_mes
        static ttstr eventname(TJS_W("onLoaded"));
        TVPPostEvent(owner, owner, eventname, 0, TVP_EPT_IMMEDIATE, 4, param);
        return;
    }
    if(TVPIsExistentStorage(name) == false) {
        TVPThrowExceptionMessage(TVPCannotFindStorage, name);
    }
    ttstr ext = TVPExtractStorageExt(name);
    if(ext == TJS_W("")) {
        TVPThrowExceptionMessage(TJS_W("Filename extension not found/%1"),
                                 name);
    }

    if(stopping) {
        bmp->SetLoading(false);
        return;
    }
    auto cmd = std::make_unique<Command>(owner, bmp, nname);
    if(krkr::determinism::Enabled()) {
        cmd->dest_ = std::make_shared<Image>();
        cmd->handlers = TVPAsyncGraphicHandlers(TVPExtractStorageExt(nname));
        Decode(*cmd, false);
        Complete(*cmd, false);
        return;
    }
    Enqueue(std::move(cmd), Lane::Demand);
}

tTVPAsyncImageLoader::tTVPAsyncImageLoader() :
    workerCount(krkr::images::Option(std::getenv("KRKR2_IMAGE_WORKERS"), 2, 8)),
    completions(
        krkr::images::Option(std::getenv("KRKR2_IMAGE_COMPLETIONS"), 8, 1024)),
    uploadKiB(krkr::images::Option(std::getenv("KRKR2_IMAGE_UPLOAD_KIB"), 8192,
                                   524288)) {}

tTVPAsyncImageLoader::~tTVPAsyncImageLoader() { Shutdown(); }

void tTVPAsyncImageLoader::Start() {
    const auto *setting = std::getenv("KRKR2_KAG_PREFETCH");
    krkr::kag::predictionEnabled = setting && std::strcmp(setting, "1") == 0;
    try {
        for(unsigned i = 0; i < workerCount; ++i)
            workers.emplace_back([this] {
                Worker();
                TVPOnThreadExited();
            });
    } catch(...) {
        Shutdown();
        throw;
    }
}

void tTVPAsyncImageLoader::Shutdown() {
    krkr::kag::predictionEnabled = false;
    waiting.clear();
    krkr::kag::suggestions.clear();
    {
        std::lock_guard lock(mutex);
        if(stopping.exchange(true))
            return;
        krkr::resource_stats::queued -=
            work.demand.size() + work.preload.size() + work.prediction.size();
        work.prediction.clear();
        work.demand.clear();
        work.preload.clear();
    }
    wake.notify_all();
    for(auto &worker : workers)
        worker.join();
    workers.clear();
    demands.clear();
    preloads.clear();
    pending.demand.clear();
    pending.preload.clear();
    pending.prediction.clear();
}

void tTVPAsyncImageLoader::CancelPreloads() {
    if(krkr::kag::predictionEnabled)
        PumpPredictions(true);
    if(preloads.empty())
        return;
    for(auto &cmd : pending.preload)
        cmd->dest_->cancelled = true;
    preloads.clear();
    {
        std::lock_guard lock(mutex);
        krkr::resource_stats::queued -= work.preload.size();
        for(auto *cmd : work.preload)
            cmd->dest_->ready = true;
        work.preload.clear();
    }
    // Free already decoded results immediately, without waiting for another
    // frame.
    auto &q = pending.preload;
    q.erase(std::remove_if(q.begin(), q.end(),
                           [](const auto &cmd) {
                               if(!cmd->dest_->ready)
                                   return false;
                               krkr::resource_stats::Count(
                                   krkr::resource_stats::skipped);
                               return true;
                           }),
            q.end());
}

bool tTVPAsyncImageLoader::Preload(
    const ttstr &path, const std::shared_ptr<krkr::preload::Batch> &batch) {
    if(stopping || pending.preload.size() >= 1024) {
        krkr::resource_stats::Count(krkr::resource_stats::skipped);
        return false;
    }
    if(preloads.count(path) || demands.count(path)) {
        krkr::resource_stats::Count(krkr::resource_stats::duplicates);
        return true;
    }
    auto cmd = std::make_unique<Command>(nullptr, nullptr, path);
    cmd->dest_ = std::make_shared<Image>();
    cmd->dest_->preload.batch = batch;
    Enqueue(std::move(cmd), Lane::Preload);
    return true;
}

void tTVPAsyncImageLoader::Enqueue(std::unique_ptr<Command> cmd, Lane lane) {
    if(stopping)
        return;
    auto &requests = pending.For(lane);
    auto &index = lane == Lane::Demand ? demands : preloads;
    if(lane == Lane::Demand) {
        auto it = demands.find(cmd->path_);
        if(it != demands.end()) {
            cmd->dest_ = it->second.lock();
            if(cmd->dest_) {
                requests.push_back(std::move(cmd));
                krkr::resource_stats::Count(krkr::resource_stats::merged);
                return;
            }
        }
        // A speculative budget or deadline must never reject a real load.
        auto spec = preloads.find(cmd->path_);
        if(spec != preloads.end()) {
            if(auto image = spec->second.lock())
                image->cancelled = true;
            preloads.erase(spec);
        }
        cmd->dest_ = std::make_shared<Image>();
    }
    cmd->handlers = TVPAsyncGraphicHandlers(TVPExtractStorageExt(cmd->path_));
    cmd->primary = true;
    auto *job = cmd.get();
    requests.push_back(std::move(cmd));
    try {
        index[job->path_] = job->dest_;
        std::lock_guard lock(mutex);
        work.For(lane).push_back(job);
        ++krkr::resource_stats::queued;
    } catch(...) {
        index.erase(job->path_);
        requests.pop_back();
        throw;
    }
    wake.notify_one();
}

void tTVPAsyncImageLoader::ReleaseReader() {
    {
        std::lock_guard lock(mutex);
        reading = false;
    }
    wake.notify_one();
}

void tTVPAsyncImageLoader::Worker() {
    while(true) {
        Command *cmd;
        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [this] {
                return stopping ||
                    (!reading && !work.Empty() &&
                     (work.demand.empty() || inFlightDemand < 2 * workerCount));
            });
            if(stopping)
                return;
            reading = true;
            cmd = work.Take();
            if(!cmd->dest_->preload.batch)
                ++inFlightDemand;
            --krkr::resource_stats::queued;
        }
        Decode(*cmd, true);
        const bool predicted = cmd->prediction && !cmd->encoded.empty();
        // Last access from this thread. The main thread can destroy cmd now.
        cmd->dest_->ready.store(true, std::memory_order_release);
        if(predicted)
            krkr::resource_stats::Count(krkr::resource_stats::kagReady);
    }
}

void tTVPAsyncImageLoader::Decode(Command &cmd, bool background) {
    auto &image = *cmd.dest_;
    bool released = false;
    try {
        auto &batch = image.preload.batch;
        if(image.cancelled || (cmd.prediction && cmd.hint.expired()) ||
           (batch &&
            (batch->Expired() || !batch->remaining ||
             !TVPGetGraphicCacheLimit())))
            throw PreloadSkipped{};
        ttstr name(cmd.path_);
        tTVPGraphicHandlerType *handler = nullptr;
        if(TVPExtractStorageExt(name).IsEmpty()) {
            for(auto &candidate : cmd.handlers) {
                auto fullName = name + candidate.Extension;
                if(TVPIsExistentStorage(fullName)) {
                    name = fullName;
                    handler = &candidate;
                    break;
                }
            }
        } else if(!cmd.handlers.empty()) {
            handler = &cmd.handlers.front();
        }
        if(!handler) {
            image.error = TVPFormatMessage(TVPUnknownGraphicFormat, cmd.path_);
        } else {
            tTVPStreamHolder holder(name);
            // Only the built-in PNG path is allowed to release the reader.
            // Never hand an XP3 handle, a registry pointer or a plugin to a
            // parallel decoder.
            std::vector<unsigned char> bytes;
            if(background && (workerCount > 1 || cmd.prediction) &&
               TVPIsBuiltinGraphicRouter(*handler) &&
               TVPExtractStorageExt(name) == TJS_W(".png")) {
                auto size = holder->GetSize();
                if(size >= 16 && size <= 16 * 1024 * 1024) {
                    bytes.resize(size);
                    holder->ReadBuffer(bytes.data(),
                                       static_cast<tjs_uint>(size));
                    if(std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8) == 0) {
                        holder.Close();
                        image.beginPixels = [this, &released] {
                            released = true;
                            ReleaseReader();
                        };
                    } else {
                        holder->SetPosition(0);
                    }
                }
            }
            // Never invoke a different codec or plugin for a speculative read.
            if(cmd.prediction &&
               (!image.beginPixels || cmd.hint.expired() || image.cancelled))
                throw PreloadSkipped{};
            krkr::resource_stats::Timer timer(krkr::resource_stats::decodeNs);
            if(image.beginPixels) {
                tTVPMemoryStream stream(bytes.data(),
                                        static_cast<tjs_uint>(bytes.size()));
                TVPLoadPNG(nullptr, &image, TVPLoadGraphicAsync_SizeCallback,
                           cmd.prediction
                               ? PredictionScanLine
                               : TVPLoadGraphicAsync_ScanLineCallback,
                           TVPLoadGraphicAsync_MetaInfoPushCallback, &stream,
                           -1, glmNormal);
                if(cmd.prediction) {
                    cmd.encoded = std::move(bytes);
                } else
                    krkr::resource_stats::Count(krkr::resource_stats::poolPng);
            } else {
                handler->Load(handler->FormatData, &image,
                              TVPLoadGraphicAsync_SizeCallback,
                              TVPLoadGraphicAsync_ScanLineCallback,
                              TVPLoadGraphicAsync_MetaInfoPushCallback,
                              holder.Get(), -1, glmNormal);
            }
            if(!image.bmp)
                image.error = TVPFormatMessage(TVPImageLoadError, cmd.path_);
        }
    } catch(const PreloadSkipped &) {
        image.cancelled = true;
    } catch(...) {
        image.error = TVPFormatMessage(TVPImageLoadError, cmd.path_);
    }
    image.beginPixels = {};
    if(background && !released)
        ReleaseReader();
}

void tTVPAsyncImageLoader::Pump() {
    if(pumping || stopping)
        return;
    if(krkr::kag::predictionEnabled)
        PumpPredictions(false);
    pumping = true;
    struct Reset {
        bool &flag;
        ~Reset() { flag = false; }
    } reset{ pumping };
    krkr::images::FrameBudget budget{ completions,
                                      std::uint64_t(uploadKiB) * 1024 };
    for(auto lane : { Lane::Demand, Lane::Preload }) {
        auto &requests = pending.For(lane);
        while(!requests.empty() && budget.remaining) {
            auto &image = *requests.front()->dest_;
            if(!image.ready.load(std::memory_order_acquire))
                break;
            const auto cost =
                lane == Lane::Demand && !image.error.length() && image.bmp
                ? std::uint64_t(image.bmp->GetWidth()) *
                    image.bmp->GetHeight() * 4
                : 0;
            if(!budget.Admit(cost))
                break;
            auto cmd = std::move(requests.front());
            requests.pop_front();
            if(lane == Lane::Demand && cmd->primary) {
                {
                    std::lock_guard lock(mutex);
                    --inFlightDemand;
                }
                wake.notify_one();
            }
            auto &index = lane == Lane::Demand ? demands : preloads;
            auto it = index.find(cmd->path_);
            if(it != index.end() && it->second.lock() == cmd->dest_)
                index.erase(it);
            krkr::resource_stats::Count(krkr::resource_stats::completed);
            Complete(*cmd, true);
        }
    }
}

void tTVPAsyncImageLoader::Complete(Command &cmd, bool upload) {
    auto &image = *cmd.dest_;
    if(image.preload.batch) {
        if(!image.cancelled && !image.error.length() && image.bmp &&
           !image.preload.batch->Expired() && TVPGetGraphicCacheLimit() &&
           !TVPHasImageCache(cmd.path_, glmNormal, 0, 0, TVP_clNone)) {
            TVPPushGraphicCache(cmd.path_, image.bmp,
                                std::exchange(image.MetaInfo, nullptr));
        } else {
            krkr::resource_stats::Count(krkr::resource_stats::skipped);
        }
        return;
    }
    if(cmd.owner_ &&
       cmd.owner_->IsValid(0, nullptr, nullptr, cmd.owner_) != TJS_S_TRUE)
        return;
    cmd.bmp_->SetLoading(false);
    tTJSVariant param[4];
    param[1] = 1;
    if(image.error.length()) {
        param[0] =
            tTJSVariant((iTJSDispatch2 *)nullptr, (iTJSDispatch2 *)nullptr);
        param[2] = 1;
        param[3] = image.error;
    } else {
        // Each subscriber gets independently writable pixels before onLoaded.
        auto *pixels = image.bmp;
        std::unique_ptr<tTVPBitmap, void (*)(tTVPBitmap *)> copy(
            nullptr, [](tTVPBitmap *p) { p->Release(); });
        if(cmd.dest_.use_count() > 1) {
            copy.reset(new tTVPBitmap(*pixels));
            copy->IsOpaque = pixels->IsOpaque;
            pixels = copy.get();
        }
        cmd.bmp_->SetSizeAndImageBuffer(pixels);
        auto *texture = cmd.bmp_->GetBitmap()->GetTexture();
        if(upload && texture && texture->PrepareForSampling()) {
            if(krkr::resource_stats::enabled)
                krkr::resource_stats::uploadBytes +=
                    std::uint64_t(pixels->GetWidth()) * pixels->GetHeight() * 4;
        }
        auto *meta = TVPMetaInfoPairsToDictionary(image.MetaInfo);
        param[0] = tTJSVariant(meta, meta);
        if(meta)
            meta->Release();
        if(!TVPHasImageCache(cmd.path_, glmNormal, 0, 0, TVP_clNone)) {
            auto *pairs = image.MetaInfo && copy
                ? new std::vector<tTVPGraphicMetaInfoPair>(*image.MetaInfo)
                : std::exchange(image.MetaInfo, nullptr);
            TVPPushGraphicCache(cmd.path_, pixels, pairs);
        }
        param[2] = 0;
        param[3] = TJS_W("");
    }
    static ttstr eventname(TJS_W("onLoaded"));
    if(cmd.owner_)
        TVPPostEvent(cmd.owner_, cmd.owner_, eventname, 0, TVP_EPT_IMMEDIATE, 4,
                     param);
}

void tTVPAsyncImageLoader::Suggest(
    const std::shared_ptr<krkr::kag::ImageHint> &hint) {
    const auto capacity = TVPGetGraphicCacheLimit();
    if(!capacity || hint->reached || pending.prediction.size() >= 2 ||
       TVPHasXP3Filters())
        return;
    ttstr storage(hint->storage.c_str());
    auto key = TVPNormalizeStorageName(storage);
    if(preloads.count(key) || demands.count(key) ||
       TVPHasCachedDefaultImage(key))
        return;
    if(TVPExtractStorageExt(key).IsEmpty())
        key += TJS_W(".png");
    if(preloads.count(key) || demands.count(key))
        return;
    for(auto &other : pending.prediction)
        if(!other->dest_->cancelled && other->path_ == key)
            return;
    auto handlers = TVPAsyncGraphicHandlers(TJS_W(".png"));
    if(handlers.empty() || !TVPIsBuiltinGraphicRouter(handlers.front()))
        return;
    auto cmd = std::make_unique<Command>(nullptr, nullptr, key);
    cmd->prediction = true;
    cmd->hint = hint;
    cmd->handlers = std::move(handlers);
    cmd->dest_ = std::make_shared<Image>();
    cmd->dest_->preload.batch = std::make_shared<krkr::preload::Batch>(
        std::min<std::uint64_t>(capacity, 16 * 1024 * 1024), 10000);
    pending.prediction.push_back(std::move(cmd));
    try {
        std::lock_guard lock(mutex);
        work.prediction.push_back(pending.prediction.back().get());
        ++krkr::resource_stats::queued;
        krkr::resource_stats::Count(krkr::resource_stats::kagQueued);
    } catch(...) {
        pending.prediction.pop_back();
        throw;
    }
    wake.notify_one();
}

void tTVPAsyncImageLoader::PumpPredictions(bool clear) {
    auto &requests = pending.prediction;
    if(!requests.empty()) {
        for(auto &cmd : requests) {
            auto &image = *cmd->dest_;
            auto hint = cmd->hint.lock();
            if(clear || !hint || hint->reached ||
               image.preload.batch->Expired() ||
               (image.ready && image.error.length()))
                image.cancelled = true;
        }
        {
            std::lock_guard lock(mutex);
            auto &jobs = work.prediction;
            jobs.erase(std::remove_if(jobs.begin(), jobs.end(),
                                      [](Command *cmd) {
                                          if(!cmd->dest_->cancelled)
                                              return false;
                                          --krkr::resource_stats::queued;
                                          cmd->dest_->ready = true;
                                          return true;
                                      }),
                       jobs.end());
        }
        requests.erase(
            std::remove_if(requests.begin(), requests.end(),
                           [](const auto &cmd) {
                               if(!cmd->dest_->ready || !cmd->dest_->cancelled)
                                   return false;
                               krkr::resource_stats::Count(
                                   krkr::resource_stats::kagDiscarded);
                               return true;
                           }),
            requests.end());
    }
    // Require one full frame at the wait. Fast-forward frequently consumes
    // the next tag on the same or following frame without waiting for input.
    if(!clear) {
        for(auto &weak : waiting) {
            if(auto hint = weak.lock()) {
                try {
                    Suggest(hint);
                } catch(...) { /* Optional work must not fail a frame. */
                }
            }
        }
    }
    waiting.clear();
    if(clear)
        krkr::kag::suggestions.clear();
    else
        waiting.swap(krkr::kag::suggestions);
}

// Keep speculative data out of the shared cache. Only consume after the real
// tag was returned and the foreground loader resolved format and companions.
tTVPBitmap *tTVPAsyncImageLoader::TakePrediction(
    const ttstr &name, tTJSBinaryStream *stream,
    std::vector<tTVPGraphicMetaInfoPair> **meta) {
    auto &requests = pending.prediction;
    for(auto it = requests.begin(); it != requests.end(); ++it) {
        auto &cmd = **it;
        auto hint = cmd.hint.lock();
        if(!hint || !hint->reached || cmd.path_ != name)
            continue;
        auto &image = *cmd.dest_;
        if(!image.ready || image.cancelled || !image.bmp ||
           image.error.length() || image.preload.batch->Expired() ||
           cmd.encoded.empty()) {
            image.cancelled = true;
            return nullptr;
        }
        // Auto paths and writable files can change during a page wait.
        // Compare the actual stream; a mismatch falls back to normal decoding.
        bool match = false;
        try {
            if(stream->GetSize() == cmd.encoded.size()) {
                unsigned char block[16384];
                match = true;
                for(size_t offset = 0; offset < cmd.encoded.size();
                    offset += sizeof(block)) {
                    const auto n =
                        std::min(sizeof(block), cmd.encoded.size() - offset);
                    stream->ReadBuffer(block, static_cast<tjs_uint>(n));
                    if(std::memcmp(block, cmd.encoded.data() + offset, n)) {
                        match = false;
                        break;
                    }
                }
            }
        } catch(...) {
            match = false;
        }
        if(!match) {
            stream->SetPosition(0);
            image.cancelled = true;
            return nullptr;
        }
        auto *pixels = std::exchange(image.bmp, nullptr);
        *meta = std::exchange(image.MetaInfo, nullptr);
        requests.erase(it);
        krkr::resource_stats::Count(krkr::resource_stats::kagUsed);
        return pixels;
    }
    return nullptr;
}
