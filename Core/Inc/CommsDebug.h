/*********************************************************************************************
//                      CommsDebug 组态调试通信协议 V2 驱动（下位机 / 单片机侧）
// * 协议简介
// * =======================================
// * 帧格式：[SOF 0xA5][CMD 1B][LEN 1B][PAYLOAD LEN 字节][CRC8 1B]，整帧 = LEN + 4 字节。
// * 多字节整数一律小端（Little-Endian）。CRC8 多项式 0x07，初值 0x00，无反转，
// *   覆盖 CMD + LEN + PAYLOAD。
// * 命令码（上行=设备→主机，下行=主机→设备）：
// *   0x01 GROUP_DATA    上行 订阅组批量上报（不带变量ID，按订阅顺序）
// *   0x02 SPARSE        上行 稀疏变化上报 [vid][val]...
// *   0x03 WAVE          上行 波形批量 [gid][count][dt][采样...]
// *   0x04 EVENT         上行 事件/告警 [vid][code]
// *   0x10 SUBSCRIBE     下行 订阅配置 [gid][period_lo][period_hi][vid...]
// *   0x20 WRITE         下行 写变量 [vid][val]...
// *   0x21 READ          下行 读变量 [vid]...
// *   0x22 VAR_TABLE_REQ 下行 请求变量表（空负载）
// *   0x23 VAR_TABLE     上行 变量表下发
// *   0x30 CONTROL       下行 控件事件 [ctrlId][val(LE int16)]
// *   0x7F ACK           双向 通用应答
// * =======================================
// *
// * 用法
// * =======================================
// * 1) 准备底层发送函数：
// *      uint8_t UartSend(const uint8_t *buf, uint16_t len){ ... 写入串口发送寄存器 ... return 1; }
// * 2) 初始化并挂接发送、注册回调：
// *      CommsDebug_SetTransmitFn(UartSend);
// *      CommsDebug_SetControlCallback(OnControl);   // 主机下发控件事件
// *      CommsDebug_SetWriteCallback(OnWrite);       // 主机写可写变量
// *      CommsDebug_Init();                          // 装载 CommsDebug_Var.h 中的变量表
// * 3) 接收：每收到 1 字节调用一次
// *      CommsDebug_FeedRxByte(rx_byte);
// * 4) 周期：定时中断（如 SysTick 1ms）调用，驱动按订阅周期自动上报组批量数据
// *      CommsDebug_Tick(1);
// * 5) 采集后更新变量（设备侧）：
// *      CommsDebug_SetVar(1, 23.5f);                // 线上 235 -> 物理 23.5℃
// *      CommsDebug_SendSparseVar(1, 23.5f);         // 变化量可主动稀疏上报
// * 6) 主机下发的写/控件事件在回调里处理：
// *      void OnControl(uint8_t ctrlId, int16_t val){ if(ctrlId==0) SetMotor(val); }
// *      void OnWrite(uint8_t vid, float physical){ if(vid==6) target = physical; }
// *
// * 协议示例
// *   主机订阅组0 变量[1,2] 周期100ms：A5 10 05 | 00 64 00 01 02 | <CRC>
// *   设备回组批量(组0, v1=3000, v2=235)：A5 01 05 | 00 B8 0B EB 00 | <CRC>
// *   主机写变量6 物理1500(Int16 scale1)：A5 20 03 | 06 DC 05 | <CRC>
// *
// **********************************************************************************************/
#ifndef __COMMS_DEBUG_H
#define __COMMS_DEBUG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ----------------------------- 配置 ----------------------------- */
#ifndef COMMS_DEBUG_MAX_VARS
#define COMMS_DEBUG_MAX_VARS        64      /* 变量表最大容量 */
#endif
#ifndef COMMS_DEBUG_MAX_GROUPS
#define COMMS_DEBUG_MAX_GROUPS      8       /* 订阅组最大数量 */
#endif
#ifndef COMMS_DEBUG_GROUP_MAX_VARS
#define COMMS_DEBUG_GROUP_MAX_VARS  32      /* 单个订阅组最多变量数 */
#endif

/* ----------------------------- 数据类型 ----------------------------- */
/******************************************************************************
函数：（类型枚举）CommsDebugVarType
参数：无
返回：无
说明：变量线上数据类型；Int16 为默认且最省字节；String 保留未启用。
******************************************************************************/
typedef enum
{
    COMMS_DEBUG_TYPE_BOOL    = 0,   /* 1 字节  0/1 */
    COMMS_DEBUG_TYPE_INT8    = 1,   /* 1 字节  有符号 8 位 */
    COMMS_DEBUG_TYPE_UINT8   = 2,   /* 1 字节  无符号 8 位 */
    COMMS_DEBUG_TYPE_INT16   = 3,   /* 2 字节  有符号 16 位（默认，最省字节） */
    COMMS_DEBUG_TYPE_UINT16  = 4,   /* 2 字节  无符号 16 位 */
    COMMS_DEBUG_TYPE_INT32   = 5,   /* 4 字节  有符号 32 位 */
    COMMS_DEBUG_TYPE_FLOAT32 = 6,   /* 4 字节  IEEE-754 单精度 */
    COMMS_DEBUG_TYPE_STRING  = 7    /* 变长（保留，当前未启用） */
} CommsDebugVarType;

/* ----------------------------- 变量表静态描述 ----------------------------- */
/******************************************************************************
结构体：CommsDebugVarDef
说明：变量表的静态常量描述项，字段顺序与 CommsDebug_RegisterVar 参数一致。
      上位机变量管理器的生成 Var.h 功能会整体生成 CommsDebug_Var.h，其中包含
          static const CommsDebugVarDef kCommsDebugVarTable[] = { ... };
      CommsDebug.c 自动 #include 该头文件并在 Init() 中装载，替换头文件即可更新。
      name/unit 为 UTF-8 字符串（可为 NULL 或 ""），随 0x23 变量表上报 PC 显示。
******************************************************************************/
typedef struct
{
    uint8_t id;
    uint8_t type;
    float scale;
    float offset;
    uint8_t writable;
    uint16_t periodMs;
    uint8_t groupId;
    const char *name;
    const char *unit;
} CommsDebugVarDef;

/* ----------------------------- 帧常量 ----------------------------- */
#define COMMS_DEBUG_SOF					0xA5
#define COMMS_DEBUG_CMD_GROUP_DATA		0x01
#define COMMS_DEBUG_CMD_SPARSE			0x02
#define COMMS_DEBUG_CMD_WAVE			0x03
#define COMMS_DEBUG_CMD_EVENT			0x04
#define COMMS_DEBUG_CMD_SUBSCRIBE		0x10
#define COMMS_DEBUG_CMD_WRITE			0x20
#define COMMS_DEBUG_CMD_READ			0x21
#define COMMS_DEBUG_CMD_VAR_TABLE_REQ	0x22
#define COMMS_DEBUG_CMD_VAR_TABLE		0x23
#define COMMS_DEBUG_CMD_CONTROL			0x30
#define COMMS_DEBUG_CMD_ACK				0x7F

/* ----------------------------- 回调类型 ----------------------------- */
/******************************************************************************
函数：CommsDebug_TransmitFn
参数：buf=待发送的完整一帧字节；len=字节数
返回：1=已交给底层发出；0=底层正忙、本帧未发出
说明：底层发送函数指针，由用户实现。
      变量表分片按此返回值逐片发送，返回 0 时驱动在下一次 Tick 重试当前片。
******************************************************************************/
typedef uint8_t (*CommsDebug_TransmitFn)(const uint8_t *buf, uint16_t len);

/******************************************************************************
函数：CommsDebug_WriteFn
参数：vid=被写的变量 ID；physical=主机下发的物理值
返回：无
说明：主机 WRITE 可写变量时的回调。
******************************************************************************/
typedef void (*CommsDebug_WriteFn)(uint8_t vid, float physical);

/******************************************************************************
函数：CommsDebug_ControlFn
参数：ctrlId=组态控件编号；val=控件值（小端 int16）
返回：无
说明：主机 CONTROL 控件事件时的回调。
******************************************************************************/
typedef void (*CommsDebug_ControlFn)(uint8_t ctrlId, int16_t val);

/******************************************************************************
函数：CommsDebug_VarTableReqFn
参数：无
返回：非 0 表示用户已自行处理变量表请求，驱动不再自动回表；0 表示由驱动自动回表
说明：主机 VAR_TABLE_REQ 时的可选回调，用于自定义变量表内容。
******************************************************************************/
typedef uint8_t (*CommsDebug_VarTableReqFn)(void);

/* ============================== 对外接口 ============================== */

/******************************************************************************
函数：CommsDebug_Init
参数：无
返回：无
说明：初始化驱动，清空变量表、订阅组与接收状态机（上电调一次）。
******************************************************************************/
void CommsDebug_Init(void);

/******************************************************************************
函数：CommsDebug_SetTransmitFn
参数：fn=底层发送函数
返回：无
说明：挂接串口/TCP 发送函数；未挂接时所有上行帧被丢弃。
******************************************************************************/
void CommsDebug_SetTransmitFn(CommsDebug_TransmitFn fn);

/******************************************************************************
函数：CommsDebug_RegisterVar
参数：id=变量编号(0..255)；type=数据类型；scale/offset=物理值换算系数；
      writable=是否可写；periodMs=上报周期(0=仅变化时上报)；groupId=所属订阅组；
      name/unit=变量名称与单位(UTF-8 字符串，可为 NULL 或 "")，随变量表上报 PC 显示
返回：变量表索引，满则返回 -1
说明：注册一个本地变量；须在主循环开始前完成全部注册。
******************************************************************************/
int8_t CommsDebug_RegisterVar(uint8_t id, uint8_t type, float scale, float offset,
                              uint8_t writable, uint16_t periodMs, uint8_t groupId,
                              const char *name, const char *unit);

/******************************************************************************
函数：CommsDebug_RegisterVarTable
参数：defs=上位机生成的静态变量描述表；count=表项个数
返回：成功装载的变量个数
说明：一次性装载整张变量表，替换此前所有已注册变量（内部先清空）。
      CommsDebug_Init() 已通过 CommsDebug_Var.h 中的 CommsDebug_Var_Register() 自动调用本函数；
      应用若自行装载其它表，须放在 CommsDebug_Init() 之后。
      count 超过 COMMS_DEBUG_MAX_VARS 时只装载前 MAX_VARS 个。
******************************************************************************/
uint8_t CommsDebug_RegisterVarTable(const CommsDebugVarDef *defs, uint16_t count);

/******************************************************************************
函数：CommsDebug_SetVar
参数：id=变量编号；physical=要设置的物理值
返回：无
说明：设置变量物理值（设备→主机）；内部按 scale/offset 量化为线上原始值。
******************************************************************************/
void CommsDebug_SetVar(uint8_t id, float physical);

/******************************************************************************
函数：CommsDebug_GetVar
参数：id=变量编号；physical=输出参数，返回该变量物理值
返回：1=成功；0=未找到该变量
说明：读取变量物理值（含主机 WRITE 回来的值）。
******************************************************************************/
uint8_t CommsDebug_GetVar(uint8_t id, float *physical);

/******************************************************************************
函数：CommsDebug_FeedRxByte
参数：b=收到的 1 字节
返回：无
说明：把串口/TCP 收到的每个字节喂入驱动；内部完成解帧、CRC 与下行指令分发。
******************************************************************************/
void CommsDebug_FeedRxByte(uint8_t b);

/******************************************************************************
函数：CommsDebug_Tick
参数：ms=距上次调用的毫秒数
返回：无
说明：周期滴答（建议 1ms 定时中断调用），按订阅周期自动上报组批量数据。
******************************************************************************/
void CommsDebug_Tick(uint16_t ms);

/******************************************************************************
函数：CommsDebug_SendGroup
参数：gid=订阅组编号
返回：无
说明：立即上报某订阅组的批量数据（GROUP_DATA，按订阅顺序不带变量 ID）。
******************************************************************************/
void CommsDebug_SendGroup(uint8_t gid);

/******************************************************************************
函数：CommsDebug_SetBroadcast
参数：period=广播周期(ms)；varIds=广播变量 ID 数组；count=变量个数
返回：无
说明：设置一个“始终广播”组（固定为组 0）：无论主机是否订阅，设备都会按
      period 周期上报该组（GROUP_DATA），用于无 PC 时的逻辑分析仪抓包 /
      连线排查。varIds 须为已注册变量；count 超过上限时截断。
******************************************************************************/
void CommsDebug_SetBroadcast(uint16_t period, const uint8_t *varIds, uint8_t count);

/******************************************************************************
函数：CommsDebug_SendSparse
参数：vids=变量 ID 数组；values=对应的物理值数组；n=变量个数
返回：无
说明：稀疏上报 n 个变量当前值（SPARSE [vid][val]...），用于变化量上报。
******************************************************************************/
void CommsDebug_SendSparse(const uint8_t *vids, const float *values, uint8_t n);

/******************************************************************************
函数：CommsDebug_SendSparseVar
参数：vid=变量编号；value=物理值
返回：无
说明：稀疏上报单个变量（SPARSE），为 SendSparse 的便捷封装。
******************************************************************************/
void CommsDebug_SendSparseVar(uint8_t vid, float value);

/******************************************************************************
函数：CommsDebug_SendWave
参数：gid=订阅组编号；count=采样点数；dtMs=采样间隔(ms)；
      samples=已按组订阅顺序打包好的采样点字节流；sampleBytes=总字节数
返回：无
说明：波形批量上报（WAVE [gid][count][dt][采样...]），用于示波器/趋势曲线。
******************************************************************************/
void CommsDebug_SendWave(uint8_t gid, uint8_t count, uint8_t dtMs,
                         const uint8_t *samples, uint16_t sampleBytes);

/******************************************************************************
函数：CommsDebug_SendEvent
参数：vid=关联变量编号；code=事件/告警代码（应用自定义）
返回：无
说明：事件/告警上报（EVENT [vid][code]）。
******************************************************************************/
void CommsDebug_SendEvent(uint8_t vid, uint8_t code);

/******************************************************************************
函数：CommsDebug_SendVarTable
参数：无
返回：无
说明：启动变量表上报（VAR_TABLE），按已注册变量表构建二进制表。
      分片由 CommsDebug_Tick 逐片发出，底层忙时保留当前片等待重试。
******************************************************************************/
void CommsDebug_SendVarTable(void);

/******************************************************************************
函数：CommsDebug_SendAck
参数：code=应答代码
返回：无
说明：通用应答（ACK）。
******************************************************************************/
void CommsDebug_SendAck(uint8_t code);

/******************************************************************************
函数：CommsDebug_GroupSampleSize
参数：gid=订阅组编号
返回：该组单个采样点（全部变量）的字节数
说明：用于打包 WAVE 采样前预知单点大小。
******************************************************************************/
uint16_t CommsDebug_GroupSampleSize(uint8_t gid);

/******************************************************************************
函数：CommsDebug_PackGroupSample
参数：gid=订阅组编号；out=输出缓冲区
返回：写入的字节数（应等于 CommsDebug_GroupSampleSize 返回值）
说明：把某订阅组当前值按订阅顺序打包，供构建 WAVE 采样缓冲。
******************************************************************************/
uint16_t CommsDebug_PackGroupSample(uint8_t gid, uint8_t *out);

/******************************************************************************
函数：CommsDebug_SetWriteCallback
参数：fn=写变量回调
返回：无
说明：注册主机 WRITE 可写变量时的回调。
******************************************************************************/
void CommsDebug_SetWriteCallback(CommsDebug_WriteFn fn);

/******************************************************************************
函数：CommsDebug_SetControlCallback
参数：fn=控件事件回调
返回：无
说明：注册主机 CONTROL 控件事件时的回调。
******************************************************************************/
void CommsDebug_SetControlCallback(CommsDebug_ControlFn fn);

/******************************************************************************
函数：CommsDebug_SetVarTableReqCallback
参数：fn=变量表请求回调
返回：无
说明：注册主机 VAR_TABLE_REQ 时的可选回调；返回非 0 时驱动不再自动回表。
******************************************************************************/
void CommsDebug_SetVarTableReqCallback(CommsDebug_VarTableReqFn fn);

/******************************************************************************
函数：CommsDebug_ToRaw
参数：type=数据类型；scale/offset=换算系数；physical=物理值
返回：线上原始值（整数解释；Float32 为其位模式）
说明：物理值 -> 线上原始值的换算工具，供用户直接使用。
******************************************************************************/
int32_t CommsDebug_ToRaw(uint8_t type, float scale, float offset, float physical);

/******************************************************************************
函数：CommsDebug_FromRaw
参数：type=数据类型；scale/offset=换算系数；raw=线上原始值
返回：物理值
说明：线上原始值 -> 物理值的换算工具，供用户直接使用。
******************************************************************************/
float CommsDebug_FromRaw(uint8_t type, float scale, float offset, int32_t raw);

#ifdef __cplusplus
}
#endif

#endif /* __COMMS_DEBUG_H */
