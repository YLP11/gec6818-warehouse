#include "../inc/data.h"
#include "../log/log.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

/* 1=读驱动设备 */
#define USE_DRIVER 1
#define FLAME_DEV  "/dev/flame_drv"
#define SMOKE_DEV  "/dev/smoke_drv"
#define HUMIDITY_DEV "/dev/dht11"

Goods goods[ITEM_MAX] = {
    {1, "矿泉水", "550mL x 24", "A01", 20, 5},
    {2, "方便面", "袋装 x 20",  "A02", 8,  5},
    {3, "洗衣液", "2L x 6",     "B01", 3,  5},
    {4, "纸巾",   "抽纸 x 30",  "B02", 30, 5},
};
int goods_count = 4;

Sensor sensor = {0};
Alarm alarms[ALARM_MAX];
int alarm_count = 0;
int low_stock_count = 0;
volatile int env_rev = 0;
volatile int goods_rev = 0;

char ai_question[256] = "";
char ai_text[512] = "";
volatile int ai_seq = 0;

// 写入一次问答: 问题和回答一起更新, ai_seq+1 通知界面刷新
void data_set_ai_qa(const char *q, const char *a)
{
    if (a == NULL) return;
    snprintf(ai_question, sizeof(ai_question), "%s", q ? q : "");
    snprintf(ai_text, sizeof(ai_text), "%s", a);
    ai_seq++;
    log_info("[数据] 问答已更新：问题 %d 字节，回答 %d 字节，版本 %d\n",
             (int)strlen(ai_question), (int)strlen(ai_text), ai_seq);
}

static int flame_fd = -1;
static int smoke_fd = -1;
static int humidity_fd = -1;
static time_t last_humidity_poll = 0;
static int prev_alarm = 0;

// 当前时间 HH:MM:SS, 固定按东八区算, 不依赖板端 TZ 配置
const char *data_now(void)
{
    static char buf[16];
    time_t t = time(NULL) + 8 * 60 * 60;
    struct tm tm;
    gmtime_r(&t, &tm);
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

// 统计低于安全线的商品数, 供平台 low_stock 上报和首页显示
static void count_low_stock(void)
{
    int n = 0;
    for (int i = 0; i < goods_count; i++)
        if (goods[i].stock < goods[i].safe)
            n++;
    low_stock_count = n;
}

// 打开火焰、烟雾、温湿度三个驱动设备; 打不开只影响对应数据, 程序照常跑
void data_init(void)
{
    count_low_stock();
    if (USE_DRIVER)
    {
        flame_fd = open(FLAME_DEV, O_RDONLY);
        smoke_fd = open(SMOKE_DEV, O_RDONLY);
        humidity_fd = open(HUMIDITY_DEV, O_RDONLY);
    }
    data_add_alarm("系统", "信息", "系统启动完成");
}

// 读一个开关量驱动: 返回 0 或 1, 读失败按 0 处理
static int read_sensor(int fd)
{
    int value = 0;
    if (fd < 0) return 0;
    if (read(fd, &value, 4) == 4) return value ? 1 : 0;
    return 0;
}

// DHT11 读温湿度: 驱动一次返回 float[2]={温度,湿度}
// 限每 2 秒读一次, 传感器本身刷新慢, 读太勤会拿到旧值; 超范围的值直接丢掉
static void read_humidity(void)
{
    float v[2];
    int ret;
    time_t now = time(NULL);

    if (humidity_fd < 0 || now - last_humidity_poll < 2) return;
    last_humidity_poll = now;

    ret = read(humidity_fd, v, sizeof(v));
    if (ret != (int)sizeof(v)) return;
    if (v[0] < -40 || v[0] > 80 || v[1] < 0 || v[1] > 100) return;

    if (sensor.temperature != v[0] || sensor.humidity != v[1])
    {
        sensor.temperature = v[0];
        sensor.humidity = v[1];
        env_rev++;
    }
}

// 界面每轮调用: 刷新火焰/烟雾/温湿度, 火警只在上跳那一刻记一条告警
void data_refresh_sensors(void)
{
#if USE_DRIVER
    sensor.flame = read_sensor(flame_fd);
    sensor.smoke = read_sensor(smoke_fd);
    read_humidity();
#endif
    /* 火警由正常变告警时, 记录一次 */
    int alarm = data_is_fire_alarm();
    if (alarm && !prev_alarm)
        data_add_alarm("火情", "高危", "烟雾或火焰已触发，已暂停出库");
    prev_alarm = alarm;
}

// 按商品名查下标, 找不到返回 -1
int data_find_goods(const char *name)
{
    for (int i = 0; i < goods_count; i++)
        if (strcmp(goods[i].name, name) == 0)
            return i;
    return -1;
}

// 火警判定: 烟雾和火焰同时为 1 才算, 单独一路触发只提示不锁出库
bool data_is_fire_alarm(void)
{
    //任一触发就算报警(原来是 && 要求两个同时, 单个传感器失灵会漏报)
    return (sensor.smoke != 0 || sensor.flame != 0);
}

// 入库: 只要求下标有效、数量大于 0
bool data_inbound(int idx, int qty)
{
    if (idx < 0 || idx >= goods_count || qty <= 0)
        return false;
    goods[idx].stock += qty;
    count_low_stock();
    char desc[64];
    snprintf(desc, sizeof(desc), "%s +%d", goods[idx].name, qty);
    data_add_alarm("入库", "信息", desc);
    return true;
}

// 出库: 额外要求库存够、且当前没有火警
bool data_outbound(int idx, int qty)
{
    if (idx < 0 || idx >= goods_count || qty <= 0)
        return false;
    if (qty > goods[idx].stock)
        return false;
    if (data_is_fire_alarm())
        return false;
    goods[idx].stock -= qty;
    count_low_stock();
    char desc[64];
    snprintf(desc, sizeof(desc), "%s -%d", goods[idx].name, qty);
    data_add_alarm("出库", "信息", desc);
    return true;
}

// 新增商品: 名称不能为空也不能重名, 新商品库存从 0 开始、安全线默认 5
int data_add_goods(const char *name, const char *spec, const char *loc)
{
    if (goods_count >= ITEM_MAX)
        return -1;
    if (name[0] == '\0' || data_find_goods(name) >= 0)
        return -1;
    Goods *g = &goods[goods_count];
    memset(g, 0, sizeof(*g));
    g->id = goods_count + 1;
    snprintf(g->name, NAME_LEN, "%s", name);
    snprintf(g->spec, NAME_LEN, "%s", spec);
    snprintf(g->loc, LOC_LEN, "%s", loc);
    g->stock = 0;
    g->safe = 5;
    goods_count++;
    count_low_stock();
    char desc[64];
    snprintf(desc, sizeof(desc), "新增 %s", name);
    data_add_alarm("商品", "信息", desc);
    return goods_count - 1;
}

// 删除商品: 后面的元素前移保持数组连续, 末尾清空
bool data_del_goods(int idx)
{
    if (idx < 0 || idx >= goods_count)
        return false;
    char desc[64];
    snprintf(desc, sizeof(desc), "删除 %s", goods[idx].name);
    /* 后面的元素前移, 保持连续 */
    for (int i = idx; i < goods_count - 1; i++)
        goods[i] = goods[i + 1];
    goods_count--;
    memset(&goods[goods_count], 0, sizeof(Goods));
    count_low_stock();
    data_add_alarm("商品", "信息", desc);
    return true;
}

/* 云端下发商品命令: SET|loc,stock  ADD|loc,name,spec,stock,safe  DEL|loc
 * 按库位定位, 成功返回 0, 失败返回 -1 */
int data_apply_goods_cmd(const char *cmd)
{
    char op[8], rest[256];
    const char *bar;
    int i;

    if (cmd == NULL || cmd[0] == '\0') return -1;
    bar = strchr(cmd, '|');
    if (bar == NULL) return -1;
    snprintf(op, sizeof(op), "%.*s", (int)(bar - cmd), cmd);
    snprintf(rest, sizeof(rest), "%s", bar + 1);

    if (strcmp(op, "SET") == 0)
    {
        char loc[LOC_LEN];
        int stock;
        if (sscanf(rest, "%11[^,],%d", loc, &stock) != 2) return -1;
        for (i = 0; i < goods_count; i++)
            if (strcmp(goods[i].loc, loc) == 0) break;
        if (i >= goods_count || stock < 0) return -1;
        goods[i].stock = stock;
    }
    else if (strcmp(op, "ADD") == 0)
    {
        char loc[LOC_LEN], name[NAME_LEN], spec[NAME_LEN];
        int stock, safe;
        if (sscanf(rest, "%11[^,],%23[^,],%23[^,],%d,%d",
                   loc, name, spec, &stock, &safe) != 5) return -1;
        if (goods_count >= ITEM_MAX || stock < 0 || safe < 0) return -1;
        for (i = 0; i < goods_count; i++)
            if (strcmp(goods[i].loc, loc) == 0) break;
        if (i < goods_count) return -1;              /* 库位已存在 */
        Goods *g = &goods[goods_count];
        memset(g, 0, sizeof(*g));
        g->id = goods_count + 1;
        snprintf(g->name, NAME_LEN, "%s", name);
        snprintf(g->spec, NAME_LEN, "%s", spec);
        snprintf(g->loc, LOC_LEN, "%s", loc);
        g->stock = stock;
        g->safe = safe;
        goods_count++;
    }
    else if (strcmp(op, "DEL") == 0)
    {
        char loc[LOC_LEN];
        snprintf(loc, sizeof(loc), "%s", rest);
        for (i = 0; i < goods_count; i++)
            if (strcmp(goods[i].loc, loc) == 0) break;
        if (i >= goods_count) return -1;
        if (!data_del_goods(i)) return -1;
        return 0;                                    /* data_del_goods 已触发 */
    }
    else
        return -1;

    count_low_stock();
    goods_rev++;
    return 0;
}

// 追加一条告警; 数组是环形的, 满了就覆盖最老的一条
// 注意 alarm_count 是累计条数, 不是当前条数, 取下标要自己 % ALARM_MAX
void data_add_alarm(const char *type, const char *level, const char *desc)
{
    int slot = alarm_count % ALARM_MAX;
    snprintf(alarms[slot].time, sizeof(alarms[slot].time), "%s", data_now());
    snprintf(alarms[slot].type, sizeof(alarms[slot].type), "%s", type);
    snprintf(alarms[slot].level, sizeof(alarms[slot].level), "%s", level);
    snprintf(alarms[slot].desc, sizeof(alarms[slot].desc), "%s", desc);
    alarm_count++;
}

// 取语音线程留下的结果文件: 有 /tmp/ai_answer 就说明一轮问答结束
// 返回 1 表示拿到新回答(界面要切回首页), 0 表示还没好
int data_poll_voice(void)
{
    const char *anspath = "/tmp/ai_answer";
    const char *askpath = "/tmp/voice_ask";

    /* voicectl 先写 ask 再写 answer, answer 在就说明这一轮齐了 */
    FILE *fa = fopen(anspath, "r");
    if (fa != NULL)
    {
        char ans[512] = "";
        size_t got = fread(ans, 1, sizeof(ans) - 1, fa);
        ans[got] = '\0';
        fclose(fa);
        remove(anspath);

        char ask[256] = "";
        FILE *fq = fopen(askpath, "r");
        if (fq != NULL)
        {
            if (fgets(ask, sizeof(ask), fq) == NULL)
                ask[0] = '\0';
            fclose(fq);
        }
        remove(askpath);

        int n = (int)strlen(ans);
        while (n > 0 && (ans[n - 1] == '\n' || ans[n - 1] == '\r' || ans[n - 1] == ' '))
            ans[--n] = '\0';
        n = (int)strlen(ask);
        while (n > 0 && (ask[n - 1] == '\n' || ask[n - 1] == '\r'))
            ask[--n] = '\0';

        if (ask[0] != '\0')
        {
            char desc[72];
            snprintf(desc, sizeof(desc), "语音: %s", ask);
            data_add_alarm("语音", "信息", desc);
        }

        if (ans[0] != '\0')
        {
            data_set_ai_qa(ask, ans);
            return 1;                      /* 新回答到达, 切回首页 */
        }
    }
    return 0;
}
