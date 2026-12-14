#ifndef __UI_H__
#define __UI_H__

// 四个页面编号, 与底部导航栏顺序一致
#define PAGE_HOME   0
#define PAGE_STOCK  1
#define PAGE_INOUT  2
#define PAGE_ALARM  3

void ui_init(void);
void ui_loop(void);       // 主循环, 不返回
void ui_show(int page);   // 切页并立即重绘

#endif
