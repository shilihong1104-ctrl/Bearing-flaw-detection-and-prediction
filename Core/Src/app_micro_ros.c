/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : app_micro_ros.c
  * @brief          : micro-ROS 节点 - 轴承故障预测系统 ROS 桥接
  *                   订阅 /bearing/control，发布 /bearing/prediction /bearing/health_alarm
  *
  * 工作流程:
  *   1. micro_ros_init()  —— 串口 transport + rcl 初始化 + 创建节点/pub/sub
  *   2. micro_ros_spin()   —— FreeRTOS 任务内周期调用，executor spin 处理回调
  *   3. micro_ros_publish_prediction(label, conf) —— 业务层调用发布预测结果
  *   4. micro_ros_publish_alarm(bool)             —— 业务层调用发布告警
  *
  * 依赖 (需在 Ubuntu 端生成):
  *   - rcl / rclc / rmw_microxrcedds
  *   - sensor_msgs 或 std_msgs (由 micro_ros_setup 在 Ubuntu 侧生成的静态库)
  *
  *   ubuntu$ ros2 pkg create bearing_msgs --build-type ament_cmake
  *   ubuntu$ cd <stm32-utils-root>/colcon_ws/src && \
  *       ros2 run micro_ros_setup create_agent_ws.sh && \
  *       ros2 run micro_ros_setup build_agent.sh
  *
  * 编译:
  *   1) Ubuntu: micro_ros_setup 生成静态库 libmicroros.a
  *   2) STM32 CubeMX: 启用 FREERTOS → Generate → 自动生成 freertos.c
  *   3) CMake: 链接 libmicroros.a + sensor_msgs.a + freertos 源码
  */
/* USER CODE END Header */

#include "app_micro_ros.h"
#include "main.h"
#include <stdio.h>
#include <string.h>

#include "rcl/rcl.h"
#include "rclc/rclc.h"
#include "rclc/executor.h"
#include "std_msgs/msg/u_int8.h"
#include "std_msgs/msg/float32.h"
#include "std_msgs/msg/bool.h"

/* USER CODE BEGIN PV */
#define RCLC_EXECUTOR_HANDLES 4
#define PUBLISH_PERIOD_MS     200   /* 周期发布预测结果 5Hz */

rcl_node_t   g_node;
rclc_executor_t g_executor;
rclc_support_t  g_support;
rcl_allocator_t g_allocator;

/* Publisher */
rcl_publisher_t g_prediction_pub;   /* std_msgs/msg/UInt8  : 0=Normal 1=IR 2=Ball 3=OR */
rcl_publisher_t g_confidence_pub;   /* std_msgs/msg/Float32: softmax 置信度 */
rcl_publisher_t g_alarm_pub;        /* std_msgs/msg/Bool   : True=需告警 */

/* Subscriber */
rcl_subscription_t g_ctrl_sub;
std_msgs__msg__UInt8 g_ctrl_msg;    /* 0=空闲 1=触发一次推理 2=清零计数器 */

/* FreeRTOS 任务句柄 */
static TaskHandle_t g_micro_ros_task = NULL;

/* 最近一次推理结果（由业务层写入，线程安全由 executor 保证） */
static volatile uint8_t  g_last_label  = 0;   /* Normal */
static volatile float    g_last_conf   = 0.0f;
static volatile bool     g_last_alarm  = false;
static volatile bool     g_publish_flag = false;

/* USER CODE END PV */

/* USER CODE BEGIN 0 */

/* ------ subscriber 回调: /bearing/control ------ */
static void ctrl_callback(const void *msg_in)
{
    const std_msgs__msg__UInt8 *msg = (const std_msgs__msg__UInt8 *)msg_in;
    switch (msg->data) {
        case 1: AI_MODEL_TRIGGER_INFERENCE(); break; /* 业务层提供的触发宏 */
        case 2: /* 预留: 清零计数器 */ break;
        default: break;
    }
}

/* ------ 心跳 publisher ------ */
static void publish_timer_cb(rcl_timer_t *timer, int64_t last_call_time)
{
    (void)timer; (void)last_call_time;
    g_publish_flag = true;
}

/* USER CODE END 0 */

/* USER CODE BEGIN 1 */

/**
 * @brief  业务层调用: 写入最新预测结果, executor 下次 spin 时发布
 * @note   线程安全: 这里只写 volatile, 实际 rcl_publish 在 executor 线程
 */
void micro_ros_publish_prediction(uint8_t label, float confidence)
{
    g_last_label = label;
    g_last_conf  = confidence;
}

void micro_ros_publish_alarm(bool alarm)
{
    g_last_alarm = alarm;
}

/**
 * @brief  micro-ROS 初始化 (必须在 FreeRTOS context 外或足够 early 调用)
 *
 *  依赖: HAL 已初始化 + USART 已启用 + FreeRTOS 已启动
 *  流程:
 *    1) 初始化 micro-ROS serial transport (USART1 走 COM1)
 *    2) rcl_init -> rclc_support_init -> rclc_node_init_default
 *    3) 创建 3 个 pub + 1 个 sub + 1 个 timer
 *    4) rclc_executor_init -> rclc_executor_add_*
 */
void micro_ros_init(void)
{
    rcl_ret_t rc;

    /* ------ 1. serial transport (stm32 platform) ------
     * ST 官方 stm32_hal 实现的 micro_ros_transport_serial 需要你在 Ubuntu 侧
     * 通过 micro_ros_setup 生成时指定 platform=stm32 -> UART driver 名一致。
     * 这里假定 transport 层由 micro_ros_setup 自动提供, 头文件通常在
     *   micro_ros_utilities/transport/micro_ros_transport_serial.h
     * 如果你的版本 API 不同, 按实际改这两行。
     */
    extern bool platform_create_transport(void);
    if (!platform_create_transport()) {
        /* 失败只打印, 不阻塞主流程 —— 允许无 ROS 连接时裸机正常跑 */
        printf("[micro-ROS] transport create failed, node not started\n");
        return;
    }

    g_allocator = rcl_get_default_allocator();

    /* ------ 2. rclc_support + node ------ */
    rc = rclc_support_init(&g_support, 0, NULL, &g_allocator);
    if (rc != RCL_RET_OK) goto fail;

    rc = rclc_node_init_default(&g_node, "bearing_node", "", &g_support);
    if (rc != RCL_RET_OK) goto fail;

    /* ------ 3. publishers ------ */
    const char *qn_pred   = "/bearing/prediction";
    const char *qn_conf   = "/bearing/confidence";
    const char *qn_alarm  = "/bearing/health_alarm";
    const char *qn_ctrl   = "/bearing/control";

    rc  = rclc_publisher_init_default(&g_prediction_pub, &g_node,
                                      ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, UInt8),
                                      qn_pred);
    rc |= rclc_publisher_init_default(&g_confidence_pub, &g_node,
                                       ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Float32),
                                       qn_conf);
    rc |= rclc_publisher_init_default(&g_alarm_pub, &g_node,
                                      ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Bool),
                                      qn_alarm);
    if (rc != RCL_RET_OK) goto fail;

    /* ------ 4. subscriber ------ */
    rc = rclc_subscription_init_default(&g_ctrl_sub, &g_node,
                                        ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, UInt8),
                                        qn_ctrl);
    if (rc != RCL_RET_OK) goto fail;

    /* ------ 5. executor ------ */
    rc = rclc_executor_init(&g_executor, &g_support.context,
                            RCLC_EXECUTOR_HANDLES, &g_allocator);
    rc |= rclc_executor_add_subscription(&g_executor, &g_ctrl_sub,
                                         &g_ctrl_msg, &ctrl_callback, ON_NEW_DATA);
    if (rc != RCL_RET_OK) goto fail;

    printf("[micro-ROS] node init OK, pubs=[%s %s %s], sub=[%s]\n",
           qn_pred, qn_conf, qn_alarm, qn_ctrl);
    return;

fail:
    printf("[micro-ROS] init FAILED rc=%d\n", rc);
}

/**
 * @brief  周期性 spin + publish, 在 FreeRTOS 任务里被调用
 */
void micro_ros_spin(void)
{
    rcl_ret_t rc = rclc_executor_spin_some(&g_executor, RCL_MS_TO_NS(50));

    if (rc != RCL_RET_OK && rc != RCL_RET_TIMEOUT) {
        /* executor 异常 —— 通常是 agent 没连上, 忽略继续 */
        return;
    }

    if (g_publish_flag) {
        g_publish_flag = false;

        std_msgs__msg__UInt8    pred = { .data = g_last_label };
        std_msgs__msg__Float32  conf = { .data = g_last_conf  };
        std_msgs__msg__Bool     alm  = { .data = g_last_alarm };

        rcl_publish(&g_prediction_pub, &pred, NULL);
        rcl_publish(&g_confidence_pub, &conf, NULL);
        rcl_publish(&g_alarm_pub, &alm, NULL);
    }
}

/* USER CODE END 1 */
