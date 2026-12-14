#ifndef _LCDDEV_H
#define _LCDDEV_H
#include <stdio.h>
#include <stdbool.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <stdio.h>

/* LCD 设备对象，保存 framebuffer 信息和绘图接口。 */
struct LcdDev{
    int fd;                // /dev/fb0 文件描述符
    unsigned int *mptr;    // mmap 后的显存首地址
    int w,h,pix;           // 屏幕宽、高、每像素字节数，实际值由 framebuffer 获取
    int stride;            // 一帧/一行显存字节数
    int map_size;          // mmap 显存字节数
    int yres_virtual;      // 虚拟高度，用于识别双缓冲
    void *fb_base;         // framebuffer 映射首地址
    int draw_offset;       // 当前绘制页的垂直像素偏移
    int pages;             // 显存可用整页数
    int back_page;         // 下一帧绘制页号
    int double_buffer;     // 1=翻页双缓冲，0=单缓冲直写

    // 画实心矩形, 不做越界裁剪
    void (*draw_rect)(int x, int y, int w, int h, unsigned int color);

    // 贴 3 字节 RGB 数据, 右/下超出屏幕会裁剪
    void (*draw_rgb)(int x, int y, char *rgb, int rgbw, int rgbh);
};

// 全局 LCD 对象, create_lcd() 成功后可用
extern struct LcdDev *lcd;

// 打开 /dev/fb0, 取分辨率/stride/页数并 mmap 显存; 失败返回 NULL
struct LcdDev* create_lcd(const char *devname);

// 选后台页作为绘制目标
void lcd_begin_frame(void);

// 提交当前页: 同步后翻页, 单缓冲时只做同步
void lcd_present(void);

// 释放显存映射和 fd
bool destroy_lcd(void);
#endif
