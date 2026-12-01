#ifndef __COMMS_DEBUG_VAR_H
#define __COMMS_DEBUG_VAR_H

// ============================================================================
// CommsDebug_Var.h —— 由 GM CommsDebug 变量管理器的生成 Var.h 功能自动生成
// 默认内容对应 GM_BalanceCar 三环 PID 调试的 32 个变量。
//
// 用法：保存本文件并整体替换 MCU 工程里的 CommsDebug_Var.h，即可更新变量表。
//   CommsDebug.c 包含本文件，CommsDebug_Init() 调用
//   CommsDebug_Var_Register() 装载整张表。
// 文件：MCU 侧文件：CommsDebug.c / CommsDebug.h / CommsDebug_Var.h。
//   底层发送函数与写/控件回调由应用代码通过
//   CommsDebug_SetTransmitFn / SetWriteCallback / SetControlCallback 挂接。
// 编码：name/unit 含中文，请把本文件保存为 UTF-8（与驱动源码一致）。
//   若工程为非 UTF-8 编码，请在上位机启用 \xNN 转义后重新生成。
// ============================================================================

#include "CommsDebug.h"

#ifdef __cplusplus
extern "C" {
#endif

// id / type / scale / offset / writable / periodMs / groupId / name / unit
static const CommsDebugVarDef kCommsDebugVarTable[] =
{
    {  1, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "加速度X", "" },  // 加速度X
    {  2, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "加速度Y", "" },  // 加速度Y
    {  3, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "加速度Z", "" },  // 加速度Z
    {  4, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "角速度X", "" },  // 角速度X
    {  5, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "角速度Y", "" },  // 角速度Y
    {  6, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "角速度Z", "" },  // 角速度Z
    {  7, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "横滚Roll", "°" },  // 横滚Roll [°]
    {  8, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "俯仰Pitch", "°" },  // 俯仰Pitch [°]
    {  9, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  20, 1, "航向Yaw", "°" },  // 航向Yaw [°]
    { 10, COMMS_DEBUG_TYPE_INT16, 0.1f, 0.0f, 1, 200, 4, "目标速度", "" },  // 目标速度
    { 11, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "直立环Kp", "" },  // 直立环Kp
    { 12, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "直立环Ki", "" },  // 直立环Ki
    { 13, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "直立环Kd", "" },  // 直立环Kd
    { 14, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "速度环Kp", "" },  // 速度环Kp
    { 15, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "速度环Ki", "" },  // 速度环Ki
    { 16, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "速度环Kd", "" },  // 速度环Kd
    { 17, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "转向环Kp", "" },  // 转向环Kp
    { 18, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "转向环Ki", "" },  // 转向环Ki
    { 19, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 1, 200, 2, "转向环Kd", "" },  // 转向环Kd
    { 20, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "直立环输出", "" },  // 直立环输出
    { 21, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "速度环输出", "" },  // 速度环输出
    { 22, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "转向环输出", "" },  // 转向环输出
    { 23, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "速度反馈", "" },  // 速度反馈
    { 24, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "转向反馈", "" },  // 转向反馈
    { 25, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "直立环偏差", "" },  // 直立环偏差
    { 26, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "速度环偏差", "" },  // 速度环偏差
    { 27, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "电机左输出", "" },  // 电机左输出
    { 28, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0,  50, 3, "电机右输出", "" },  // 电机右输出
    { 29, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0, 200, 4, "电池电压", "V" },  // 电池电压 [V]
    { 30, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0, 200, 4, "电流M1", "A" },  // 电流M1 [A]
    { 31, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0, 200, 4, "电流M2", "A" },  // 电流M2 [A]
    { 32, COMMS_DEBUG_TYPE_FLOAT32, 1.0f, 0.0f, 0, 200, 4, "系统状态", "" },  // 系统状态
};

/******************************************************************************
函数：装载 CommsDebug_Var.h 中的变量表
参数：无
返回：无
******************************************************************************/
static void CommsDebug_Var_Register(void)
{
    CommsDebug_RegisterVarTable(kCommsDebugVarTable,
                                (uint16_t)(sizeof(kCommsDebugVarTable) / sizeof(kCommsDebugVarTable[0])));
}

#ifdef __cplusplus
}
#endif

#endif // __COMMS_DEBUG_VAR_H
