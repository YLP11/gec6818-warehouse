#include "../inc/ui.h"
#include "../inc/gfx.h"
#include "../inc/data.h"
#include "../inc/touch.h"
#include "../inc/voice.h"
#include "../inc/beep.h"
#include "../log/log.h"
#include <stdio.h>
#include <string.h>

static int cur_page = PAGE_HOME;
static int sel_goods = 0;
static int qty = 1;
static int add_mode = 0;   /* 出入库页: 1=显示候选添加列表 */
static char tip[64] = "请选择商品后操作";

/* 各页起始行(滑动翻页用) */
static int stock_scroll = 0;
static int inout_scroll = 0;
static int add_scroll = 0;
static int alarm_scroll = 0;
static int ai_page = 0;          /* 首页 AI 回答当前页 */
static int ai_last_seq = -1;     /* ai_seq 变化 -> 新回答, 回到第0页 */
static int ai_total_pages = 1;

#define PAGE_ROWS 6   /* 库存/出入库每屏行数 */
#define ADD_ROWS  8   /* 候选页每屏行数 */
#define SLIDE_MIN 40  /* 判定为滑动的最小位移(px) */

/* 预设候选商品库: 点"添加商品"时从这里选 */
typedef struct {
    const char *name;
    const char *spec;
    const char *loc;
} Candidate;
static const Candidate candidates[] = {
    {"可乐",   "330mL x 24", "A03"},
    {"雪碧",   "330mL x 24", "A04"},
    {"薯片",   "袋装 x 12",  "B03"},
    {"饼干",   "散装 x 20",  "B04"},
    {"牙膏",   "120g x 12",  "C01"},
    {"洗发水", "500mL x 12", "C02"},
    {"牛奶",   "250mL x 24", "C03"},
    {"鸡蛋",   "30枚 x 盒",  "C04"},
    {"面包",   "400g x 12",  "D01"},
    {"火腿肠", "40g x 30",   "D02"},
    {"酱油",   "500mL x 12", "D03"},
    {"醋",     "450mL x 12", "D04"},
    {"大米",   "5kg x 6",    "E01"},
    {"食用油", "2.5L x 6",   "E02"},
    {"棉花糖", "袋装 x 20",  "E03"},
    {"咖啡",   "速溶 x 24",  "E04"},
};
#define CAND_COUNT ((int)(sizeof(candidates) / sizeof(candidates[0])))

/* 触摸热区: 与素材里的元素对齐 */
static Button nav[4] = {
    {0,   424, 200, 56, 0, 0},
    {200, 424, 200, 56, 1, 0},
    {400, 424, 200, 56, 2, 0},
    {600, 424, 200, 56, 3, 0},
};

/* 出入库页: 左侧6行商品 (点选区不含删除键) */
#define ROW_Y(i)  (100 + (i) * 54)
static Button goods_btn[ITEM_MAX] = {
    {20, ROW_Y(0), 410, 48, 0, 0},
    {20, ROW_Y(1), 410, 48, 1, 0},
    {20, ROW_Y(2), 410, 48, 2, 0},
    {20, ROW_Y(3), 410, 48, 3, 0},
    {20, ROW_Y(4), 410, 48, 4, 0},
    {20, ROW_Y(5), 410, 48, 5, 0},
};
static Button del_btn[ITEM_MAX] = {
    {438, ROW_Y(0) + 8, 46, 32, 0, 0},
    {438, ROW_Y(1) + 8, 46, 32, 0, 0},
    {438, ROW_Y(2) + 8, 46, 32, 0, 0},
    {438, ROW_Y(3) + 8, 46, 32, 0, 0},
    {438, ROW_Y(4) + 8, 46, 32, 0, 0},
    {438, ROW_Y(5) + 8, 46, 32, 0, 0},
};
static Button qty_minus = {528, 172, 60, 48, 0, 0};
static Button qty_plus  = {672, 172, 60, 48, 0, 0};
static Button btn_in    = {528, 236, 112, 52, 0, 0};
static Button btn_out   = {652, 236, 112, 52, 0, 0};
static Button btn_add   = {528, 300, 236, 52, 0, 0};

/* 添加候选页: 8行候选 + 返回键 */
static Button cand_btn[8] = {
    {20, 104, 600, 36, 0, 0},
    {20, 142, 600, 36, 0, 0},
    {20, 180, 600, 36, 0, 0},
    {20, 218, 600, 36, 0, 0},
    {20, 256, 600, 36, 0, 0},
    {20, 294, 600, 36, 0, 0},
    {20, 332, 600, 36, 0, 0},
    {20, 370, 600, 36, 0, 0},
};
static Button btn_back = {200, 12, 100, 36, 0, 0};

/* 首页语音入口(下方语音卡片): 上半点录音, 下半点 AI 回答翻页 */
static Button btn_voice  = {410, 222, 370, 74,  0, 0};
static Button btn_ai_page = {410, 296, 370, 120, 0, 0};
/* 首页报警音开关: 系统状态卡底部 */
static Button btn_beep   = {30, 364, 345, 28, 0, 0};

// 顶栏右侧时钟
static void draw_header_time(void)
{
    gfx_text_header(650, 16, 140, 32, data_now(), C_WHITE, 18);
}

/* 页码提示: 画在顶栏中部 (1-6/16 这种) */
static void draw_pager(int scroll, int rows, int total)
{
    char buf[40];
    if (total <= 0)
        snprintf(buf, sizeof(buf), "0 项");
    else if (total <= rows)
        snprintf(buf, sizeof(buf), "共 %d 项", total);
    else
        snprintf(buf, sizeof(buf), "%d-%d / %d",
                 scroll + 1, scroll + rows > total ? total : scroll + rows, total);
    gfx_text_header(430, 16, 200, 32, buf, C_WHITE, 16);
}

/* 按像素宽度折行绘制, 最多 maxlines 行, 超出用省略号; tag 非空时行首画小标签 */
static void draw_wrap(int x, int y, int maxw, int size, int maxlines,
                      const char *s, unsigned int color, const char *tag)
{
    int lh = size + 9;
    int cx = x, cy = y, line = 0;
    const unsigned char *p = (const unsigned char *)s;

    if (tag != NULL)
    {
        /* 标签框和字形都下移 3px: 画布高 size+8, 字形贴顶会显得偏上 */
        gfx_fill_rect(x, y, 26, 20, C_ACCENT);
        gfx_text_bg(x + 4, y + 3, 22, 16, tag, C_WHITE, 13, C_ACCENT);
        cx = x + 34;
    }
    while (*p && line < maxlines)
    {
        const unsigned char *start = p;
        char tmp[220];
        int w = 0, n, cut;

        while (*p)
        {
            int adv = (*p < 0x80) ? (size / 2) : size;
            if (w + adv > maxw - (cx - x)) break;
            w += adv;
            if (*p < 0x80) p += 1;
            else if ((*p & 0xE0) == 0xC0) p += 2;
            else if ((*p & 0xF0) == 0xE0) p += 3;
            else p += 4;
        }
        n = (int)(p - start);
        if (n > (int)sizeof(tmp) - 8) n = (int)sizeof(tmp) - 8;
        memcpy(tmp, start, n);
        tmp[n] = '\0';
        if (line == maxlines - 1 && *p)   /* 还有剩余 -> 省略号收尾 */
        {
            cut = n;
            while (cut > 0 && (tmp[cut - 1] & 0xC0) == 0x80) cut--;
            if (cut > 0) tmp[cut - 1] = '\0';
            strncat(tmp, "…", sizeof(tmp) - strlen(tmp) - 1);
        }
        gfx_text(cx, cy + 3, maxw, size + 8, tmp, color, size);
        cy += lh;
        cx = x;
        line++;
    }
}

/* 首页录音按钮: 覆盖素材里画死的"开始录音", 文字随录音状态切换 */
#define REC_BTN_BG  0xF0F6FC00u
#define REC_TEXT_X 660
#define REC_TEXT_Y 252
#define REC_TEXT_W 80
#define REC_TEXT_H 22
static void draw_rec_button(void)
{
    const char *label;
    unsigned int color;
    int vs = voice_state();

    if (vs == 1)           /* 录音中 */
    {
        label = "结束录音"; color = C_DANGER;
    }
    else if (vs == 2)      /* 录音已结束, 等服务端识别 */
    {
        label = "录音结束"; color = C_WARN;
    }
    else                   /* 空闲/完成/失败: 显示开始 */
    {
        label = "开始录音"; color = C_HEADER;
    }
    /* 只缩小内部文字画布, 外层按钮和触摸热区保持不变 */
    gfx_text_bg(REC_TEXT_X, REC_TEXT_Y, REC_TEXT_W, REC_TEXT_H,
                label, color, 15, REC_BTN_BG);
}

/* 首页报警音开关: 系统状态卡底部整条, 右侧提示可点击关闭 */
static void draw_beep_switch(void)
{
    int on = beep_enabled();
    unsigned int bg = on ? 0xE6F7EE00u : 0xF0F2F500u;
    unsigned int fg = on ? C_OK : C_SUB;

    gfx_fill_rect(30, 364, 345, 28, bg);
    gfx_fill_rect(40, 370, 16, 16, fg);
    gfx_text_bg(66, 368, 150, 24, on ? "报警音：开" : "报警音：关", fg, 16, bg);
    gfx_text_bg(248, 369, 120, 22, on ? "点击关闭" : "点击开启", C_SUB, 13, bg);
}

/* 系统状态卡: 低库存/设备状态两枚胶囊并排 */
static void draw_home_status(void)
{
    char buf[24];
    unsigned int bg, fg;

    snprintf(buf, sizeof(buf), "低库存 %d 种", low_stock_count);
    if (low_stock_count > 0) { bg = 0xFDF3E400u; fg = C_WARN; }
    else                     { bg = 0xE6F7EE00u; fg = C_OK; }
    gfx_fill_rect(30, 332, 165, 26, bg);
    gfx_text_bg(30, 334, 165, 22, buf, fg, 15, bg);

    if (data_is_fire_alarm()) { bg = 0xFDEAEA00u; fg = C_DANGER; }
    else                      { bg = 0xE6F7EE00u; fg = C_OK; }
    gfx_fill_rect(205, 332, 170, 26, bg);
    gfx_text_bg(205, 334, 170, 22,
                data_is_fire_alarm() ? "警告中" : "设备在线", fg, 15, bg);
}

/* ---- 文本折行: 按像素宽度切, 和绘制用同一套宽度算法 ---- */
#define AI_LINES   2      /* 回答每页行数 */
#define AI_W       320    /* 回答区宽度 */
#define AI_SIZE    13     /* 答/问 字号 */
#define AI_INDENT  34     /* 行首标签占位 */
#define AI_DY      3      /* 字形下移 3px, 否则贴着行上沿显得偏上 */

// 这些标点不能出现在行首(中文避头点)
static int punct_bad(const unsigned char *p)
{
    static const char *bad[] = { "，", "。", "、", "；", "：", "？", "！", "）", "】", "》", "”", "’" };
    if (*p < 0x80)
        return (*p == '%' || *p == ')' || *p == ',' || *p == '.' ||
                *p == ';' || *p == ':' || *p == '!' || *p == '?');
    for (int i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++)
        if (memcmp(p, bad[i], 3) == 0) return 1;
    return 0;
}

/* 切一页: 最多 rows 行, 每行字节数写进 len[], 首行给标签留 indent; *pp 前进, 返回行数 */
static int page_rows(const char **pp, int maxw, int size, int indent, int rows, int len[])
{
    const unsigned char *p = (const unsigned char *)*pp;
    int r = 0;

    while (r < rows && *p)
    {
        int avail = (r == 0) ? maxw - indent : maxw;
        int w = 0;
        const unsigned char *start = p;

        while (*p)
        {
            int adv = (*p < 0x80) ? (size / 2) : size;
            if (w + adv > avail) break;
            w += adv;
            p += (*p < 0x80) ? 1 : ((*p & 0xE0) == 0xC0 ? 2 : ((*p & 0xF0) == 0xE0 ? 3 : 4));
        }
        //单个字就超宽(画布极窄)时强制放一个, 防止原地死循环
        if (p == start)
            p += (*p < 0x80) ? 1 : ((*p & 0xE0) == 0xC0 ? 2 : ((*p & 0xF0) == 0xE0 ? 3 : 4));
        //行首不能是标点: 直接并到上一行末尾(最多并 2 个, 允许轻微超宽)
        for (int k = 0; k < 2 && *p && punct_bad(p) && p > start; k++)
            p += (*p < 0x80) ? 1 : ((*p & 0xE0) == 0xC0 ? 2 : ((*p & 0xF0) == 0xE0 ? 3 : 4));
        len[r++] = (int)(p - start);
    }
    *pp = (const char *)p;
    return r;
}

/* 首页问答: 上方问题, 下方回答按实际折行分页 */
static void draw_ai(void)
{
    char line[224];
    const char *p, *page;
    int total, rows, len[AI_LINES], off, i;
    int vs = voice_state();
    unsigned int color = C_TXT;

    if (vs == 1)
    {
        draw_wrap(426, 308, AI_W, 14, 3, "正在录音，请对着麦克风说话…", C_DANGER, NULL);
        return;
    }
    if (vs == 2)
    {
        draw_wrap(426, 308, AI_W, 14, 3, "录音已结束，正在识别并思考…", C_WARN, NULL);
        return;
    }
    if (ai_text[0] == '\0')
    {
        draw_wrap(426, 308, AI_W, 14, 3, "点上方录音提问，问题和回答会显示在这里…", C_SUB, NULL);
        return;
    }

    /* 新回答到达 -> 从第 0 页开始 */
    if (ai_last_seq != ai_seq) { ai_last_seq = ai_seq; ai_page = 0; }

    draw_wrap(426, 300, AI_W, AI_SIZE, 2,
              ai_question[0] ? ai_question : "（未听清，请重新提问）",
              ai_question[0] ? C_HEADER : C_SUB, "问");

    /* 先数总页数, 再把指针走到当前页: 分页按能放下的行数算, 行没写满不会再翻页 */
    p = ai_text;
    total = 1;
    while (1)
    {
        int tmp[AI_LINES];
        page_rows(&p, AI_W, AI_SIZE, AI_INDENT, AI_LINES, tmp);
        if (*p == '\0') break;
        total++;
    }
    ai_total_pages = total;
    if (ai_page >= total) ai_page = 0;

    p = ai_text;
    for (i = 0; i < ai_page; i++)
        page_rows(&p, AI_W, AI_SIZE, AI_INDENT, AI_LINES, len);
    /* page_rows 会推进 p, 所以本页起点必须在调用前存下来, 否则取字会取到页尾之后 */
    page = p;
    rows = page_rows(&p, AI_W, AI_SIZE, AI_INDENT, AI_LINES, len);

    /* 板子侧失败原因(连不上/发不出/没回包)用红字提示 */
    if (strncmp(ai_text, "【错误】", strlen("【错误】")) == 0)
        color = C_DANGER;

    gfx_fill_rect(426, 346, 26, 20, C_ACCENT);
    gfx_text_bg(430, 346 + AI_DY, 22, 16, "答", C_WHITE, AI_SIZE, C_ACCENT);

    off = 0;
    for (i = 0; i < rows; i++)
    {
        int n = len[i];
        if (n > (int)sizeof(line) - 8) n = (int)sizeof(line) - 8;
        memcpy(line, page + off, n);
        line[n] = '\0';
        gfx_text(i == 0 ? 426 + AI_INDENT : 426, 346 + i * (AI_SIZE + 9) + AI_DY,
                 AI_W, AI_SIZE + 8, line, color, AI_SIZE);
        off += len[i];
    }

    /* 页脚: 页码 + 翻页提示 */
    {
        char pg[40];
        if (ai_total_pages > 1)
            snprintf(pg, sizeof(pg), "%d/%d 页 · 点击翻页", ai_page + 1, ai_total_pages);
        else
            snprintf(pg, sizeof(pg), "第 1/1 页");
        gfx_text(426, 394, AI_W, 18, pg, C_SUB, 12);
    }
}

// 首页: 四张传感器卡 + 系统状态 + 语音/问答卡
static void draw_home(void)
{
    char buf[32];
    int has_env = (sensor.temperature != 0 || sensor.humidity != 0);

    gfx_show_bg("home.bmp");
    draw_header_time();

    /* 上排四张卡片数值: 卡片 y=70~210, 数值落在 y=150 一带 */
    gfx_text_center(112, 150, 150, 40, sensor.flame ? "警告" : "正常",
                    sensor.flame ? C_DANGER : C_OK, 26);
    gfx_text_center(304, 150, 150, 40, sensor.smoke ? "警告" : "正常",
                    sensor.smoke ? C_DANGER : C_OK, 26);
    if (has_env) snprintf(buf, sizeof(buf), "%.1f C", sensor.temperature);
    else snprintf(buf, sizeof(buf), "--");
    gfx_text_center(496, 150, 150, 40, buf, has_env ? C_TXT : C_SUB, 26);
    if (has_env) snprintf(buf, sizeof(buf), "%.1f %%", sensor.humidity);
    else snprintf(buf, sizeof(buf), "--");
    gfx_text_center(688, 150, 150, 40, buf, has_env ? C_TXT : C_SUB, 26);

    draw_home_status();
    draw_rec_button();
    draw_beep_switch();
    draw_ai();
}

// 库存页: 每屏 6 行, 库存低于安全线用橙色, 为 0 用红色
static void draw_stock(void)
{
    gfx_show_bg("stock.bmp");
    draw_header_time();
    draw_pager(stock_scroll, PAGE_ROWS, goods_count);
    for (int r = 0; r < PAGE_ROWS && (stock_scroll + r) < goods_count; r++)
    {
        int i = stock_scroll + r;
        int y = ROW_Y(r) + 8;
        gfx_text(36, y, 60, 40, goods[i].loc, C_TXT, 18);
        gfx_text(100, y, 180, 40, goods[i].name, C_TXT, 18);
        gfx_text(288, y, 170, 40, goods[i].spec, C_SUB, 15);
        char q[16];
        snprintf(q, sizeof(q), "%d", goods[i].stock);
        gfx_text(466, y, 76, 40, q, C_TXT, 18);
        const char *st = (goods[i].stock == 0) ? "缺货" :
                         (goods[i].stock < goods[i].safe) ? "不足" : "正常";
        unsigned int sc = (goods[i].stock == 0) ? C_DANGER :
                          (goods[i].stock < goods[i].safe) ? C_WARN : C_OK;
        gfx_text(548, y, 150, 40, st, sc, 18);
    }
}

// 出入库页(列表态): 左侧商品列表 + 右侧数量/入库/出库/添加
static void draw_inout_list(void)
{
    gfx_show_bg("inout.bmp");
    draw_header_time();
    draw_pager(inout_scroll, PAGE_ROWS, goods_count);
    /* 左侧商品列表 (滑动映射) */
    for (int r = 0; r < PAGE_ROWS && (inout_scroll + r) < goods_count; r++)
    {
        int i = inout_scroll + r;
        int y = ROW_Y(r);
        if (i == sel_goods)
            gfx_fill_rect(20, y, 4, 48, C_ACCENT);   /* 选中高亮条 */
        unsigned int col = (i == sel_goods) ? C_HEADER : C_TXT;
        gfx_text(30, y + 4, 52, 40, goods[i].loc, col, 15);
        gfx_text(86, y + 4, 146, 40, goods[i].name, col, 17);
        gfx_text(236, y + 4, 148, 40, goods[i].spec, col, 14);
        char q[16];
        snprintf(q, sizeof(q), "%d", goods[i].stock);
        gfx_text(390, y + 4, 44, 40, q, col, 16);
    }
    /* 右侧操作面板 */
    if (goods_count > 0 && sel_goods < goods_count)
    {
        gfx_text(528, 102, 240, 22, goods[sel_goods].name, C_HEADER, 16);
        gfx_text(528, 125, 240, 18, goods[sel_goods].spec, C_SUB, 13);
    }
    char qs[16];
    snprintf(qs, sizeof(qs), "%d", qty);
    gfx_text_center(630, 178, 60, 40, qs, C_TXT, 24);
    gfx_text(528, 364, 236, 40, tip, C_DANGER, 15);
}

// 出入库页(添加态): 从预设候选库里挑一个加进库存
static void draw_add_page(void)
{
    gfx_show_bg("add.bmp");
    draw_header_time();
    draw_pager(add_scroll, ADD_ROWS, CAND_COUNT);
    char line[64];
    for (int r = 0; r < ADD_ROWS && (add_scroll + r) < CAND_COUNT; r++)
    {
        int i = add_scroll + r;
        int y = cand_btn[r].y + 3;
        gfx_text(36, y, 300, 30, candidates[i].name, C_TXT, 18);
        snprintf(line, sizeof(line), "%s  /  %s", candidates[i].spec, candidates[i].loc);
        gfx_text(340, y, 280, 30, line, C_SUB, 15);
    }
}

// 出入库页: add_mode 决定画列表还是画候选
static void draw_inout(void)
{
    if (add_mode)
        draw_add_page();
    else
        draw_inout_list();
}

// 告警页: 环形缓冲区里的记录分页显示, 最新的在前
static void draw_alarm(void)
{
    gfx_show_bg("alarm.bmp");
    draw_header_time();
    int total = alarm_count < ALARM_MAX ? alarm_count : ALARM_MAX;
    draw_pager(alarm_scroll, PAGE_ROWS, total);
    for (int r = 0; r < PAGE_ROWS && (alarm_scroll + r) < total; r++)
    {
        int i = alarm_scroll + r;
        int y = 90 + r * 54;
        gfx_text(30, y + 8, 120, 36, alarms[i].time, C_SUB, 16);
        gfx_text(150, y + 8, 100, 36, alarms[i].type, C_TXT, 18);
        gfx_text(260, y + 8, 120, 36, alarms[i].level, C_WARN, 18);
        gfx_text(390, y + 8, 380, 36, alarms[i].desc, C_TXT, 18);
    }
    if (total == 0)
        gfx_text(40, 120, 720, 40, "暂无记录", C_SUB, 22);
}

// 画当前页: 先切到后台页, 画完整页再提交, 屏幕看不到半帧
static void render(void)
{
    lcd_begin_frame();
    switch (cur_page)
    {
    case PAGE_HOME:  draw_home();  break;
    case PAGE_STOCK: draw_stock(); break;
    case PAGE_INOUT: draw_inout(); break;
    case PAGE_ALARM: draw_alarm(); break;
    }
    lcd_present();
}

// 切换到指定页面并立即重绘, 各页滚动位置同时归位
void ui_show(int page)
{
    cur_page = page;
    add_mode = 0;
    /* 切页时归位到顶部, 避免沿用上页滚到底的位置 */
    stock_scroll = 0;
    inout_scroll = 0;
    add_scroll = 0;
    alarm_scroll = 0;
    render();
}

// 选中一个商品, 右侧面板和提示跟着变
static void select_goods(int i)
{
    sel_goods = i;
    snprintf(tip, sizeof(tip), "已选 %s", goods[i].name);
}

// 处理一次点按: 先看底部导航栏, 再按当前页把点击分发到各按钮
static void on_touch(int x, int y)
{
    for (int i = 0; i < 4; i++)
    {
        if (gfx_hit(&nav[i], x, y))
        {
            ui_show(i);
            return;
        }
    }

    if (cur_page == PAGE_HOME)
    {
        if (gfx_hit(&btn_beep, x, y))
        {
            beep_toggle();
            render();
            return;
        }
        if (gfx_hit(&btn_voice, x, y))
        {
            voice_request();
            render();
            return;
        }
        if (gfx_hit(&btn_ai_page, x, y))
        {
            ai_page++;
            render();
            return;
        }
    }

    if (cur_page == PAGE_INOUT && add_mode)
    {
        for (int r = 0; r < ADD_ROWS && (add_scroll + r) < CAND_COUNT; r++)
        {
            int i = add_scroll + r;
            if (gfx_hit(&cand_btn[r], x, y))
            {
                int idx = data_add_goods(candidates[i].name,
                                         candidates[i].spec, candidates[i].loc);
                if (idx < 0)
                    snprintf(tip, sizeof(tip), "添加失败: 已满或已存在");
                else
                    snprintf(tip, sizeof(tip), "已添加 %s", candidates[i].name);
                add_mode = 0;
                render();
                return;
            }
        }
        if (gfx_hit(&btn_back, x, y))
        {
            add_mode = 0;
            render();
            return;
        }
    }

    if (cur_page == PAGE_INOUT && !add_mode)
    {
        for (int r = 0; r < PAGE_ROWS && (inout_scroll + r) < goods_count; r++)
        {
            int i = inout_scroll + r;
            if (gfx_hit(&del_btn[r], x, y))
            {
                char name[NAME_LEN];
                snprintf(name, sizeof(name), "%s", goods[i].name);
                if (data_del_goods(i))
                {
                    if (sel_goods >= goods_count && goods_count > 0)
                        sel_goods = goods_count - 1;
                    snprintf(tip, sizeof(tip), "已删除 %s", name);
                }
                render();
                return;
            }
            if (gfx_hit(&goods_btn[r], x, y))
            {
                select_goods(i);
                render();
                return;
            }
        }
        if (gfx_hit(&qty_minus, x, y))
        {
            if (qty > 1) qty--;
            render();
            return;
        }
        if (gfx_hit(&qty_plus, x, y))
        {
            if (qty < 99) qty++;
            render();
            return;
        }
        if (gfx_hit(&btn_in, x, y))
        {
            bool ok = data_inbound(sel_goods, qty);
            snprintf(tip, sizeof(tip), "%s", ok ? "入库成功" : "入库失败");
            render();
            return;
        }
        if (gfx_hit(&btn_out, x, y))
        {
            bool ok = data_outbound(sel_goods, qty);
            if (!ok && data_is_fire_alarm())
                snprintf(tip, sizeof(tip), "火警状态，禁止出库");
            else
                snprintf(tip, sizeof(tip), "%s", ok ? "出库成功" : "库存不足");
            render();
            return;
        }
        if (gfx_hit(&btn_add, x, y))
        {
            add_mode = 1;
            add_scroll = 0;   /* 每次进入候选页从头显示 */
            render();
            return;
        }
    }
}

// 启动时先把首页画出来
void ui_init(void)
{
    cur_page = PAGE_HOME;
    render();
}

// 有新回答时切回首页, 让问答直接可见
static void on_voice_answer(void)
{
    ui_show(PAGE_HOME);
}

/* 处理滑动: 返回1表示已消费, 0表示不是滑动(当成点按) */
static int handle_slide(int x0, int y0, int x1, int y1)
{
    int dy = y1 - y0;
    int dx = x1 - x0;
    /* 竖直位移不够或横向为主 -> 不当成滑动 */
    if (dy > -SLIDE_MIN && dy < SLIDE_MIN)
        return 0;
    if (dx > 40 || dx < -40)
        return 0;

    int *scroll = 0;
    int rows = 0;
    int total = 0;
    int row_h = 54;   /* 每行高度, 用于把滑动距离换算成行数 */
    if (cur_page == PAGE_STOCK)
    {
        scroll = &stock_scroll; rows = PAGE_ROWS; total = goods_count;
    }
    else if (cur_page == PAGE_INOUT && !add_mode)
    {
        scroll = &inout_scroll; rows = PAGE_ROWS; total = goods_count;
    }
    else if (cur_page == PAGE_INOUT && add_mode)
    {
        scroll = &add_scroll; rows = ADD_ROWS; total = CAND_COUNT; row_h = 38;
    }
    else if (cur_page == PAGE_ALARM)
    {
        total = alarm_count < ALARM_MAX ? alarm_count : ALARM_MAX;
        scroll = &alarm_scroll; rows = PAGE_ROWS;
    }
    else
        return 1;   /* 其它页吃掉滑动但不动 */

    int max = total > rows ? total - rows : 0;
    /* 按滑动距离换算滚动行数: 轻滑1行, 滑得越远滚得越多 */
    int dist = dy < 0 ? -dy : dy;
    int step = dist / row_h;
    if (step < 1) step = 1;
    if (step > rows) step = rows;
    if (dy > 0) step = -step;   /* 下滑看上面 -> scroll 减小 */
    int newscroll = *scroll + step;
    if (newscroll < 0) newscroll = 0;
    if (newscroll > max) newscroll = max;
    if (newscroll != *scroll)
    {
        *scroll = newscroll;
        render();
    }
    return 1;
}

// 主循环: 刷新传感器 -> 报警音 -> 查语音结果 -> 状态/时间变化重绘 -> 等触摸
// 触摸最多等 200ms 就返回, 所以数据变化最迟 200ms 后就能自己刷出来
void ui_loop(void)
{
    int x0, y0, x1, y1;
    int last_state = -1;
    int last_ai_seq = -1;
    char last_time[16] = "";
    while (1)
    {
        data_refresh_sensors();
        /* 火焰或烟雾告警 -> 断续鸣叫(开关关闭时不响) */
        beep_alarm_tick(sensor.flame || sensor.smoke);
        /* 收到新回答时切回首页; 不 continue, 让下面继续完成重绘 */
        if (data_poll_voice())
            on_voice_answer();

        /* AI 回答到达: 独立直接比较 ai_seq, 不依赖压缩状态位, 立即上屏 */
        if (ai_seq != last_ai_seq)
        {
            log_info("[界面] AI 回答版本 %d → %d，立即刷新\n", last_ai_seq, ai_seq);
            last_ai_seq = ai_seq;
            render();
        }
        /* 状态变化就重绘: 告警/库存变动都不用等触摸 */
        int state = sensor.flame | (sensor.smoke << 1) |
                    (goods_count << 2) | (low_stock_count << 6) |
                    ((goods_rev & 0x03) << 22) |
                    (voice_state() << 24) | ((env_rev & 0x03) << 28);
        if (state != last_state)
        {
            last_state = state;
            render();
        }
        /* 时间每秒变化也要重绘, 不能等触摸 */
        {
            const char *now = data_now();
            if (strcmp(now, last_time) != 0)
            {
                snprintf(last_time, sizeof(last_time), "%s", now);
                render();
            }
        }
        /* 触摸最多等 200ms, 超时回去查状态 */
        if (touch_wait(200) > 0)
        {
            /* 只有真实按下过才处理: 残留坐标不算点击, 否则一次点击会执行两遍 */
            if (get_slide(&x0, &y0, &x1, &y1))
            {
                if (!handle_slide(x0, y0, x1, y1))
                    on_touch(x1, y1);
            }
        }
    }
}
