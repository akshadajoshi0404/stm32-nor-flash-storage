/**
 * @file    board.h
 * @brief   Board wiring: the ONLY file to edit for a different pin-out.
 *
 *  Blue Pill (STM32F103C8T6)        W25Q128JV
 *  -------------------------        ---------------------------------
 *  PA4  (GPIO, software CS)  -----> /CS   (pin 1)
 *  PA5  (SPI1_SCK)           -----> CLK   (pin 6)
 *  PA6  (SPI1_MISO)          <----- DO    (pin 2)
 *  PA7  (SPI1_MOSI)          -----> DI    (pin 5)
 *  3V3                       -----> VCC (pin 8), /WP (pin 3), /HOLD (pin 7)
 *  GND                       -----> GND   (pin 4)
 *  + 100 nF decoupling capacitor between VCC and GND, close to the flash.
 *
 *  /WP and /HOLD MUST be tied high in standard SPI mode. A floating /HOLD pin
 *  can pause the chip mid-transfer and produce "random" read errors.
 *
 *  Console: USART1  PA9 = TX -> adapter RX,  PA10 = RX <- adapter TX, GND-GND
 *  LED    : PC13 (active low on Blue Pill)
 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32f103.h"

#define BOARD_NAME            "STM32F103C8 Blue Pill"

/* ---- External SPI NOR flash --------------------------------------------- */
#define FLASH_SPI_CS_PORT     GPIOA
#define FLASH_SPI_CS_PIN      4U
#define FLASH_SPI_SCK_PIN     5U    /* GPIOA */
#define FLASH_SPI_MISO_PIN    6U    /* GPIOA */
#define FLASH_SPI_MOSI_PIN    7U    /* GPIOA */

/* STM32F103 datasheet (DS5319), SPI characteristics: fSCK max = 18 MHz in
 * master mode. The W25Q128JV accepts up to 50 MHz for the 03h read command
 * and 133 MHz for fast read, so the MCU is the limiting side. */
#define FLASH_SPI_MAX_HZ      18000000UL

/* ---- Console UART -------------------------------------------------------- */
#define CONSOLE_BAUD          115200UL
#define CONSOLE_TX_PIN        9U    /* GPIOA, USART1_TX */
#define CONSOLE_RX_PIN        10U   /* GPIOA, USART1_RX */

/* ---- Status LED ------------------------------------------------------------ */
#define LED_PORT              GPIOC
#define LED_PIN               13U

/* ---- Interrupt priorities (0 = most urgent, 15 = least) ------------------ */
#define IRQ_PRIO_UART_RX      1U    /* must never lose a received byte */
#define IRQ_PRIO_DMA_SPI      2U
#define IRQ_PRIO_SYSTICK      3U

#endif /* BOARD_H */
