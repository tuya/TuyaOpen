/* StackChan self-test. No media or network identifiers are persisted. */
#include "board_com_api.h"
#include "tal_api.h"
#include "tkl_output.h"
#include "tdl_display_manage.h"
#include "tdl_tp_manage.h"
#include "tdl_audio_manage.h"
#include "tdl_camera_manage.h"

#include "tkl_bluetooth.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

enum {WAIT, PASS, FAIL, CHECK, SKIP};
enum {LCD, RGB, POWER, RTC, LIGHT, MOTION, MAG, NFC, HEAD, TOUCH, YAW, PITCH,
      MIC, SPEAKER, CAMERA, SD, TX, RX, WIFI, BLE, TOTAL};
static const char *labels[TOTAL] = {"LCD","RGB","POWER","RTC","LIGHT","IMU","MAG","NFC","HEAD","TOUCH",
    "YAW","PITCH","MIC","SOUND","CAM","SD","IR TX","IR RX","WIFI","BLE"};
static const char *states[] = {"..","OK","FAIL","CHECK","SKIP"};
static const uint16_t colors[] = {0x7c32,0x472f,0xfaca,0xfda8,0x9d3a};
static int results[TOTAL];
static TDL_DISP_HANDLE_T lcd;
static TDL_DISP_FRAME_BUFF_T *fb;
static TDL_TP_HANDLE_T touch;
static uint8_t zones;
static THREAD_HANDLE worker;
static atomic_uint level;
static atomic_uint frames, samples, peak, clipped, changes;
static uint16_t *preview;
static const uint8_t letters[][7] = {
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},
 {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
 {15,16,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
 {7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
 {17,27,21,21,17,17,17},{17,25,25,21,19,19,17},{14,17,17,17,17,17,14},
 {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
 {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
 {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
 {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},{0,0,0,0,0,6,6}
};

static void rect(int x,int y,int w,int h,uint16_t c)
{
    if (!fb || x<0 || y<0 || x+w>320 || y+h>240) return;
    uint16_t *pixels = (uint16_t *)fb->frame;
    for(int j=y;j<y+h;j++) for(int i=x;i<x+w;i++) pixels[j*320+i]=__builtin_bswap16(c);
}
static void text_at(int x,int y,const char *s,uint16_t c)
{
    for(;*s;s++,x+=12) {
        if (*s==' ') continue;
        const uint8_t *glyph=letters[*s>='A'&&*s<='Z'?*s-'A':26];
        for(int j=0;j<7;j++) for(int i=0;i<5;i++)
            if(glyph[j]&(16>>i)) rect(x+2*i,y+2*j,2,2,c);
    }
}
static void dashboard(const char *hint)
{
    if(!fb) return;
    rect(0,0,320,240,0x08c4);
    text_at(9,6,"STACKCHAN",0x6ffa);
    text_at(170,6,"SELF TEST",0xffff);
    for(int i=0;i<TOTAL;i++){
        int x=8+160*(i/10), y=29+18*(i%10);
        text_at(x,y,labels[i],0xe75e);
        text_at(x+82,y,states[results[i]],colors[results[i]]);
    }
    rect(0,212,320,28,0x11ea);
    text_at(8,219,hint,0xffff);
    tdl_disp_dev_flush(lcd,fb);
}
static void report(int i,int state,const char *detail)
{
    results[i]=state;
    printf("SC|%s|%s|%s\n",labels[i],states[state],detail);
    fflush(stdout);
}
static void screen(void)
{
    lcd=tdl_disp_find_dev(DISPLAY_NAME);
    if(lcd && !tdl_disp_dev_open(lcd)) fb=tdl_disp_create_frame_buff(DISP_FB_TP_PSRAM,320*240*2);
    if(!fb) { report(LCD,FAIL,"open or PSRAM"); return; }
    fb->width=320; fb->height=240; fb->x_start=fb->y_start=0; fb->fmt=TUYA_PIXEL_FMT_RGB565;
    uint16_t bars[]={0xf800,0x07e0,0x001f,0xffff,0};
    for(int i=0;i<5;i++) rect(i*64,0,64,240,bars[i]);
    int rc=tdl_disp_dev_flush(lcd,fb);
    rc |= stackchan_backlight(20);
    tal_system_sleep(600);
    rc |= stackchan_backlight(85);
    tal_system_sleep(800);
    report(LCD,rc?FAIL:CHECK,"RGB white black and brightness");
}
static void sensors(void)
{
    uint8_t b=0,h=0,m=0,s=0,id=0;
    uint16_t mv=0,a=0,ir=0,p=0;
    int16_t acc[3]={0},g[3]={0},mag[3]={0};
    int rc=stackchan_battery(&b) | stackchan_bus_mv(&mv);
    printf("SC power %u percent %u mV\n",b,mv);
    report(POWER,rc||!mv?FAIL:PASS,"AXP and INA");
    rc=stackchan_clock_read(&h,&m,&s);
    uint8_t first=s;
    if(!rc) {
        tal_system_sleep(1100);
        rc=stackchan_clock_read(&h,&m,&s);
        printf("SC RTC %u:%u:%u\n",h,m,s);
    }
    if(rc){
        uint8_t raw[2]={0};
        int err=stackchan_clock_seconds_raw(&raw[0]);
        tal_system_sleep(1150);
        err |= stackchan_clock_seconds_raw(&raw[1]);
        printf("SC RTC seconds %02x %02x\n",raw[0],raw[1]);
        report(RTC,!err && (raw[0]&128) && raw[0]!=raw[1]?CHECK:FAIL,"low voltage or invalid time");
    } else report(RTC,s==first?FAIL:PASS,"tick");
    rc=stackchan_light_read(&a,&ir,&p);
    printf("SC ambient %u IR %u proximity %u\n",a,ir,p);
    report(LIGHT,rc?FAIL:PASS,"LTR raw read");
    rc=stackchan_imu_init();
    tal_system_sleep(100);
    if(!rc) rc=stackchan_imu_read(acc,g);
    printf("SC accel %d %d %d gyro %d %d %d\n",acc[0],acc[1],acc[2],g[0],g[1],g[2]);
    report(MOTION,rc||!(acc[0]|acc[1]|acc[2])?FAIL:PASS,"BMI270");
    rc=stackchan_mag_read(mag);
    printf("SC mag %d %d %d\n",mag[0],mag[1],mag[2]);
    report(MAG,rc?FAIL:PASS,"BMM150");
    rc=stackchan_nfc_read(63,&id);
    printf("SC NFC identity %02x\n",id);
    report(NFC,rc||(id&0xf8)!=0x28?FAIL:PASS,"chip identity only");
}

static void motor(int item,stackchan_axis_t axis)
{
    uint16_t start=0,after=0,end=0;
    int rc=OPRT_COM_ERROR;
    for(int retry=0;retry<4&&rc;retry++){
        tal_system_sleep(150);
        rc=stackchan_servo_position(axis,&start);
    }
    printf("SC axis %s initial %u rc %d\n",labels[item],start,rc);
    if(rc || start<50 || start>950) { report(item,FAIL,"invalid feedback, no move"); return; }
    int delta=axis==STACKCHAN_YAW && start>460 ? -5:5;
    if(axis==STACKCHAN_PITCH && start>880) {report(item,SKIP,"near limit");return;}
    // Take up backlash at the measured origin before sampling displacement.
    if(stackchan_move(axis,0,start,350)){report(item,FAIL,"hold");return;}
    tal_system_sleep(550);
    uint16_t held=0;
    if(stackchan_servo_position(axis,&held) || abs((int)held-start)>20){
        report(item,FAIL,"unstable origin");return;
    }
    printf("SC %s hold %u\n",labels[item],held);
    if(axis==STACKCHAN_PITCH) delta=7;
    rc=stackchan_move(axis,delta,start,450);
    tal_system_sleep(650);
    rc |= stackchan_servo_position(axis,&after);
    rc |= stackchan_move(axis,0,start,450);
    tal_system_sleep(650);
    rc |= stackchan_servo_position(axis,&end);
    printf("SC %s raw %u %u %u\n",labels[item],start,after,end);
    int change=(int)after-held;
    report(item,rc||change*(delta>0?1:-1)<4||abs(change)>35||abs((int)end-start)>10?FAIL:PASS,"move and return");
}

static void microphone(TDL_AUDIO_FRAME_FORMAT_E type,TDL_AUDIO_STATUS_E status,uint8_t *data,uint32_t len)
{
    if(!data) return;
    unsigned top=atomic_load(&peak), rails=0, distinct=0, total=0;
    int previous=0;
    for(uint32_t i=0;i+1<len;i+=2){
        int v=abs((int16_t)(data[i]|(data[i+1]<<8)));
        total+=v;
        if(v>=32767) rails++;
        if(i && v!=previous) distinct++;
        previous=v;
        if((unsigned)v>top) top=v;
    }
    atomic_fetch_add(&level,total);
    atomic_fetch_add(&clipped,rails);
    atomic_fetch_add(&changes,distinct);
    atomic_store(&peak,top);
    atomic_fetch_add(&samples,len/2);
}
static void sound(void)
{
    TDL_AUDIO_HANDLE_T audio=NULL;
    if(tdl_audio_find(AUDIO_CODEC_NAME,&audio)||tdl_audio_open(audio,microphone)){
        report(MIC,FAIL,"open");report(SPEAKER,FAIL,"open");return;
    }
    tal_system_sleep(300);
    unsigned before=samples, baseline=level;
    tal_system_sleep(450);
    unsigned quiet=samples-before, ambient=(level-baseline)/(quiet?quiet:1);
    printf("SC ambient samples %u mean %u clipped %u\n",quiet,ambient,atomic_load(&clipped));
    before=samples; baseline=level;
    int16_t tone[320];
    int rc=tdl_audio_volume_set(audio,25);
    for(int n=0;n<2;n++){
        int period=n?20:32;
        for(int i=0;i<320;i++) tone[i]=((i%period)<period/2?1:-1)*3600;
        for(int j=0;j<12;j++) rc |= tdl_audio_play(audio,(uint8_t *)tone,sizeof(tone));
        tal_system_sleep(200);
    }
    rc |= tdl_audio_close(audio);
    unsigned during=samples-before, response=(level-baseline)/(during?during:1);
    printf("SC tones samples %u mean %u\n",during,response);
    printf("SC audio samples %u peak %u\n",atomic_load(&samples),atomic_load(&peak));
    printf("SC audio clipped %u changes %u\n",atomic_load(&clipped),atomic_load(&changes));
    report(MIC,samples>1600&&peak>2&&changes>100?(clipped>samples/10?CHECK:PASS):FAIL,"PCM capture");
    report(SPEAKER,rc?FAIL:CHECK,"listen for two tones");
}
static OPERATE_RET camera_frame(TDL_CAMERA_HANDLE_T h,TDL_CAMERA_FRAME_T *f)
{
    if(!f||!f->data||f->width!=320||f->height!=240||f->data_len<153600) return OPRT_INVALID_PARM;
    if(!atomic_load(&frames) && preview){
        for(int i=0;i<76800;i++) {
            unsigned y=f->data[2*i];
            preview[i]=__builtin_bswap16(((y>>3)<<11)|((y>>2)<<5)|(y>>3));
        }
    }
    atomic_fetch_add(&frames,1);
    return OPRT_OK;
}
static void camera(void)
{
    TDL_CAMERA_HANDLE_T h=tdl_camera_find_dev(CAMERA_NAME);
    TDL_CAMERA_CFG_T cfg={.fps=10,.width=320,.height=240,.out_fmt=TDL_CAMERA_FMT_YUV422,.get_frame_cb=camera_frame};
    preview=fb?(uint16_t *)fb->frame:NULL;
    if(!h||tdl_camera_dev_open(h,&cfg)){report(CAMERA,FAIL,"open");return;}
    for(int i=0;i<40&&frames<3;i++) tal_system_sleep(100);
    int rc=tdl_camera_dev_close(h);
    printf("SC camera frames %u\n",atomic_load(&frames));
    if(frames&&fb) {tdl_disp_dev_flush(lcd,fb);tal_system_sleep(1500);}
    report(CAMERA,rc||frames<2?FAIL:PASS,"QVGA YUV422");
}
static void radios(void)
{
    uint16_t count=0;
    int rc=stackchan_wifi_probe(&count);
    printf("SC WiFi AP count %u rc %d\n",count,rc);
    report(WIFI,rc?FAIL:(count?PASS:CHECK),"scan only");
    dashboard("BLE CONTROLLER");
    TKL_BLE_GAP_SCAN_PARAMS_T scan={.interval=80,.window=40,.active=0};
    rc=tkl_ble_stack_init(TKL_BLE_ROLE_SERVER);
    if(!rc) rc=tkl_ble_gap_scan_start(&scan);
    if(!rc) {
        tal_system_sleep(1500);
        rc=tkl_ble_gap_scan_stop();
    }
    printf("SC BLE scan rc %d\n",rc);
    report(BLE,rc?FAIL:PASS,"passive scan start and stop");
}
static void poll_inputs(void)
{
    uint8_t z[3]={0};
    if(stackchan_touch(z)) {
        if(results[HEAD]!=FAIL) report(HEAD,FAIL,"read");
    } else {
        uint8_t before=zones;
        for(int i=0;i<3;i++) if(z[i]) zones|=1<<i;
        if(zones!=before){
            printf("SC head mask %u\n",zones);
            if(zones==7) report(HEAD,PASS,"three zones");
        }
    }
    if(touch){
        uint8_t n=0;
        TDL_TP_POS_T pt={0};
        if(tdl_tp_dev_read(touch,1,&pt,&n)){
            if(results[TOUCH]!=FAIL) report(TOUCH,FAIL,"read");
        }else if(n&&pt.x<320&&pt.y<240&&results[TOUCH]!=PASS){
            printf("SC touch %d %d\n",pt.x,pt.y);
            report(TOUCH,PASS,"coordinate");
        }
    }
}
static atomic_int ir_status;
static THREAD_HANDLE ir_task;
static void emitter(void *arg)
{
    const stackchan_pulse_t tx[]={{900,600},{500,1100},{500,600},{500,600},{500,600}};
    tal_system_sleep(150);
    atomic_store(&ir_status,stackchan_ir_send(tx,5));
    tal_thread_delete(ir_task);
}

static void run(void *arg)
{
    tal_log_init(TAL_LOG_LEVEL_NOTICE,2048,(TAL_LOG_OUTPUT_CB)tkl_log_output);
    tal_system_sleep(1700);
    printf("SC BEGIN STACKCHAN\n");
    int rc=board_register_hardware();
    printf("SC board rc %d\n",rc);
    if(rc) {printf("SC STOP board init failed\n");goto idle;}
    screen();
    touch=tdl_tp_find_dev(DISPLAY_NAME);
    if(!touch||tdl_tp_dev_open(touch)) {touch=NULL;report(TOUCH,FAIL,"open");}
    else report(TOUCH,CHECK,"tap screen");
    report(HEAD,CHECK,"touch all three zones");
    dashboard("TOUCH SCREEN AND HEAD");
    uint16_t pixels[12]={0};
    for(int i=0;i<12;i++){
        pixels[i]=(uint16_t[]){0x3800,0x01c0,0x0007}[i%3];
        rc |= stackchan_rgb(pixels);
        poll_inputs();
        tal_system_sleep(100);
    }
    memset(pixels,0,sizeof(pixels));
    rc |= stackchan_rgb(pixels);
    report(RGB,rc?FAIL:CHECK,"twelve LEDs");
    sensors();
    dashboard("MOTION TEST");
    if(!stackchan_servo_power(true)){
        motor(YAW,STACKCHAN_YAW);
        motor(PITCH,STACKCHAN_PITCH);
    } else {report(YAW,FAIL,"power");report(PITCH,FAIL,"power");}
    if(stackchan_servo_power(false)) printf("SC ERROR servo power off\n");
    dashboard("AUDIO TEST");
    sound();
    dashboard("CAMERA TEST");
    camera();
    dashboard("SD CARD TEST");
    tal_system_sleep(200);
    if(!fb||stackchan_sd_mount()) report(SD,SKIP,"card absent or mount failed");
    else {
        int status=stackchan_sd_unmount();
        report(SD,status?FAIL:PASS,"mount and unmount");
    }
    dashboard("POINT IR REMOTE HERE");
    stackchan_pulse_t pulses[96]={0};
    THREAD_CFG_T ir_cfg={.stackDepth=4096,.priority=THREAD_PRIO_1,.thrdname="ir-test"};
    atomic_store(&ir_status,OPRT_COM_ERROR);
    rc=tal_thread_create_and_start(&ir_task,NULL,NULL,emitter,NULL,&ir_cfg);
    size_t n=96;
    int rx=stackchan_ir_receive(pulses,&n,2500);
    tal_system_sleep(300);
    bool echo=!rx && n>=4 && abs((int)pulses[0].mark_us-900)<250 &&
              abs((int)pulses[1].space_us-1100)<250;
    printf("SC IR symbols %u echo %d rc %d\n",(unsigned)n,echo,rx);
    report(TX,rc||ir_status?FAIL:echo?PASS:CHECK,"38 kHz");
    report(RX,rx==OPRT_TIMEOUT?CHECK:rx?FAIL:n>=4?PASS:CHECK,"IR pulses");
    dashboard("WIFI SCAN");
    radios();
    printf("SC END AUTO\n");
    int loops=0;
    while(1){
        poll_inputs();
        if(++loops%40==0) printf("SC live HEAD=%d TOUCH=%d IR=%d\n",results[HEAD],results[TOUCH],results[RX]);
        if(results[RX]==CHECK){
            n=96;
            if(!stackchan_ir_receive(pulses,&n,100)&&n>=4) report(RX,PASS,"IR pulses");
        }
        dashboard(zones!=7?"TOUCH ALL HEAD ZONES":results[TOUCH]!=PASS?"TAP SCREEN":"TEST COMPLETE");
        tal_system_sleep(150);
    }
idle:
    while(1) tal_system_sleep(1000);
}
void tuya_app_main(void)
{
    THREAD_CFG_T cfg={.stackDepth=12288,.priority=THREAD_PRIO_1,.thrdname="stackchan-test"};
    tal_thread_create_and_start(&worker,NULL,NULL,run,NULL,&cfg);
}
