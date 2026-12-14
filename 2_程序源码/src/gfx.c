#include "../inc/gfx.h"
#include "../inc/lcddev.h"
#include "../inc/bmp.h"
#include <string.h>

extern font *f;
extern struct LcdDev *lcd;

// 显示 res/ 目录下的背景图
void gfx_show_bg(const char *name)
{
    char path[64];
    snprintf(path, sizeof(path), "res/%s", name);
    Show_Bmp(path);
}

// 在指定底色的画布上画一行字, 画布比字大一圈, 用来盖住背景
void gfx_text_bg(int x, int y, int w, int h, const char *str,
                 unsigned int color, int size, unsigned int bg)
{
    Lcd_DrawText(lcd, f, x, y, w, h, bg, 0, 0, (char *)str, color, size);
}

// 白底画字
void gfx_text(int x, int y, int w, int h, const char *str,
              unsigned int color, int size)
{
    gfx_text_bg(x, y, w, h, str, color, size, C_WHITE);
}

// 深色标题栏底画字
void gfx_text_header(int x, int y, int w, int h, const char *str,
                     unsigned int color, int size)
{
    gfx_text_bg(x, y, w, h, str, color, size, C_HEADER);
}

// 以 cx 为中心水平居中画字
void gfx_text_center(int cx, int y, int w, int h, const char *str,
                     unsigned int color, int size)
{
    gfx_text(cx - w / 2, y, w, h, str, color, size);
}

// 填纯色矩形: 借 bitmap 走 draw_rgb, 不用手写像素循环
void gfx_fill_rect(int x, int y, int w, int h, unsigned int color)
{
    if (lcd == 0 || w <= 0 || h <= 0)
        return;
    bitmap *bm = createBitmapWithInit(w, h, 3, color);
    if (bm == 0)
        return;
    lcd->draw_rgb(x, y, (char *)bm->map, bm->width, bm->height);
    destroyBitmap(bm);
}

// 判断点是否落在按钮热区内; 闭区间, 相邻热区的边界像素会重叠
int gfx_hit(Button *b, int x, int y)
{
    return (x >= b->x && x <= b->x + b->w &&
            y >= b->y && y <= b->y + b->h);
}

// 把文字画到临时画布再贴到 LCD: 先铺底色, 再按宽度 bmp_w-2 折行
void Lcd_DrawText(struct LcdDev *lcd, font *f,
                  int lcd_x, int lcd_y,
                  int bmp_w, int bmp_h,
                  unsigned int bg_color,
                  int font_x, int font_y,
                  char *str,
                  unsigned int font_color,
                  int font_size)
{
    if (lcd == 0 || f == 0 || str == 0 || bmp_w <= 0 || bmp_h <= 0)
    {
        return;
    }
    fontSetSize(f, font_size);
    bitmap *bm = createBitmapWithInit(bmp_w, bmp_h, 3, bg_color);
    if (bm == 0)
    {
        return;
    }
    // 右边留 2px, 避免最后一列像素被裁掉
    fontPrint(f, bm, font_x, font_y, str, font_color, bmp_w - 2);
    lcd->draw_rgb(lcd_x, lcd_y, (char *)bm->map, bm->width, bm->height);
    destroyBitmap(bm);
}
