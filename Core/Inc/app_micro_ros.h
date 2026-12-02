/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : app_micro_ros.h
  * @brief          : micro-ROS 节点 API (轴承故障预测节点桥接)
  *
  * 被业务层 (state_machine.c / control.c) 调用的 3 个入口:
  *   micro_ros_init()             —— FreeRTOS 起来后调用一次
  *   micro_ros_spin()             —— executor 任务周期调用
  *   micro_ros_publish_prediction/alarms() —— 业务层写入最新结果
  *
  * 被 main.c 的 FreeRTOS 任务调用:
  *   void micro_ros_task(void *arg) —— executor 主循环
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef APP_MICRO_ROS_H
#define APP_MICRO_ROS_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"
#include "cmsis_os2.h"   /* FreeRTOS CMSIS_V2 API — CubeMX Generate 后自动生成 */

/* ================== 业务层需要实现的宏 ==================
 * 注意: 这不是 app_micro_ros.c 的 #include, 是业务层 (state_machine.c) 自己
 * 实现的触发接口。如果不定义, 编译时会被弱符号 (do {} while(0)) 替换。
 */
#ifndef AI_MODEL_TRIGGER_INFERENCE
  #define AI_MODEL_TRIGGER_INFERENCE()  do {} while(0)
#endif

/* ================== 公开 API ================== */
void micro_ros_init(void);
void micro_ros_spin(void);
void micro_ros_publish_prediction(uint8_t label, float confidence);
void micro_ros_publish_alarm(bool alarm);

/* executor 任务入口 —— 由 CubeMX freertos.c 创建任务时指定 */
void micro_ros_task(void *argument);

#ifdef __cplusplus
}
#endif

#endif /* APP_MICRO_ROS_H */
