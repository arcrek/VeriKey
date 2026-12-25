#ifndef VERIKEY_ESP32S3_BOARD_PINS_H
#define VERIKEY_ESP32S3_BOARD_PINS_H

#include <stdint.h>
#include "driver/gpio.h"
#include "sdkconfig.h"

/**
 * VeriKey ESP32-S3-N16R8 Pin Allocation
 *
 * Forbidden GPIOs (enforced at compile time below):
 *   - GPIO0, 3, 45, 46 : Strapping pins (GPIO0 relaxed ONLY for BTN_OK when
 *                        CONFIG_VERIKEY_HEADLESS_BOOT_BTN=y, input-only)
 *   - GPIO19, 20       : Native USB OTG D-/D+ (DWC2)
 *   - GPIO26..32       : Internal QIO SPI Flash
 *   - GPIO33..37       : Octal PSRAM package pins (CONFIG_SPIRAM=n)
 */

/* USB OTG (Fixed PHY) */
#define VERIKEY_PIN_USB_DM          GPIO_NUM_19
#define VERIKEY_PIN_USB_DP          GPIO_NUM_20

/* User Interface Buttons (RTC GPIOs) */
#if defined(CONFIG_VERIKEY_HEADLESS_BOOT_BTN) && (CONFIG_VERIKEY_HEADLESS_BOOT_BTN == 1)
#define VERIKEY_PIN_BTN_OK          GPIO_NUM_0   /* Onboard BOOT button (input-only, PU) */
#else
#define VERIKEY_PIN_BTN_OK          GPIO_NUM_1   /* RTC_GPIO1 (ext0 active-low wake) */
#endif
#define VERIKEY_PIN_BTN_UP          GPIO_NUM_2   /* RTC_GPIO2 */
#define VERIKEY_PIN_BTN_DOWN        GPIO_NUM_4   /* RTC_GPIO4 */
#define VERIKEY_PIN_BTN_BACK        GPIO_NUM_7   /* RTC_GPIO7 */

/* Power & Battery Sense (RTC GPIOs) */
#define VERIKEY_PIN_VBAT_ADC        GPIO_NUM_5   /* ADC1_CH4 (serialized via sar_adc_rng_mutex) */
#define VERIKEY_PIN_VBUS_SENSE      GPIO_NUM_6   /* RTC_GPIO6 (ext1 active-high USB plug-in wake) */

/* Exterior 0.92" OLED Display (Dedicated I2C_NUM_0) */
#define VERIKEY_PIN_OLED_SDA        GPIO_NUM_8
#define VERIKEY_PIN_OLED_SCL        GPIO_NUM_9

/* Optional Internal OPTIGA Trust M Secure Element (Dedicated I2C_NUM_1, ESP32-S3 seam) */
#define VERIKEY_PIN_SE050_ENA       GPIO_NUM_10  /* RTC_GPIO10 / TRUSTM_RST */
#define VERIKEY_PIN_SE050_SDA       GPIO_NUM_41
#define VERIKEY_PIN_SE050_SCL       GPIO_NUM_42

/* Reserved Expansion Pins */
#define VERIKEY_PIN_TRF_CS          GPIO_NUM_11
#define VERIKEY_PIN_TRF_MOSI        GPIO_NUM_12
#define VERIKEY_PIN_TRF_CLK         GPIO_NUM_13
#define VERIKEY_PIN_TRF_MISO        GPIO_NUM_14
#define VERIKEY_PIN_TRF_IRQ         GPIO_NUM_15  /* RTC_GPIO15 */
#define VERIKEY_PIN_TRF_EN          GPIO_NUM_16  /* RTC_GPIO16 */

#define VERIKEY_PIN_ZW_TX           GPIO_NUM_17
#define VERIKEY_PIN_ZW_RX           GPIO_NUM_18
#define VERIKEY_PIN_ZW_TOUCH_IRQ    GPIO_NUM_21  /* RTC_GPIO21 */
#define VERIKEY_PIN_ZW_PWR_EN       GPIO_NUM_38  /* Digital switch (100k PD) */

/* Debug Console (UART_NUM_0) */
#define VERIKEY_PIN_DBG_TX          GPIO_NUM_43
#define VERIKEY_PIN_DBG_RX          GPIO_NUM_44

/* Deep-sleep peripheral power-enable pins held low (external 100 kOhm pull-downs) */
#define VERIKEY_DEEP_SLEEP_HOLD_MASK \
    ((1ULL << VERIKEY_PIN_SE050_ENA) | (1ULL << VERIKEY_PIN_TRF_EN) | (1ULL << VERIKEY_PIN_ZW_PWR_EN))

/* Compile-time guard helper */
#define VERIKEY_IS_FORBIDDEN_PIN(p) ( \
    ((p) == 3) || ((p) == 19) || ((p) == 20) || \
    (((p) >= 26) && ((p) <= 37)) || \
    ((p) == 45) || ((p) == 46) \
)

#define VERIKEY_ASSERT_PERIPH_PIN(name, p) \
    _Static_assert(!VERIKEY_IS_FORBIDDEN_PIN(p) && ((p) != 0), \
                   "VeriKey pin guard: " #name " uses a forbidden/strapping/flash/PSRAM/USB GPIO")

#if defined(CONFIG_VERIKEY_HEADLESS_BOOT_BTN) && (CONFIG_VERIKEY_HEADLESS_BOOT_BTN == 1)
_Static_assert(!VERIKEY_IS_FORBIDDEN_PIN(VERIKEY_PIN_BTN_OK),
               "VeriKey pin guard: BTN_OK uses a forbidden GPIO");
#else
VERIKEY_ASSERT_PERIPH_PIN(BTN_OK, VERIKEY_PIN_BTN_OK);
#endif

#if defined(CONFIG_VERIKEY_HEADLESS_LED_GPIO) && (CONFIG_VERIKEY_HEADLESS_LED_GPIO >= 0)
_Static_assert(!VERIKEY_IS_FORBIDDEN_PIN(CONFIG_VERIKEY_HEADLESS_LED_GPIO) &&
               (CONFIG_VERIKEY_HEADLESS_LED_GPIO != 0) &&
               (CONFIG_VERIKEY_HEADLESS_LED_GPIO != VERIKEY_PIN_ZW_PWR_EN),
               "VeriKey pin guard: HEADLESS_LED_GPIO conflicts with forbidden GPIO or ZW_PWR_EN");
#endif

VERIKEY_ASSERT_PERIPH_PIN(BTN_UP,       VERIKEY_PIN_BTN_UP);
VERIKEY_ASSERT_PERIPH_PIN(BTN_DOWN,     VERIKEY_PIN_BTN_DOWN);
VERIKEY_ASSERT_PERIPH_PIN(BTN_BACK,     VERIKEY_PIN_BTN_BACK);
VERIKEY_ASSERT_PERIPH_PIN(VBAT_ADC,     VERIKEY_PIN_VBAT_ADC);
VERIKEY_ASSERT_PERIPH_PIN(VBUS_SENSE,   VERIKEY_PIN_VBUS_SENSE);
VERIKEY_ASSERT_PERIPH_PIN(OLED_SDA,     VERIKEY_PIN_OLED_SDA);
VERIKEY_ASSERT_PERIPH_PIN(OLED_SCL,     VERIKEY_PIN_OLED_SCL);
VERIKEY_ASSERT_PERIPH_PIN(SE050_ENA,    VERIKEY_PIN_SE050_ENA);
VERIKEY_ASSERT_PERIPH_PIN(SE050_SDA,    VERIKEY_PIN_SE050_SDA);
VERIKEY_ASSERT_PERIPH_PIN(SE050_SCL,    VERIKEY_PIN_SE050_SCL);
VERIKEY_ASSERT_PERIPH_PIN(TRF_CS,       VERIKEY_PIN_TRF_CS);
VERIKEY_ASSERT_PERIPH_PIN(TRF_MOSI,     VERIKEY_PIN_TRF_MOSI);
VERIKEY_ASSERT_PERIPH_PIN(TRF_CLK,      VERIKEY_PIN_TRF_CLK);
VERIKEY_ASSERT_PERIPH_PIN(TRF_MISO,     VERIKEY_PIN_TRF_MISO);
VERIKEY_ASSERT_PERIPH_PIN(TRF_IRQ,      VERIKEY_PIN_TRF_IRQ);
VERIKEY_ASSERT_PERIPH_PIN(TRF_EN,       VERIKEY_PIN_TRF_EN);
VERIKEY_ASSERT_PERIPH_PIN(ZW_TX,        VERIKEY_PIN_ZW_TX);
VERIKEY_ASSERT_PERIPH_PIN(ZW_RX,        VERIKEY_PIN_ZW_RX);
VERIKEY_ASSERT_PERIPH_PIN(ZW_TOUCH_IRQ, VERIKEY_PIN_ZW_TOUCH_IRQ);
VERIKEY_ASSERT_PERIPH_PIN(ZW_PWR_EN,    VERIKEY_PIN_ZW_PWR_EN);

/* Ensure I2C_NUM_0 (exterior OLED) and I2C_NUM_1 (internal SE) stay physically isolated */
_Static_assert(VERIKEY_PIN_OLED_SDA != VERIKEY_PIN_SE050_SDA &&
               VERIKEY_PIN_OLED_SCL != VERIKEY_PIN_SE050_SCL,
               "OLED and SE must remain on separate I2C buses");

#endif /* VERIKEY_ESP32S3_BOARD_PINS_H */
