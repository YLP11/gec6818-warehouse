/*
 * 火焰传感器驱动 (GEC6818 / S5P6818)
 * 照光敏驱动框架编写, DO 数字输出接 GPIO
 * 按本模块实测: 检测到火焰时 DO 输出高电平, 1=有火焰, 0=正常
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

/* 火焰 DO 接 GPIOD17 */
#define FLAME_GPIO (PAD_GPIO_D + 17)

static struct cdev gec6818_flame_cdev;
static unsigned int flame_major = 0;
static unsigned int flame_minor = 0;
static dev_t flame_num;
static struct class *gec6818_flame_class;
static struct device *gec6818_flame_device;

// 读一次传感器: 应用层必须读 4 字节(int), 返回值 1=有火焰 0=正常
static ssize_t gec6818_flame_read(struct file *filp, char __user *buf,
                                  size_t len, loff_t *off)
{
    int ret;
    int value;
    if (len != 4)
        return -EINVAL;

    value = gpio_get_value(FLAME_GPIO);
    ret = copy_to_user(buf, &value, len);
    if (ret != 0)
    {
        printk("copy to user error\n");
        return -EFAULT;
    }
    return len;
}

static const struct file_operations gec6818_flame_fops = {
    .owner = THIS_MODULE,
    .read = gec6818_flame_read,
};

// 注册字符设备: 申请设备号 -> cdev -> 自动建 /dev/flame_drv -> 申请 GPIO 并设为输入
// 任何一步失败都跳到对应的 failed_ 标签反向清理, 不留半截资源
static int __init gec6818_flame_init(void)
{
    int ret;
    if (flame_major == 0)
        ret = alloc_chrdev_region(&flame_num, flame_minor, 1, "gec6818_flames");
    else
    {
        flame_num = MKDEV(flame_major, flame_minor);
        ret = register_chrdev_region(flame_num, 1, "gec6818_flames");
    }
    if (ret < 0)
    {
        printk("can not register device number\n");
        return ret;
    }

    cdev_init(&gec6818_flame_cdev, &gec6818_flame_fops);
    ret = cdev_add(&gec6818_flame_cdev, flame_num, 1);
    if (ret < 0)
    {
        printk("can not add cdev\n");
        goto failed_cdev_add;
    }

    gec6818_flame_class = class_create(THIS_MODULE, "gec6818_flame_class");
    if (IS_ERR(gec6818_flame_class))
    {
        ret = PTR_ERR(gec6818_flame_class);
        goto failed_class_create;
    }

    gec6818_flame_device = device_create(gec6818_flame_class, NULL,
                                         flame_num, NULL, "flame_drv");
    if (IS_ERR(gec6818_flame_device))
    {
        ret = PTR_ERR(gec6818_flame_device);
        goto failed_device_create;
    }

    ret = gpio_request(FLAME_GPIO, "flame_gpio");
    if (ret < 0)
    {
        printk("request flame gpio error\n");
        goto failed_request_gpio;
    }
    gpio_direction_input(FLAME_GPIO);
    printk("flame driver loaded on GPIOD17\n");
    return 0;

failed_request_gpio:
    device_destroy(gec6818_flame_class, flame_num);
failed_device_create:
    class_destroy(gec6818_flame_class);
failed_class_create:
    cdev_del(&gec6818_flame_cdev);
failed_cdev_add:
    return ret;
}

// 卸载: 按加载的反向顺序释放 GPIO、设备节点、class、cdev、设备号
static void __exit gec6818_flame_exit(void)
{
    unregister_chrdev_region(flame_num, 1);
    cdev_del(&gec6818_flame_cdev);
    device_destroy(gec6818_flame_class, flame_num);
    class_destroy(gec6818_flame_class);
    gpio_free(FLAME_GPIO);
    printk("flame driver removed\n");
}

module_init(gec6818_flame_init);
module_exit(gec6818_flame_exit);

MODULE_AUTHOR("gec6818");
MODULE_DESCRIPTION("S5P6818 flame sensor driver");
MODULE_VERSION("V1.0");
MODULE_LICENSE("GPL");
