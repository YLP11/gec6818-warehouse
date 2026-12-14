#include "../inc/bmp.h"
#include "../inc/lcddev.h"
#include "../log/log.h"

// 显示图片: 只认 800x480、24 位、无压缩的 BMP
int Show_Bmp(const char* filename)
{
    //打开图片
    int bmp_fd=open(filename,O_RDONLY);
    if(bmp_fd==-1)
    {
        log_error("[图片] 打开 %s 失败\n", filename);
        return -1;
    }

    // 两个大数组都放在栈上, 合计约 3.1MB, 线程栈不够大会直接崩
    unsigned char bmp_buf[800*480*3]={0};
    //跳过54字节格式头
    lseek(bmp_fd,54,SEEK_SET);
    //读取像素数据
    int n=read(bmp_fd,bmp_buf,sizeof(bmp_buf));
    //判断读取的字节数错误
    if(n!=(int)sizeof(bmp_buf))
    {
        log_info("[图片] 读取 %s 不完整：%d 字节\n", filename, n);
        close(bmp_fd);
        return -1;
    }

    //将3字节的bmp图片RGB转换为4字节的LCD显示的图片ARGB
    int i,j;
    int lcd_buf[800*480]={0};
    for(i=0,j=0;i<800*480;i++,j+=3)
    {
        lcd_buf[i]=bmp_buf[j+0]<<0 | bmp_buf[j+1]<<8 | bmp_buf[j+2]<<16 | 0x00<<24;
    }

    // BMP 是自底向上存的, 所以按 479-y 翻转; 目标偏移用 stride 算, 兼容双缓冲
    int x,y;
    for(y=0;y<480;y++)
    {
        for(x=0;x<800;x++)
        {
            lcd->mptr[y * (lcd->stride / 4) + x] = lcd_buf[(479 - y) * 800 + x];
        }
    }

    close(bmp_fd);
    return 0;
}

// Lcd_DrawText 实现在 gfx.c, 这里不重复定义


