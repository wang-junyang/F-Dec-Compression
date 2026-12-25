/* F-Dec board integration for NORENV; see THIRD_PARTY.md. */
#include <stdio.h>

#include "delay.h"
#include "sys.h"
#include "usart.h"
#include "w25qxx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "paper_benchmark.h"

#define BENCHMARK_STACK_WORDS 8192

static void benchmark_task(void *arg)
{
    (void) arg;
    paper_benchmark();
    vTaskDelete(NULL);
}

int main(void)
{
    Cache_Enable();
    HAL_Init();
    Stm32_Clock_Init(160, 5, 2, 4);
    delay_init(400);
    uart_init(115200);
    W25QXX_Init();

    if (xTaskCreate(benchmark_task, "paper", BENCHMARK_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 1, NULL) != pdPASS) {
        puts("error,could not create the benchmark task");
    } else {
        vTaskStartScheduler();
        puts("error,could not start the scheduler");
    }
    for (;;) { }
}
