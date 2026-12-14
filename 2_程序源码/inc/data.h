#ifndef __DATA_H__
#define __DATA_H__

#include <stdbool.h>

#define ITEM_MAX   16   // 最多能录入的商品数
#define ALARM_MAX  8    // 告警环形缓冲区大小
#define NAME_LEN   24
#define LOC_LEN    12

// 一个商品: 名称/规格/库位 + 当前库存 + 安全线
typedef struct {
    int id;
    char name[NAME_LEN];
    char spec[NAME_LEN];
    char loc[LOC_LEN];
    int stock;
    int safe;
} Goods;

// 传感器读数: 火焰/烟雾是 0/1, 温湿度来自 DHT11
typedef struct {
    int smoke;
    int flame;
    float temperature;
    float humidity;
} Sensor;

// 一条告警: 时间 + 类型 + 级别 + 描述
typedef struct {
    char time[16];
    char type[16];
    char level[16];
    char desc[64];
} Alarm;

extern Goods goods[ITEM_MAX];
extern int goods_count;
extern Sensor sensor;
extern Alarm alarms[ALARM_MAX];
extern int alarm_count;   // 累计写入条数(环形, 不是当前条数)
extern int low_stock_count;
extern volatile int env_rev;     // 温湿度变化计数, UI 靠它判断要不要重绘
extern volatile int goods_rev;   // 库存/商品变化计数

/* 板端语音问答(首页显示), ai_seq 变化即表示有新内容 */
extern char ai_question[256];
extern char ai_text[512];
extern volatile int ai_seq;
void data_set_ai_qa(const char *q, const char *a);

/* 云端下发的商品操作命令: SET|库位,库存 / ADD|库位,名称,规格,库存,安全线 / DEL|库位 */
int  data_apply_goods_cmd(const char *cmd);

void data_init(void);
void data_refresh_sensors(void);
int  data_find_goods(const char *name);
bool data_is_fire_alarm(void);
bool data_inbound(int idx, int qty);
bool data_outbound(int idx, int qty);
int  data_add_goods(const char *name, const char *spec, const char *loc);
bool data_del_goods(int idx);
void data_add_alarm(const char *type, const char *level, const char *desc);
const char *data_now(void);

/* 语音: 返回 1 表示收到新回答, 0 表示没有新内容 */
int data_poll_voice(void);

#endif
