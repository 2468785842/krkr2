
#include "tjsCommHead.h"
#include "TVPTimer.h"
#include "TickCount.h"
#include "VirtualClock.h"

struct tTVPTimerImpl {
    tTVPTimerImpl *Prev = nullptr, *Next = nullptr;
    tTVPTimerImpl *AllPrev = nullptr, *AllNext = nullptr;
    TVPTimer *pTimer = nullptr;
    uint32_t Index = 0;
    bool Scheduled = false;
    bool RequeueOnClockReset = false;

    ~tTVPTimerImpl();

    void UnlinkWheel() {
        if(Prev)
            Prev->Next = Next;
        if(Next)
            Next->Prev = Prev;
        Prev = Next = nullptr;
        Scheduled = false;
    }

    void UnregisterAll() {
        if(AllPrev)
            AllPrev->AllNext = AllNext;
        if(AllNext)
            AllNext->AllPrev = AllPrev;
        AllPrev = AllNext = nullptr;
    }

    void SetTimer(TVPTimer *p) { pTimer = p; }

    void Kill() {
        if(Prev)
            Prev->Next = Next;
        if(Next)
            Next->Prev = Prev;
        Next = Prev = nullptr;
    }

    void Set();

    void Set(int idx);

    void Schedule(int idx);

    [[nodiscard]] bool IsArmed() const {
        return pTimer && pTimer->event_ && pTimer->enabled_ &&
            pTimer->interval_ > 0;
    }

    void Add(tTVPTimerImpl *p) {
        p->Next = Next;
        Next = p;
        p->Prev = this;
    }

    void FireNext();
};

static tTVPTimerImpl _timer_v1[256], _timer_v2[64], _timer_v3[64],
    _timer_v4[64], _timer_v5[64];
static tTVPTimerImpl _allTimers;
static tTVPTimerImpl _processedTimer;

static struct t_timer_idx {
    union {
        struct {
            unsigned int _idx_v1 : 8;
            unsigned int _idx_v2 : 6;
            unsigned int _idx_v3 : 6;
            unsigned int _idx_v4 : 6;
            unsigned int _idx_v5 : 6;
        };
        uint32_t _idx;
    };

    t_timer_idx() : _idx(0) {}
} _timer_idx;

static bool _timer_clock_ready = false;
static uint64_t _timer_clock_epoch = 0;

static void SyncClockEpoch() {
    const uint64_t epoch = krkr::virtualclock::Generation();
    if(_timer_clock_ready && _timer_clock_epoch == epoch)
        return;

    // A clock epoch change invalidates every absolute bucket index. Detach all
    // live timers, re-base the wheel at the new clock origin, then arm the
    // timers that were armed before as if newly scheduled. This also covers
    // the first use after virtualclock::Enable() replaced the wall clock.
    for(tTVPTimerImpl *p = _allTimers.AllNext; p;) {
        tTVPTimerImpl *next = p->AllNext;
        p->RequeueOnClockReset = p->Scheduled && p->IsArmed();
        p->UnlinkWheel();
        p = next;
    }
    for(auto &head : _timer_v1)
        head.Prev = head.Next = nullptr;
    for(auto &head : _timer_v2)
        head.Prev = head.Next = nullptr;
    for(auto &head : _timer_v3)
        head.Prev = head.Next = nullptr;
    for(auto &head : _timer_v4)
        head.Prev = head.Next = nullptr;
    for(auto &head : _timer_v5)
        head.Prev = head.Next = nullptr;
    _processedTimer.Prev = _processedTimer.Next = nullptr;

    _timer_idx._idx = TVPGetRoughTickCount32();
    _timer_clock_ready = true;
    _timer_clock_epoch = epoch;

    for(tTVPTimerImpl *p = _allTimers.AllNext; p;) {
        tTVPTimerImpl *next = p->AllNext;
        if(p->RequeueOnClockReset) {
            p->RequeueOnClockReset = false;
            p->Schedule(p->pTimer->GetInterval());
        }
        p = next;
    }
}

tTVPTimerImpl::~tTVPTimerImpl() {
    UnlinkWheel();
    UnregisterAll();
}

void tTVPTimerImpl::Set() {
    int interval = pTimer->GetInterval();
    Set(interval);
}

void tTVPTimerImpl::Set(int idx) {
    SyncClockEpoch();
    Schedule(idx);
}

void tTVPTimerImpl::Schedule(int idx) {
    Scheduled = true;
    idx += _timer_idx._idx_v1;
    Index = idx;
    if(idx < 256) {
        _timer_v1[idx].Add(this);
        return;
    }
    idx >>= 8;
    idx += _timer_idx._idx_v2;
    if(idx < 64) {
        _timer_v2[idx].Add(this);
        return;
    }
    idx >>= 6;
    idx += _timer_idx._idx_v3;
    if(idx < 64) {
        _timer_v3[idx].Add(this);
        return;
    }
    idx >>= 6;
    idx += _timer_idx._idx_v4;
    if(idx < 64) {
        _timer_v4[idx].Add(this);
        return;
    }
    idx >>= 6;
    idx += _timer_idx._idx_v5;
    _timer_v5[idx].Add(this);
}

void tTVPTimerImpl::FireNext() {
    tTVPTimerImpl *p = Next;
    if(!p)
        return;
    Next = nullptr;

    p->pTimer->FireEvent();
    p->FireNext();
    _processedTimer.Add(p);
    // 	int interval = p->pTimer->GetInterval();
    // 	p->Set(interval);
}

void TVPTimer::ProgressAllTimer() {
    SyncClockEpoch();
    uint32_t curTick = TVPGetRoughTickCount32();
    int past = curTick - _timer_idx._idx;
    for(int i = 0; i < past; ++i) {
        _timer_v1[_timer_idx._idx_v1].FireNext();
        ++_timer_idx._idx;
        if(_timer_idx._idx_v1 == 0) { // v2 step
            tTVPTimerImpl *root = &_timer_v2[_timer_idx._idx_v2];
            tTVPTimerImpl *p = root->Next;
            root->Next = nullptr;
            while(p) {
                tTVPTimerImpl *next = p->Next;
                p->Next = nullptr;
                p->Index &= 255;
                _timer_v1[p->Index].Add(p);
                p = next;
            }
        }
        if(_timer_idx._idx_v2 == 0) { // v3 step
            tTVPTimerImpl *root = &_timer_v3[_timer_idx._idx_v3];
            tTVPTimerImpl *p = root->Next;
            root->Next = nullptr;
            while(p) {
                tTVPTimerImpl *next = p->Next;
                p->Next = nullptr;
                int idx = p->Index >> 8;
                p->Index &= 255 | (63 << 8);
                _timer_v2[idx].Add(p);
                p = next;
            }
        }
        if(_timer_idx._idx_v3 == 0) { // v4 step
            tTVPTimerImpl *root = &_timer_v4[_timer_idx._idx_v4];
            tTVPTimerImpl *p = root->Next;
            root->Next = nullptr;
            while(p) {
                tTVPTimerImpl *next = p->Next;
                p->Next = nullptr;
                int idx = p->Index >> (8 + 6);
                p->Index &= 255 | (63 << 8) | (63 << (8 + 6));
                _timer_v3[idx].Add(p);
                p = next;
            }
        }
        if(_timer_idx._idx_v4 == 0) { // v5 step
            tTVPTimerImpl *root = &_timer_v5[_timer_idx._idx_v5];
            tTVPTimerImpl *p = root->Next;
            root->Next = nullptr;
            while(p) {
                tTVPTimerImpl *next = p->Next;
                p->Next = nullptr;
                int idx = p->Index >> (8 + 6 + 6);
                p->Index &=
                    255 | (63 << 8) | (63 << (8 + 6)) | (63 << (8 + 6 + 6));
                _timer_v4[idx].Add(p);
                p = next;
            }
        }
    }
    tTVPTimerImpl *p = _processedTimer.Next;
    _processedTimer.Next = nullptr;
    while(p) {
        tTVPTimerImpl *next = p->Next;
        p->Next = nullptr;
        p->Set();
        p = next;
    }
}

TVPTimer::TVPTimer() : event_(nullptr), interval_(1000), enabled_(true) {
    impl_ = new tTVPTimerImpl;
    impl_->pTimer = this;
    impl_->AllPrev = &_allTimers;
    impl_->AllNext = _allTimers.AllNext;
    if(_allTimers.AllNext)
        _allTimers.AllNext->AllPrev = impl_;
    _allTimers.AllNext = impl_;
}

TVPTimer::~TVPTimer() {
    delete impl_;

    delete event_;
}

void TVPTimer::UpdateTimer() {
    impl_->Kill();
    if(interval_ > 0 && enabled_ && event_ != nullptr) {
        impl_->Set();
    }
}
