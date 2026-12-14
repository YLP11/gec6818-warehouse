#ifndef __VOICE_AI_H__
#define __VOICE_AI_H__

// 一次语音请求的结果: 豆包听完音频后按 Q:/A: 输出
typedef struct {
    char question[256];   // AI 听到的用户原话, 听不清时为空
    char answer[512];     // 给用户看的回答
} voice_ai_result_t;

// 初始化 TLS 随机数、恢复 RTC、联网校时(启动时调一次)
int voice_ai_init(void);
void voice_ai_deinit(void);

/* WAV 录音 + 本地数据上下文一次上传, 返回听到的问题和回答 */
int voice_ai_ask_audio(const char *wav_path, const char *context,
                       voice_ai_result_t *res);

#endif
