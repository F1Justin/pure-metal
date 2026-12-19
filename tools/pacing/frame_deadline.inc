// MCOpt local modifications for Minecraft 26.4.1, 2026-12-19.
// Keep a stable phase when a timer wakes late. A missed frame never triggers
// a burst of catch-up frames. There is no last-half-millisecond spin phase.
typedef struct {uint64_t next; int hz;} PMFrameClock;
static inline uint64_t pm_clock_advance(PMFrameClock *clock,uint64_t now,int hz,uint64_t ticks) {
    if(clock->hz!=hz || !clock->next || (now>clock->next && now-clock->next>ticks/2)) {
        clock->hz=hz;
        clock->next=now+ticks;
        return 0;
    }
    uint64_t deadline=clock->next;
    clock->next+=ticks;
    return now<deadline ? deadline : 0;
}
PM_EXPORT int64_t pm_sleep_frame(int hz) {
    static _Thread_local PMFrameClock clock;
    if(hz<1 || hz>240 || !g_tb.numer){clock.next=0;return 0;}
    uint64_t ticks=llround((1e9*g_tb.denom)/(g_tb.numer*(double)hz));
    uint64_t now=mach_absolute_time();
    uint64_t deadline=pm_clock_advance(&clock,now,hz,ticks);
    if(!deadline)return 0;
    // One blocking kernel call per frame at most, including on interruption.
    mach_wait_until(deadline);
    return (int64_t)((mach_absolute_time()-now)*g_tb.numer/g_tb.denom);
}
