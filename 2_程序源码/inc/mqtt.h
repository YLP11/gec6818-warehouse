#ifndef __MQTT_H__
#define __MQTT_H__

/* 初始化MQTT连接(阻塞, 失败返回-1) */
int mqtt_init(void);

/* 上报一条数据流: 数据流名 -> 整数值 */
int mqtt_report_int(const char *name, int value);

/* 上报一条数据流: 数据流名 -> 浮点值 */
int mqtt_report_float(const char *name, double value);

/* 上报一条字符串属性, 自动加引号并转义 */
int mqtt_report_str(const char *name, const char *value);

/* 上报完整商品清单: 库位,名称,规格,库存,安全线|... */
int mqtt_report_goods(void);

/* 关闭连接 */
void mqtt_close(void);

/* MQTT 后台线程入口: 周期性上报传感器和库存 */
void *mqtt_thread(void *arg);

#endif
