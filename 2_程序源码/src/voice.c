/* 语音后台线程: 板端录音 → 豆包音频理解 → 意图执行 */
#include "../inc/voice.h"
#include "../inc/voice_ai.h"
#include "../inc/data.h"
#include "../log/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <errno.h>

#define WAV_FILE     "/tmp/cmd.wav"
#define REC_MAX_MS   30000
#define ASK_FILE     "/tmp/voice_ask"
#define ANSWER_FILE  "/tmp/ai_answer"
#define CONTEXT_SIZE 2048

static volatile int g_req;
static volatile int g_stop;
static volatile int g_state;
static volatile pid_t g_rec_pid;
static pthread_t g_tid;

// 录音按钮入口: 正在录音就置停止, 空闲或已完成就发起新一轮
void voice_request(void)
{
    if (g_state == 1)
    {
        g_stop = 1;
        g_state = 2;
    }
    else if (g_state == 0 || g_state >= 3)
    {
        g_req = 1;
        g_state = 1;
    }
}

// 当前状态: 0 空闲 1 录音中 2 识别中 3 完成 4 失败, 界面据此换按钮文字
int voice_state(void)
{
    return g_state;
}

// 写一个结果文件, 界面线程轮询这两个文件拿问答
static void write_file(const char *path, const char *text)
{
    FILE *fp = fopen(path, "w");
    if (fp == NULL) return;
    fprintf(fp, "%s", text);
    fclose(fp);
}

// 先写问题再写回答; 界面以 /tmp/ai_answer 出现作为"这一轮结束"的标志
static void notify_ui(const char *ask, const char *answer)
{
    write_file(ASK_FILE, ask);
    write_file(ANSWER_FILE, answer);
}

/* 直接录 WAV: 44 字节头由 arecord 写, 云端按容器解析 */
// 起 arecord 录 30 秒: 直接录 wav, 头由 arecord 自己写
// 子进程的 stdout/stderr 丢到 /dev/null, 免得刷串口
static int start_record(void)
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0)
    {
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) { dup2(dn, 1); dup2(dn, 2); close(dn); }
        execlp("arecord", "arecord", "-c1", "-r16000", "-fS16_LE", "-twav",
               "-d", "30", WAV_FILE, (char *)NULL);
        _exit(127);
    }
    g_rec_pid = pid;
    return 0;
}

// 结束录音: 发 SIGINT 让 arecord 正常收尾并回填 wav 头
// 最多等 2 秒, 再不退就 SIGKILL, 防止线程卡死
static void stop_record(void)
{
    pid_t pid = g_rec_pid;
    if (pid <= 0) return;
    kill(pid, SIGINT);
    int n = 0;
    while (n < 20 && waitpid(pid, NULL, WNOHANG) != pid)
    {
        usleep(100000);
        n++;
    }
    if (n >= 20)
    {
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
    }
    g_rec_pid = 0;
}

/* 本地实时数据: 语音问题不转文字, 数据直接当上下文随音频一起发 */
// 拼一份本地实时数据, 作为上下文和音频一起发给模型
static void build_context(char *ctx, int size)
{
    char items[1400] = "";
    int used = 0;
    for (int i = 0; i < goods_count && used < (int)sizeof(items) - 96; i++)
    {
        int n = snprintf(items + used, sizeof(items) - used,
                         "%s(%s,%s) 库存%d 安全线%d；",
                         goods[i].name, goods[i].loc, goods[i].spec,
                         goods[i].stock, goods[i].safe);
        if (n > 0) used += n;
    }
    snprintf(ctx, size,
        "火焰告警:%s；烟雾告警:%s；温度:%.1f℃；湿度:%.1f%%；低库存商品:%d 种；"
        "商品清单：%s",
        sensor.flame ? "有" : "无", sensor.smoke ? "有" : "无",
        sensor.temperature, sensor.humidity, low_stock_count, items);
}

// 语音线程: 每 200ms 看一次有没有请求, 有就录音 -> 上传 -> 写结果
static void *voice_thread(void *arg)
{
    (void)arg;
    while (1)
    {
        if (!g_req) { usleep(200000); continue; }
        g_req = 0;
        g_stop = 0;
        g_state = 1;
        unlink(WAV_FILE);
        if (start_record() < 0)
        {
            g_state = 4;
            notify_ui("", "【错误】麦克风启动失败，检查音频设备");
            continue;
        }
        log_info("[语音] 录音中，再次点击按钮结束\n");

        int waited = 0;
        while (!g_stop && waited < REC_MAX_MS)
        {
            usleep(100000);
            waited += 100;
        }
        stop_record();
        g_state = 2;
        log_info("[语音] 录音结束，约 %d 毫秒\n", waited);

        char context[CONTEXT_SIZE];
        voice_ai_result_t res;

        build_context(context, sizeof(context));
        memset(&res, 0, sizeof(res));
        if (voice_ai_ask_audio(WAV_FILE, context, &res) != 0)
        {
            log_error("[语音] 音频问答失败\n");
            g_state = 4;
            notify_ui("", "【错误】听不清或网络不通，请重试");
            continue;
        }
        log_info("[语音] 听到：%s；回答：%s\n",
                 res.question[0] ? res.question : "（未听清）", res.answer);

        g_state = 3;
        notify_ui(res.question, res.answer);
    }
    return NULL;
}

// 初始化 TLS 并起语音线程; 线程里的网络失败不会拖垮主程序
void voice_start(void)
{
    signal(SIGPIPE, SIG_IGN);
    if (voice_ai_init() != 0)
    {
        log_info("[语音] TLS 初始化失败\n");
        return;
    }
    if (pthread_create(&g_tid, NULL, voice_thread, NULL) != 0)
        log_info("[语音] 后台线程创建失败\n");
    else
        log_info("[语音] 板端语音（豆包音频理解）已启动\n");
}
