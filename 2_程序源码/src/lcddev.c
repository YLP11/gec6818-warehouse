#include "../inc/lcddev.h"
#include "../log/log.h"
#include <string.h>
#include <errno.h>
struct LcdDev *lcd = NULL;


// 在 lcd 上绘制实心矩形; 这里不做越界裁剪, 调用方要保证 x+w<=屏宽、y+h<=屏高
void  draw_rect(int x, int y, int w, int h, unsigned int color)
{
    //在x=200，y=300位置显示100x100矩形框
    unsigned int *p=lcd->mptr+y*lcd->w+x;
    for(int i=0; i<h; i++)
    {
        for(int j=0; j<w; j++)
        {
            p[j] =color;
        }
        //p移动到下一行
        p+=lcd->w;
    }
}

// 把 3 字节 RGB 像素贴到 lcd 指定位置, 右边和下边超出屏幕的部分会被裁掉
// 行偏移必须用 stride/4 算, 否则双缓冲时会画到错误的页上
void draw_rgb(int x, int y, char *rgb, int rgbw, int rgbh)
{
    if (lcd == NULL || rgb == NULL || x < 0 || y < 0 || rgbw <= 0 || rgbh <= 0)
        return;

    int dw = (x + rgbw > lcd->w) ? (lcd->w - x) : rgbw;
    int dh = (y + rgbh > lcd->h) ? (lcd->h - y) : rgbh;
    unsigned char *src = (unsigned char *)rgb;

    for (int i = 0; i < dh; i++)
    {
        unsigned int *dst = lcd->mptr + (y + i) * (lcd->stride / 4) + x;
        for (int j = 0; j < dw; j++)
        {
            unsigned char *p = src + (i * rgbw + j) * 3;
            dst[j] = (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
                     ((unsigned int)p[2] << 16);
        }
    }
}


// 打开 framebuffer, 取得分辨率/stride/页数, 映射显存并注册绘图函数
struct LcdDev *create_lcd(const char *devname)
{
    if (lcd != NULL)
        return lcd;

    struct LcdDev *dev = calloc(1, sizeof(struct LcdDev));
    if (dev == NULL)
        return NULL;

    dev->fd = open(devname, O_RDWR);
    if (dev->fd < 0)
    {
        log_error("[显示] 打开 %s 失败：%s", devname, strerror(errno));
        free(dev);
        return NULL;
    }

    struct fb_var_screeninfo vinfo;
    if (ioctl(dev->fd, FBIOGET_VSCREENINFO, &vinfo) != 0)
    {
        log_error("[显示] 读取 LCD 属性失败：%s", strerror(errno));
        close(dev->fd);
        free(dev);
        return NULL;
    }

    dev->w = vinfo.xres;
    dev->h = vinfo.yres;
    dev->pix = vinfo.bits_per_pixel / 8;
    dev->yres_virtual = vinfo.yres_virtual;
    dev->stride = vinfo.xres_virtual * dev->pix;
    dev->map_size = vinfo.yres_virtual * dev->stride;
    if (dev->pix != 4 || dev->stride < dev->w * 4)
    {
        log_error("[显示] 不支持的 framebuffer：%dx%d，%d bpp，stride=%d",
                  dev->w, dev->h, vinfo.bits_per_pixel, dev->stride);
        close(dev->fd);
        free(dev);
        return NULL;
    }

    dev->fb_base = mmap(NULL, dev->map_size, PROT_READ | PROT_WRITE,
                        MAP_SHARED, dev->fd, 0);
    if (dev->fb_base == MAP_FAILED)
    {
        log_error("[显示] 映射 LCD 显存失败：%s", strerror(errno));
        close(dev->fd);
        free(dev);
        return NULL;
    }

    /* 显存够两页就翻页双缓冲, 否则退回单缓冲直写。 */
    dev->pages = dev->yres_virtual / dev->h;
    if (dev->pages < 1)
        dev->pages = 1;
    dev->double_buffer = dev->pages >= 2;
    dev->back_page = 0;
    dev->draw_offset = 0;
    dev->mptr = dev->fb_base;

    /* 清空整块显存, 避免首帧前露出上一程序的残留画面。 */
    memset(dev->fb_base, 0, dev->map_size);

    dev->draw_rect = draw_rect;
    dev->draw_rgb = draw_rgb;
    lcd = dev;

    /* 先把显示窗口对到最后一页, 首帧画在第 0 页再切过去, 第一帧也不闪。 */
    {
        int start = dev->double_buffer ? (dev->pages - 1) * dev->h : 0;
        int ok;

        vinfo.xoffset = 0;
        vinfo.yoffset = (unsigned int)start;
#ifdef FB_ACTIVATE_NOW
        vinfo.activate = FB_ACTIVATE_NOW;
#endif
        ok = (ioctl(dev->fd, FBIOPAN_DISPLAY, &vinfo) == 0);
        /* 有些驱动接受 ioctl 但不移动显示窗口, 读回确认一次 */
        if (ok && ioctl(dev->fd, FBIOGET_VSCREENINFO, &vinfo) == 0 &&
            vinfo.yoffset != (unsigned int)start)
            ok = 0;
        if (!ok)
        {
            if (dev->double_buffer)
            {
                log_warn("[显示] 驱动不支持翻页，改用单缓冲直写");
                dev->double_buffer = 0;
            }
            /* 把显示窗口拉回第 0 页, 单缓冲时画面才看得见 */
            vinfo.xoffset = 0;
            vinfo.yoffset = 0;
            ioctl(dev->fd, FBIOPAN_DISPLAY, &vinfo);
        }
    }
#ifdef FBIOBLANK
    if (ioctl(lcd->fd, FBIOBLANK, FB_BLANK_UNBLANK) != 0)
        log_warn("[显示] 点亮屏幕失败：%s", strerror(errno));
#endif

    log_info("[显示] framebuffer：%dx%d，虚拟 %dx%d，stride=%d，%d bpp，%d 页%s",
             lcd->w, lcd->h, vinfo.xres_virtual, lcd->yres_virtual,
             lcd->stride, vinfo.bits_per_pixel, lcd->pages,
             lcd->double_buffer ? "，翻页双缓冲" : "，单缓冲直写");
    return lcd;
}

/* 选后台页作为绘制目标, 画的过程不会显示出来。 */
void lcd_begin_frame(void)
{
    if (lcd == NULL || lcd->fb_base == NULL)
        return;
    if (!lcd->double_buffer)
    {
        lcd->draw_offset = 0;
        lcd->mptr = lcd->fb_base;
        return;
    }
    lcd->draw_offset = lcd->back_page * lcd->h;
    lcd->mptr = (unsigned int *)lcd->fb_base +
                lcd->draw_offset * (lcd->stride / 4);
}

/* 画完再整页切过去, 屏幕不会看到半帧。 */
void lcd_present(void)
{
    static int warned;
    struct fb_var_screeninfo vinfo;

    if (lcd == NULL || lcd->mptr == NULL)
        return;
    msync(lcd->mptr, lcd->stride * lcd->h, MS_SYNC);
    if (!lcd->double_buffer)
        return;

    if (ioctl(lcd->fd, FBIOGET_VSCREENINFO, &vinfo) != 0)
        return;
    vinfo.xoffset = 0;
    vinfo.yoffset = (unsigned int)lcd->draw_offset;
#ifdef FB_ACTIVATE_NOW
    vinfo.activate = FB_ACTIVATE_NOW;
#endif
    if (ioctl(lcd->fd, FBIOPAN_DISPLAY, &vinfo) != 0)
    {
        if (!warned)
        {
            log_warn("[显示] 翻页失败：%s，改用单缓冲直写", strerror(errno));
            warned = 1;
        }
        lcd->double_buffer = 0;
        lcd->draw_offset = 0;
        lcd->mptr = lcd->fb_base;
        vinfo.xoffset = 0;
        vinfo.yoffset = 0;
        ioctl(lcd->fd, FBIOPAN_DISPLAY, &vinfo);
        return;
    }
    /* 个别驱动接受 ioctl 却不移动显示窗口, 读回校验一次再决定用不用双缓冲 */
    if (ioctl(lcd->fd, FBIOGET_VSCREENINFO, &vinfo) == 0 &&
        vinfo.yoffset != (unsigned int)lcd->draw_offset)
    {
        if (!warned)
        {
            log_warn("[显示] 驱动不移动显示窗口，改用单缓冲直写");
            warned = 1;
        }
        lcd->double_buffer = 0;
        lcd->draw_offset = 0;
        lcd->mptr = lcd->fb_base;
        vinfo.xoffset = 0;
        vinfo.yoffset = 0;
        ioctl(lcd->fd, FBIOPAN_DISPLAY, &vinfo);
        return;
    }
    lcd->back_page = lcd->back_page ? 0 : 1;
}

// 释放显存映射和文件描述符
bool destroy_lcd(void)
{
    if (lcd != NULL)
    {
        /* mptr 只指向映射区内的页, 不能 free */
        munmap(lcd->fb_base, lcd->map_size);
        close(lcd->fd);
        free(lcd);
        lcd = NULL;
    }
    return true;
}

