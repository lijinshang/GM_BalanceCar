/*********************************************************************************************
// CommsDebug 组态调试通信协议 V2 驱动（下位机 / 单片机侧）
// * 实现 CommsDebug 组态仪表盘主机端 ProtocolV2（见 CommsDebug.h 用法与移植说明）。
// * 完整用法与移植注意见 CommsDebug.h 顶部注释。
// *
// * 最小示例（STM32 HAL 伪代码）：
// *   uint8_t UartSend(const uint8_t *b, uint16_t n){ HAL_UART_Transmit(&huart1,b,n,HAL_MAX_DELAY); return 1; }
// *   void OnControl(uint8_t id, int16_t v){ if(id==0) SetMotor(v); }
// *   CommsDebug_SetTransmitFn(UartSend);
// *   CommsDebug_SetControlCallback(OnControl);
// *   CommsDebug_Init();                       // 装载 CommsDebug_Var.h 中的变量表
// *   // 串口中断：CommsDebug_FeedRxByte(rx);    SysTick 1ms：CommsDebug_Tick(1);
// *   // 采集后：CommsDebug_SetVar(1, 23.5f);   CommsDebug_SendSparseVar(1, 23.5f);
// **********************************************************************************************/

#include <string.h>

#include "CommsDebug.h"
#include "CommsDebug_Var.h"   /* 上位机生成的变量表 */

/* ============================== 内部存储 ============================== */
typedef struct
{
	uint8_t  id;
	uint8_t  type;
	float    scale;
	float    offset;
	uint8_t  writable;
	uint16_t periodMs;
	uint8_t  groupId;
	const char *name;
	const char *unit;
	union
	{
		int32_t  i;
		uint32_t u;
		float    f;
	} raw;
} CommsDebugVar;

typedef struct
{
	uint8_t  gid;
	uint16_t period;
	uint8_t  varIds[COMMS_DEBUG_GROUP_MAX_VARS];
	uint8_t  count;
	uint16_t tick;
	uint8_t  active;
} CommsDebugGroup;

static CommsDebugVar    g_Vars[COMMS_DEBUG_MAX_VARS];
static uint8_t         g_VarCount = 0;
static CommsDebugGroup g_Groups[COMMS_DEBUG_MAX_GROUPS];

static CommsDebug_TransmitFn       g_TransmitFn    = 0;
static CommsDebug_WriteFn          g_WriteFn       = 0;
static CommsDebug_ControlFn        g_ControlFn     = 0;
static CommsDebug_VarTableReqFn    g_VarTableReqFn = 0;


static volatile uint8_t s_VtTotal   = 0;
static volatile uint8_t s_VtSeq     = 0;
static volatile uint8_t s_VtVarIdx  = 0;
static volatile uint8_t s_VtSending = 0;

typedef enum
{
	RX_IDLE = 0,
	RX_CMD,
	RX_LEN,
	RX_PAYLOAD,
	RX_CRC
} CommsDebugRxState;

static CommsDebugRxState g_RxState = RX_IDLE;
static uint8_t  g_RxCmd = 0;
static uint8_t  g_RxLen = 0;
static uint8_t  g_RxIdx = 0;
static uint8_t  g_RxPayload[256];

/* ============================== 内部辅助 ============================== */

/******************************************************************************
函数：crc8_byte
参数：crc=当前 CRC 值；data=参与计算的字节
返回：计算后的 CRC 值
说明：单字节 CRC8 步进，多项式 0x07、初值 0x00、无反转。
******************************************************************************/
static uint8_t crc8_byte(uint8_t crc, uint8_t data)
{
	crc ^= data;
	for (int j = 0; j < 8; j++)
		crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
	return crc;
}

/******************************************************************************
函数：VarTypeSize
参数：type=数据类型
返回：该类型占用字节数（String 返回 0，保留）
说明：获取单个变量线上字节长度。
******************************************************************************/
static uint8_t VarTypeSize(uint8_t type)
{
	if (type == COMMS_DEBUG_TYPE_INT16 || type == COMMS_DEBUG_TYPE_UINT16) return 2;
	if (type == COMMS_DEBUG_TYPE_INT32 || type == COMMS_DEBUG_TYPE_FLOAT32) return 4;
	if (type == COMMS_DEBUG_TYPE_STRING) return 0; /* 保留 */
	return 1; /* BOOL / INT8 / UINT8 */
}

/******************************************************************************
函数：FindVar
参数：id=变量编号
返回：变量指针，未找到返回 0
说明：按 ID 查找变量。
******************************************************************************/
static CommsDebugVar *FindVar(uint8_t id)
{
	for (uint8_t i = 0; i < g_VarCount; i++)
		if (g_Vars[i].id == id) return &g_Vars[i];
	return 0;
}

/******************************************************************************
函数：FindGroup
参数：gid=订阅组编号
返回：订阅组指针，未找到返回 0
说明：查找已激活的订阅组。
******************************************************************************/
static CommsDebugGroup *FindGroup(uint8_t gid)
{
	for (uint8_t i = 0; i < COMMS_DEBUG_MAX_GROUPS; i++)
		if (g_Groups[i].active && g_Groups[i].gid == gid) return &g_Groups[i];
	return 0;
}

/* 处理一帧已校验通过的指令（下行 / ACK），定义见文件末尾 */
static void CommsDebug_ProcessFrame(uint8_t cmd, const uint8_t *p, uint8_t len);

/******************************************************************************
函数：CommsDebug_ToRaw
参数：type=数据类型；scale/offset=换算系数；physical=物理值
返回：线上原始值（整数解释；Float32 为其位模式）
说明：物理值 -> 线上原始值；scale=0 时按 1 处理，自带四舍五入。
******************************************************************************/
int32_t CommsDebug_ToRaw(uint8_t type, float scale, float offset, float physical)
{
	if (type == COMMS_DEBUG_TYPE_FLOAT32)
	{
		union
		{
			float f;
			int32_t i;
		} u;
		u.f = physical;
		return u.i;
	}
	if (scale == 0.0f) scale = 1.0f;
	float x = (physical - offset) / scale;
	int32_t r = (x >= 0.0f) ? (int32_t)(x + 0.5f) : (int32_t)(x - 0.5f);
	return r;
}

/******************************************************************************
函数：CommsDebug_FromRaw
参数：type=数据类型；scale/offset=换算系数；raw=线上原始值
返回：物理值
说明：线上原始值 -> 物理值；Float32 直接按位还原。
******************************************************************************/
float CommsDebug_FromRaw(uint8_t type, float scale, float offset, int32_t raw)
{
	if (type == COMMS_DEBUG_TYPE_FLOAT32)
	{
		union
		{
			float f;
			int32_t i;
		} u;
		u.i = raw;
		return u.f;
	}
	return (float)raw * scale + offset;
}

/******************************************************************************
函数：EncodeVar
参数：v=变量指针；out=输出缓冲区
返回：写入字节数
说明：把变量当前 raw 按类型小端编码进 out。
******************************************************************************/
static uint8_t EncodeVar(CommsDebugVar *v, uint8_t *out)
{
	switch (v->type)
	{
	case COMMS_DEBUG_TYPE_BOOL:
		out[0] = (v->raw.i != 0) ? 1 : 0;
		return 1;
	case COMMS_DEBUG_TYPE_INT8:
		out[0] = (uint8_t)(int8_t)v->raw.i;
		return 1;
	case COMMS_DEBUG_TYPE_UINT8:
		out[0] = (uint8_t)v->raw.i;
		return 1;
	case COMMS_DEBUG_TYPE_INT16:
	{
		int16_t x = (int16_t)v->raw.i;
		out[0] = (uint8_t)(x & 0xFF);
		out[1] = (uint8_t)((x >> 8) & 0xFF);
		return 2;
	}
	case COMMS_DEBUG_TYPE_UINT16:
	{
		uint16_t x = (uint16_t)v->raw.i;
		out[0] = (uint8_t)(x & 0xFF);
		out[1] = (uint8_t)((x >> 8) & 0xFF);
		return 2;
	}
	case COMMS_DEBUG_TYPE_INT32:
	{
		int32_t x = v->raw.i;
		out[0] = (uint8_t)(x & 0xFF);
		out[1] = (uint8_t)((x >> 8) & 0xFF);
		out[2] = (uint8_t)((x >> 16) & 0xFF);
		out[3] = (uint8_t)((x >> 24) & 0xFF);
		return 4;
	}
	case COMMS_DEBUG_TYPE_FLOAT32:
	{
		uint32_t x = v->raw.u;
		out[0] = (uint8_t)(x & 0xFF);
		out[1] = (uint8_t)((x >> 8) & 0xFF);
		out[2] = (uint8_t)((x >> 16) & 0xFF);
		out[3] = (uint8_t)((x >> 24) & 0xFF);
		return 4;
	}
	default:
		return 0;
	}
}

/******************************************************************************
函数：DecodeVar
参数：v=变量指针；in=输入缓冲区
返回：无
说明：从 in 按类型小端解码写入变量 raw。
******************************************************************************/
static void DecodeVar(CommsDebugVar *v, const uint8_t *in)
{
	switch (v->type)
	{
	case COMMS_DEBUG_TYPE_BOOL:
		v->raw.i = in[0] ? 1 : 0;
		break;
	case COMMS_DEBUG_TYPE_INT8:
		v->raw.i = (int32_t)(int8_t)in[0];
		break;
	case COMMS_DEBUG_TYPE_UINT8:
		v->raw.i = in[0];
		break;
	case COMMS_DEBUG_TYPE_INT16:
		v->raw.i = (int32_t)(int16_t)(in[0] | (in[1] << 8));
		break;
	case COMMS_DEBUG_TYPE_UINT16:
		v->raw.i = (int32_t)(uint16_t)(in[0] | (in[1] << 8));
		break;
	case COMMS_DEBUG_TYPE_INT32:
		v->raw.i = (int32_t)(in[0] | (in[1] << 8) | (in[2] << 16) | (in[3] << 24));
		break;
	case COMMS_DEBUG_TYPE_FLOAT32:
		v->raw.u = (uint32_t)(in[0] | (in[1] << 8) | (in[2] << 16) | (in[3] << 24));
		break;
	default:
		break;
	}
}

/******************************************************************************
函数：CommsDebug_SendFrame
参数：cmd=命令码；payload=负载数据；len=负载长度
返回：1=已发出；0=底层忙或未挂接发送，本帧未发出
说明：组好一帧 [A5][CMD][LEN][PAYLOAD][CRC8] 并经发送回调发出。
******************************************************************************/
static uint8_t CommsDebug_SendFrame(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
	if (g_TransmitFn == 0) return 0;

	uint8_t frame[260];
	frame[0] = COMMS_DEBUG_SOF;
	frame[1] = cmd;
	frame[2] = len;
	if (len > 0 && payload) memcpy(frame + 3, payload, len);

	/* CRC8 覆盖 CMD + LEN + PAYLOAD */
	uint8_t crc = 0;
	crc = crc8_byte(crc, cmd);
	crc = crc8_byte(crc, len);
	for (uint8_t i = 0; i < len; i++) crc = crc8_byte(crc, payload[i]);
	frame[3 + len] = crc;

	return g_TransmitFn(frame, (uint16_t)len + 4);
}

/* ============================== 对外实现 ============================== */

/******************************************************************************
函数：CommsDebug_Init
参数：无
返回：无
说明：初始化驱动，清空变量表、订阅组与接收状态机。
******************************************************************************/
void CommsDebug_Init(void)
{
	g_VarCount = 0;
	memset(g_Groups, 0, sizeof(g_Groups));
	g_RxState = RX_IDLE;
	g_RxIdx = 0;
	g_RxLen = 0;
	s_VtSending = 0;
	/* 装载 CommsDebug_Var.h 中的变量表 */
	CommsDebug_Var_Register();
}

/******************************************************************************
函数：CommsDebug_SetTransmitFn
参数：fn=底层发送函数
返回：无
说明：挂接串口/TCP 发送函数。
******************************************************************************/
void CommsDebug_SetTransmitFn(CommsDebug_TransmitFn fn)
{
	g_TransmitFn = fn;
}

/******************************************************************************
函数：CommsDebug_SetWriteCallback
参数：fn=写变量回调
返回：无
说明：注册主机 WRITE 可写变量时的回调。
******************************************************************************/
void CommsDebug_SetWriteCallback(CommsDebug_WriteFn fn)
{
	g_WriteFn = fn;
}

/******************************************************************************
函数：CommsDebug_SetControlCallback
参数：fn=控件事件回调
返回：无
说明：注册主机 CONTROL 控件事件时的回调。
******************************************************************************/
void CommsDebug_SetControlCallback(CommsDebug_ControlFn fn)
{
	g_ControlFn = fn;
}

/******************************************************************************
函数：CommsDebug_SetVarTableReqCallback
参数：fn=变量表请求回调
返回：无
说明：注册主机 VAR_TABLE_REQ 时的可选回调；返回非 0 时驱动不再自动回表。
******************************************************************************/
void CommsDebug_SetVarTableReqCallback(CommsDebug_VarTableReqFn fn)
{
	g_VarTableReqFn = fn;
}

/******************************************************************************
函数：CommsDebug_RegisterVar
参数：id=变量编号；type=数据类型；scale/offset=换算系数；
      writable=是否可写；periodMs=上报周期；groupId=所属订阅组；
      name/unit=变量名称与单位(UTF-8，可为 NULL)
返回：变量表索引，满则返回 -1
说明：注册一个本地变量；已存在同名 id 时覆盖；须在上电初始化阶段完成。
******************************************************************************/
int8_t CommsDebug_RegisterVar(uint8_t id, uint8_t type, float scale, float offset,
                              uint8_t writable, uint16_t periodMs, uint8_t groupId,
                              const char *name, const char *unit)
{
	if (g_VarCount >= COMMS_DEBUG_MAX_VARS) return -1;
	CommsDebugVar *v = FindVar(id);
	if (v == 0) v = &g_Vars[g_VarCount++];
	v->id = id;
	v->type = type;
	v->scale = scale;
	v->offset = offset;
	v->writable = writable ? 1 : 0;
	v->periodMs = periodMs;
	v->groupId = groupId;
	v->name = name;
	v->unit = unit;
	v->raw.i = 0;
	return (int8_t)(v - g_Vars);
}

/******************************************************************************
函数：CommsDebug_RegisterVarTable
参数：defs=上位机生成的静态变量描述表；count=表项个数
返回：成功装载的变量个数
说明：一次性装载整张变量表。先清空已注册表再逐条注册；
      CommsDebug_Init() 末尾会自动调用（经 CommsDebug_Var.h 的 CommsDebug_Var_Register）。
******************************************************************************/
uint8_t CommsDebug_RegisterVarTable(const CommsDebugVarDef *defs, uint16_t count)
{
	uint16_t i;
	if (defs == 0) return 0;
	memset(g_Vars, 0, sizeof(g_Vars));
	g_VarCount = 0;
	if (count > COMMS_DEBUG_MAX_VARS) count = COMMS_DEBUG_MAX_VARS;
	for (i = 0; i < count; i++)
	{
		const CommsDebugVarDef *d = &defs[i];
		if (CommsDebug_RegisterVar(d->id, d->type, d->scale, d->offset,
		                           d->writable, d->periodMs, d->groupId,
		                           d->name, d->unit) < 0)
			break;
	}
	return g_VarCount;
}

/******************************************************************************
函数：CommsDebug_SetVar
参数：id=变量编号；physical=物理值
返回：无
说明：设置变量物理值（设备→主机），内部按 scale/offset 量化。
******************************************************************************/
void CommsDebug_SetVar(uint8_t id, float physical)
{
	CommsDebugVar *v = FindVar(id);
	if (v == 0) return;
	v->raw.i = CommsDebug_ToRaw(v->type, v->scale, v->offset, physical);
}

/******************************************************************************
函数：CommsDebug_GetVar
参数：id=变量编号；physical=输出参数，返回物理值
返回：1=成功；0=未找到
说明：读取变量物理值（含主机 WRITE 回来的值）。
******************************************************************************/
uint8_t CommsDebug_GetVar(uint8_t id, float *physical)
{
	CommsDebugVar *v = FindVar(id);
	if (v == 0) return 0;
	*physical = CommsDebug_FromRaw(v->type, v->scale, v->offset, v->raw.i);
	return 1;
}

/******************************************************************************
函数：CommsDebug_GroupSampleSize
参数：gid=订阅组编号
返回：该组单个采样点（全部变量）的字节数
说明：用于打包 WAVE 采样前预知单点大小。
******************************************************************************/
uint16_t CommsDebug_GroupSampleSize(uint8_t gid)
{
	CommsDebugGroup *g = FindGroup(gid);
	if (g == 0) return 0;
	uint16_t sz = 0;
	for (uint8_t i = 0; i < g->count; i++)
	{
		CommsDebugVar *v = FindVar(g->varIds[i]);
		if (v) sz += VarTypeSize(v->type);
	}
	return sz;
}

/******************************************************************************
函数：CommsDebug_PackGroupSample
参数：gid=订阅组编号；out=输出缓冲区
返回：写入的字节数
说明：把某订阅组当前值按订阅顺序打包，供构建 WAVE 采样缓冲。
******************************************************************************/
uint16_t CommsDebug_PackGroupSample(uint8_t gid, uint8_t *out)
{
	CommsDebugGroup *g = FindGroup(gid);
	if (g == 0) return 0;
	uint16_t n = 0;
	for (uint8_t i = 0; i < g->count; i++)
	{
		CommsDebugVar *v = FindVar(g->varIds[i]);
		if (v) n += EncodeVar(v, out + n);
	}
	return n;
}

/******************************************************************************
函数：CommsDebug_SendGroup
参数：gid=订阅组编号
返回：无
说明：立即上报某订阅组的批量数据（GROUP_DATA，按订阅顺序不带变量 ID）。
******************************************************************************/
void CommsDebug_SendGroup(uint8_t gid)
{
	CommsDebugGroup *g = FindGroup(gid);
	if (g == 0) return;

	uint8_t payload[256];
	uint16_t n = 0;
	payload[n++] = gid;
	for (uint8_t i = 0; i < g->count; i++)
	{
		CommsDebugVar *v = FindVar(g->varIds[i]);
		if (v)
		{
			if (n + VarTypeSize(v->type) > 255) break;
			n += EncodeVar(v, payload + n);
		}
	}
	CommsDebug_SendFrame(COMMS_DEBUG_CMD_GROUP_DATA, payload, (uint8_t)n);
}

/******************************************************************************
函数：CommsDebug_SendSparse
参数：vids=变量 ID 数组；values=对应物理值数组；n=变量个数
返回：无
说明：稀疏上报 n 个变量当前值（SPARSE [vid][val]...），用于变化量上报。
******************************************************************************/
void CommsDebug_SendSparse(const uint8_t *vids, const float *values, uint8_t n)
{
	uint8_t payload[256];
	uint16_t p = 0;
	for (uint8_t i = 0; i < n; i++)
	{
		CommsDebugVar *v = FindVar(vids[i]);
		if (v == 0) continue;
		if (p + 1 + VarTypeSize(v->type) > 255) break;
		v->raw.i = CommsDebug_ToRaw(v->type, v->scale, v->offset, values[i]);
		payload[p++] = vids[i];
		p += EncodeVar(v, payload + p);
	}
	if (p > 0) CommsDebug_SendFrame(COMMS_DEBUG_CMD_SPARSE, payload, (uint8_t)p);
}

/******************************************************************************
函数：CommsDebug_SendSparseVar
参数：vid=变量编号；value=物理值
返回：无
说明：稀疏上报单个变量（SPARSE），为 SendSparse 的便捷封装。
******************************************************************************/
void CommsDebug_SendSparseVar(uint8_t vid, float value)
{
	CommsDebug_SendSparse(&vid, &value, 1);
}

/******************************************************************************
函数：CommsDebug_SendWave
参数：gid=订阅组编号；count=采样点数；dtMs=采样间隔(ms)；
      samples=已打包的采样点字节流；sampleBytes=总字节数
返回：无
说明：波形批量上报（WAVE [gid][count][dt][采样...]），用于示波器/趋势曲线。
******************************************************************************/
void CommsDebug_SendWave(uint8_t gid, uint8_t count, uint8_t dtMs,
                         const uint8_t *samples, uint16_t sampleBytes)
{
	uint8_t payload[260];
	uint8_t n = 0;
	payload[n++] = gid;
	payload[n++] = count;
	payload[n++] = dtMs;
	for (uint16_t i = 0; i < sampleBytes && n < 255; i++)
		payload[n++] = samples[i];
	CommsDebug_SendFrame(COMMS_DEBUG_CMD_WAVE, payload, n);
}

/******************************************************************************
函数：CommsDebug_SendEvent
参数：vid=关联变量编号；code=事件/告警代码
返回：无
说明：事件/告警上报（EVENT [vid][code]）。
******************************************************************************/
void CommsDebug_SendEvent(uint8_t vid, uint8_t code)
{
	uint8_t payload[2] = { vid, code };
	CommsDebug_SendFrame(COMMS_DEBUG_CMD_EVENT, payload, 2);
}

/******************************************************************************
函数：CommsDebug_SendAck
参数：code=应答代码
返回：无
说明：通用应答（ACK）。
******************************************************************************/
void CommsDebug_SendAck(uint8_t code)
{
	uint8_t payload[1] = { code };
	CommsDebug_SendFrame(COMMS_DEBUG_CMD_ACK, payload, 1);
}

/******************************************************************************
函数：CommsDebug_StrLenCap
参数：s=字符串；cap=最大长度(字节)
返回：字符串长度（超过 cap 截断），s 为 NULL 时返回 0
说明：变量表记录中 name/unit 长度计算。
******************************************************************************/
static uint8_t CommsDebug_StrLenCap(const char *s, uint8_t cap)
{
	uint8_t n = 0;
	if (s == 0) return 0;
	while (s[n] != 0 && n < cap) n++;
	return n;
}

/******************************************************************************
函数：CommsDebug_SendVarTableFrag
参数：无
返回：无
说明：按当前分片状态构建并发送一片 VAR_TABLE；底层忙时保留状态，下次 Tick 重试本片。
      片负载 = [seq][total][记录...]，记录 = 16 字节定长段 + [name...][unit...]。
******************************************************************************/
static void CommsDebug_SendVarTableFrag(void)
{
	const uint8_t LIMIT = 250;
	const uint8_t STRCAP = 31;
	uint8_t payload[256];
	uint8_t n = 0;
	uint8_t seq = s_VtSeq;
	uint8_t total = s_VtTotal;
	uint8_t i = s_VtVarIdx;

	payload[n++] = seq;
	payload[n++] = total;
	while (i < g_VarCount)
	{
		CommsDebugVar *v = &g_Vars[i];
		uint8_t nl = CommsDebug_StrLenCap(v->name, STRCAP);
		uint8_t ul = CommsDebug_StrLenCap(v->unit, STRCAP);
		uint8_t rl = (uint8_t)(16 + nl + ul);
		if (n + rl > LIMIT && n > 2) break;
		union
		{
			float f;
			uint32_t u;
		} su;
		payload[n++] = v->id;
		payload[n++] = v->type;
		payload[n++] = v->writable;
		payload[n++] = (uint8_t)(v->periodMs & 0xFF);
		payload[n++] = (uint8_t)((v->periodMs >> 8) & 0xFF);
		payload[n++] = v->groupId;
		su.f = v->scale;
		payload[n++] = (uint8_t)(su.u & 0xFF);
		payload[n++] = (uint8_t)((su.u >> 8) & 0xFF);
		payload[n++] = (uint8_t)((su.u >> 16) & 0xFF);
		payload[n++] = (uint8_t)((su.u >> 24) & 0xFF);
		su.f = v->offset;
		payload[n++] = (uint8_t)(su.u & 0xFF);
		payload[n++] = (uint8_t)((su.u >> 8) & 0xFF);
		payload[n++] = (uint8_t)((su.u >> 16) & 0xFF);
		payload[n++] = (uint8_t)((su.u >> 24) & 0xFF);
		payload[n++] = nl;
		payload[n++] = ul;
		for (uint8_t j = 0; j < nl; j++) payload[n++] = (uint8_t)v->name[j];
		for (uint8_t j = 0; j < ul; j++) payload[n++] = (uint8_t)v->unit[j];
		i++;
	}
	if (CommsDebug_SendFrame(COMMS_DEBUG_CMD_VAR_TABLE, payload, n) == 0) return;

	s_VtVarIdx = i;
	s_VtSeq = (uint8_t)(seq + 1);
	if (seq + 1 >= total || i >= g_VarCount) s_VtSending = 0;
}

/******************************************************************************
函数：CommsDebug_SendVarTable
参数：无
返回：无
说明：启动变量表上报（VAR_TABLE）。分片由 CommsDebug_Tick 逐片发出，底层忙时保留当前片
      等待重试；分片期间组数据上报暂停。
      记录 = [id][type][writable][period_lo][period_hi][group]
             [scale(4B LE)][offset(4B LE)][namelen][unitlen][name...][unit...]。
      name/unit 为 UTF-8 字符串；长度 0 表示未携带（PC 端回退为 Var{id} 显示）。
      PC 端按 seq/total 重组所有记录后即为完整变量表。
******************************************************************************/
void CommsDebug_SendVarTable(void)
{
	if (g_VarCount == 0) return;
	const uint8_t LIMIT = 250;
	const uint8_t STRCAP = 31;
	uint8_t total = 0, n = 0;

	for (uint8_t i = 0; i < g_VarCount; i++)
	{
		uint8_t rl = (uint8_t)(16 + CommsDebug_StrLenCap(g_Vars[i].name, STRCAP)
		                       + CommsDebug_StrLenCap(g_Vars[i].unit, STRCAP));
		if (n == 0) n = 2;
		if (n + rl > LIMIT && n > 2)
		{
			total++;
			n = 2;
		}
		n = (uint8_t)(n + rl);
	}
	if (n > 2) total++;
	if (total == 0) return;

	s_VtSending = 0;
	s_VtTotal = total;
	s_VtSeq = 0;
	s_VtVarIdx = 0;
	s_VtSending = 1;
}

/******************************************************************************
函数：CommsDebug_SetBroadcast
参数：period=广播周期(ms)；varIds=广播变量 ID 数组；count=变量个数
返回：无
说明：设置“始终广播”组（固定组 0）：无论主机是否订阅，设备都按 period 周期
      上报该组（GROUP_DATA），用于无 PC 时的逻辑分析仪抓包 / 连线排查。
******************************************************************************/
void CommsDebug_SetBroadcast(uint16_t period, const uint8_t *varIds, uint8_t count)
{
	if (varIds == 0 || count == 0) return;
	CommsDebugGroup *g = &g_Groups[0];
	g->gid = 0;
	g->period = period;
	g->tick = 0;
	g->active = 1;
	g->count = 0;
	for (uint8_t i = 0; i < count && i < COMMS_DEBUG_GROUP_MAX_VARS; i++)
		g->varIds[g->count++] = varIds[i];
}

/******************************************************************************
函数：CommsDebug_FeedRxByte
参数：b=收到的 1 字节
返回：无
说明：把串口/TCP 收到的每个字节喂入驱动；内部完成解帧、CRC 与下行指令分发。
******************************************************************************/
void CommsDebug_FeedRxByte(uint8_t b)
{
	switch (g_RxState)
	{
	case RX_IDLE:
		if (b == COMMS_DEBUG_SOF) g_RxState = RX_CMD;
		break;

	case RX_CMD:
		g_RxCmd = b;
		g_RxState = RX_LEN;
		break;

	case RX_LEN:
		g_RxLen = b;
		g_RxIdx = 0;
		g_RxState = (g_RxLen == 0) ? RX_CRC : RX_PAYLOAD;
		break;

	case RX_PAYLOAD:
		g_RxPayload[g_RxIdx++] = b;
		if (g_RxIdx >= g_RxLen) g_RxState = RX_CRC;
		break;

	case RX_CRC:
	{
		uint8_t crc = 0;
		crc = crc8_byte(crc, g_RxCmd);
		crc = crc8_byte(crc, g_RxLen);
		for (uint8_t i = 0; i < g_RxLen; i++) crc = crc8_byte(crc, g_RxPayload[i]);
		if (crc == b)
		{
			CommsDebug_ProcessFrame(g_RxCmd, g_RxPayload, g_RxLen);
		}
		g_RxState = RX_IDLE;
		break;
	}

	default:
		g_RxState = RX_IDLE;
		break;
	}
}

/******************************************************************************
函数：CommsDebug_ProcessFrame
参数：cmd=命令码；p=负载数据；len=负载长度
返回：无
说明：处理一帧已校验通过的下行指令：SUBSCRIBE/WRITE/READ/VAR_TABLE_REQ/CONTROL/ACK。
******************************************************************************/
void CommsDebug_ProcessFrame(uint8_t cmd, const uint8_t *p, uint8_t len)
{
	switch (cmd)
	{
	case COMMS_DEBUG_CMD_SUBSCRIBE:
	{
		/* [gid][period_lo][period_hi][vid...] */
		if (len < 3) break;
		uint8_t gid = p[0];
		uint16_t period = (uint16_t)(p[1] | (p[2] << 8));
		CommsDebugGroup *g = FindGroup(gid);
		if (g == 0)
		{
			for (uint8_t i = 0; i < COMMS_DEBUG_MAX_GROUPS; i++)
				if (!g_Groups[i].active)
				{
					g = &g_Groups[i];
					break;
				}
		}
		if (g == 0) break;
		g->gid = gid;
		g->period = period;
		g->tick = 0;
		g->active = 1;
		g->count = 0;
		for (uint8_t i = 3; i < len && g->count < COMMS_DEBUG_GROUP_MAX_VARS; i++)
			g->varIds[g->count++] = p[i];
		break;
	}

	case COMMS_DEBUG_CMD_WRITE:
	{
		/* [vid][val...]... */
		uint8_t idx = 0;
		while (idx < len)
		{
			uint8_t vid = p[idx++];
			CommsDebugVar *v = FindVar(vid);
			if (v == 0) break;
			uint8_t sz = VarTypeSize(v->type);
			if (idx + sz > len) break;
			DecodeVar(v, p + idx);
			idx += sz;
			if (g_WriteFn)
			{
				float physical = CommsDebug_FromRaw(v->type, v->scale, v->offset, v->raw.i);
				g_WriteFn(vid, physical);
			}
		}
		break;
	}

	case COMMS_DEBUG_CMD_READ:
	{
		/* [vid...] -> 回应 SPARSE */
		uint8_t payload[256];
		uint8_t n = 0;
		for (uint8_t i = 0; i < len; i++)
		{
			CommsDebugVar *v = FindVar(p[i]);
			if (v == 0) continue;
			if (n + 1 + VarTypeSize(v->type) > 255) break;
			payload[n++] = p[i];
			n += EncodeVar(v, payload + n);
		}
		if (n > 0) CommsDebug_SendFrame(COMMS_DEBUG_CMD_SPARSE, payload, n);
		break;
	}

	case COMMS_DEBUG_CMD_VAR_TABLE_REQ:
	{
		if (g_VarTableReqFn && g_VarTableReqFn() != 0) break;
		CommsDebug_SendVarTable();
		break;
	}

	case COMMS_DEBUG_CMD_CONTROL:
	{
		/* [ctrlId][val_lo][val_hi]  val 为小端 int16 */
		if (len < 3) break;
		uint8_t ctrlId = p[0];
		int16_t val = (int16_t)(p[1] | (p[2] << 8));
		if (g_ControlFn) g_ControlFn(ctrlId, val);
		break;
	}

	case COMMS_DEBUG_CMD_ACK:
	default:
		/* 保留 / 忽略 */
		break;
	}
}

/******************************************************************************
函数：CommsDebug_Tick
参数：ms=距上次调用的毫秒数
返回：无
说明：周期滴答（建议 1ms 定时中断调用），按订阅周期自动上报组批量数据；
      变量表分片期间按底层发送能力逐片发出 VAR_TABLE。
******************************************************************************/
void CommsDebug_Tick(uint16_t ms)
{
	if (s_VtSending)
	{
		CommsDebug_SendVarTableFrag();
		return;
	}
	for (uint8_t i = 0; i < COMMS_DEBUG_MAX_GROUPS; i++)
	{
		CommsDebugGroup *g = &g_Groups[i];
		if (!g->active || g->period == 0) continue;
		g->tick += ms;
		if (g->tick >= g->period)
		{
			g->tick = 0;
			CommsDebug_SendGroup(g->gid);
		}
	}
}
