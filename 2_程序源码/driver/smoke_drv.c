/*
 * 烟雾传感器驱动 (GEC6818 / S5P6818)
 * 照光敏驱动框架编写, DO 数字输出接 GPIO
 * MQ-2 超标时 DO 输出高电平: 1=烟雾超标, 0=正常
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/cdev.h>
#include <linux/fs.h>
#include <linux/errno.h>
#include <linux/uaccess.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/gpio.h>
#include "cfg_type.h"
#include <linux/ioport.h>
#include <linux/delay.h>
#include <linux/time.h>

/* 烟雾 DO 接 GPIOD16 (CON3-3), 按实际接线改这里的数字 */
#define SMOKE_GPIO (PAD_GPIO_D + 16)

static struct cdev gec6818_smoke_cdev;
static unsigned int smoke_major = 0;
static unsigned int smoke_minor = 0;
static dev_t smoke_num;
static struct class *gec6818_smoke_class;
static struct device *gec6818_smoke_device;

// 读一次传感器: 应用层必须读 4 字节(int), 返回值 1=烟雾报警 0=正常
static ssize_t gec6818_smoke_read(struct file *filp, char __user *buf,
                                  size_t len, loff_t *off)
{
    int ret;
    int value;
    if (len != 4)
        return -EINVAL;

    value = gpio_get_value(SMOKE_GPIO);
    ret = copy_to_user(buf, &value, len);
    if (ret != 0)
    {
        printk("copy to user error\n");
        return -EFAULT;
    }
    return len;
}

static const struct file_operations gec6818_smoke_fops = {
    .owner = THIS_MODULE,
    .read = gec6818_smoke_read,
};

// 注册字符设备并建 /dev/smoke_drv 节点, 最后把 GPIO 设为输入
static int __init gec6818_smoke_init(void)
{
    int ret;
    if (smoke_major == 0)
        ret = alloc_chrdev_region(&smoke_num, smoke_minor, 1, "gec6818_smokes");
    else
    {
        smoke_num = MKDEV(smoke_major, smoke_minor);
        ret = register_chrdev_region(smoke_num, 1, "gec6818_smokes");
    }
    if (ret < 0)
    {
        printk("can not register device number\n");
        return ret;
    }

    cdev_init(&gec6818_smoke_cdev, &gec6818_smoke_fops);
    ret = cdev_add(&gec6818_smoke_cdev, smoke_num, 1);
    if (ret < 0)
    {
        printk("can not add cdev\n");
        goto failed_cdev_add;
    }

    gec6818_smoke_class = class_create(THIS_MODULE, "gec6818_smoke_class");
    if (IS_ERR(gec6818_smoke_class))
    {
        ret = PTR_ERR(gec6818_smoke_class);
        goto failed_class_create;
    }

    gec6818_smoke_device = device_create(gec6818_smoke_class, NULL,
                                         smoke_num, NULL, "smoke_drv");
    if (IS_ERR(gec6818_smoke_device))
    {
        ret = PTR_ERR(gec6818_smoke_device);
        goto failed_device_create;
    }

    ret = gpio_request(SMOKE_GPIO, "smoke_gpio");
    if (ret < 0)
    {
        printk("request smoke gpio error\n");
        goto failed_request_gpio;
    }
    gpio_direction_input(SMOKE_GPIO);
    printk("smoke driver loaded on GPIOD16\n");
    return 0;

failed_request_gpio:
    device_destroy(gec6818_smoke_class, smoke_num);
failed_device_create:
    class_destroy(gec6818_smoke_class);
failed_class_create:
    cdev_del(&gec6818_smoke_cdev);
failed_cdev_add:
    return ret;
}

// 卸载: 释放 GPIO、设备节点、class、cdev 和设备号
static void __exit gec6818_smoke_exit(void)
{
    unregister_chrdev_region(smoke_num, 1);
    cdev_del(&gec6818_smoke_cdev);
    device_destroy(gec6818_smoke_class, smoke_num);
    class_destroy(gec6818_smoke_class);
    gpio_free(SMOKE_GPIO);
    printk("smoke driver removed\n");
}

module_init(gec6818_smoke_init);
module_exit(gec6818_smoke_exit);

MODULE_AUTHOR("gec6818");
MODULE_DESCRIPTION("S5P6818 smoke sensor driver");
MODULE_VERSION("V1.0");
MODULE_LICENSE("GPL");
