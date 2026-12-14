#ifndef __BEEP_H__
#define __BEEP_H__

int  beep_init(void);              // 打开 /dev/beep, 失败返回 -1
int  beep_enabled(void);           // 报警音开关状态
void beep_toggle(void);            // 翻转开关
void beep_set_enabled(int on);     // 设置开关, 只改状态不试响
// 主循环调用: 默认关闭, 开启后 need_alarm=1 时按 0.4s响/1s停 断续鸣叫
void beep_alarm_tick(int need_alarm);

#endif
