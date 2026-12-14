/*
 * 轻量 MQTT 3.1.1 客户端 (仅 CONNECT / PUBLISH QoS0)
 * 用于 OneNET 物模型上报, 不依赖第三方库
 */
#include "../inc/mqtt.h"
#include "../inc/mqtt_config.h"
#include "../inc/data.h"
#include "../log/log.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>

static int sockfd = -1;

static int mqtt_subscribe_commands(void);

/* 剩余长度编码(MQTT变长字节) */
static int encode_len(unsigned char *buf, int len)
{
    int n = 0;
    do
    {
        unsigned char b = len % 128;
        len /= 128;
        if (len > 0) b |= 0x80;
        buf[n++] = b;
    } while (len > 0);
    return n;
}

/* CONNECT 报文: clientid = 设备名, username = 产品ID, password = token */
static int mqtt_connect(void)
{
    unsigned char buf[512];
    int pos = 0;
    const char *cid = ONENET_DEVICE;
    const char *user = ONENET_PID;
    const char *pass = ONENET_TOKEN;
    int cid_len = strlen(cid), user_len = strlen(user), pass_len = strlen(pass);

    buf[pos++] = 0x10;              /* CONNECT 固定头 */
    int payload_len = 10 + (2 + cid_len) + (2 + user_len) + (2 + pass_len);
    pos += encode_len(buf + pos, payload_len);

    buf[pos++] = 0x00; buf[pos++] = 0x04;  /* 协议名 "MQTT" */
    buf[pos++] = 'M'; buf[pos++] = 'Q'; buf[pos++] = 'T'; buf[pos++] = 'T';
    buf[pos++] = 0x04;              /* 协议级别 3.1.1 */
    buf[pos++] = 0xC2;              /* clean session + username + password */
    buf[pos++] = 0x00; buf[pos++] = 0x3c;  /* keepalive 60s */

    buf[pos++] = cid_len >> 8; buf[pos++] = cid_len & 0xff;
    memcpy(buf + pos, cid, cid_len); pos += cid_len;

    buf[pos++] = user_len >> 8; buf[pos++] = user_len & 0xff;
    memcpy(buf + pos, user, user_len); pos += user_len;

    buf[pos++] = pass_len >> 8; buf[pos++] = pass_len & 0xff;
    memcpy(buf + pos, pass, pass_len); pos += pass_len;

    if (send(sockfd, buf, pos, 0) != pos)
        return -1;

    /* 等 CONNACK (4字节: 0x20 0x02 0x00 code) */
    unsigned char ack[8];
    int n = recv(sockfd, ack, sizeof(ack), 0);
    if (n < 4 || ack[0] != 0x20 || ack[3] != 0x00)
        return -1;
    return 0;
}

// 解析域名 -> 建 TCP -> 发 CONNECT -> 订阅下行主题; 任一步失败返回 -1
int mqtt_init(void)
{
    struct hostent *host = gethostbyname(ONENET_SERVER);
    if (host == NULL)
    {
        log_info("[物联网] OneNET 域名解析失败\n");
        return -1;
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(ONENET_PORT);
    memcpy(&addr.sin_addr, host->h_addr_list[0], host->h_length);

    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0)
        return -1;
    if (connect(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
    {
        log_info("[物联网] 连接 OneNET 失败：%s\n", strerror(errno));
        close(sockfd);
        sockfd = -1;
        return -1;
    }
    if (mqtt_connect() < 0)
    {
        log_info("[物联网] OneNET 登录失败，请检查 Token 和设备信息\n");
        close(sockfd);
        sockfd = -1;
        return -1;
    }
    mqtt_subscribe_commands();     /* 订阅商品库存指令 */
    log_info("[物联网] 已连接 OneNET\n");
    return 0;
}

/* PUBLISH QoS0 到指定 topic */
static int mqtt_publish_to(const char *topic, const char *payload)
{
    if (sockfd < 0) return -1;
    int topic_len = strlen(topic);
    int data_len = strlen(payload);
    /* 剩余长度 = 2(topic len) + topic + payload */
    int rem = 2 + topic_len + data_len;
    unsigned char buf[2048];
    int pos = 0;
    buf[pos++] = 0x30;              /* PUBLISH QoS0 */
    pos += encode_len(buf + pos, rem);
    buf[pos++] = topic_len >> 8; buf[pos++] = topic_len & 0xff;
    memcpy(buf + pos, topic, topic_len); pos += topic_len;
    memcpy(buf + pos, payload, data_len); pos += data_len;
    return (send(sockfd, buf, pos, 0) == pos) ? 0 : -1;
}

/* 属性上报 */
// 属性上报: 自动拼 $sys/产品/设备/thing/property/post
static int mqtt_publish(const char *payload)
{
    char topic[128];
    snprintf(topic, sizeof(topic), "$sys/%s/%s/thing/property/post",
             ONENET_PID, ONENET_DEVICE);
    return mqtt_publish_to(topic, payload);
}

/* ---------------- 下行: 订阅属性下发 ---------------- */

// 订阅货物变更服务调用: 网页调服务后指令从这个主题进来
static int mqtt_subscribe_commands(void)
{
    char topic[128];
    int tl, rem, pos = 0;
    unsigned char buf[192];

    snprintf(topic, sizeof(topic), "$sys/%s/%s/thing/service/goodsCmd/invoke",
             ONENET_PID, ONENET_DEVICE);
    tl = (int)strlen(topic);
    rem = 2 + 2 + tl + 1;           /* 报文ID + topic长度 + topic + QoS */

    buf[pos++] = 0x82;              /* SUBSCRIBE 固定头, 低4位必须为 0010 */
    pos += encode_len(buf + pos, rem);
    buf[pos++] = 0x00; buf[pos++] = 0x01;   /* 报文ID = 1 */
    buf[pos++] = tl >> 8; buf[pos++] = tl & 0xff;
    memcpy(buf + pos, topic, tl); pos += tl;
    buf[pos++] = 0x00;              /* 请求 QoS0 */

    if (send(sockfd, buf, pos, 0) != pos)
        return -1;
    log_info("[物联网] 已订阅设备下发主题：%s\n", topic);
    return 0;
}

// 读满 n 字节; TCP 会短读, 所以必须循环到读够为止
static int read_exact(unsigned char *b, int n)
{
    int got = 0;
    while (got < n)
    {
        int r = (int)recv(sockfd, b + got, n - got, 0);
        if (r <= 0) return -1;
        got += r;
    }
    return 0;
}

// 4 位十六进制字符串转数值, 用于 \uXXXX
static int hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++)
    {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

/* 从 JSON 里取 "key":"字符串", 支持 \" \\ \n 与 \uXXXX(转 UTF-8) */
static int json_get_str(const char *js, const char *key, char *out, int outsz)
{
    char pat[64];
    const char *p;
    int o = 0;

    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(js, pat);
    if (p == NULL) return -1;
    p = strchr(p + strlen(pat), ':');
    if (p == NULL) return -1;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return -1;
    p++;

    while (*p && *p != '"' && o < outsz - 8)
    {
        if (*p == '\\' && p[1])
        {
            p++;
            if (*p == 'u')
            {
                int cp = hex4(p + 1);
                p += 5;
                if (cp < 0) continue;
                if (cp < 0x80)
                    out[o++] = (char)cp;
                else if (cp < 0x800)
                {
                    out[o++] = (char)(0xC0 | (cp >> 6));
                    out[o++] = (char)(0x80 | (cp & 0x3F));
                }
                else
                {
                    out[o++] = (char)(0xE0 | (cp >> 12));
                    out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[o++] = (char)(0x80 | (cp & 0x3F));
                }
                continue;
            }
            switch (*p)
            {
            case 'n': case 'r': case 't': out[o++] = ' '; break;
            case 'b': case 'f': break;
            default: out[o++] = *p; break;
            }
        }
        else
            out[o++] = *p;
        p++;
    }
    out[o] = '\0';
    return 0;
}

/* 取 "id" 原始值(字符串带引号), 用于回执原样带回 */
static int json_get_id(const char *js, char *out, int outsz)
{
    const char *p = strstr(js, "\"id\"");
    int o = 0;

    if (p == NULL) return -1;
    p = strchr(p + 4, ':');
    if (p == NULL) return -1;
    p++;
    while (*p == ' ' || *p == '\t') p++;

    if (*p != '"')                  /* 数字型 id */
    {
        while (*p && *p != ',' && *p != '}' && o < outsz - 1) out[o++] = *p++;
        out[o] = '\0';
        return (o > 0) ? 0 : -1;
    }
    out[o++] = *p++;                /* 字符串型 id, 连引号一起复制 */
    while (*p && *p != '"' && o < outsz - 2) out[o++] = *p++;
    if (*p != '"') return -1;
    out[o++] = '"';
    out[o] = '\0';
    return 0;
}

// QoS1 下行必须回 PUBACK, 否则平台会重发同一条
static int mqtt_puback(int pid)
{
    unsigned char a[4];
    a[0] = 0x40; a[1] = 0x02;
    a[2] = pid >> 8; a[3] = pid & 0xff;
    return (send(sockfd, a, 4, 0) == 4) ? 0 : -1;
}

// 收一帧报文: 只处理 PUBLISH, 取出 cmd 执行, 再回 invoke_reply
// 注意这里是 MQTT 线程在改 goods[], 与界面线程没有加锁, 演示场景够用
static int mqtt_handle_incoming(void)
{
    static unsigned char buf[4096];
    unsigned char hdr, b;
    int rem = 0, mul = 1, type, qos, tl, off;
    char val[2048];

    if (read_exact(&hdr, 1) < 0) return -1;
    do
    {
        if (read_exact(&b, 1) < 0) return -1;
        rem += (b & 0x7F) * mul;
        mul *= 128;
        if (mul > 128 * 128 * 128) return -1;
    } while (b & 0x80);

    if (rem <= 0 || rem > (int)sizeof(buf) - 1) return -1;
    if (read_exact(buf, rem) < 0) return -1;

    type = hdr >> 4;
    if (type != 3) return 0;            /* SUBACK / PINGRESP 等, 忽略 */

    qos = (hdr >> 1) & 0x03;
    tl = (buf[0] << 8) | buf[1];
    if (tl < 0 || tl + 2 > rem) return 0;
    off = 2 + tl;
    if (qos > 0) off += 2;              /* 跳过报文ID */
    if (off >= rem) return 0;

    buf[rem] = '\0';
    if (json_get_str((char *)(buf + off), "cmd", val, sizeof(val)) == 0)
    {
        int ok = data_apply_goods_cmd(val);
        log_info("[物联网] 商品指令%s：%s\n", ok == 0 ? "执行成功" : "执行失败", val);
    }
    /* 同步服务调用必须回执, 否则平台报响应超时 */
    {
        char id[64], topic[128], rep[192];
        if (json_get_id((char *)(buf + off), id, sizeof(id)) == 0)
        {
            snprintf(rep, sizeof(rep), "{\"id\":%s,\"code\":200,\"msg\":\"success\",\"data\":{}}", id);
            snprintf(topic, sizeof(topic), "$sys/%s/%s/thing/service/goodsCmd/invoke_reply",
                     ONENET_PID, ONENET_DEVICE);
            mqtt_publish_to(topic, rep);
            log_info("[物联网] 已回执服务调用，编号 %s\n", id);
        }
    }
    if (qos == 1)
        mqtt_puback((buf[2 + tl] << 8) | buf[3 + tl]);

    return 0;
}

/* 等上报周期的间隙接收下发; 收到就处理, 断链则标记重连 */
static void mqtt_wait(int ms)
{
    fd_set rf;
    struct timeval tv;

    if (sockfd < 0)
    {
        usleep(ms * 1000);
        return;
    }
    FD_ZERO(&rf);
    FD_SET(sockfd, &rf);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;

    if (select(sockfd + 1, &rf, NULL, NULL, &tv) > 0)
    {
        if (mqtt_handle_incoming() < 0)
        {
            log_info("[物联网] 下行连接断开，准备重新连接\n");
            close(sockfd);
            sockfd = -1;
        }
    }
}

// 拼 OneJson 单属性报文并上报, valstr 是已经拼好的 JSON 值
static void report_one(const char *name, const char *valstr)
{
    char payload[1024];
    /* 物模型 OneJson: id必须是字符串, 带version, 否则平台返回2404丢弃 */
    snprintf(payload, sizeof(payload),
             "{\"id\":\"1\",\"version\":\"1.0\",\"params\":{\"%s\":{\"value\":%s}}}",
             name, valstr);
    mqtt_publish(payload);
}

// 上报整数属性, 库位库存就是用它发的
int mqtt_report_int(const char *name, int value)
{
    char v[32];
    snprintf(v, sizeof(v), "%d", value);
    report_one(name, v);
    return 0;
}

// 上报浮点属性: 温湿度固定两位小数
int mqtt_report_float(const char *name, double value)
{
    char v[32];
    snprintf(v, sizeof(v), "%.2f", value);
    report_one(name, v);
    return 0;
}

/* 字符串属性要带引号, 内部引号和反斜杠需转义 */
int mqtt_report_str(const char *name, const char *value)
{
    char v[600];
    int o = 0;

    v[o++] = '"';
    for (int i = 0; value[i] != '\0' && o < (int)sizeof(v) - 8; i++)
    {
        if (value[i] == '"' || value[i] == '\\')
            v[o++] = '\\';
        v[o++] = value[i];
    }
    v[o++] = '"';
    v[o] = '\0';
    report_one(name, v);
    return 0;
}

/* 把全部商品打包成一段字符串上报, 供网页解析成详细表格
 * 格式: 库位,名称,规格,库存,安全线|库位,名称,规格,库存,安全线|...
 * 名称/规格不含逗号和竖线, 故可直接用分隔符 */
int mqtt_report_goods(void)
{
    char list[1536];
    int pos = 0;
    for (int i = 0; i < goods_count; i++)
    {
        int n = snprintf(list + pos, sizeof(list) - pos,
                         "%s,%s,%s,%d,%d|",
                         goods[i].loc, goods[i].name, goods[i].spec,
                         goods[i].stock, goods[i].safe);
        if (n < 0 || n >= (int)(sizeof(list) - pos))
            break;
        pos += n;
    }
    if (pos > 0)
        list[pos - 1] = '\0';   /* 去掉末尾竖线 */

    char payload[1792];
    snprintf(payload, sizeof(payload),
             "{\"id\":\"2\",\"version\":\"1.0\",\"params\":{\"goods_list\":{\"value\":\"%s\"}}}",
             list);
    return mqtt_publish(payload);
}

// 关闭连接并复位描述符
void mqtt_close(void)
{
    if (sockfd >= 0)
    {
        close(sockfd);
        sockfd = -1;
    }
}

// MQTT 线程: 断线就 5 秒后重连, 每轮把所有属性发一遍再等 REPORT_INTERVAL
void *mqtt_thread(void *arg)
{
    (void)arg;
    while (1)
    {
        if (sockfd < 0)
        {
            if (mqtt_init() < 0)
            {
                sleep(5);
                continue;
            }
        }
        /* 上报传感器与低库存 */
        mqtt_report_int("flame", sensor.flame);
        mqtt_report_int("smoke", sensor.smoke);
        mqtt_report_float("temperature", sensor.temperature);
        mqtt_report_float("humidity", sensor.humidity);
        mqtt_report_int("low_stock", low_stock_count);
        mqtt_report_goods();   /* 商品清单(库位/名称/规格/库存/安全线) */
        mqtt_wait(REPORT_INTERVAL * 1000);   /* 间隙接收云端下发 */
    }
    return NULL;
}
