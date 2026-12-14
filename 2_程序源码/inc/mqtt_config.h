#ifndef __MQTT_CONFIG_H__
#define __MQTT_CONFIG_H__

/* ===== OneNET 接入配置: 按你的设备信息填写 ===== */
#define ONENET_SERVER   "mqtts.heclouds.com"   /* 接入域名 */
#define ONENET_PORT     1883                   /* 非加密端口, 走 TLS 要换 8883 并改代码 */
#define ONENET_PID      "7i10ninl9g"           /* 产品 ID */
#define ONENET_DEVICE   "dev1"                 /* 设备名, MQTT clientid 用它 */

/* token 用 tools/gen_token.py 生成后填这里(很长的一整行), 注意 et 是过期时间戳, 过期要重新生成 */
#define ONENET_TOKEN    "在这里填tools/gen_token.py生成的token"

/* 上报周期(秒): 每轮把所有属性发一遍, 改大可以降低平台流量 */
#define REPORT_INTERVAL 2


#endif
