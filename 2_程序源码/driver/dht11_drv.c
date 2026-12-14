/* DHT11 温湿度驱动, DATA 接 GPIOD15
 * read() 返回 8 字节: float 温度 + float 湿度 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/cdev.h>
#include <linux/fs.h>
#include <linux/errno.h>
#include <linux/uaccess.h>
#include <linux/device.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include "cfg_type.h"

#define DHT_DATA (PAD_GPIO_D + 15)

static struct cdev dht11_cdev;
static dev_t dht11_dev_num;
static struct class *dht11_class;
static struct device *dht11_device;

/* 单总线读一个字节 */
static unsigned char get_byte(void)
{
    int i, k;
    unsigned char ret = 0;

    for (k = 0; k < 8; k++) {
        i = 0;
        while (!gpio_get_value(DHT_DATA)) {
            if (++i > 120) break;
            udelay(1);
        }
        udelay(22);
        ret <<= 1;
        if (gpio_get_value(DHT_DATA)) ret |= 1;
        i = 0;
        while (gpio_get_value(DHT_DATA)) {
            if (++i > 200) break;
            udelay(1);
        }
    }
    return ret;
}

/* 采样一次: 成功写 temp/humi 并返回 0, 失败返回负错误码 */
static int dht11_sample(float *temp, float *humi)
{
    unsigned char d[5] = {0};
    unsigned long flags;
    int i;

    gpio_direction_output(DHT_DATA, 0);
    gpio_set_value(DHT_DATA, 0);
    mdelay(20);                      /* 起始信号: 拉低 20ms */

    local_irq_save(flags);           /* 读数据期间关中断, 保证时序 */
    gpio_set_value(DHT_DATA, 1);
    udelay(30);
    gpio_direction_input(DHT_DATA);
    udelay(10);

    if (gpio_get_value(DHT_DATA)) {  /* 传感器无响应 */
        local_irq_restore(flags);
        return -EAGAIN;
    }
    i = 0;
    while (!gpio_get_value(DHT_DATA)) {
        if (++i > 160) break;
        udelay(1);
    }
    i = 0;
    while (gpio_get_value(DHT_DATA)) {
        if (++i > 160) break;
        udelay(1);
    }
    for (i = 0; i < 5; i++) d[i] = get_byte();
    local_irq_restore(flags);

    if ((unsigned char)(d[0] + d[1] + d[2] + d[3]) != d[4])
        return -EAGAIN;              /* 校验和错误 */

    *humi = d[0] + d[1] / 10.0f;
    *temp = d[2] + d[3] / 10.0f;
    return 0;
}

// open/release 没有需要做的事, 保留空实现即可
static int dht11_open(struct inode *inode, struct file *filp)
{
    return 0;
}

static int dht11_release(struct inode *inode, struct file *filp)
{
    return 0;
}

// 应用层读 8 字节: 前 4 字节 float 温度, 后 4 字节 float 湿度
// 采样失败直接返回负错误码, 应用层会按"没读到"处理
static ssize_t dht11_read(struct file *filp, char __user *buf,
                          size_t count, loff_t *ppos)
{
    float v[2];
    int ret;

    if (count < sizeof(v)) return -EINVAL;
    ret = dht11_sample(&v[0], &v[1]);
    if (ret < 0) return ret;
    if (copy_to_user(buf, v, sizeof(v))) return -EFAULT;
    return sizeof(v);
}

static const struct file_operations dht11_fops = {
    .owner = THIS_MODULE,
    .open = dht11_open,
    .release = dht11_release,
    .read = dht11_read,
};

// 注册 /dev/dht11; GPIO 先设为输出高电平(总线空闲态)
static int __init dht11_init(void)
{
    int ret;

    ret = alloc_chrdev_region(&dht11_dev_num, 0, 1, "dht11");
    if (ret < 0) {
        printk("dht11: alloc chrdev failed\n");
        return ret;
    }
    cdev_init(&dht11_cdev, &dht11_fops);
    ret = cdev_add(&dht11_cdev, dht11_dev_num, 1);
    if (ret < 0) goto cdev_err;

    dht11_class = class_create(THIS_MODULE, "dht11_class");
    if (IS_ERR(dht11_class)) {
        ret = PTR_ERR(dht11_class);
        goto class_err;
    }
    dht11_device = device_create(dht11_class, NULL, dht11_dev_num,
                                 NULL, "dht11");
    if (IS_ERR(dht11_device)) {
        ret = PTR_ERR(dht11_device);
        goto device_err;
    }

    ret = gpio_request(DHT_DATA, "dht11_data");
    if (ret != 0) {
        printk("dht11: request GPIOD15 error\n");
        goto gpio_err;
    }
    gpio_direction_output(DHT_DATA, 1);

    printk("dht11 driver loaded on GPIOD15 (/dev/dht11)\n");
    return 0;

gpio_err:
    device_destroy(dht11_class, dht11_dev_num);
device_err:
    class_destroy(dht11_class);
class_err:
    cdev_del(&dht11_cdev);
cdev_err:
    unregister_chrdev_region(dht11_dev_num, 1);
    return ret;
}

// 卸载: 释放 GPIO、设备节点、class、cdev、设备号
static void __exit dht11_exit(void)
{
    gpio_free(DHT_DATA);
    device_destroy(dht11_class, dht11_dev_num);
    class_destroy(dht11_class);
    cdev_del(&dht11_cdev);
    unregister_chrdev_region(dht11_dev_num, 1);
    printk("dht11 driver unloaded\n");
}

module_init(dht11_init);
module_exit(dht11_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("DHT11 driver for GEC6818 on GPIOD15");
