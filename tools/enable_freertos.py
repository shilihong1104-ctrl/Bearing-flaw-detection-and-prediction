"""
在 CubeMX .ioc 里注入 FreeRTOS + CMSIS_V2 + 1 个默认任务 (供用户在 GUI 里调参)。

不重生成 .ioc 的其他部分, 只增量注入 FREERTOS Middleware 和 CMSIS_V2 IP。
改完后用户用 CubeMX 打开 -> Generate Code -> 自动生成 freertos.c + cmsis_os2.c。

用法:
    python enable_freertos.py blink_demo.ioc         # 原地修改
    python enable_freertos.py GripperCtrl.ioc        # (Gripper 仓库)
"""
import re
import sys


def patch_ioc(path: str):
    with open(path, 'r', encoding='utf-8') as f:
        text = f.read()

    original = text
    changes = 0

    # --- 1. 注入 FREERTOS Middleware ---
    freertos_block = """

# ============================================================
# USER PATCH: FreeRTOS + CMSIS_V2  (auto-injected by enable_freertos.py)
# 在 CubeMX Middleware → FREERTOS → CMSIS_V2 也能看到
# ============================================================
FREERTOS.IPParameters=ParameterSet
FREERTOS.Version=Version1
FREERTOS.Mode=CMSIS_V2
FREERTOS.ConfigParameters=ParameterSet
FREERTOS.ConfigParameters.Description=Memory settings + hooks + tasks
FREERTOS.ConfigParameters.Parameters=USE_MUTEXES:USE_COUNTING_SEMAPHORES:USE_MUTEX_RECURSIVE:USE_TIME_SLICING:USE_TICKLESS_IDLE:USE_IDLE_HOOK:USE_TICK_HOOK:CHECK_FOR_STACK_OVERFLOW:USE_MALLOC_FAILED_HOOK:USE_DAEMON_TASK_STARTUP_HOOK:configUSE_IDLE_HOOK:configUSE_TICK_HOOK:configCHECK_FOR_STACK_OVERFLOW:configUSE_MALLOC_FAILED_HOOK:configUSE_DAEMON_TASK_STARTUP_HOOK:configUSE_COUNTING_SEMAPHORES:configUSE_MUTEXES:configUSE_RECURSIVE_MUTEXES:configUSE_TIME_SLICING:configUSE_TICKLESS_IDLE:configMINIMAL_STACK_SIZE:configTOTAL_HEAP_SIZE
FREERTOS.TasksParameters=ParameterSet
FREERTOS.TasksParameters.NbOfTasks=1
FREERTOS.TasksParameters.TaskParameters0=ParameterSet
FREERTOS.TasksParameters.TaskParameters0.Name=micro_ros_task
FREERTOS.TasksParameters.TaskParameters0.TaskControlBlock=static
FREERTOS.TasksParameters.TaskParameters0.Priority=osPriorityNormal
FREERTOS.TasksParameters.TaskParameters0.StackSize=1024
FREERTOS.TasksParameters.TaskParameters0.EntryFunction=StartMicroR_Entry
FREERTOS.TasksParameters.TaskParameters0.Parameter=0
# ============================================================
"""

    if "FREERTOS.IPParameters" not in text:
        # 注入到文件末尾最后一个 '#' section 之后 / Mcu.IPxx 之前 都可以
        text = text.rstrip() + freertos_block + "\n"
        changes += 1
        print("  [+] 注入 FREERTOS + CMSIS_V2 + 1 task")
    else:
        print("  [=] FREERTOS 已存在, 跳过")

    # --- 2. IP 列表追加 FREERTOS ---
    m = re.search(r'^Mcu\.IP(\d+)=', text, re.MULTILINE)
    if m:
        new_idx = int(m.group(1)) + 1
        ip_line = f"Mcu.IP{new_idx}=FREERTOS"
        if f"Mcu.IP{new_idx}=FREERTOS" not in text:
            text += f"\n{ip_line}\n"
            changes += 1
            print(f"  [+] 追加 Mcu.IP{new_idx}=FREERTOS")

    # --- 3. 写入 (仅当变更) ---
    if changes == 0:
        print(f"  无变更, 跳过写入")
    elif text != original:
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
        print(f"  ✅ 修改完成, {changes} 处变更已保存到 {path}")
    else:
        print("  文本与原文件相同, 跳过写入")


if __name__ == '__main__':
    if len(sys.argv) != 2:
        print("用法: python enable_freertos.py <xxx.ioc>")
        sys.exit(1)
    patch_ioc(sys.argv[1])
