#include <mach/mach_time.h>
#include <stdint.h>
#include <math.h>
#define PM_EXPORT __attribute__((visibility("default")))
static mach_timebase_info_data_t g_tb;
#include <pthread.h>
#include <pthread/qos.h>
#include "frame_deadline.inc"

PM_EXPORT int init_timer(int interactive) {
    if (mach_timebase_info(&g_tb)) return -1;
    if (interactive && pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0)) return -2;
    return (int)qos_class_self();
}
