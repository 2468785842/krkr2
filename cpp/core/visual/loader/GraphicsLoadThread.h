#pragma once

#include "../../common/KagImageHint.h"
#include "GraphicsLoaderIntf.h"
#include "ImageLoadPolicy.h"
#include "PreloadBudget.h"
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

struct tTVPTmpBitmapImage {
    class tTVPBitmap *bmp = nullptr;
    std::vector<tTVPGraphicMetaInfoPair> *MetaInfo = nullptr;
    krkr::preload::Reservation preload;
    std::function<void()> beginPixels;
    std::atomic_bool cancelled{ false }, ready{ false };
    ttstr error;
    tTVPTmpBitmapImage();
    ~tTVPTmpBitmapImage();
};

struct tTVPImageLoadCommand {
    iTJSDispatch2 *owner_ = nullptr;
    class tTJSNI_Bitmap *bmp_ = nullptr;
    ttstr path_;
    std::vector<tTVPGraphicHandlerType> handlers;
    bool primary = false;
    bool prediction = false;
    std::weak_ptr<krkr::kag::ImageHint> hint;
    std::vector<unsigned char> encoded;
    std::shared_ptr<tTVPTmpBitmapImage> dest_;
    tTVPImageLoadCommand(iTJSDispatch2 *owner, tTJSNI_Bitmap *bmp,
                         const ttstr &path);
    ~tTVPImageLoadCommand();
};

class tTVPAsyncImageLoader {
    using Command = tTVPImageLoadCommand;
    using Image = tTVPTmpBitmapImage;
    using Lane = krkr::images::Lane;
    // Main thread owns commands (including TJS references) until ready.
    krkr::images::Queues<std::unique_ptr<Command>> pending;
    std::map<ttstr, std::weak_ptr<Image>> demands, preloads;
    std::vector<std::weak_ptr<krkr::kag::ImageHint>> waiting;
    const unsigned workerCount, completions, uploadKiB;
    bool pumping = false;

    std::mutex mutex;
    std::condition_variable wake;
    krkr::images::Queues<Command *> work;
    std::vector<std::thread> workers;
    bool reading = false;
    unsigned inFlightDemand = 0;
    std::atomic_bool stopping{ false };
    void Worker();
    void Enqueue(std::unique_ptr<Command> cmd, Lane lane);
    void Decode(Command &cmd, bool background);
    void Complete(Command &cmd, bool upload);
    void ReleaseReader();
    void PumpPredictions(bool clear);
    void Suggest(const std::shared_ptr<krkr::kag::ImageHint> &hint);

public:
    tTVPAsyncImageLoader();
    ~tTVPAsyncImageLoader();
    void Start();
    void Shutdown();
    void CancelPreloads();
    void Pump();
    tTVPBitmap *TakePrediction(const ttstr &name, TJS::tTJSBinaryStream *stream,
                               std::vector<tTVPGraphicMetaInfoPair> **meta);
    bool Preload(const ttstr &path,
                 const std::shared_ptr<krkr::preload::Batch> &batch);
    void LoadRequest(iTJSDispatch2 *owner, tTJSNI_Bitmap *bmp,
                     const ttstr &name);
};
