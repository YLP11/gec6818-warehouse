#include "../inc/touch.h"
#include "../log/log.h"
#include <fcntl.h>

int ts_fd;
//初始化触摸屏
int Touch_Init()
{
    //非阻塞: 只取已经到达的事件, 不允许 read 把主循环卡住
    ts_fd = open("/dev/input/event0", O_RDWR | O_NONBLOCK);
    if (ts_fd < 0)
    {
        log_info("[触摸] 打开 /dev/input/event0 失败\n");
        return -1;
    }
    return 0;
}
//销毁触摸屏
int Touch_Destroy()
{
    close(ts_fd);
    return 0;
}

//等待触摸事件, 超时返回 0, 用于主循环定期重绘
int touch_wait(int ms)
{
    fd_set rf;
    struct timeval tv;
    FD_ZERO(&rf);
    FD_SET(ts_fd, &rf);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return select(ts_fd + 1, &rf, NULL, NULL, &tv);
}

/* 取一次触摸: x0,y0 按下点, x1,y1 抬起点
 * 返回 1 才是真实点击/滑动, 返回 0 表示没有按下过, 调用者不能当成点击
 * 少了这个判定, 一次点击会被当成两次: 抬手后残留的坐标会再进一轮, 空等 800ms 后拿旧坐标再报一次
 */
int get_slide(int *x0,int *y0,int *x1,int *y1)
{
    struct input_event ts;
    //上次有效坐标跨调用保存, 本屏驱动先报坐标后报按下, 按下事件前先用它兜底
    static int last_x = 400, last_y = 240;
    static int no_press = 0;   //连续多少次只来坐标不来按下事件
    int x = last_x, y = last_y;
    int pressed = 0;      //本次是否真的按下过
    int start_set = 0;    //起点是否已记录
    int elapsed = 0;      //已等待的毫秒数

    *x0 = x;
    *y0 = y;
    *x1 = x;
    *y1 = y;

    while (elapsed < 800)
    {
        fd_set rf;
        struct timeval tv;
        FD_ZERO(&rf);
        FD_SET(ts_fd, &rf);
        tv.tv_sec = 0;
        tv.tv_usec = 20000;
        if (select(ts_fd + 1, &rf, NULL, NULL, &tv) <= 0)
        {
            //只收到坐标、等不到按下事件 = 上次点击的残留, 立刻退出(否则要干等 800ms)
            if (!pressed && elapsed >= 200)
            {
                /* 驱动若不发按下事件, 触摸会整体失效, 连续 3 次就报一次日志便于定位 */
                if (++no_press == 3)
                    log_warn("[触摸] 只收到坐标、收不到按下事件，请检查 /dev/input/event0 驱动");
                return 0;
            }
            elapsed += 20;
            continue;
        }
        //只取当前已到达的事件, 读完立刻返回, 不再阻塞
        while (read(ts_fd, &ts, sizeof(ts)) == sizeof(ts))
        {
            //触摸屏事件：坐标无条件累积（本屏驱动先报坐标后报按下事件）
            //驱动报的坐标范围是 1024x600, 按屏幕 800x480 缩放
            if (ts.type == EV_ABS)
            {
                if (ts.code == ABS_X)
                    x = ts.value * 800 / 1024;
                else if (ts.code == ABS_Y)
                    y = ts.value * 480 / 600;
                else
                    continue;
                *x1 = x;
                *y1 = y;
                //兜底：按下事件之后才来坐标的驱动顺序，起点还没记就先记
                if (pressed && !start_set)
                {
                    *x0 = x;
                    *y0 = y;
                    start_set = 1;
                }
            }
            //按键事件
            else if (ts.type == EV_KEY && ts.code == BTN_TOUCH)
            {
                //手指刚按下
                if (ts.value == 1)
                {
                    pressed = 1;
                    no_press = 0;
                    if (!start_set)
                    {
                        *x0 = x;
                        *y0 = y;
                        start_set = 1;
                    }
                }
                //手指离开
                else if (ts.value == 0)
                {
                    //没按下过的抬手是残留事件, 丢掉
                    if (!pressed)
                        return 0;
                    *x1 = x;
                    *y1 = y;
                    last_x = x;
                    last_y = y;
                    return 1;
                }
            }
        }
    }

    //超时或驱动漏发抬手: 真按下过才算一次点击, 没按下过返回 0
    *x1 = x;
    *y1 = y;
    last_x = x;
    last_y = y;
    return pressed;
}
