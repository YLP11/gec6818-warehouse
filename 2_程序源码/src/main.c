#include "../inc/font.h"
#include "../inc/lcddev.h"
#include "../inc/touch.h"
#include "../inc/data.h"
#include "../inc/ui.h"
#include "../inc/mqtt.h"
#include "../inc/mqtt_config.h"
#include "../inc/voice.h"
#include "../inc/beep.h"
#include "../log/log.h"
#include <pthread.h>

font *f = NULL; // 全局字体, gfx.c 里 extern 使用

#define LOG_FILE "/root/warehouse_log.txt"
static pthread_mutex_t log_mtx = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_fp;

// 给日志库挂互斥锁: 多个线程同时写文件时会串行, 避免日志交错
static void log_lock_cb(bool lock, void *udata)
{
    if (lock)
        pthread_mutex_lock((pthread_mutex_t *)udata);
    else
        pthread_mutex_unlock((pthread_mutex_t *)udata);
}

// 日志同时输出到串口和 /root/warehouse_log.txt, 文件打不开只影响文件
static void log_init(void)
{
    log_fp = fopen(LOG_FILE, "a");
    if (log_fp == NULL)
        fprintf(stderr, "[日志] 打开 %s 失败，仅输出到串口\n", LOG_FILE);
    log_set_lock(log_lock_cb, &log_mtx);
    log_set_level(LOG_INFO);
    if (log_fp != NULL)
        log_add_fp(log_fp, LOG_INFO);
}

// 程序入口: 依次初始化显示、触摸、字体、数据、蜂鸣器, 再起语音和 MQTT 线程
// 顺序不能乱: 字体必须在 ui 之前, LCD 必须在任何绘制之前
int main(void)
{
    log_init();
    log_info("===== GEC6818 超市后仓界面 =====");
    log_info("日志文件：%s", LOG_FILE);

    create_lcd("/dev/fb0");
    if (lcd == NULL)
    {
        log_error("[显示] 初始化 LCD 失败");
        return -1;
    }

    if (Touch_Init() < 0)
    {
        log_error("[触摸] 初始化失败");
        return -1;
    }

    f = fontLoad("simhei.ttf");
    if (f == NULL)
    {
        log_error("[字体] 加载 simhei.ttf 失败，请确认文件存在");
        return -1;
    }

    data_init();
    beep_init(); // 失败也只是没有报警音, 不中断启动

    voice_start(); // 语音线程: 点录音后自己跑录音 + 云端问答

    pthread_t mqtt_tid;
    if (pthread_create(&mqtt_tid, NULL, mqtt_thread, NULL) != 0)
        log_error("[物联网] MQTT 线程创建失败");


    ui_init();
    ui_loop();

    fontUnload(f);
    Touch_Destroy();
    destroy_lcd();
    if (log_fp != NULL)
    {
        fclose(log_fp);
        log_fp = NULL;
    }
    return 0;
}
