#include "../inc/beep.h"
#include "../log/log.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

/* 本板 /dev/beep 是 misc 设备(10:37, 驱动 gec6818_beep), 接口就两条命令:
 *   ioctl(fd, 0, 1) -> 响   ioctl(fd, 1, 1) -> 停
 * 第三个参数必须非 0, 传 0 驱动一律返回 EINVAL。
 */
#define BEEP_NODE   "/dev/beep"
#define BEEP_ON     0
#define BEEP_OFF    1

#define BEEP_ON_MS   400    /* 每次鸣叫时长 */
#define BEEP_OFF_MS  1000   /* 两次鸣叫的间隔, 调小就滴得更密 */

static int beep_fd = -1;
static int enabled = 0;
static int output_on = 0;
static int broken = 0;      // ioctl 出错后不再重复打日志

// 真正驱动蜂鸣器: on=1 响, on=0 停
static void write_beep(int on)
{
    if (beep_fd < 0 || broken) return;
    if (ioctl(beep_fd, on ? BEEP_ON : BEEP_OFF, 1) == -1)
    {
        //只报一次: 报警时每 400ms 刷一条 error 会淹掉别的日志
        broken = 1;
        log_error("[蜂鸣器] ioctl 失败：%s，报警音停用", strerror(errno));
        return;
    }
    output_on = on;
}

// 打开蜂鸣器设备并确保开机不响; 失败只是没有报警音, 不影响主流程
int beep_init(void)
{
    beep_fd = open(BEEP_NODE, O_RDWR);
    if (beep_fd < 0)
    {
        log_error("[蜂鸣器] 打开 %s 失败：%s，报警音停用", BEEP_NODE, strerror(errno));
        return -1;
    }
    ioctl(beep_fd, BEEP_OFF, 1);
    log_info("[蜂鸣器] %s 就绪，默认关闭", BEEP_NODE);
    return 0;
}

// 报警音开关是否打开
int beep_enabled(void)
{
    return enabled;
}

// 设置报警音开关: 只改状态, 开启时不试响(点按钮不该出声)
void beep_set_enabled(int on)
{
    enabled = on ? 1 : 0;
    //关闭时立即停鸣, 避免正在报警时关掉还留着长音
    if (!enabled) write_beep(0);
    log_info("[蜂鸣器] 报警音已%s", enabled ? "开启" : "关闭");
}

// 翻转报警音开关
void beep_toggle(void)
{
    beep_set_enabled(!enabled);
}

// 主循环每轮调用一次: 有报警且开关打开时, 按周期给出响/停
void beep_alarm_tick(int need_alarm)
{
    static int last_alarm = -1;
    struct timespec ts;
    long long ms;
    int phase, want;

    if (!enabled || !need_alarm)
    {
        if (output_on) write_beep(0);
        if (need_alarm && !enabled && last_alarm != 2)
        {
            log_info("[蜂鸣器] 检测到报警，但报警音开关已关闭，未鸣叫");
            last_alarm = 2;
        }
        if (!need_alarm) last_alarm = 0;
        return;
    }

    /* 进入报警的第一轮打一条日志, 串口能看到告警确实传到了蜂鸣器模块 */
    if (last_alarm != 1)
    {
        log_info("[蜂鸣器] 报警触发，开始间断鸣叫");
        last_alarm = 1;
    }

    clock_gettime(CLOCK_MONOTONIC, &ts);
    ms = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    /* 响窗口必须大于主循环 200ms 采样周期, 否则轮询会错过响的时段 */
    phase = (int)(ms % (BEEP_ON_MS + BEEP_OFF_MS));
    want = (phase < BEEP_ON_MS) ? 1 : 0;
    if (want != output_on)
        write_beep(want);
}
