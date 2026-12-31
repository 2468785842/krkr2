#include <cassert>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

extern "C" {
#include "libswscale/swscale.h"
}

#include "KRMoviePlayer.h"
#include "VideoCodec.h"
#include "CodecUtils.h"
#include "AudioDevice.h"
#include "WaveMixer.h"
#include "WindowImpl.h"
#include "VideoOvlImpl.h"

#include "HostDecls.h"

NS_KRMOVIE_BEGIN

TVPMoviePlayer::TVPMoviePlayer() { m_pPlayer = new BasePlayer(this); }

TVPMoviePlayer::~TVPMoviePlayer() {
    delete m_pPlayer;
    if(img_convert_ctx)
        sws_freeContext(img_convert_ctx), img_convert_ctx = nullptr;
}

void TVPMoviePlayer::Release() {
    if(RefCount == 1)
        delete this;
    else
        RefCount--;
}

void TVPMoviePlayer::SetPosition(uint64_t tick) { m_pPlayer->SeekTime(tick); }

void TVPMoviePlayer::GetPosition(uint64_t *tick) {
    if(tick)
        *tick = m_pPlayer->GetTime();
}

void TVPMoviePlayer::GetStatus(tTVPVideoStatus *status) {
    if(m_pPlayer->IsStop())
        *status = vsStopped;
    else if(m_pPlayer->GetSpeed() == 0)
        *status = vsPaused;
    else
        *status = vsPlaying;
    //	else *status = vsProcessing;
}

void TVPMoviePlayer::Rewind() { SetPosition(0); }

void TVPMoviePlayer::SetFrame(int f) {
    // TODO seek accurately
    m_pPlayer->SeekTime(f / m_pPlayer->GetFPS() * DVD_PLAYSPEED_NORMAL);
}

void TVPMoviePlayer::GetFrame(int *f) { *f = m_pPlayer->GetCurrentFrame(); }

void TVPMoviePlayer::GetFPS(double *f) { *f = m_pPlayer->GetFPS(); }

void TVPMoviePlayer::GetNumberOfFrame(int *f) {
    *f = m_pPlayer->GetTotalTime() * m_pPlayer->GetFPS() / DVD_PLAYSPEED_NORMAL;
}

void TVPMoviePlayer::GetTotalTime(int64_t *t) {
    *t = m_pPlayer->GetTotalTime();
}

void TVPMoviePlayer::GetVideoSize(long *width, long *height) {
    m_pPlayer->GetVideoSize(width, height);
}

void TVPMoviePlayer::SetPlayRate(double rate) { m_pPlayer->SetSpeed(rate); }

void TVPMoviePlayer::GetPlayRate(double *rate) {
    *rate = m_pPlayer->GetSpeed();
}

iTVPSoundBuffer *TVPMoviePlayer::GetSoundDevice() {
    IDVDStreamPlayerAudio *audioplayer = m_pPlayer->GetAudioPlayer();
    if(!audioplayer)
        return nullptr;
    IAEStream *audiostream = audioplayer->GetOutputDevice()->m_pAudioStream;
    if(!audiostream)
        return nullptr;
    return audiostream->GetNativeImpl();
}

void TVPMoviePlayer::GetAudioBalance(long *balance) {
    iTVPSoundBuffer *alsound = GetSoundDevice();
    if(alsound) {
        *balance = alsound->GetPan() * 100000;
    }
}

void TVPMoviePlayer::SetAudioBalance(long balance) {
    iTVPSoundBuffer *alsound = GetSoundDevice();
    if(alsound) {
        alsound->SetPan(balance / 100000.0f);
    }
}

void TVPMoviePlayer::SetAudioVolume(long volume) {
    iTVPSoundBuffer *alsound = GetSoundDevice();
    if(alsound)
        alsound->SetVolume(volume / 100000.f);
}

void TVPMoviePlayer::GetAudioVolume(long *volume) {
    iTVPSoundBuffer *alsound = GetSoundDevice();
    if(alsound)
        *volume = alsound->GetVolume() * 100000;
}

void TVPMoviePlayer::GetNumberOfAudioStream(unsigned long *streamCount) {
    *streamCount = m_pPlayer->GetAudioStreamCount();
}

void TVPMoviePlayer::SelectAudioStream(unsigned long iStream) {
    m_pPlayer->GetMessageQueue().Put(new CDVDMsgPlayerSetAudioStream(iStream));
    m_pPlayer->SynchronizeDemuxer();
}

void TVPMoviePlayer::GetEnableAudioStreamNum(long *num) {
    *num = m_pPlayer->GetAudioStream();
}

void TVPMoviePlayer::DisableAudioStream() {
    // TODO
}

void TVPMoviePlayer::GetNumberOfVideoStream(unsigned long *streamCount) {
    *streamCount = m_pPlayer->GetVideoStreamCount();
}

void TVPMoviePlayer::SelectVideoStream(unsigned long iStream) {
    m_pPlayer->GetMessageQueue().Put(new CDVDMsgPlayerSetVideoStream(iStream));
    m_pPlayer->SynchronizeDemuxer();
}

void TVPMoviePlayer::GetEnableVideoStreamNum(long *num) {
    *num = m_pPlayer->GetVideoStream();
}

int TVPMoviePlayer::WaitForBuffer(volatile std::atomic_bool &bStop,
                                  int timeout) {
    std::unique_lock<std::mutex> lk(m_mtxPicture);
    int remainBuf = MAX_BUFFER_COUNT - m_usedPicture;
    if(remainBuf > 0)
        return remainBuf;
    while(!bStop && MAX_BUFFER_COUNT <= m_usedPicture && timeout > 0) {
        timeout -= 10;
        m_condPicture.wait_for(lk, std::chrono::milliseconds(10));
    }
    return MAX_BUFFER_COUNT - m_usedPicture - 1;
}

void TVPMoviePlayer::Flush() {
    std::unique_lock<std::mutex> lk(m_mtxPicture);
    for(int i = 0; i < MAX_BUFFER_COUNT; ++i) {
        m_picture[i].Clear();
    }
    m_curpts = 0.0;
    m_legacyClockStarted = false;
    m_usedPicture = 0;
    // The decoder may flush while Present still borrows the overlay planes.
    // Only the presentation thread can release its retained frames.
    m_discardHistory = true;
    m_condPicture.notify_all();
}

void TVPMoviePlayer::FrameMove() { m_pPlayer->FrameMove(); }

void TVPMoviePlayer::SetLoopSegement(int beginFrame, int endFrame) {
    m_pPlayer->SetLoopSegement(beginFrame, endFrame);
}

int TVPMoviePlayer::AddVideoPicture(DVDVideoPicture &pic, int index) {
    // from other thread
    if(pic.format != RENDER_FMT_YUV420P)
        return -2;
    if(pic.pts == DVD_NOPTS_VALUE)
        return 0;

    {
        std::unique_lock<std::mutex> lk(m_mtxPicture);
        if(m_usedPicture >= MAX_BUFFER_COUNT)
            m_condPicture.wait(lk);
        if(m_usedPicture >= MAX_BUFFER_COUNT)
            return -1;
    }

    int width = pic.iWidth, height = pic.iHeight;
    // YUV data passthrough
    const int chromaWidth = (width + 1) / 2;
    const int chromaHeight = (height + 1) / 2;
    int yuvwidth[3] = { width, chromaWidth, chromaWidth };
    int yuvheight[3] = { height, chromaHeight, chromaHeight };
    uint8_t *yuvdata[3] = { nullptr };
    for(int i = 0; i < sizeof(yuvdata) / sizeof(yuvdata[0]); ++i) {
        int size = yuvwidth[i] * yuvheight[i];
        yuvdata[i] = (uint8_t *)TJSAlignedAlloc(size, 4);
        if(yuvwidth[i] == pic.iLineSize[i]) {
            memcpy(yuvdata[i], pic.data[i], size);
        } else {
            uint8_t *d = yuvdata[i], *s = pic.data[i];
            for(int y = 0; y < yuvheight[i]; ++y) {
                memcpy(d, s, yuvwidth[i]);
                d += yuvwidth[i];
                s += pic.iLineSize[i];
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(m_mtxPicture);
        BitmapPicture &picbuf =
            m_picture[(m_curPicture + m_usedPicture) & (MAX_BUFFER_COUNT - 1)];
        picbuf.Clear();
        picbuf.width = width;
        picbuf.height = height;
        for(int i = 0; i < sizeof(yuvdata) / sizeof(yuvdata[0]); ++i) {
            picbuf.yuv[i] = yuvdata[i];
        }
        picbuf.pts = pic.pts / DVD_TIME_BASE;
        picbuf.serial = ++m_pictureSerial;
        ++m_usedPicture;
        return MAX_BUFFER_COUNT - m_usedPicture;
    }
}

VideoPresentOverlay::~VideoPresentOverlay() = default;

void VideoPresentOverlay::PresentPicture(float dt) {
    if(m_presentation &&
       m_presentation->Interpolation() !=
           krkr::video::FrameInterpolationMode::Off) {
        PresentPictureInterpolated(dt);
        return;
    }
    PresentPictureLegacy(dt);
}

void VideoPresentOverlay::ClearHistory() {
    std::lock_guard<std::mutex> lk(m_mtxPicture);
    m_current.Clear();
    m_next.Clear();
}

void VideoPresentOverlay::SetPosition(uint64_t tick) {
    ClearHistory();
    TVPMoviePlayer::SetPosition(tick);
}

void VideoPresentOverlay::SetFrame(int f) {
    ClearHistory();
    TVPMoviePlayer::SetFrame(f);
}

void VideoPresentOverlay::PresentPictureLegacy(float dt) {
    BitmapPicture pic;
    {
        std::lock_guard<std::mutex> lk(m_mtxPicture);
        if(!m_usedPicture)
            return;
        BitmapPicture &picbuf = m_picture[m_curPicture];
        // check pts
        // Zero is a valid first PTS. Do not advance to the next picture
        // until the elapsed presentation time reaches its timestamp.
        if(!m_legacyClockStarted) {
            m_curpts = picbuf.pts;
            m_legacyClockStarted = true;
        } else {
            m_curpts += dt;
            if(picbuf.pts > m_curpts) { // present in future
                return;
            }
        }
        do { // skip frame
            pic.Clear();
            m_picture[m_curPicture].swap(pic);
            m_curPicture = (m_curPicture + 1) & (MAX_BUFFER_COUNT - 1);
            --m_usedPicture;
        } while(m_usedPicture > 0 && m_curpts >= m_picture[m_curPicture].pts);
        assert(m_usedPicture >= 0);
        m_condPicture.notify_all();
    }
    FrameMove();
    if(!pic.data[0] || !m_presentation)
        return;

    m_presentation->SetVisible(Visible);
    if(!Visible)
        return;

    const auto &bounds = GetBounds();
    m_presentation->Present(
        { pic.data[0], pic.data[1], pic.data[2], pic.width, pic.height },
        nullptr, {},
        { bounds.left, bounds.top, bounds.get_width(), bounds.get_height() });
}

void VideoPresentOverlay::PresentPictureInterpolated(float dt) {
    (void)dt;
    const double speed = m_pPlayer ? m_pPlayer->GetSpeed() : 0.0;
    const bool running = m_pPlayer && speed != 0.0 && !m_pPlayer->IsStop();
    const double clock =
        m_pPlayer ? m_pPlayer->GetClock() / DVD_TIME_BASE : 0.0;
    double time = clock;
    bool progressed = false;
    {
        std::lock_guard<std::mutex> lk(m_mtxPicture);
        if(m_discardHistory) {
            m_current.Clear();
            m_next.Clear();
            m_discardHistory = false;
        }
        if(!std::isfinite(time))
            time = m_curpts;
        const auto takeNext = [&]() {
            if(!m_next.data[0] && m_usedPicture > 0) {
                m_next.Clear();
                m_picture[m_curPicture].swap(m_next);
                m_curPicture = (m_curPicture + 1) & (MAX_BUFFER_COUNT - 1);
                --m_usedPicture;
                m_condPicture.notify_all();
            }
        };
        // 大幅回退（seek/循环）时丢弃旧时间线上的历史帧。
        if(m_current.data[0] && time + 0.25 < m_current.pts) {
            m_current.Clear();
            m_next.Clear();
        }
        takeNext();
        if(!m_current.data[0] && m_next.data[0]) {
            m_current.swap(m_next);
            progressed = true;
            takeNext();
        }
        if(m_current.data[0]) {
            if(time < m_current.pts)
                time = m_current.pts;
            while(m_next.data[0] && m_next.pts <= time + 1e-6) {
                m_current.swap(m_next);
                m_next.Clear();
                progressed = true;
                takeNext();
            }
        }
    }
    if(!m_current.data[0])
        return;
    if(progressed)
        FrameMove();
    m_presentation->SetVisible(Visible);
    if(!Visible)
        return;

    double duration = 1.0 / 30.0;
    const double fps = m_pPlayer ? m_pPlayer->GetFPS() : 0.0;
    if(std::isfinite(fps) && fps > 0.0)
        duration = 1.0 / fps;
    krkr::video::FrameTiming timing;
    timing.pts = m_current.pts;
    timing.time = time;
    if(m_next.data[0])
        timing.nextPts = std::max(m_current.pts + 1e-6, m_next.pts);
    else
        timing.nextPts = m_current.pts + duration;
    timing.hasNext = m_next.data[0] != nullptr;
    timing.running = running;
    if(timing.hasNext && timing.nextPts > timing.pts) {
        const double phase =
            (time - timing.pts) / (timing.nextPts - timing.pts);
        timing.phase = static_cast<float>(std::clamp(phase, 0.0, 1.0));
    }
    const auto frameOf = [](const BitmapPicture &pic) {
        return krkr::video::Yuv420Frame{ pic.yuv[0], pic.yuv[1], pic.yuv[2],
                                         pic.width,  pic.height, pic.serial,
                                         pic.pts };
    };
    const auto current = frameOf(m_current);
    krkr::video::Yuv420Frame next{};
    if(timing.hasNext)
        next = frameOf(m_next);
    const auto &bounds = GetBounds();
    m_presentation->Present(
        current, timing.hasNext ? &next : nullptr, timing,
        { bounds.left, bounds.top, bounds.get_width(), bounds.get_height() });
}

void VideoPresentOverlay::Play() {
    if(m_presentation)
        m_presentation->SetPictureVisible(true);
    TVPMoviePlayer::Play();
}

void VideoPresentOverlay::Stop() {
    if(m_presentation)
        m_presentation->SetPictureVisible(false);
    ClearHistory();
    TVPMoviePlayer::Stop();
}

MoviePlayerOverlay::~MoviePlayerOverlay() {
    assert(std::this_thread::get_id() == TVPMainThreadID);
    delete m_pPlayer;
    m_pPlayer = nullptr;
}

bool MoviePlayerOverlay::HasPendingPictures() {
    std::lock_guard<std::mutex> lk(m_mtxPicture);
    return m_presentation &&
        (m_usedPicture > 0 || (!m_discardHistory && m_next.data[0]));
}

void MoviePlayerOverlay::SetWindow(tTJSNI_Window *window) {
    std::lock_guard<std::mutex> lk(m_mtxPicture);
    m_presentation.reset();
    if(window && window->getForm())
        m_presentation = krkr::video::CreateWindowPresentation(
            *window->getForm(), [this](float dt) { PresentPicture(dt); });
}

void MoviePlayerOverlay::BuildGraph(tTJSNI_VideoOverlay *callbackwin,
                                    IStream *stream, const tjs_char *streamname,
                                    const tjs_char *type, uint64_t size) {
    m_pCallbackWin = callbackwin;
    m_pPlayer->SetCallback([this](auto &&PH1, auto &&PH2) {
        OnPlayEvent(std::forward<decltype(PH1)>(PH1),
                    std::forward<decltype(PH2)>(PH2));
    });
    m_pPlayer->OpenFromStream(stream, streamname, type, size);
}

const tTVPRect &MoviePlayerOverlay::GetBounds() {
    return m_pCallbackWin->GetBounds();
}

void KRMovie::MoviePlayerOverlay::SetVisible(bool b) {
    VideoPresentOverlay::SetVisible(b);
    if(m_presentation)
        m_presentation->SetVisible(b);
}

void MoviePlayerOverlay::OnPlayEvent(KRMovieEvent msg, void *p) {
    if(msg == KRMovieEvent::Ended) {
        NativeEvent ev(WM_GRAPHNOTIFY);
        ev.WParam = EC_COMPLETE;
        ev.LParam = 0;
        m_pCallbackWin->PostEvent(ev);
    }
}

void VideoPresentOverlay::BitmapPicture::swap(BitmapPicture &r) {
    std::swap(data, r.data);
    std::swap(width, r.width);
    std::swap(height, r.height);
    std::swap(pts, r.pts);
    std::swap(serial, r.serial);
}

void TVPMoviePlayer::BitmapPicture::Clear() {
    for(int i = 0; i < sizeof(data) / sizeof(data[0]); ++i)
        if(data[i])
            TJSAlignedDealloc(data[i]), data[i] = nullptr;
}

VideoPresentOverlay2 *VideoPresentOverlay2::create() {
    return new VideoPresentOverlay2;
}

NS_KRMOVIE_END
