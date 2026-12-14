#ifndef __VOICE_H__
#define __VOICE_H__

// 启动板端语音后台线程
void voice_start(void);

// 请求录音一次(点首页录音按钮调用), 正在录音时再点就是结束
void voice_request(void);

// 语音状态: 0空闲 1录音中 2识别中 3完成 4失败
int  voice_state(void);

#endif
