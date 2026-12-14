#ifndef __TOUCH_H
#define __TOUCH_H

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <string.h>
#include <linux/input.h>

extern int ts_fd;

int Touch_Init(void);      // 打开 /dev/input/event0(非阻塞)
int Touch_Destroy(void);   // 关闭触摸设备
int get_slide(int *x0,int *y0,int *x1,int *y1);  // 取一次触摸: 返回1=真实点击/滑动, 0=没有按下
int touch_wait(int ms);    // 等待触摸事件最多 ms 毫秒, 有事件返回>0, 超时返回0

#endif
