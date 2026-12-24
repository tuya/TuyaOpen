#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <stddef.h>
#define BOARD_CHOICE_TUYA_T5AI_BOARD_JD9855 1
#define ENABLE_COMP_AI_MODE_WAKEUP 1
#define ENABLE_COMP_AI_MODE_FREE 1
#define PR_NOTICE(...)
typedef int OPERATE_RET, AI_MODE_STATE_E, AI_CHAT_MODE_E, TDL_BUTTON_TOUCH_EVENT_E, AI_AUDIO_VAD_STATE_E;
typedef struct {int type;} AI_NOTIFY_EVENT_T;
typedef struct {char *name; int (*task)(void*), (*get_state)(void), (*handle_event)(AI_NOTIFY_EVENT_T*),
 (*handle_key)(int,void*), (*vad_change)(int);} AI_MODE_HANDLE_T;
enum {OPRT_OK, AI_MODE_STATE_IDLE, AI_MODE_STATE_INVALID, AI_MODE_STATE_LISTEN, AI_MODE_STATE_UPLOAD,
AI_MODE_STATE_THINK, AI_MODE_STATE_SPEAK, AI_CHAT_MODE_FREE, AI_CHAT_MODE_WAKEUP, TDL_BUTTON_PRESS_SINGLE_CLICK,
AI_USER_EVT_EXIT, AI_USER_EVT_ASR_EMPTY, AI_USER_EVT_ASR_ERROR, AI_USER_EVT_ASR_OK, AI_USER_EVT_TTS_PRE,
AI_USER_EVT_PLAY_END, AI_USER_EVT_PLAY_CTL_END, AI_AUDIO_VAD_START, AI_AUDIO_PLAYER_ALL, AI_AGENT_SCODE_DEFAULT,
AI_EVENT_CHAT_BREAK, AI_USER_EVT_MODE_STATE_UPDATE};
static bool listening, recording, ready=true;
static int stops, breaks, resets;
int ai_mode_get_curr_mode(int *m){*m=AI_CHAT_MODE_WAKEUP;return 0;}
bool tuya_ai_agent_is_ready(void){return ready;}
void ai_audio_player_stop(int x){stops++;}
void tuya_ai_agent_set_scode(int x){}
void tuya_ai_input_start(bool x){recording=true;}
void tuya_ai_input_stop(void){recording=false;}
void ai_audio_input_wakeup_set(bool x){listening=x;}
void tuya_ai_output_stop(bool x){}
void tuya_ai_agent_event(int x,int y){breaks++;}
void ai_audio_input_reset(void){resets++;}
static uint32_t clock_ms = 100;
uint32_t tal_system_get_millisecond(void){return clock_ms;}
static bool playing;
bool ai_audio_player_is_playing(void){return playing;}
void ai_user_event_notify(int x,void*y){}
int ai_mode_register(int x,AI_MODE_HANDLE_T*y){return 0;}
#include "ai_mode_a100.c"
static void emit(int type){AI_NOTIFY_EVENT_T e={type}; on_event(&e);}
int main(void){
 run(NULL);
 for(int stage=0;stage<3;stage++){
  key(TDL_BUTTON_PRESS_SINGLE_CLICK,NULL); run(NULL);
  assert(listening && !a100_voice_accept_reply());
  vad(AI_AUDIO_VAD_START); assert(recording && a100_voice_sending());
  if(stage){vad(0);emit(AI_USER_EVT_ASR_OK);run(NULL);assert(state()==AI_MODE_STATE_THINK);}
  if(stage==2){emit(AI_USER_EVT_TTS_PRE);run(NULL);assert(state()==AI_MODE_STATE_SPEAK);}
  int s=stops,b=breaks,r=resets;
  emit(AI_USER_EVT_EXIT); assert(!a100_voice_sending()&&!a100_voice_accept_reply());
  run(NULL);assert(stops>s && breaks>b && resets>r && !recording && !listening);
  emit(AI_USER_EVT_TTS_PRE);emit(AI_USER_EVT_PLAY_END);vad(AI_AUDIO_VAD_START);run(NULL);
  assert(state()==AI_MODE_STATE_IDLE && !recording);
 }
 // The page controller now owns the listen deadline and sends EXIT.
 key(TDL_BUTTON_PRESS_SINGLE_CLICK,NULL); run(NULL);
 clock_ms += 30000; run(NULL);
 assert(listening && state()==AI_MODE_STATE_LISTEN);
 emit(AI_USER_EVT_EXIT); run(NULL);
 assert(!listening && state()==AI_MODE_STATE_IDLE);
 key(TDL_BUTTON_PRESS_SINGLE_CLICK,NULL); run(NULL);
 vad(AI_AUDIO_VAD_START); clock_ms += 31000; run(NULL);
 assert(recording && a100_voice_sending());
 vad(0); emit(AI_USER_EVT_ASR_OK); run(NULL);
 playing=true; emit(AI_USER_EVT_TTS_PRE); run(NULL);
 clock_ms += 45000; run(NULL);
 assert(state()==AI_MODE_STATE_SPEAK);
 playing=false; emit(AI_USER_EVT_PLAY_END); run(NULL);
 assert(listening && state()==AI_MODE_STATE_LISTEN);
 emit(AI_USER_EVT_EXIT); run(NULL);
 ready=false; key(TDL_BUTTON_PRESS_SINGLE_CLICK,NULL);run(NULL);
 emit(AI_USER_EVT_EXIT);run(NULL);ready=true;run(NULL);
 assert(state()==AI_MODE_STATE_IDLE && !listening);
}
