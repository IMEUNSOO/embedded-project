/**
 ******************************************************************************
 * @file           : main.c
 * @brief          : Potentiometer UART game input with PC6 passive buzzer music.
 ******************************************************************************
 */

/* USER CODE BEGIN Header */
/*
 * CubeMX setup notes:
 * - Pinout: set PC13 to GPIO_EXTI13.
 * - GPIO: set PC13 mode to External Interrupt Mode with Falling edge trigger.
 * - GPIO: set PC13 Pull-up.
 * - GPIO: set PC8 to GPIO_Output for the LED.
 * - GPIO: set PC6 to GPIO_Output for the passive buzzer signal.
 * - NVIC: enable EXTI line[15:10] interrupts.
 * - NVIC: enable TIM2 global interrupt for passive buzzer tone generation.
 * - Connectivity: enable USART2 in Asynchronous mode.
 * - ADC1_IN0: connect player 1 5k potentiometer wiper to PA0/A0.
 * - ADC1_IN4: connect player 2 5k potentiometer wiper to PA4/Arduino A2.
 * - ADC1_IN1: connect the CDS light sensor divider to PA1/A1.
 * - USART2: set baud rate to 115200, 8-N-1, no hardware flow control.
 * - USART2: use PA2 as TX and PA3 as RX for the NUCLEO-F103RB ST-LINK virtual COM port.
 * - Arduino D2/PA10: connect the theme-change tactile switch to GND.
 * - I2C1: remap SCL/SDA to PB8/PB9 (Arduino header D15/D14), standard mode
 *   100kHz. Connect a 0.91 inch SSD1306 128x32 I2C OLED (address 0x3C) to show which
 *   melody is currently playing ("GHIBRI" for the default theme, "summer"
 *   for the summer theme).
 *
 * This project does not include STM32 HAL sources, so the small HAL-compatible
 * functions used below are implemented locally with STM32F103 registers.
 */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdint.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef struct
{
    volatile uint32_t CRL;
    volatile uint32_t CRH;
    volatile uint32_t IDR;
    volatile uint32_t ODR;
    volatile uint32_t BSRR;
    volatile uint32_t BRR;
    volatile uint32_t LCKR;
} GPIO_TypeDef;

typedef struct
{
    volatile uint32_t SR;
    volatile uint32_t DR;
    volatile uint32_t BRR;
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t CR3;
    volatile uint32_t GTPR;
} USART_TypeDef;

typedef struct
{
    USART_TypeDef *Instance;
} UART_HandleTypeDef;

typedef struct
{
    uint16_t frequency_hz;
    uint16_t duration_ms;
} BuzzerNote;

typedef enum
{
    HAL_OK = 0x00u,
    HAL_ERROR = 0x01u
} HAL_StatusTypeDef;

typedef enum
{
    GPIO_PIN_RESET = 0u,
    GPIO_PIN_SET
} GPIO_PinState;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define GPIOA_BASE                  0x40010800u
#define GPIOB_BASE                  0x40010C00u
#define GPIOC_BASE                  0x40011000u
#define ADC1_BASE                   0x40012400u
#define USART2_BASE                 0x40004400u
#define I2C1_BASE                   0x40005400u

#define GPIOA                       ((GPIO_TypeDef *)GPIOA_BASE)
#define GPIOB                       ((GPIO_TypeDef *)GPIOB_BASE)
#define GPIOC                       ((GPIO_TypeDef *)GPIOC_BASE)
#define USART2                      ((USART_TypeDef *)USART2_BASE)

#define RCC_CFGR                    (*(volatile uint32_t *)0x40021004u)
#define RCC_APB2ENR                 (*(volatile uint32_t *)0x40021018u)
#define RCC_APB1ENR                 (*(volatile uint32_t *)0x4002101Cu)
#define AFIO_MAPR                   (*(volatile uint32_t *)0x40010004u)
#define I2C1_CR1                    (*(volatile uint32_t *)(I2C1_BASE + 0x00u))
#define I2C1_CR2                    (*(volatile uint32_t *)(I2C1_BASE + 0x04u))
#define I2C1_DR                     (*(volatile uint32_t *)(I2C1_BASE + 0x10u))
#define I2C1_SR1                    (*(volatile uint32_t *)(I2C1_BASE + 0x14u))
#define I2C1_SR2                    (*(volatile uint32_t *)(I2C1_BASE + 0x18u))
#define I2C1_CCR                    (*(volatile uint32_t *)(I2C1_BASE + 0x1Cu))
#define I2C1_TRISE                  (*(volatile uint32_t *)(I2C1_BASE + 0x20u))
#define ADC1_SR                     (*(volatile uint32_t *)(ADC1_BASE + 0x00u))
#define ADC1_CR1                    (*(volatile uint32_t *)(ADC1_BASE + 0x04u))
#define ADC1_CR2                    (*(volatile uint32_t *)(ADC1_BASE + 0x08u))
#define ADC1_SMPR2                  (*(volatile uint32_t *)(ADC1_BASE + 0x10u))
#define ADC1_SQR1                   (*(volatile uint32_t *)(ADC1_BASE + 0x2Cu))
#define ADC1_SQR3                   (*(volatile uint32_t *)(ADC1_BASE + 0x34u))
#define ADC1_DR                     (*(volatile uint32_t *)(ADC1_BASE + 0x4Cu))
#define AFIO_EXTICR4                (*(volatile uint32_t *)0x40010014u)
#define EXTI_IMR                    (*(volatile uint32_t *)0x40010400u)
#define EXTI_EMR                    (*(volatile uint32_t *)0x40010404u)
#define EXTI_RTSR                   (*(volatile uint32_t *)0x40010408u)
#define EXTI_FTSR                   (*(volatile uint32_t *)0x4001040Cu)
#define EXTI_PR                     (*(volatile uint32_t *)0x40010414u)
#define TIM2_CR1                    (*(volatile uint32_t *)0x40000000u)
#define TIM2_DIER                   (*(volatile uint32_t *)0x4000000Cu)
#define TIM2_SR                     (*(volatile uint32_t *)0x40000010u)
#define TIM2_EGR                    (*(volatile uint32_t *)0x40000014u)
#define TIM2_CNT                    (*(volatile uint32_t *)0x40000024u)
#define TIM2_PSC                    (*(volatile uint32_t *)0x40000028u)
#define TIM2_ARR                    (*(volatile uint32_t *)0x4000002Cu)
#define SYST_CSR                    (*(volatile uint32_t *)0xE000E010u)
#define SYST_RVR                    (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR                    (*(volatile uint32_t *)0xE000E018u)
#define NVIC_ISER0                  (*(volatile uint32_t *)0xE000E100u)
#define NVIC_ISER1                  (*(volatile uint32_t *)0xE000E104u)

#define RCC_APB2ENR_AFIOEN          (1u << 0)
#define RCC_APB2ENR_IOPAEN          (1u << 2)
#define RCC_APB2ENR_IOPBEN          (1u << 3)
#define RCC_APB2ENR_IOPCEN          (1u << 4)
#define RCC_APB2ENR_ADC1EN          (1u << 9)
#define RCC_APB1ENR_TIM2EN          (1u << 0)
#define RCC_APB1ENR_I2C1EN          (1u << 21)
#define RCC_APB1ENR_USART2EN        (1u << 17)
#define AFIO_MAPR_I2C1_REMAP        (1u << 1)
#define RCC_CFGR_ADCPRE             (0x3u << 14)
#define RCC_CFGR_ADCPRE_DIV6        (0x2u << 14)

#define GPIO_PIN_6                  ((uint16_t)(1u << 6))
#define GPIO_PIN_8                  ((uint16_t)(1u << 8))
#define GPIO_PIN_9                  ((uint16_t)(1u << 9))
#define GPIO_PIN_10                 ((uint16_t)(1u << 10))
#define GPIO_PIN_13                 ((uint16_t)(1u << 13))

#define GPIO_CRL_PIN0_SHIFT         0u
#define GPIO_CRL_PIN1_SHIFT         4u
#define GPIO_CRL_PIN2_SHIFT         8u
#define GPIO_CRL_PIN3_SHIFT         12u
#define GPIO_CRL_PIN4_SHIFT         16u
#define GPIO_CRL_PIN6_SHIFT         24u
#define GPIO_CRH_PIN8_SHIFT         0u
#define GPIO_CRH_PIN9_SHIFT         4u
#define GPIO_CRH_PIN10_SHIFT        8u
#define GPIO_CRH_PIN13_SHIFT        20u
#define AFIO_EXTICR4_EXTI13_SHIFT   4u
#define AFIO_EXTICR_PORTC           0x2u
#define TIM2_IRQn_ISER0_BIT         28u
#define EXTI15_10_IRQn_ISER1_BIT    8u

#define CORE_CLOCK_HZ               8000000u
#define SYSTICK_1MS_RELOAD          ((CORE_CLOCK_HZ / 1000u) - 1u)
#define TIM2_TICK_HZ                1000000u
#define TIM2_PSC_1MHZ               ((CORE_CLOCK_HZ / TIM2_TICK_HZ) - 1u)
#define TIM_CR1_CEN                 (1u << 0)
#define TIM_DIER_UIE                (1u << 0)
#define TIM_SR_UIF                  (1u << 0)
#define TIM_EGR_UG                  (1u << 0)
#define SYST_CSR_ENABLE             (1u << 0)
#define SYST_CSR_TICKINT            (1u << 1)
#define SYST_CSR_CLKSRC             (1u << 2)

#define USART2_BRR_8MHZ_115200      0x0045u
#define USART_SR_TXE                (1u << 7)
#define USART_SR_TC                 (1u << 6)
#define USART_SR_RXNE               (1u << 5)
#define USART_CR1_RE                (1u << 2)
#define USART_CR1_TE                (1u << 3)
#define USART_CR1_UE                (1u << 13)

#define ADC_SR_EOC                  (1u << 1)
#define ADC_CR2_ADON                (1u << 0)
#define ADC_CR2_CAL                 (1u << 2)
#define ADC_CR2_RSTCAL              (1u << 3)
#define ADC_CR2_EXTSEL_SWSTART      (0x7u << 17)
#define ADC_CR2_EXTTRIG             (1u << 20)
#define ADC_CR2_SWSTART             (1u << 22)
#define ADC_MAX_COUNT               4095u
#define ADC_VREF_MV                 3300u
#define POT_TOTAL_RESISTANCE_OHM    5000u
#define POT_SAMPLE_PERIOD_MS        100u
#define ADC_MEDIAN_SAMPLE_COUNT     7u
#define POT_DEBOUNCE_ADC_COUNTS     8u
#define USER_BUTTON_POLL_MS         10u
#define USER_BUTTON_DEBOUNCE_TICKS  3u
#define D2_BUTTON_POLL_MS           10u
#define D2_BUTTON_DEBOUNCE_TICKS    3u
#define NOTE_GATE_PERCENT           88u
#define B_STATUS_TEMPO_PERCENT      72u
#define NOTE_REST_HZ                0u
#define NOTE_G3_HZ                  196u
#define NOTE_A3_HZ                  220u
#define NOTE_B3_HZ                  247u
#define NOTE_C4_HZ                  262u
#define NOTE_CS4_HZ                 277u
#define NOTE_D4_HZ                  294u
#define NOTE_DS4_HZ                 311u
#define NOTE_E4_HZ                  330u
#define NOTE_F4_HZ                  349u
#define NOTE_FS4_HZ                 370u
#define NOTE_G4_HZ                  392u
#define NOTE_GS4_HZ                 415u
#define NOTE_A4_HZ                  440u
#define NOTE_AS4_HZ                 466u
#define NOTE_B4_HZ                  494u
#define NOTE_C5_HZ                  523u
#define NOTE_CS5_HZ                 554u
#define NOTE_D5_HZ                  587u
#define NOTE_DS5_HZ                 622u
#define NOTE_E5_HZ                  659u
#define NOTE_F5_HZ                  698u
#define NOTE_FS5_HZ                 740u
#define NOTE_G5_HZ                  784u
#define NOTE_GS5_HZ                 831u
#define NOTE_A5_HZ                  880u
#define NOTE_AS5_HZ                 932u
#define NOTE_B5_HZ                  988u
#define NOTE_C6_HZ                  1047u
#define NOTE_E6_HZ                  1319u
#define THEME_Q_MS                  545u
#define THEME_E_MS                  (THEME_Q_MS / 2u)
#define THEME_H_MS                  (THEME_Q_MS * 2u)
#define THEME_FAST_Q_MS             333u
#define THEME_FAST_E_MS             (THEME_FAST_Q_MS / 2u)
#define THEME_FAST_H_MS             (THEME_FAST_Q_MS * 2u)
#define THEME_FAST_DH_MS            (THEME_FAST_Q_MS * 3u)
#define SUMMER_Q_MS                 430u
#define SUMMER_E_MS                 (SUMMER_Q_MS / 2u)
#define SUMMER_H_MS                 (SUMMER_Q_MS * 2u)

#define LED_GPIO                    GPIOC
#define LED_PIN                     GPIO_PIN_8
#define BUZZER_GPIO                 GPIOC
#define BUZZER_PIN                  GPIO_PIN_6

#define I2C_CR1_PE                  (1u << 0)
#define I2C_CR1_START               (1u << 8)
#define I2C_CR1_STOP                (1u << 9)
#define I2C_CR2_FREQ_8MHZ           8u
#define I2C_SR1_SB                  (1u << 0)
#define I2C_SR1_ADDR                (1u << 1)
#define I2C_SR1_BTF                 (1u << 2)
#define I2C_SR1_TXE                 (1u << 7)
#define I2C1_CCR_100KHZ_8MHZ        40u
#define I2C1_TRISE_100KHZ_8MHZ      9u
#define I2C_WAIT_TIMEOUT            20000u

#define SSD1306_I2C_ADDR            0x3Cu
#define SSD1306_PAGE_COUNT          4u
#define SSD1306_WIDTH_PX            128u
#define SSD1306_TEXT_PAGE           1u
#define SSD1306_TEXT_COL            46u
#define SSD1306_GLYPH_WIDTH_PX      6u
#define OLED_BOOT_TEST_MS           800u

#define HAL_MAX_DELAY               0xFFFFFFFFu
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
UART_HandleTypeDef huart2;

static const BuzzerNote melody[] = {
    {NOTE_D4_HZ, THEME_Q_MS}, {NOTE_G4_HZ, THEME_Q_MS},
    {NOTE_AS4_HZ, THEME_Q_MS}, {NOTE_D5_HZ, THEME_H_MS},
    {NOTE_D5_HZ, THEME_Q_MS}, {NOTE_C5_HZ, THEME_Q_MS},
    {NOTE_AS4_HZ, THEME_Q_MS}, {NOTE_A4_HZ, THEME_Q_MS},
    {NOTE_AS4_HZ, THEME_H_MS}, {NOTE_REST_HZ, THEME_E_MS},

    {NOTE_G4_HZ, THEME_Q_MS}, {NOTE_AS4_HZ, THEME_Q_MS},
    {NOTE_D5_HZ, THEME_Q_MS}, {NOTE_G5_HZ, THEME_Q_MS},
    {NOTE_G5_HZ, THEME_Q_MS}, {NOTE_G5_HZ, THEME_Q_MS},
    {NOTE_F5_HZ, THEME_Q_MS}, {NOTE_DS5_HZ, THEME_Q_MS},
    {NOTE_F5_HZ, THEME_H_MS}, {NOTE_REST_HZ, THEME_E_MS},

    {NOTE_A4_HZ, THEME_Q_MS}, {NOTE_D5_HZ, THEME_E_MS},
    {NOTE_F5_HZ, THEME_E_MS}, {NOTE_A5_HZ, THEME_Q_MS},
    {NOTE_G5_HZ, THEME_Q_MS}, {NOTE_F5_HZ, THEME_Q_MS},
    {NOTE_E5_HZ, THEME_Q_MS}, {NOTE_F5_HZ, THEME_Q_MS},
    {NOTE_G5_HZ, THEME_Q_MS}, {NOTE_F5_HZ, THEME_Q_MS},
    {NOTE_E5_HZ, THEME_Q_MS}, {NOTE_D5_HZ, THEME_Q_MS},
    {NOTE_C5_HZ, THEME_Q_MS}, {NOTE_AS4_HZ, THEME_Q_MS},
    {NOTE_C5_HZ, THEME_Q_MS}, {NOTE_D5_HZ, THEME_Q_MS},
    {NOTE_C5_HZ, THEME_Q_MS}, {NOTE_G4_HZ, THEME_Q_MS},
    {NOTE_A4_HZ, THEME_H_MS}, {NOTE_REST_HZ, THEME_Q_MS},

    {NOTE_D4_HZ, THEME_FAST_Q_MS}, {NOTE_G4_HZ, THEME_FAST_Q_MS},
    {NOTE_AS4_HZ, THEME_FAST_Q_MS}, {NOTE_D5_HZ, THEME_FAST_H_MS},
    {NOTE_D5_HZ, THEME_FAST_Q_MS}, {NOTE_C5_HZ, THEME_FAST_Q_MS},
    {NOTE_AS4_HZ, THEME_FAST_Q_MS}, {NOTE_A4_HZ, THEME_FAST_Q_MS},
    {NOTE_AS4_HZ, THEME_FAST_H_MS},

    {NOTE_G4_HZ, THEME_FAST_Q_MS}, {NOTE_AS4_HZ, THEME_FAST_Q_MS},
    {NOTE_D5_HZ, THEME_FAST_Q_MS}, {NOTE_G5_HZ, THEME_FAST_Q_MS},
    {NOTE_G5_HZ, THEME_FAST_Q_MS}, {NOTE_G5_HZ, THEME_FAST_Q_MS},
    {NOTE_A5_HZ, THEME_FAST_Q_MS}, {NOTE_F5_HZ, THEME_FAST_E_MS},
    {NOTE_DS5_HZ, THEME_FAST_E_MS}, {NOTE_F5_HZ, THEME_FAST_H_MS},

    {NOTE_A4_HZ, THEME_FAST_Q_MS}, {NOTE_D5_HZ, THEME_FAST_E_MS},
    {NOTE_F5_HZ, THEME_FAST_E_MS}, {NOTE_A5_HZ, THEME_FAST_Q_MS},
    {NOTE_G5_HZ, THEME_FAST_Q_MS}, {NOTE_F5_HZ, THEME_FAST_Q_MS},
    {NOTE_E5_HZ, THEME_FAST_Q_MS}, {NOTE_D5_HZ, THEME_FAST_Q_MS},
    {NOTE_E5_HZ, THEME_FAST_Q_MS}, {NOTE_G5_HZ, THEME_FAST_Q_MS},
    {NOTE_F5_HZ, THEME_FAST_Q_MS}, {NOTE_E5_HZ, THEME_FAST_Q_MS},
    {NOTE_D5_HZ, THEME_FAST_E_MS}, {NOTE_CS5_HZ, THEME_FAST_E_MS},
    {NOTE_D5_HZ, THEME_FAST_Q_MS}, {NOTE_D5_HZ, THEME_FAST_E_MS},
    {NOTE_C5_HZ, THEME_FAST_E_MS}, {NOTE_D5_HZ, THEME_FAST_E_MS},
    {NOTE_C5_HZ, THEME_FAST_E_MS}, {NOTE_AS4_HZ, THEME_FAST_Q_MS},
    {NOTE_A4_HZ, THEME_FAST_Q_MS}, {NOTE_B4_HZ, THEME_FAST_E_MS},
    {NOTE_CS5_HZ, THEME_FAST_E_MS}, {NOTE_D5_HZ, THEME_FAST_DH_MS}
};

static const BuzzerNote summer_melody[] = {
    {NOTE_C4_HZ, SUMMER_E_MS}, {NOTE_G4_HZ, SUMMER_E_MS},
    {NOTE_C5_HZ, SUMMER_E_MS}, {NOTE_E5_HZ, SUMMER_E_MS},
    {NOTE_D5_HZ, SUMMER_Q_MS}, {NOTE_C5_HZ, SUMMER_E_MS},
    {NOTE_D5_HZ, SUMMER_E_MS}, {NOTE_E5_HZ, SUMMER_H_MS},

    {NOTE_A3_HZ, SUMMER_E_MS}, {NOTE_E4_HZ, SUMMER_E_MS},
    {NOTE_A4_HZ, SUMMER_E_MS}, {NOTE_C5_HZ, SUMMER_E_MS},
    {NOTE_B4_HZ, SUMMER_Q_MS}, {NOTE_A4_HZ, SUMMER_E_MS},
    {NOTE_B4_HZ, SUMMER_E_MS}, {NOTE_C5_HZ, SUMMER_H_MS},

    {NOTE_F4_HZ, SUMMER_E_MS}, {NOTE_C5_HZ, SUMMER_E_MS},
    {NOTE_F5_HZ, SUMMER_E_MS}, {NOTE_A5_HZ, SUMMER_E_MS},
    {NOTE_G5_HZ, SUMMER_Q_MS}, {NOTE_E5_HZ, SUMMER_E_MS},
    {NOTE_D5_HZ, SUMMER_E_MS}, {NOTE_C5_HZ, SUMMER_H_MS},

    {NOTE_G3_HZ, SUMMER_E_MS}, {NOTE_D4_HZ, SUMMER_E_MS},
    {NOTE_G4_HZ, SUMMER_E_MS}, {NOTE_B4_HZ, SUMMER_E_MS},
    {NOTE_C5_HZ, SUMMER_Q_MS}, {NOTE_D5_HZ, SUMMER_E_MS},
    {NOTE_E5_HZ, SUMMER_E_MS}, {NOTE_G5_HZ, SUMMER_H_MS},

    {NOTE_E5_HZ, SUMMER_E_MS}, {NOTE_D5_HZ, SUMMER_E_MS},
    {NOTE_C5_HZ, SUMMER_Q_MS}, {NOTE_D5_HZ, SUMMER_E_MS},
    {NOTE_E5_HZ, SUMMER_E_MS}, {NOTE_G5_HZ, SUMMER_Q_MS},
    {NOTE_E5_HZ, SUMMER_Q_MS}, {NOTE_C5_HZ, SUMMER_H_MS},

    {NOTE_D5_HZ, SUMMER_E_MS}, {NOTE_E5_HZ, SUMMER_E_MS},
    {NOTE_G5_HZ, SUMMER_Q_MS}, {NOTE_A5_HZ, SUMMER_E_MS},
    {NOTE_G5_HZ, SUMMER_E_MS}, {NOTE_E5_HZ, SUMMER_Q_MS},
    {NOTE_D5_HZ, SUMMER_Q_MS}, {NOTE_C5_HZ, SUMMER_H_MS}
};

static volatile uint8_t output_is_on;
static volatile uint8_t music_is_on;
static volatile uint8_t pot_sample_due;
static volatile uint8_t user_button_sample_due;
static volatile uint8_t d2_button_sample_due;
static volatile uint8_t game_on_message_due;
static volatile uint8_t game_off_message_due;
static volatile uint8_t summer_message_due;
static volatile uint8_t display_update_due;
static volatile uint8_t display_clear_due;
static volatile uint8_t display_boot_test_due;
static volatile uint8_t music_fast_status;
static volatile uint8_t summer_theme_enabled;
static volatile uint16_t pot_sample_elapsed_ms;
static volatile uint16_t display_boot_test_elapsed_ms;
static volatile uint16_t user_button_poll_elapsed_ms;
static volatile uint16_t d2_button_poll_elapsed_ms;
static volatile uint16_t music_note_index;
static volatile uint16_t music_note_remaining_ms;
static volatile uint16_t music_note_sounding_ms;
static volatile uint16_t buzzer_frequency_hz;
static uint16_t pot_adc_debounced;
static uint16_t pot2_adc_debounced;
static uint8_t pot_adc_debounce_ready;
static uint8_t pot2_adc_debounce_ready;
static uint8_t user_button_last_sample;
static uint8_t user_button_stable_sample;
static uint8_t user_button_debounce_ticks;
static uint8_t user_button_press_latched;
static uint8_t d2_button_last_sample;
static uint8_t d2_button_stable_sample;
static uint8_t d2_button_debounce_ticks;
static uint8_t d2_button_press_latched;
static uint8_t display_enabled;
static char uart_rx_line[16];
static uint8_t uart_rx_index;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART2_UART_Init(void);

/* USER CODE BEGIN PFP */
void HAL_Init(void);
void HAL_GPIO_EXTI_IRQHandler(uint16_t GPIO_Pin);
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin);
void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState);
HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *huart,
                                    uint8_t *pData,
                                    uint16_t Size,
                                    uint32_t Timeout);
static void SysTick_Init_1ms(void);
static void MX_ADC1_Init(void);
static void MX_TIM2_Init(void);
static void Music_Start(void);
static void Music_Stop(void);
static void Music_LoadNextNote(void);
static void Buzzer_SetFrequency(uint16_t frequency_hz);
static uint16_t ADC1_ReadChannel(uint8_t channel);
static uint16_t ADC1_ReadChannelMedian(uint8_t channel);
static uint16_t ADC_DebouncePot(uint16_t candidate,
                                uint16_t *debounced_value,
                                uint8_t *debounce_ready);
static void User_Button_Init(void);
static uint8_t User_Button_ReadRaw(void);
static void User_Button_Poll(void);
static void ToggleGameOutput(void);
static void D2_Button_Init(void);
static uint8_t D2_Button_ReadRaw(void);
static void D2_Button_Poll(void);
static void ApplySummerThemeToggle(void);
static void MX_I2C1_Init(void);
static void I2C1_Delay(void);
static void I2C1_SetSCL(uint8_t high);
static void I2C1_SetSDA(uint8_t high);
static uint8_t I2C1_WaitFlag(uint32_t flag_mask);
static void I2C1_Start(void);
static void I2C1_SendAddress(uint8_t addr7, uint8_t read);
static void I2C1_WriteByte(uint8_t data);
static void I2C1_Stop(void);
static void SSD1306_WriteCommand(uint8_t cmd);
static void SSD1306_SetPosition(uint8_t page, uint8_t column);
static void SSD1306_Init(void);
static void SSD1306_EntireDisplayOn(uint8_t enabled);
static void SSD1306_Clear(void);
static const uint8_t *Font5x7_Lookup(char character);
static void SSD1306_DrawText(uint8_t page, uint8_t column, const char *text);
static void UpdateThemeDisplay(void);
static void UART_WriteGameOn(void);
static void UART_WriteGameOff(void);
static void UART_WriteSummerMode(void);
static void UART_WriteSensorLine(uint16_t pot_adc_raw,
                                 uint16_t pot2_adc_raw,
                                 uint16_t cds_adc_raw);
static void UART_PollStatusCommand(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
void SystemInit(void)
{
}

void HAL_Init(void)
{
}

void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState)
{
    if (PinState == GPIO_PIN_SET)
    {
        GPIOx->BSRR = GPIO_Pin;
    }
    else
    {
        GPIOx->BRR = GPIO_Pin;
    }
}

HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *huart,
                                    uint8_t *pData,
                                    uint16_t Size,
                                    uint32_t Timeout)
{
    uint16_t index;

    (void)Timeout;

    if ((huart == 0) || (huart->Instance == 0) || (pData == 0))
    {
        return HAL_ERROR;
    }

    for (index = 0u; index < Size; index++)
    {
        while ((huart->Instance->SR & USART_SR_TXE) == 0u)
        {
        }

        huart->Instance->DR = pData[index];
    }

    while ((huart->Instance->SR & USART_SR_TC) == 0u)
    {
    }

    return HAL_OK;
}

static void Delay_Short(void)
{
    volatile uint32_t index;

    for (index = 0u; index < 8000u; index++)
    {
    }
}

static void UART_WriteChar(char value)
{
    while ((huart2.Instance->SR & USART_SR_TXE) == 0u)
    {
    }

    huart2.Instance->DR = (uint32_t)(uint8_t)value;
}

static void UART_WriteString(const char *text)
{
    while (*text != '\0')
    {
        UART_WriteChar(*text);
        text++;
    }

    while ((huart2.Instance->SR & USART_SR_TC) == 0u)
    {
    }
}

static void UART_WriteUInt32(uint32_t value)
{
    char digits[10];
    uint32_t digit_count = 0u;

    if (value == 0u)
    {
        UART_WriteChar('0');
        return;
    }

    while (value != 0u)
    {
        digits[digit_count] = (char)('0' + (value % 10u));
        value /= 10u;
        digit_count++;
    }

    while (digit_count != 0u)
    {
        digit_count--;
        UART_WriteChar(digits[digit_count]);
    }
}

static uint32_t ADC_RawToMillivolts(uint16_t adc_raw)
{
    return (((uint32_t)adc_raw * ADC_VREF_MV) + (ADC_MAX_COUNT / 2u)) /
           ADC_MAX_COUNT;
}

static uint32_t ADC_RawToPotOhms(uint16_t adc_raw)
{
    return (uint32_t)((((uint64_t)adc_raw * POT_TOTAL_RESISTANCE_OHM) +
                       (ADC_MAX_COUNT / 2u)) /
                      ADC_MAX_COUNT);
}

static void UART_WriteGameOn(void)
{
    UART_WriteString("GAME ON\r\n");
}

static void UART_WriteGameOff(void)
{
    UART_WriteString("GAME OFF\r\n");
}

static void UART_WriteSummerMode(void)
{
    if (summer_theme_enabled != 0u)
    {
        UART_WriteString("SUMMER ON\r\n");
    }
    else
    {
        UART_WriteString("SUMMER OFF\r\n");
    }
}

static uint8_t D2_Button_ReadRaw(void)
{
    return ((GPIOA->IDR & GPIO_PIN_10) != 0u) ? 1u : 0u;
}

static uint8_t User_Button_ReadRaw(void)
{
    return ((GPIOC->IDR & GPIO_PIN_13) != 0u) ? 1u : 0u;
}

static void User_Button_Init(void)
{
    user_button_last_sample = 1u;
    user_button_stable_sample = 1u;
    user_button_debounce_ticks = 0u;
    user_button_press_latched = 0u;
    user_button_poll_elapsed_ms = 0u;
    user_button_sample_due = 0u;
}

static void D2_Button_Init(void)
{
    d2_button_last_sample = 1u;
    d2_button_stable_sample = 1u;
    d2_button_debounce_ticks = 0u;
    d2_button_press_latched = 0u;
    d2_button_poll_elapsed_ms = 0u;
    d2_button_sample_due = 0u;
}

static void ApplySummerThemeToggle(void)
{
    summer_theme_enabled ^= 1u;
    music_note_index = 0u;
    summer_message_due = 1u;
    display_update_due = 1u;
}

static void ToggleGameOutput(void)
{
    output_is_on ^= 1u;

    if (output_is_on != 0u)
    {
        HAL_GPIO_WritePin(LED_GPIO, LED_PIN, GPIO_PIN_SET);
        Music_Start();
        pot_adc_debounce_ready = 0u;
        pot2_adc_debounce_ready = 0u;
        pot_sample_elapsed_ms = 0u;
        pot_sample_due = 1u;
        game_off_message_due = 0u;
        game_on_message_due = 1u;
        summer_message_due = 1u;
        display_clear_due = 0u;
        display_update_due = 1u;
    }
    else
    {
        HAL_GPIO_WritePin(LED_GPIO, LED_PIN, GPIO_PIN_RESET);
        Music_Stop();
        music_fast_status = 0u;
        pot_adc_debounce_ready = 0u;
        pot2_adc_debounce_ready = 0u;
        pot_sample_elapsed_ms = 0u;
        pot_sample_due = 0u;
        game_on_message_due = 0u;
        game_off_message_due = 1u;
        display_update_due = 0u;
        display_clear_due = 1u;
    }
}

static void User_Button_Poll(void)
{
    uint8_t button_sample;

    if (user_button_sample_due == 0u)
    {
        return;
    }

    user_button_sample_due = 0u;
    button_sample = User_Button_ReadRaw();

    if (button_sample != user_button_last_sample)
    {
        user_button_last_sample = button_sample;
        user_button_debounce_ticks = 0u;
        return;
    }

    if (user_button_debounce_ticks < USER_BUTTON_DEBOUNCE_TICKS)
    {
        user_button_debounce_ticks++;
    }

    if ((user_button_debounce_ticks == USER_BUTTON_DEBOUNCE_TICKS) &&
        (button_sample != user_button_stable_sample))
    {
        user_button_stable_sample = button_sample;

        if (user_button_stable_sample == 0u)
        {
            if (user_button_press_latched == 0u)
            {
                user_button_press_latched = 1u;
                ToggleGameOutput();
            }
        }
        else
        {
            user_button_press_latched = 0u;
        }
    }
}

static void D2_Button_Poll(void)
{
    uint8_t button_sample;

    if (d2_button_sample_due == 0u)
    {
        return;
    }

    d2_button_sample_due = 0u;
    button_sample = D2_Button_ReadRaw();

    if (button_sample != d2_button_last_sample)
    {
        d2_button_last_sample = button_sample;
        d2_button_debounce_ticks = 0u;
        return;
    }

    if (d2_button_debounce_ticks < D2_BUTTON_DEBOUNCE_TICKS)
    {
        d2_button_debounce_ticks++;
    }

    if ((d2_button_debounce_ticks == D2_BUTTON_DEBOUNCE_TICKS) &&
        (button_sample != d2_button_stable_sample))
    {
        d2_button_stable_sample = button_sample;

        if ((output_is_on != 0u) && (d2_button_stable_sample == 0u))
        {
            if (d2_button_press_latched == 0u)
            {
                d2_button_press_latched = 1u;
                ApplySummerThemeToggle();
            }
        }
        else
        {
            d2_button_press_latched = 0u;
        }
    }
}

static void UART_WriteSensorLine(uint16_t pot_adc_raw,
                                 uint16_t pot2_adc_raw,
                                 uint16_t cds_adc_raw)
{
    UART_WriteString("POT raw=");
    UART_WriteUInt32(pot_adc_raw);
    UART_WriteString(" voltage=");
    UART_WriteUInt32(ADC_RawToMillivolts(pot_adc_raw));
    UART_WriteString("mV value=");
    UART_WriteUInt32(ADC_RawToPotOhms(pot_adc_raw));
    UART_WriteString("ohm pot2_raw=");
    UART_WriteUInt32(pot2_adc_raw);
    UART_WriteString(" pot2_voltage=");
    UART_WriteUInt32(ADC_RawToMillivolts(pot2_adc_raw));
    UART_WriteString("mV pot2_value=");
    UART_WriteUInt32(ADC_RawToPotOhms(pot2_adc_raw));
    UART_WriteString("ohm cds_raw=");
    UART_WriteUInt32(cds_adc_raw);
    UART_WriteString(" cds_voltage=");
    UART_WriteUInt32(ADC_RawToMillivolts(cds_adc_raw));
    UART_WriteString("mV summer=");
    UART_WriteUInt32((summer_theme_enabled != 0u) ? 1u : 0u);
    UART_WriteString("\r\n");
}

static void UART_HandleStatusLine(void)
{
    if ((uart_rx_line[0] == 'S') && (uart_rx_line[1] == 'T') &&
        (uart_rx_line[2] == 'A') && (uart_rx_line[3] == 'T') &&
        (uart_rx_line[4] == 'U') && (uart_rx_line[5] == 'S') &&
        (uart_rx_line[6] == ' '))
    {
        if (uart_rx_line[7] == 'B')
        {
            music_fast_status = 1u;

            if (music_note_remaining_ms > 30u)
            {
                music_note_remaining_ms =
                    (uint16_t)(((uint32_t)music_note_remaining_ms *
                                B_STATUS_TEMPO_PERCENT) /
                               100u);
            }
        }
        else if (uart_rx_line[7] == 'A')
        {
            music_fast_status = 0u;
        }
    }
}

static void UART_PollStatusCommand(void)
{
    while ((huart2.Instance->SR & USART_SR_RXNE) != 0u)
    {
        char value = (char)(huart2.Instance->DR & 0xFFu);

        if ((value == '\r') || (value == '\n'))
        {
            if (uart_rx_index != 0u)
            {
                uart_rx_line[uart_rx_index] = '\0';
                UART_HandleStatusLine();
                uart_rx_index = 0u;
            }
        }
        else if (uart_rx_index < (uint8_t)(sizeof(uart_rx_line) - 1u))
        {
            uart_rx_line[uart_rx_index] = value;
            uart_rx_index++;
        }
        else
        {
            uart_rx_index = 0u;
        }
    }
}

static void MX_ADC1_Init(void)
{
    RCC_APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_ADC1EN;

    /* PA0/A0: player 1 pot. PA4/A2: player 2 pot. PA1/A1: CDS divider. */
    GPIOA->CRL &= ~(0xFu << GPIO_CRL_PIN0_SHIFT);
    GPIOA->CRL &= ~(0xFu << GPIO_CRL_PIN1_SHIFT);
    GPIOA->CRL &= ~(0xFu << GPIO_CRL_PIN4_SHIFT);

    RCC_CFGR &= ~RCC_CFGR_ADCPRE;
    RCC_CFGR |= RCC_CFGR_ADCPRE_DIV6;

    ADC1_CR1 = 0u;
    ADC1_CR2 = 0u;
    ADC1_SMPR2 &= ~(0x7u << 0);
    ADC1_SMPR2 |= (0x7u << 0);
    ADC1_SMPR2 &= ~(0x7u << 3);
    ADC1_SMPR2 |= (0x7u << 3);
    ADC1_SMPR2 &= ~(0x7u << 12);
    ADC1_SMPR2 |= (0x7u << 12);
    ADC1_SQR1 &= ~(0xFu << 20);
    ADC1_SQR3 &= ~(0x1Fu << 0);

    ADC1_CR2 |= ADC_CR2_ADON;
    Delay_Short();

    ADC1_CR2 |= ADC_CR2_RSTCAL;
    while ((ADC1_CR2 & ADC_CR2_RSTCAL) != 0u)
    {
    }

    ADC1_CR2 |= ADC_CR2_CAL;
    while ((ADC1_CR2 & ADC_CR2_CAL) != 0u)
    {
    }

    ADC1_CR2 |= ADC_CR2_EXTSEL_SWSTART | ADC_CR2_EXTTRIG;
}

static uint16_t ADC1_ReadChannel(uint8_t channel)
{
    ADC1_SR &= ~ADC_SR_EOC;
    ADC1_SQR3 &= ~(0x1Fu << 0);
    ADC1_SQR3 |= ((uint32_t)channel & 0x1Fu);
    ADC1_CR2 |= ADC_CR2_SWSTART;

    while ((ADC1_SR & ADC_SR_EOC) == 0u)
    {
    }

    return (uint16_t)(ADC1_DR & 0x0FFFu);
}

static uint16_t ADC1_ReadChannelMedian(uint8_t channel)
{
    uint16_t samples[ADC_MEDIAN_SAMPLE_COUNT];
    uint8_t index;
    uint8_t sorted_index;

    for (index = 0u; index < ADC_MEDIAN_SAMPLE_COUNT; index++)
    {
        samples[index] = ADC1_ReadChannel(channel);
    }

    for (index = 1u; index < ADC_MEDIAN_SAMPLE_COUNT; index++)
    {
        uint16_t value = samples[index];
        sorted_index = index;

        while ((sorted_index > 0u) && (samples[sorted_index - 1u] > value))
        {
            samples[sorted_index] = samples[sorted_index - 1u];
            sorted_index--;
        }

        samples[sorted_index] = value;
    }

    return samples[ADC_MEDIAN_SAMPLE_COUNT / 2u];
}

static uint16_t ADC_DebouncePot(uint16_t candidate,
                                uint16_t *debounced_value,
                                uint8_t *debounce_ready)
{
    uint16_t difference;

    if (*debounce_ready == 0u)
    {
        *debounced_value = candidate;
        *debounce_ready = 1u;
        return candidate;
    }

    if (candidate >= *debounced_value)
    {
        difference = candidate - *debounced_value;
    }
    else
    {
        difference = *debounced_value - candidate;
    }

    if (difference > POT_DEBOUNCE_ADC_COUNTS)
    {
        *debounced_value = candidate;
    }

    return *debounced_value;
}
/* USER CODE END 0 */

/**
 * @brief  The application entry point.
 * @retval int
 */
int main(void)
{
    /* USER CODE BEGIN 1 */
    /* USER CODE END 1 */

    HAL_Init();

    /* USER CODE BEGIN Init */
    /* USER CODE END Init */

    SystemClock_Config();

    /* USER CODE BEGIN SysInit */
    /* USER CODE END SysInit */

    MX_GPIO_Init();
    MX_USART2_UART_Init();
    MX_ADC1_Init();
    MX_TIM2_Init();
    User_Button_Init();
    D2_Button_Init();
    SysTick_Init_1ms();
    SSD1306_Init();
    SSD1306_EntireDisplayOn(1u);
    display_boot_test_elapsed_ms = 0u;
    display_boot_test_due = 0u;

    /* USER CODE BEGIN 2 */
    /* USER CODE END 2 */

    while (1)
    {
        /* USER CODE END WHILE */

        /* USER CODE BEGIN 3 */
        UART_PollStatusCommand();
        User_Button_Poll();
        D2_Button_Poll();

        if (game_on_message_due != 0u)
        {
            game_on_message_due = 0u;
            UART_WriteGameOn();
        }

        if (game_off_message_due != 0u)
        {
            game_off_message_due = 0u;
            UART_WriteGameOff();
        }

        if (summer_message_due != 0u)
        {
            summer_message_due = 0u;
            UART_WriteSummerMode();
        }

        if (display_boot_test_due != 0u)
        {
            display_boot_test_due = 0u;
            SSD1306_EntireDisplayOn(0u);
            UpdateThemeDisplay();
        }

        if (display_clear_due != 0u)
        {
            display_clear_due = 0u;
            SSD1306_Clear();
        }

        if (display_update_due != 0u)
        {
            display_update_due = 0u;
            UpdateThemeDisplay();
        }

        if ((output_is_on != 0u) && (pot_sample_due != 0u))
        {
            uint16_t pot_adc_raw;
            uint16_t pot2_adc_raw;
            uint16_t cds_adc_raw;

            pot_sample_due = 0u;
            pot_adc_raw = ADC_DebouncePot(ADC1_ReadChannelMedian(0u),
                                          &pot_adc_debounced,
                                          &pot_adc_debounce_ready);
            pot2_adc_raw = ADC_DebouncePot(ADC1_ReadChannelMedian(4u),
                                           &pot2_adc_debounced,
                                           &pot2_adc_debounce_ready);
            cds_adc_raw = ADC1_ReadChannelMedian(1u);
            UART_WriteSensorLine(pot_adc_raw, pot2_adc_raw, cds_adc_raw);
        }
    }
    /* USER CODE END 3 */
}

/**
 * @brief System Clock Configuration
 * @retval None
 */
void SystemClock_Config(void)
{
    /* USER CODE BEGIN SystemClock_Config */
    /* Keep the default 8 MHz HSI clock. USART2_BRR_8MHZ_115200 depends on it. */
    /* USER CODE END SystemClock_Config */
}

/**
 * @brief USART2 Initialization Function
 * @param None
 * @retval None
 */
static void MX_USART2_UART_Init(void)
{
    /* USER CODE BEGIN USART2_Init 0 */
    /* USER CODE END USART2_Init 0 */

    /* USER CODE BEGIN USART2_Init 1 */
    /* USER CODE END USART2_Init 1 */

    RCC_APB2ENR |= RCC_APB2ENR_IOPAEN;
    RCC_APB1ENR |= RCC_APB1ENR_USART2EN;

    /* PA2: USART2_TX, alternate-function push-pull output, 2 MHz. */
    GPIOA->CRL &= ~(0xFu << GPIO_CRL_PIN2_SHIFT);
    GPIOA->CRL |= (0xAu << GPIO_CRL_PIN2_SHIFT);

    /* PA3: USART2_RX, floating input. */
    GPIOA->CRL &= ~(0xFu << GPIO_CRL_PIN3_SHIFT);
    GPIOA->CRL |= (0x4u << GPIO_CRL_PIN3_SHIFT);

    huart2.Instance = USART2;
    huart2.Instance->CR1 = 0u;
    huart2.Instance->BRR = USART2_BRR_8MHZ_115200;
    huart2.Instance->CR1 = USART_CR1_RE | USART_CR1_TE | USART_CR1_UE;

    /* USER CODE BEGIN USART2_Init 2 */
    /* USER CODE END USART2_Init 2 */
}

/**
 * @brief GPIO Initialization Function
 * @param None
 * @retval None
 */
static void MX_GPIO_Init(void)
{
    /* USER CODE BEGIN MX_GPIO_Init_1 */
    /* USER CODE END MX_GPIO_Init_1 */

    RCC_APB2ENR |= RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPCEN;

    /* PC8: LED output, push-pull, 2 MHz. Start OFF. */
    HAL_GPIO_WritePin(LED_GPIO, LED_PIN, GPIO_PIN_RESET);
    GPIOC->CRH &= ~(0xFu << GPIO_CRH_PIN8_SHIFT);
    GPIOC->CRH |= (0x2u << GPIO_CRH_PIN8_SHIFT);

    /* PC6: passive buzzer output, push-pull, 2 MHz. Start OFF. */
    HAL_GPIO_WritePin(BUZZER_GPIO, BUZZER_PIN, GPIO_PIN_RESET);
    GPIOC->CRL &= ~(0xFu << GPIO_CRL_PIN6_SHIFT);
    GPIOC->CRL |= (0x2u << GPIO_CRL_PIN6_SHIFT);

    /* PC13: USER button as input with pull-up. */
    GPIOC->CRH &= ~(0xFu << GPIO_CRH_PIN13_SHIFT);
    GPIOC->CRH |= (0x8u << GPIO_CRH_PIN13_SHIFT);
    GPIOC->ODR |= GPIO_PIN_13;

    /* PA10 / Arduino D2: theme-change tactile switch input with pull-up. */
    GPIOA->CRH &= ~(0xFu << GPIO_CRH_PIN10_SHIFT);
    GPIOA->CRH |= (0x8u << GPIO_CRH_PIN10_SHIFT);
    GPIOA->ODR |= GPIO_PIN_10;

    /* PC13 is debounced in SysTick/main instead of EXTI to avoid missed toggles. */
    AFIO_EXTICR4 &= ~(0xFu << AFIO_EXTICR4_EXTI13_SHIFT);
    AFIO_EXTICR4 |= (AFIO_EXTICR_PORTC << AFIO_EXTICR4_EXTI13_SHIFT);
    EXTI_IMR &= ~GPIO_PIN_13;
    EXTI_EMR &= ~GPIO_PIN_13;
    EXTI_RTSR &= ~GPIO_PIN_13;
    EXTI_FTSR |= GPIO_PIN_13;
    EXTI_PR = GPIO_PIN_13;

    /* NVIC: enable EXTI15_10 IRQ. */
    NVIC_ISER1 = (1u << EXTI15_10_IRQn_ISER1_BIT);

    /* USER CODE BEGIN MX_GPIO_Init_2 */
    /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
static void MX_I2C1_Init(void)
{
    RCC_APB2ENR |= RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPBEN;
    AFIO_MAPR |= AFIO_MAPR_I2C1_REMAP;

    /* PB8: SCL, PB9: SDA. Software I2C open-drain output, 2 MHz. */
    GPIOB->CRH &= ~((0xFu << GPIO_CRH_PIN8_SHIFT) | (0xFu << GPIO_CRH_PIN9_SHIFT));
    GPIOB->CRH |= (0x6u << GPIO_CRH_PIN8_SHIFT) | (0x6u << GPIO_CRH_PIN9_SHIFT);
    GPIOB->BSRR = GPIO_PIN_8 | GPIO_PIN_9;

    RCC_APB1ENR &= ~RCC_APB1ENR_I2C1EN;
}

static void I2C1_Delay(void)
{
    volatile uint32_t index;

    for (index = 0u; index < 48u; index++)
    {
    }
}

static void I2C1_SetSCL(uint8_t high)
{
    if (high != 0u)
    {
        GPIOB->BSRR = GPIO_PIN_8;
    }
    else
    {
        GPIOB->BRR = GPIO_PIN_8;
    }
}

static void I2C1_SetSDA(uint8_t high)
{
    if (high != 0u)
    {
        GPIOB->BSRR = GPIO_PIN_9;
    }
    else
    {
        GPIOB->BRR = GPIO_PIN_9;
    }
}

static uint8_t I2C1_WaitFlag(uint32_t flag_mask)
{
    uint32_t timeout = I2C_WAIT_TIMEOUT;

    while ((I2C1_SR1 & flag_mask) == 0u)
    {
        if (timeout == 0u)
        {
            display_enabled = 0u;
            return 0u;
        }

        timeout--;
    }

    return 1u;
}

static void I2C1_Start(void)
{
    if (display_enabled == 0u)
    {
        return;
    }

    I2C1_SetSDA(1u);
    I2C1_SetSCL(1u);
    I2C1_Delay();
    I2C1_SetSDA(0u);
    I2C1_Delay();
    I2C1_SetSCL(0u);
}

static void I2C1_SendAddress(uint8_t addr7, uint8_t read)
{
    if (display_enabled == 0u)
    {
        return;
    }

    I2C1_WriteByte((uint8_t)((addr7 << 1) | (read != 0u ? 1u : 0u)));
}

static void I2C1_WriteByte(uint8_t data)
{
    uint8_t bit_index;

    if (display_enabled == 0u)
    {
        return;
    }

    for (bit_index = 0u; bit_index < 8u; bit_index++)
    {
        I2C1_SetSDA((data & 0x80u) != 0u ? 1u : 0u);
        I2C1_Delay();
        I2C1_SetSCL(1u);
        I2C1_Delay();
        I2C1_SetSCL(0u);
        data <<= 1;
    }

    /* Release SDA for ACK, but do not block if the display does not answer. */
    I2C1_SetSDA(1u);
    I2C1_Delay();
    I2C1_SetSCL(1u);
    I2C1_Delay();
    I2C1_SetSCL(0u);
}

static void I2C1_Stop(void)
{
    if (display_enabled == 0u)
    {
        return;
    }

    I2C1_SetSDA(0u);
    I2C1_Delay();
    I2C1_SetSCL(1u);
    I2C1_Delay();
    I2C1_SetSDA(1u);
    I2C1_Delay();
}

static void SSD1306_WriteCommand(uint8_t cmd)
{
    if (display_enabled == 0u)
    {
        return;
    }

    I2C1_Start();
    I2C1_SendAddress(SSD1306_I2C_ADDR, 0u);
    I2C1_WriteByte(0x00u);
    I2C1_WriteByte(cmd);
    I2C1_Stop();
}

static void SSD1306_SetPosition(uint8_t page, uint8_t column)
{
    SSD1306_WriteCommand((uint8_t)(0xB0u | (page & 0x0Fu)));
    SSD1306_WriteCommand((uint8_t)(0x00u | (column & 0x0Fu)));
    SSD1306_WriteCommand((uint8_t)(0x10u | ((column >> 4) & 0x0Fu)));
}

static void SSD1306_Init(void)
{
    static const uint8_t init_cmds[] = {
        0xAEu,
        0x20u, 0x00u,
        0xB0u,
        0xC8u,
        0x00u,
        0x10u,
        0x40u,
        0x81u, 0x8Fu,
        0xA1u,
        0xA6u,
        0xA8u, 0x1Fu,
        0xA4u,
        0xD3u, 0x00u,
        0xD5u, 0x80u,
        0xD9u, 0xF1u,
        0xDAu, 0x02u,
        0xDBu, 0x40u,
        0x8Du, 0x14u,
        0xAFu
    };
    uint16_t index;

    MX_I2C1_Init();
    Delay_Short();
    display_enabled = 1u;

    for (index = 0u; index < (uint16_t)(sizeof(init_cmds) / sizeof(init_cmds[0])); index++)
    {
        SSD1306_WriteCommand(init_cmds[index]);
    }
}

static void SSD1306_EntireDisplayOn(uint8_t enabled)
{
    if (enabled != 0u)
    {
        SSD1306_WriteCommand(0xA5u);
    }
    else
    {
        SSD1306_WriteCommand(0xA4u);
    }
}

static void SSD1306_Clear(void)
{
    uint8_t page;
    uint16_t column;

    if (display_enabled == 0u)
    {
        return;
    }

    for (page = 0u; page < SSD1306_PAGE_COUNT; page++)
    {
        SSD1306_SetPosition(page, 0u);
        I2C1_Start();
        I2C1_SendAddress(SSD1306_I2C_ADDR, 0u);
        I2C1_WriteByte(0x40u);

        for (column = 0u; column < SSD1306_WIDTH_PX; column++)
        {
            I2C1_WriteByte(0x00u);
        }

        I2C1_Stop();
    }
}

static const uint8_t *Font5x7_Lookup(char character)
{
    static const uint8_t glyph_B[] = {0x7Fu, 0x49u, 0x49u, 0x49u, 0x36u};
    static const uint8_t glyph_G[] = {0x3Eu, 0x41u, 0x49u, 0x49u, 0x7Au};
    static const uint8_t glyph_H[] = {0x7Fu, 0x08u, 0x08u, 0x08u, 0x7Fu};
    static const uint8_t glyph_I[] = {0x00u, 0x41u, 0x7Fu, 0x41u, 0x00u};
    static const uint8_t glyph_R[] = {0x7Fu, 0x09u, 0x19u, 0x29u, 0x46u};
    static const uint8_t glyph_e[] = {0x38u, 0x54u, 0x54u, 0x54u, 0x18u};
    static const uint8_t glyph_m[] = {0x7Cu, 0x04u, 0x18u, 0x04u, 0x78u};
    static const uint8_t glyph_r[] = {0x7Cu, 0x08u, 0x04u, 0x04u, 0x08u};
    static const uint8_t glyph_s[] = {0x48u, 0x54u, 0x54u, 0x54u, 0x20u};
    static const uint8_t glyph_u[] = {0x3Cu, 0x40u, 0x40u, 0x20u, 0x7Cu};
    static const uint8_t glyph_blank[] = {0x00u, 0x00u, 0x00u, 0x00u, 0x00u};

    switch (character)
    {
        case 'B': return glyph_B;
        case 'G': return glyph_G;
        case 'H': return glyph_H;
        case 'I': return glyph_I;
        case 'R': return glyph_R;
        case 'e': return glyph_e;
        case 'm': return glyph_m;
        case 'r': return glyph_r;
        case 's': return glyph_s;
        case 'u': return glyph_u;
        default: return glyph_blank;
    }
}

static void SSD1306_DrawText(uint8_t page, uint8_t column, const char *text)
{
    const uint8_t *glyph;
    uint8_t glyph_index;

    if (display_enabled == 0u)
    {
        return;
    }

    while (*text != '\0')
    {
        glyph = Font5x7_Lookup(*text);
        SSD1306_SetPosition(page, column);

        I2C1_Start();
        I2C1_SendAddress(SSD1306_I2C_ADDR, 0u);
        I2C1_WriteByte(0x40u);

        for (glyph_index = 0u; glyph_index < 5u; glyph_index++)
        {
            I2C1_WriteByte(glyph[glyph_index]);
        }

        I2C1_WriteByte(0x00u);
        I2C1_Stop();

        column = (uint8_t)(column + SSD1306_GLYPH_WIDTH_PX);
        text++;
    }
}

static void UpdateThemeDisplay(void)
{
    SSD1306_Clear();

    if (summer_theme_enabled != 0u)
    {
        SSD1306_DrawText(SSD1306_TEXT_PAGE, SSD1306_TEXT_COL, "summer");
    }
    else
    {
        SSD1306_DrawText(SSD1306_TEXT_PAGE, SSD1306_TEXT_COL, "GHIBRI");
    }
}

static void SysTick_Init_1ms(void)
{
    SYST_RVR = SYSTICK_1MS_RELOAD;
    SYST_CVR = 0u;
    SYST_CSR = SYST_CSR_CLKSRC | SYST_CSR_TICKINT | SYST_CSR_ENABLE;
}

static void MX_TIM2_Init(void)
{
    RCC_APB1ENR |= RCC_APB1ENR_TIM2EN;

    TIM2_CR1 = 0u;
    TIM2_PSC = TIM2_PSC_1MHZ;
    TIM2_ARR = 1000u;
    TIM2_CNT = 0u;
    TIM2_DIER = TIM_DIER_UIE;
    TIM2_SR = 0u;

    NVIC_ISER0 = (1u << TIM2_IRQn_ISER0_BIT);
}

static void Buzzer_SetFrequency(uint16_t frequency_hz)
{
    uint32_t half_period_us;

    buzzer_frequency_hz = frequency_hz;
    TIM2_CR1 &= ~TIM_CR1_CEN;
    HAL_GPIO_WritePin(BUZZER_GPIO, BUZZER_PIN, GPIO_PIN_RESET);

    if ((music_is_on == 0u) || (frequency_hz == 0u))
    {
        return;
    }

    half_period_us = 500000u / frequency_hz;
    if (half_period_us == 0u)
    {
        half_period_us = 1u;
    }

    TIM2_CNT = 0u;
    TIM2_ARR = half_period_us - 1u;
    TIM2_EGR = TIM_EGR_UG;
    TIM2_SR = 0u;
    TIM2_CR1 |= TIM_CR1_CEN;
}

static void Music_LoadNextNote(void)
{
    const BuzzerNote *theme;
    const BuzzerNote *note;
    uint16_t theme_length;
    uint32_t duration_ms;

    if (summer_theme_enabled != 0u)
    {
        theme = summer_melody;
        theme_length = (uint16_t)(sizeof(summer_melody) / sizeof(summer_melody[0]));
    }
    else
    {
        theme = melody;
        theme_length = (uint16_t)(sizeof(melody) / sizeof(melody[0]));
    }

    if (music_note_index >= theme_length)
    {
        music_note_index = 0u;
    }

    note = &theme[music_note_index];
    music_note_index++;
    duration_ms = note->duration_ms;

    if (music_fast_status != 0u)
    {
        duration_ms = (duration_ms * B_STATUS_TEMPO_PERCENT) / 100u;

        if (duration_ms < 25u)
        {
            duration_ms = 25u;
        }
    }

    music_note_remaining_ms = (uint16_t)duration_ms;
    music_note_sounding_ms =
        (uint16_t)((duration_ms * NOTE_GATE_PERCENT) / 100u);
    Buzzer_SetFrequency(note->frequency_hz);
}

static void Music_Start(void)
{
    music_is_on = 1u;
    music_note_index = 0u;
    music_note_remaining_ms = 0u;
    Music_LoadNextNote();
}

static void Music_Stop(void)
{
    music_is_on = 0u;
    music_note_index = 0u;
    music_note_remaining_ms = 0u;
    music_note_sounding_ms = 0u;
    Buzzer_SetFrequency(0u);
}

void SysTick_Handler(void)
{
    if (display_boot_test_due == 0u)
    {
        if (display_boot_test_elapsed_ms < OLED_BOOT_TEST_MS)
        {
            display_boot_test_elapsed_ms++;
        }

        if (display_boot_test_elapsed_ms == OLED_BOOT_TEST_MS)
        {
            display_boot_test_due = 1u;
            display_boot_test_elapsed_ms++;
        }
    }

    if (user_button_poll_elapsed_ms < USER_BUTTON_POLL_MS)
    {
        user_button_poll_elapsed_ms++;
    }

    if (user_button_poll_elapsed_ms >= USER_BUTTON_POLL_MS)
    {
        user_button_poll_elapsed_ms = 0u;
        user_button_sample_due = 1u;
    }

    if (d2_button_poll_elapsed_ms < D2_BUTTON_POLL_MS)
    {
        d2_button_poll_elapsed_ms++;
    }

    if (d2_button_poll_elapsed_ms >= D2_BUTTON_POLL_MS)
    {
        d2_button_poll_elapsed_ms = 0u;
        d2_button_sample_due = 1u;
    }

    if (output_is_on != 0u)
    {
        if (pot_sample_elapsed_ms < POT_SAMPLE_PERIOD_MS)
        {
            pot_sample_elapsed_ms++;
        }

        if (pot_sample_elapsed_ms >= POT_SAMPLE_PERIOD_MS)
        {
            pot_sample_elapsed_ms = 0u;
            pot_sample_due = 1u;
        }
    }
    else
    {
        pot_sample_elapsed_ms = 0u;
        pot_sample_due = 0u;
    }

    if (music_is_on == 0u)
    {
        return;
    }

    if (music_note_remaining_ms > 0u)
    {
        music_note_remaining_ms--;
    }

    if (music_note_sounding_ms > 0u)
    {
        music_note_sounding_ms--;

        if (music_note_sounding_ms == 0u)
        {
            Buzzer_SetFrequency(0u);
        }
    }

    if (music_note_remaining_ms == 0u)
    {
        Music_LoadNextNote();
    }
}

void TIM2_IRQHandler(void)
{
    if ((TIM2_SR & TIM_SR_UIF) != 0u)
    {
        TIM2_SR &= ~TIM_SR_UIF;

        if ((music_is_on != 0u) && (buzzer_frequency_hz != 0u))
        {
            BUZZER_GPIO->ODR ^= BUZZER_PIN;
        }
        else
        {
            HAL_GPIO_WritePin(BUZZER_GPIO, BUZZER_PIN, GPIO_PIN_RESET);
        }
    }
}

void EXTI15_10_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_13);
}

void HAL_GPIO_EXTI_IRQHandler(uint16_t GPIO_Pin)
{
    if ((EXTI_PR & GPIO_Pin) != 0u)
    {
        EXTI_PR = GPIO_Pin;
        HAL_GPIO_EXTI_Callback(GPIO_Pin);
    }
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == GPIO_PIN_13)
    {
        ToggleGameOutput();
    }
}
/* USER CODE END 4 */
