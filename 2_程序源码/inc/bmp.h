#ifndef __BMP_H
#define __BMP_H

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <string.h>
#include "font.h"
#include "lcddev.h"

//全局字库指针，main.c里fontLoad后可用
extern font *f;

//显示图片: 只支持 800x480、24 位、无压缩 BMP
int Show_Bmp(const char* filename);

// 在 LCD 指定位置画一段文字: 先建一块 bmp_w x bmp_h 的画布铺 bg_color,
// 再在画布内 (font_x,font_y) 处按 font_color/font_size 画字, 最后整块贴到 (lcd_x,lcd_y)
void Lcd_DrawText(struct LcdDev *lcd, font *f,
                  int lcd_x, int lcd_y,
                  int bmp_w, int bmp_h,
                  unsigned int bg_color,
                  int font_x, int font_y,
                  char *str,
                  unsigned int font_color,
                  int font_size);



#endif 