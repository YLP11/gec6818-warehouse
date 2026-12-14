/* 板端语音: WAV 录音直传豆包音频理解, 一次得到问题/意图/回答 */
#include "../inc/voice_ai.h"
#include "../log/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <stdint.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <linux/rtc.h>
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/error.h"
#include "mbedtls/base64.h"
#include "../third_party/cJSON/cJSON.h"

/* ==== 豆包 ==== */
#define ARK_HOST      "ark.cn-beijing.volces.com"
#define ARK_PORT      "443"
#define ARK_PATH      "/api/v3/chat/completions"
#define ARK_KEY       "在这里填你的豆包APIKey"
#define ARK_MODEL     "doubao-seed-2-1-lite-260915"

#define RAW_CHUNK     3072    /* 读 3K 编码成 4K, 保证分块拼接后与整体编码一致 */
#define B64_BUF       4200
#define PROMPT_BUF    2048
#define RESP_BUF      32768

static mbedtls_entropy_context g_entropy;
static mbedtls_ctr_drbg_context g_ctr_drbg;

// 把 mbedtls 的错误码翻译成人能看懂的文字
static void perr(const char *tag, int ret)
{
    char buf[256];
    mbedtls_strerror(ret, buf, sizeof(buf));
    log_error("[网络] %s失败，错误 -0x%04x：%s\n", tag, -ret, buf);
}

// 单调毫秒数, 只用来量各阶段耗时(RTC 被校时改过也不受影响)
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---------- 校时: 从 HTTP Date 头取网络时间 ----------
 * 板子无 RTC 电池时开机时间可能是 1970, 界面时间会错。
 * 豆包是唯一必连的 HTTPS 服务, 就取它的 Date 头。
 */
static int http_date_to_time(const char *date, time_t *out)
{
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    if (strptime(date, "%a, %d %b %Y %H:%M:%S", &tm) == NULL)
        return -1;
    *out = timegm(&tm);
    return 0;
}

/* RTC 按 UTC 读写，避免系统时区变化造成偏差。 */
// 打开 RTC 设备; 打不开只记一次日志, 后面直接返回失败, 不反复刷屏
static int rtc_open(void)
{
    static int unavailable;
    int fd;

    if (unavailable)
        return -1;
    fd = open("/dev/rtc0", O_RDWR);
    if (fd < 0)
        fd = open("/dev/rtc", O_RDWR);
    if (fd < 0)
    {
        unavailable = 1;
        log_warn("[时间] 打开 RTC 设备失败：%s，继续使用系统时钟", strerror(errno));
    }
    return fd;
}

// 把 UTC 时间写进 RTC; 日期字段必须用 gmtime 拆, 不能用 localtime
static int rtc_write_time(time_t t)
{
    struct rtc_time rtm;
    struct tm tm;
    int fd = rtc_open();
    if (fd < 0)
        return -1;

    gmtime_r(&t, &tm);
    rtm.tm_sec = tm.tm_sec;
    rtm.tm_min = tm.tm_min;
    rtm.tm_hour = tm.tm_hour;
    rtm.tm_mday = tm.tm_mday;
    rtm.tm_mon = tm.tm_mon;
    rtm.tm_year = tm.tm_year;
    rtm.tm_wday = tm.tm_wday;
    rtm.tm_yday = tm.tm_yday;
    rtm.tm_isdst = 0;
    if (ioctl(fd, RTC_SET_TIME, &rtm) != 0)
    {
        log_warn("[时间] 写入 RTC 失败：%s", strerror(errno));
        close(fd);
        return -1;
    }
    close(fd);
    log_info("[时间] 已将 UTC 时间写入 RTC：%ld", (long)t);
    return 0;
}

// 开机从 RTC 取时间回填系统时钟; 年份明显不对就当没读到
static void rtc_restore_time(void)
{
    struct rtc_time rtm;
    struct tm tm;
    time_t t, now = time(NULL);
    int fd = rtc_open();
    if (fd < 0)
        return;

    if (ioctl(fd, RTC_RD_TIME, &rtm) != 0)
    {
        log_warn("[时间] 读取 RTC 失败：%s", strerror(errno));
        close(fd);
        return;
    }
    close(fd);

    memset(&tm, 0, sizeof(tm));
    tm.tm_sec = rtm.tm_sec;
    tm.tm_min = rtm.tm_min;
    tm.tm_hour = rtm.tm_hour;
    tm.tm_mday = rtm.tm_mday;
    tm.tm_mon = rtm.tm_mon;
    tm.tm_year = rtm.tm_year;
    t = timegm(&tm);
    if (tm.tm_year + 1900 < 2020)
    {
        log_warn("[时间] RTC 时间无效：%04d-%02d-%02d %02d:%02d:%02d UTC",
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                 tm.tm_hour, tm.tm_min, tm.tm_sec);
        return;
    }
    if (now < 1609459200 || now > t + 5 || now < t - 5)
    {
        struct timeval tv = { t, 0 };
        if (settimeofday(&tv, NULL) == 0)
            log_info("[时间] 已从 RTC 恢复系统时间：%ld", (long)t);
        else
            log_warn("[时间] 从 RTC 恢复系统时间失败：%s", strerror(errno));
    }
}

// 循环写直到写完; TLS 偶尔返回 WANT_READ/WANT_WRITE, 不是错误, 稍等重试
static int ssl_write_all(mbedtls_ssl_context *ssl, const unsigned char *buf, int len)
{
    int done = 0;
    while (done < len)
    {
        int ret = mbedtls_ssl_write(ssl, buf + done, len - done);
        if (ret > 0) { done += ret; continue; }
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
        {
            usleep(1000);
            continue;
        }
        return ret;
    }
    return done;
}

/* 连豆包取 Date 头校时, 启动时做一次即可 */
static int sync_time_from_net(void)
{
    mbedtls_net_context fd;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    char req[256], resp[4096];
    int ret, total = 0, ok = -1;

    log_info("[时间] 正在从公网校准系统时钟，当前时间 %ld", (long)time(NULL));

    mbedtls_net_init(&fd);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);

    ret = mbedtls_net_connect(&fd, ARK_HOST, ARK_PORT, MBEDTLS_NET_PROTO_TCP);
    if (ret) { perr("校时连接", ret); goto done; }
    ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
            MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret) goto done;
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &g_ctr_drbg);
    ret = mbedtls_ssl_setup(&ssl, &conf);
    if (ret) goto done;
    mbedtls_ssl_set_hostname(&ssl, ARK_HOST);
    mbedtls_ssl_set_bio(&ssl, &fd, mbedtls_net_send, mbedtls_net_recv, NULL);
    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0)
    {
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        goto done;
    }
    snprintf(req, sizeof(req), "HEAD / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", ARK_HOST);
    mbedtls_ssl_write(&ssl, (const unsigned char *)req, strlen(req));
    while (total < (int)sizeof(resp) - 1)
    {
        ret = mbedtls_ssl_read(&ssl, (unsigned char *)resp + total, sizeof(resp) - 1 - total);
        if (ret > 0) { total += ret; continue; }
        if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) break;
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        break;
    }
    resp[total] = '\0';
    {
        char *p = strcasestr(resp, "Date:");
        if (p)
        {
            char date[64] = {0};
            int i = 0;
            p += 5;
            while (*p == ' ' || *p == '\t') p++;
            while (*p && i < 63 && *p != '\r' && *p != '\n') date[i++] = *p++;
            time_t t;
            if (http_date_to_time(date, &t) == 0)
            {
                struct timeval tv = { t, 0 };
                if (settimeofday(&tv, NULL) == 0)
                {
                    ok = 0;
                    rtc_write_time(t);
                }
            }
        }
    }

done:
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_net_free(&fd);
    return ok;
}

/* ---------- 字符串工具 ---------- */
/* 按 UTF-8 字符边界截断, 避免半个汉字上屏 */
static void utf8_copy(char *dst, int sz, const char *src)
{
    int n;
    if (src == NULL) src = "";
    n = (int)strlen(src);
    if (n > sz - 1)
    {
        n = sz - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* 用 cJSON 生成带引号的转义字符串, 提示词里的中文/引号直接塞进请求体 */
static char *json_quote(const char *s)
{
    cJSON *item = cJSON_CreateString(s);
    char *out;
    if (item == NULL) return NULL;
    out = cJSON_PrintUnformatted(item);
    cJSON_Delete(item);
    return out;
}

/* ---------- WAV 头修补 ----------
 * arecord 被 SIGINT 结束时正常应回填大小, 但个别版本会留 0。
 * 这里按实际文件长度补 RIFF 和 data 两个长度字段。
 */
static int wav_patch(const char *path)
{
    FILE *fp = fopen(path, "r+b");
    unsigned char h[64];
    size_t n;
    long flen, dpos = -1;
    unsigned int v;

    if (fp == NULL) return -1;
    fseek(fp, 0, SEEK_END);
    flen = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    n = fread(h, 1, sizeof(h), fp);
    if (n < 44 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0)
    {
        fclose(fp);
        return -1;
    }
    for (size_t i = 12; i + 8 <= n; i++)
    {
        if (memcmp(h + i, "data", 4) == 0) { dpos = (long)i + 8; break; }
    }
    if (dpos < 0) { fclose(fp); return -1; }

    v = (unsigned int)(flen - 8);
    h[4] = v & 0xff; h[5] = (v >> 8) & 0xff;
    h[6] = (v >> 16) & 0xff; h[7] = (v >> 24) & 0xff;
    fseek(fp, 4, SEEK_SET);
    fwrite(h + 4, 1, 4, fp);

    v = (unsigned int)(flen - dpos);
    h[4] = v & 0xff; h[5] = (v >> 8) & 0xff;
    h[6] = (v >> 16) & 0xff; h[7] = (v >> 24) & 0xff;
    fseek(fp, dpos, SEEK_SET);
    fwrite(h + 4, 1, 4, fp);

    fclose(fp);
    return 0;
}

/* ---------- 提示词 ---------- */
/* 只要问题和回答, 不给模型任何可执行动作 */
static void build_prompt(const char *context, char *out, int sz)
{
    snprintf(out, sz,
        "你是语音助手，能同时看到超市后仓的实时数据。请听懂用户的话，只输出三行，不要任何其他内容：\n"
        "第一行必须以 Q: 开头，用一句话复述你听到的问题\n"
        "第二行必须以 A: 开头，直接回答用户的问题，不超过 150 个汉字\n"
        "问仓库相关的事就以实时数据为准，不要编造数量；问别的事就正常回答，不用套仓库数据。没听清就把 Q 写成听不清。\n"
        "实时数据：%s", context);
}

/* ---------- 分块发送 Base64 ---------- */
// 边读边编码边发: 每块 3072 字节是 3 的倍数, 所以分块编码拼起来和整体编码完全一致
static int send_b64_file(mbedtls_ssl_context *ssl, FILE *fp, long flen)
{
    unsigned char raw[RAW_CHUNK];
    char enc[B64_BUF];
    long left = flen;

    while (left > 0)
    {
        size_t want = (left > RAW_CHUNK) ? (size_t)RAW_CHUNK : (size_t)left;
        size_t rd = fread(raw, 1, want, fp);
        size_t olen = 0;

        if (rd == 0) return -1;
        if (mbedtls_base64_encode((unsigned char *)enc, sizeof(enc), &olen, raw, rd) != 0)
            return -1;
        if (ssl_write_all(ssl, (unsigned char *)enc, (int)olen) < 0)
            return -1;
        left -= (long)rd;
    }
    return 0;
}

/* ---------- 响应体处理 ---------- */
// 解 Transfer-Encoding: chunked, 原地把块头和块尾去掉, 结果往前压
static void dechunk(char *body, int len)
{
    char *r = body, *w = body, *end = body + len;

    while (r < end)
    {
        char *eol = strstr(r, "\r\n");
        long n;
        if (eol == NULL || eol >= end) break;
        n = strtol(r, NULL, 16);
        if (n <= 0) break;
        r = eol + 2;
        if (r + n > end) n = end - r;
        memmove(w, r, n);
        w += n;
        r += n;
        if (r + 1 < end && r[0] == '\r' && r[1] == '\n') r += 2;
    }
    *w = '\0';
}

// 只在响应头范围内找某个头字段, 不能用 strstr 全包搜, 否则会误中正文
static int has_header(const char *resp, const char *end, const char *key)
{
    size_t n = strlen(key);
    for (const char *p = resp; p + n <= end; p++)
        if (strncasecmp(p, key, n) == 0) return 1;
    return 0;
}

/* 屏幕按像素折行, 换行符会画成方块, 先拍平成空格 */
static void flatten(char *s)
{
    for (; *s; s++)
        if (*s == '\r' || *s == '\n' || *s == '\t') *s = ' ';
}

/* 找 Q: 或 A: 标记, 中英文冒号都认 */
static char *find_tag(char *s, char tag)
{
    for (char *p = s; *p != '\0'; p++)
    {
        if (*p != tag && *p != tag + 32) continue;
        if (p[1] == ':') return p;
        if (strncmp(p + 1, "：", 3) == 0) return p;
    }
    return NULL;
}

/* 标记本身占几个字节: 中文冒号是 3 字节 */
static int tag_len(const char *tag)
{
    return tag[1] == ':' ? 2 : 4;
}

// 去掉首尾空白
static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
    *e = '\0';
    return s;
}

/* 模型按 Q:/A: 两行输出, 拆成问题和回答; 没按格式就把整段当回答 */
static int parse_qa(char *text, voice_ai_result_t *res)
{
    char *at = find_tag(text, 'A');
    char *qt = find_tag(text, 'Q');
    char body[256];
    int n;

    /* 模型偶尔漏写标签: 第一行问题、第二行回答, 就按行拆 */
    if (at == NULL && qt == NULL)
    {
        char *nl = strchr(text, '\n');
        if (nl != NULL)
        {
            *nl = '\0';
            utf8_copy(res->question, sizeof(res->question), trim(text));
            utf8_copy(res->answer, sizeof(res->answer), trim(nl + 1));
            if (res->answer[0] == '\0') *nl = '\n';  /* 没答就还原, 让上层兜底拿全文 */
        }
        else
            utf8_copy(res->answer, sizeof(res->answer), trim(text));
        return res->answer[0] != '\0' ? 0 : -1;
    }

    if (at == NULL)
    {
        utf8_copy(res->answer, sizeof(res->answer), trim(qt ? qt + tag_len(qt) : text));
        return res->answer[0] != '\0' ? 0 : -1;
    }

    if (qt != NULL && qt < at)
    {
        n = (int)(at - (qt + tag_len(qt)));
        if (n > (int)sizeof(body) - 1) n = (int)sizeof(body) - 1;
        if (n > 0)
        {
            memcpy(body, qt + tag_len(qt), (size_t)n);
            body[n] = '\0';
            utf8_copy(res->question, sizeof(res->question), trim(body));
        }
    }
    /* 答案后面若又冒出 Q:, 就在那里截断 */
    if (qt != NULL && qt > at)
        *qt = '\0';

    utf8_copy(res->answer, sizeof(res->answer), trim(at + tag_len(at)));
    return res->answer[0] != '\0' ? 0 : -1;
}

/* 模型听不出内容时会写"听不清""未识别"之类, 这类不算有效问题 */
static int question_bad(const char *q)
{
    static const char *bad[] = {
        "听不清", "没听清", "未听清", "听不到", "没听到", "没有听到",
        "听不出", "听不明白", "无法听清",
        "识别不出", "无法识别", "未识别", "没有声音", "无声音", "无声",
        "没说话", "没有语音", "不清楚", "杂音", "噪音", "空白", "未知",
        "unclear", "inaudible"
    };
    int len = (int)strlen(q);
    int i;

    if (len < 6)               /* 不足两个汉字, 不可能是完整问题 */
        return 1;
    for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++)
    {
        if (strstr(q, bad[i]) != NULL)
            return 1;
    }
    return 0;
}

/* 从 API 响应里取 choices[0].message.content, 再解析其中的 JSON */
// 剥掉 HTTP 头 -> 必要时解 chunked -> cJSON 取 choices[0].message.content -> 拆 Q/A
static int parse_response(char *resp, int total, voice_ai_result_t *res)
{
    char *body = strstr(resp, "\r\n\r\n");
    cJSON *root, *choices, *msg, *content, *item;

    if (body == NULL) return -1;
    if (has_header(resp, body, "Transfer-Encoding: chunked"))
        dechunk(body + 4, total - (int)(body + 4 - resp));
    body += 4;

    root = cJSON_ParseWithOpts(body, NULL, 1);
    if (root == NULL)
    {
        log_error("[语音] 豆包响应不是合法 JSON：%.200s\n", body);
        return -1;
    }
    choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
    msg = cJSON_IsArray(choices) ? cJSON_GetArrayItem(choices, 0) : NULL;
    msg = cJSON_GetObjectItemCaseSensitive(msg, "message");
    content = cJSON_GetObjectItemCaseSensitive(msg, "content");

    if (cJSON_IsString(content) && content->valuestring)
    {
        log_info("[语音] 模型原文：%s\n", content->valuestring);
        if (parse_qa(content->valuestring, res) != 0)
        {
            /* 没按 Q:/A: 输出时, 至少把原文当回答显示 */
            utf8_copy(res->answer, sizeof(res->answer), content->valuestring);
        }
    }
    else
    {
        /* 数组形态: 取所有 text 段 */
        char all[1024] = "";
        int used = 0;
        if (cJSON_IsArray(content))
        {
            for (item = content->child; item != NULL; item = item->next)
            {
                cJSON *t = cJSON_GetObjectItemCaseSensitive(item, "text");
                if (cJSON_IsString(t) && t->valuestring && used < 900 && used >= 0)
                    used += snprintf(all + used, sizeof(all) - used, "%s", t->valuestring);
            }
        }
        if (all[0] != '\0')
        {
            if (parse_qa(all, res) != 0)
                utf8_copy(res->answer, sizeof(res->answer), all);
        }
    }

    cJSON_Delete(root);
    flatten(res->question);
    flatten(res->answer);
    /* 听不清时清空问题, 界面改显示提示, 不把"听不清"当问题写上去 */
    if (question_bad(res->question))
        res->question[0] = '\0';
    return res->answer[0] ? 0 : -1;
}

/* ---------- 主流程 ---------- */
// 一次完整请求: 修 WAV 头 -> 拼"头+JSON 前缀+Base64 流+JSON 后缀" -> 上传 -> 解析问答
int voice_ai_ask_audio(const char *wav_path, const char *context,
                       voice_ai_result_t *res)
{
    mbedtls_net_context fd;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    char prompt[PROMPT_BUF];
    char prefix[512], suffix[PROMPT_BUF + 256];
    char *pes = NULL;
    char head[600];
    static char resp[RESP_BUF];
    FILE *fp = NULL;
    long flen;
    long long b64len;
    int ret, total = 0, plen, slen, hlen, ok = -1;
    long long t_start, t_conn = 0, t_sent = 0, t_recv = 0;   //各阶段耗时(毫秒), 用于定位到底慢在哪

    if (wav_path == NULL || context == NULL || res == NULL) return -1;
    memset(res, 0, sizeof(*res));
    t_start = now_ms();

    if (wav_patch(wav_path) != 0)
        log_warn("[语音] WAV 头不是标准格式，按原文件发送");

    fp = fopen(wav_path, "rb");
    if (fp == NULL)
    {
        log_error("[语音] 打开录音文件 %s 失败：%s", wav_path, strerror(errno));
        return -1;
    }
    fseek(fp, 0, SEEK_END);
    flen = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (flen <= 44)
    {
        log_error("[语音] 录音文件为空（%ld 字节）\n", flen);
        fclose(fp);
        return -1;
    }
    log_info("[语音] 上传 WAV %ld 字节，约 %.1f 秒", flen, (flen - 44) / 32000.0);

    build_prompt(context, prompt, sizeof(prompt));
    pes = json_quote(prompt);
    if (pes == NULL) { fclose(fp); return -1; }

    /* Base64 后长度: 先补到 3 的倍数再 *4/3, 即 (n+2)/3*4 */
    b64len = ((long long)flen + 2) / 3 * 4;
    /* thinking 默认开启(先思考再答), 语音问答要的是"复述+照数据念", 关掉能省好几秒 */
    plen = snprintf(prefix, sizeof(prefix),
        "{\"model\":\"%s\",\"max_tokens\":300,\"temperature\":0.1,"
        "\"thinking\":{\"type\":\"disabled\"},"
        "\"messages\":[{\"role\":\"user\",\"content\":["
        "{\"type\":\"input_audio\",\"input_audio\":{\"data\":\"",
        ARK_MODEL);
    slen = snprintf(suffix, sizeof(suffix),
        "\",\"format\":\"wav\"}},{\"type\":\"text\",\"text\":%s}]}]}", pes);
    free(pes);
    if (plen <= 0 || slen <= 0 || plen >= (int)sizeof(prefix) || slen >= (int)sizeof(suffix))
    {
        log_error("[语音] 请求体拼接失败（提示词过长）\n");
        fclose(fp);
        return -1;
    }

    hlen = snprintf(head, sizeof(head),
        "POST %s HTTP/1.1\r\nHost: %s\r\nContent-Type: application/json\r\n"
        "Authorization: Bearer %s\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n",
        ARK_PATH, ARK_HOST, ARK_KEY, (long long)plen + b64len + slen);

    mbedtls_net_init(&fd);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);

    ret = mbedtls_net_connect(&fd, ARK_HOST, ARK_PORT, MBEDTLS_NET_PROTO_TCP);
    if (ret) { perr("豆包连接", ret); goto done; }
    ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
            MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret) goto done;
    /* 板端没有 CA 证书, 只能不校验证书; 正式交付应换成带 CA 的校验 */
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &g_ctr_drbg);
    mbedtls_ssl_conf_read_timeout(&conf, 60000);
    ret = mbedtls_ssl_setup(&ssl, &conf);
    if (ret) goto done;
    mbedtls_ssl_set_hostname(&ssl, ARK_HOST);
    /* recv_timeout 才会让上面的 60 秒读超时生效, 避免网络卡住时线程永久挂起 */
    mbedtls_ssl_set_bio(&ssl, &fd, mbedtls_net_send, mbedtls_net_recv,
                        mbedtls_net_recv_timeout);
    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0)
    {
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        perr("豆包握手", ret);
        goto done;
    }
    t_conn = now_ms();

    /* 头 + JSON 前缀 + Base64 流 + JSON 后缀, 不把 1MB 音频堆在内存里 */
    if (ssl_write_all(&ssl, (unsigned char *)head, hlen) < 0) goto done;
    if (ssl_write_all(&ssl, (unsigned char *)prefix, plen) < 0) goto done;
    if (send_b64_file(&ssl, fp, flen) != 0) goto done;
    if (ssl_write_all(&ssl, (unsigned char *)suffix, slen) < 0) goto done;
    fclose(fp);
    fp = NULL;
    t_sent = now_ms();
    log_info("[语音] 音频已上传，等待应答");

    while (total < (int)sizeof(resp) - 1)
    {
        ret = mbedtls_ssl_read(&ssl, (unsigned char *)resp + total, sizeof(resp) - 1 - total);
        if (ret > 0) { total += ret; continue; }
        if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) break;
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        break;
    }
    resp[total] = '\0';
    if (total == 0)
    {
        log_error("[语音] 豆包没有返回数据\n");
        goto done;
    }
    ok = parse_response(resp, total, res);

done:
    /* 各阶段耗时: 连接握手 / 上传 / 等应答, 慢在哪一段一眼看出来 */
    if (t_sent)
    {
        t_recv = now_ms();
        log_info("[语音] 耗时 连接+握手 %lld ms，上传 %lld ms，等应答 %lld ms\n",
                 t_conn - t_start, t_sent - t_conn, t_recv - t_sent);
    }
    if (fp) fclose(fp);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_net_free(&fd);
    return ok;
}

// 初始化随机数源, 先从 RTC 恢复时间, 再联网校准一次并写回 RTC
int voice_ai_init(void)
{
    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_ctr_drbg);
    if (mbedtls_ctr_drbg_seed(&g_ctr_drbg, mbedtls_entropy_func, &g_entropy, NULL, 0) != 0)
        return -1;

    /* 启动先恢复 RTC, 再联网校准并写回; 无电池时每次启动仍以网络时间为准。 */
    rtc_restore_time();
    if (sync_time_from_net() == 0)
        log_info("[时间] 启动校时完成，当前时间 %ld", (long)time(NULL));
    else
        log_warn("[时间] 启动公网校时失败，继续使用板端当前时间");
    return 0;
}

// 释放 mbedtls 上下文, 正常流程不会走到这里
void voice_ai_deinit(void)
{
    mbedtls_ctr_drbg_free(&g_ctr_drbg);
    mbedtls_entropy_free(&g_entropy);
}
