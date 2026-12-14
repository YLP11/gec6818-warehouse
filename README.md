# 基于 GEC6818 的后仓安全库存管理系统

以 GEC6818 ARM 板为边缘网关的超市后仓监测与库存管理系统。板端本地完成环境感知、人机交互、库存管理与告警，通过 MQTT 接入 OneNET 上云，并提供 Web 看板与语音问 AI。

## 功能

- 环境采集：火焰、烟雾、DHT11 温湿度，异常时蜂鸣器告警
- 图形界面：800×480 framebuffer，三页双缓冲，触摸操作
- 库存管理：商品增删改查、入库出库、低库存与安全线联动
- 数据上云：MQTT 周期上报环境与库存，云端下发商品指令并回执
- Web 看板：环境/库存可视化、远程编辑商品
- 语音问 AI：板端录音经火山方舟豆包音频理解，返回问题复述与回答

## 目录

```
1_项目书/     项目文档（.lake 格式）
2_程序源码/   板端程序、驱动、Web 前端
  ├─ src/     应用层源码
  ├─ inc/     头文件，配置集中在 mqtt_config.h、voice_ai.c
  ├─ driver/  传感器内核驱动
  ├─ build/   mbedTLS 源码与预编译静态库
  ├─ third_party/  cJSON、mbedTLS 源码包
  ├─ tools/   mbedTLS 编译脚本
  └─ web/     Web 看板（index.html + server.js/server.py）
3_开发资料/   芯片手册、底板原理图、烧录工具
4_视频资料/   代码讲解与演示视频
```

## 硬件接线

| 传感器 | 设备节点 | GPIO |
| --- | --- | --- |
| 火焰 | /dev/flame_drv | GPIOD17 |
| 烟雾 | /dev/smoke_drv | GPIOD16（CON3-3） |
| DHT11 | /dev/dht11 | GPIOD15 |
| 蜂鸣器 | /dev/beep | 板载 misc 设备 |

## 编译与运行

编译环境为 ARM Linux 交叉工具链，路径按本机实际修改 Makefile 顶部的 `CROSS` / `KERNELDIR` / `CROSS_COMPILE`。

```bash
cd 2_程序源码

# 1. 编译驱动（需已编译好的内核源码树）
cd driver && make && cd ..

# 2. 编译主程序（mbedTLS 静态库缺失时会自动从 third_party 解压并编译）
make

# 3. 加载驱动并运行（开发板上）
insmod flame_drv.ko
insmod smoke_drv.ko
insmod dht11_drv.ko
./main
```

## 配置（重要）

源码中的 API Key 与 OneNET token 已替换为占位符，运行前必须填入自己的值，否则联网功能不可用：

- `src/voice_ai.c` 的 `ARK_KEY`：火山方舟控制台申请的 API Key
- `inc/mqtt_config.h` 的 `ONENET_TOKEN`：按 OneNET 2018-10-31 算法生成的 token，填产品 ID、设备名、accessKey 和过期时间 et（Unix 时间戳）后计算 sign

注意：这两个密钥一旦提交到公开仓库就会被扫描盗用。请只在本地填写，不要提交含真实密钥的改动。

## Web 看板

`web/index.html` 前端直连 OneNET 查询设备属性、下发商品指令。本地可用 `web/server.js`（静态服务）或 `web/server.py`（带属性查询代理）启动。

## 说明

- 当前 TLS 使用 `MBEDTLS_SSL_VERIFY_NONE`，正式交付应加载 CA 证书并改为校验模式。
- 视频资料较大（约 95 MB），克隆时若不需要可用 GitHub LFS 或稀疏检出处理。
