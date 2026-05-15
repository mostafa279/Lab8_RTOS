/*
 * main.c — Temperature-Based Motor Control with FreeRTOS
 * ATmega168 @ 8 MHz
 *
 * Tasks:
 *   vButtonTask      (priority 2) — button open = override OFF motor
 *   vTemperatureTask (priority 1) — LM35 > 25 C => forward, else stop
 *   vMotorTask       (priority 1) — motor commands via queue
 *
 * motorQueue — passes MOTOR_CMD_STOP / MOTOR_CMD_FORWARD between tasks
 * uartMutex  — protects UART output
 */

#define F_CPU 8000000UL

#include <stdint.h>
#include <avr/io.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

/* -------- Pin definitions (ATmega168) -------- */
#define MOTOR_IN1      PB2
#define MOTOR_IN2      PB3
#define BTN_PIN        PB5
#define LM35_ADC_CH    0          /* PC0 = ADC0 */
#define TEMP_THRESHOLD 25

#define MOTOR_CMD_STOP     0
#define MOTOR_CMD_FORWARD  1

/* -------- FreeRTOS objects -------- */
static QueueHandle_t     motorQueue = NULL;
static SemaphoreHandle_t uartMutex  = NULL;
static volatile uint8_t  override_mode = 0;   /* 1 = button open, motor forced OFF */

/* ==========================================================
 *  UART
 * ========================================================== */
static void uart_init(uint32_t baud)
{
    uint16_t ubrr = (uint16_t)((F_CPU / (16UL * baud)) - 1);

    UBRR0H = (uint8_t)(ubrr >> 8);
    UBRR0L = (uint8_t)(ubrr);
    UCSR0B = (1 << TXEN0);
    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);
}

static void uart_send_char(char c)
{
    while (!(UCSR0A & (1 << UDRE0)));
    UDR0 = c;
}

static void uart_send_string(const char *str)
{
    while (*str)
        uart_send_char(*str++);
}

static void uart_print_number(uint8_t num)
{
    if (num >= 100)
        uart_send_char('0' + (num / 100));
    if (num >= 10)
        uart_send_char('0' + ((num / 10) % 10));
    uart_send_char('0' + (num % 10));
}

static void uart_print(const char *msg)
{
    if (xSemaphoreTake(uartMutex, portMAX_DELAY) == pdTRUE)
    {
        uart_send_string(msg);
        xSemaphoreGive(uartMutex);
    }
}

/* ==========================================================
 *  LM35 temperature sensor (ADC0 / PC0)
 * ========================================================== */
static void lm35_init(void)
{
    DDRC &= ~(1 << PC0);
    ADMUX  = (1 << REFS0);
    ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0);
}

static uint8_t lm35_read(void)
{
    ADMUX = (ADMUX & 0xF0) | (LM35_ADC_CH & 0x0F);
    ADCSRA |= (1 << ADSC);
    while (ADCSRA & (1 << ADSC));
    return (uint8_t)((ADC * 500UL) / 1024UL);
}

/* ==========================================================
 *  DC motor (L298P on PORTB)
 * ========================================================== */
static void motor_init(void)
{
    DDRB |= (1 << MOTOR_IN1) | (1 << MOTOR_IN2);
}

static void motor_forward(void)
{
    PORTB |=  (1 << MOTOR_IN1);
    PORTB &= ~(1 << MOTOR_IN2);
}

static void motor_stop(void)
{
    PORTB &= ~((1 << MOTOR_IN1) | (1 << MOTOR_IN2));
}

/* ==========================================================
 *  Push button (active-low, internal pull-up)
 * ========================================================== */
static void button_init(void)
{
    DDRB &= ~(1 << BTN_PIN);
    PORTB |= (1 << BTN_PIN);
}

static uint8_t button_read(void)
{
    return !(PINB & (1 << BTN_PIN));   /* 1 = pressed, 0 = open */
}

static void send_motor_cmd(uint8_t cmd)
{
    xQueueOverwrite(motorQueue, &cmd);
}

static uint8_t temp_to_motor_cmd(uint8_t temp)
{
    return (temp > TEMP_THRESHOLD) ? MOTOR_CMD_FORWARD : MOTOR_CMD_STOP;
}

/* ==========================================================
 *  TASK 1 — Button (priority 2, preempts temperature task)
 *
 *  Button OPEN  (released) → override ON,  motor forced OFF
 *  Button CLICK (pressed)   → override OFF, sensor controls motor
 * ========================================================== */
static void vButtonTask(void *pv)
{
    uint8_t prev_pressed = 0;
    uint8_t pressed;
    uint8_t motor_cmd;

    (void)pv;

    while (1)
    {
        pressed = button_read();

        if (pressed != prev_pressed)
        {
            if (pressed)
            {
                /* Clicked — return control to temperature sensor */
                override_mode = 0;
                uart_print("[BTN] Clicked — sensor in control\r\n");
                motor_cmd = temp_to_motor_cmd(lm35_read());
            }
            else
            {
                /* Opened — override temperature, force motor OFF */
                override_mode = 1;
                uart_print("[BTN] Opened — override ON, motor OFF\r\n");
                motor_cmd = MOTOR_CMD_STOP;
            }
            send_motor_cmd(motor_cmd);
        }

        prev_pressed = pressed;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/* ==========================================================
 *  TASK 2 — Temperature (priority 1)
 * ========================================================== */
static void vTemperatureTask(void *pv)
{
    uint8_t temperature;

    (void)pv;

    while (1)
    {
        temperature = lm35_read();

        if (xSemaphoreTake(uartMutex, portMAX_DELAY) == pdTRUE)
        {
            uart_send_string("[TEMP] ");
            uart_print_number(temperature);
            uart_send_string(" C");
            if (override_mode)
                uart_send_string("  (override active)");
            uart_send_string("\r\n");
            xSemaphoreGive(uartMutex);
        }

        if (!override_mode)
            send_motor_cmd(temp_to_motor_cmd(temperature));

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

/* ==========================================================
 *  TASK 3 — Motor (priority 1)
 * ========================================================== */
static void vMotorTask(void *pv)
{
    uint8_t motor_cmd;
    uint8_t last_state = 0xFF;

    (void)pv;

    while (1)
    {
        if (xQueueReceive(motorQueue, &motor_cmd, portMAX_DELAY) == pdTRUE)
        {
            if (motor_cmd != last_state)
            {
                if (motor_cmd == MOTOR_CMD_FORWARD)
                    motor_forward();
                else
                    motor_stop();

                if (xSemaphoreTake(uartMutex, portMAX_DELAY) == pdTRUE)
                {
                    if (motor_cmd == MOTOR_CMD_FORWARD)
                        uart_send_string("[MOTOR] Running FORWARD\r\n");
                    else
                        uart_send_string("[MOTOR] STOPPED\r\n");
                    xSemaphoreGive(uartMutex);
                }

                last_state = motor_cmd;
            }
        }
    }
}

/* ==========================================================
 *  MAIN
 * ========================================================== */
int main(void)
{
    uart_init(9600);
    lm35_init();
    motor_init();
    button_init();

    uart_send_string("=== FreeRTOS Motor Control (ATmega168) ===\r\n");

    motorQueue = xQueueCreate(1, sizeof(uint8_t));
    uartMutex  = xSemaphoreCreateMutex();

    xTaskCreate(vButtonTask,      "BTN",  100, NULL, 2, NULL);
    xTaskCreate(vTemperatureTask, "TEMP", 100, NULL, 1, NULL);
    xTaskCreate(vMotorTask,       "MOT",  100, NULL, 1, NULL);

    vTaskStartScheduler();

    while (1);
}
