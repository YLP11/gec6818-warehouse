#ifndef __GFX_H__
#define __GFX_H__

#include "../inc/font.h"
#include "../inc/lcddev.h"
#include "../inc/bmp.h"

/* 浅色简洁风配色, 格式 0x00RRGGBB(经 setPixel/显存换算后与BMP素材一致) */
#define C_WHITE    0xFFFFFF00u
#define C_PAGE     0xF2F5FA00u
#define C_TXT      0x26324400u
#define C_SUB      0x828EA000u
#define C_OK       0x2EA05A00u
#define C_WARN     0xE8A01E00u
#define C_DANGER   0xD63E3E00u
#define C_HEADER   0x215AA000u
#define C_ACCENT   0x00B2A900u

typedef struct {
    int x, y, w, h;
    int id;
    int active;
} Button;

/* 显示全屏背景素材 */
void gfx_show_bg(const char *name);

/* 指定背景色的文字(贴在对应底色上才无缝) */
void gfx_text_bg(int x, int y, int w, int h, const char *str,
                 unsigned int color, int size, unsigned int bg);

/* 白底文字(贴在白色卡片上) */
void gfx_text(int x, int y, int w, int h, const char *str,
              unsigned int color, int size);

/* 深蓝底文字(贴在顶栏上) */
void gfx_text_header(int x, int y, int w, int h, const char *str,
                     unsigned int color, int size);

/* 居中文字(白底) */
void gfx_text_center(int cx, int y, int w, int h, const char *str,
                     unsigned int color, int size);

/* 纯色矩形(与文字同色路径, 画选中高亮条) */
void gfx_fill_rect(int x, int y, int w, int h, unsigned int color);

/* 触摸命中判断 */
int gfx_hit(Button *b, int x, int y);

#endif
