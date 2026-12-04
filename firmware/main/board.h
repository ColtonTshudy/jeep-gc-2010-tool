// Pin map for the Waveshare ESP32-S3-RS485-CAN board.
// Source: Waveshare schematic (ESP32-S3-RS485-CAN-Schematic.pdf, GPIO table)
// and their demo code (WS_GPIO.h, I2C_Driver.h).
#pragma once

#include "driver/gpio.h"

// CAN: TWAI controller -> pi163E31 digital isolator -> TJA1051T/3 transceiver.
// The transceiver's S (silent) pin is tied low, so it is always in normal mode.
// 120R termination is a jumper (H1) next to the CAN terminal; fit it only if
// this board is at one end of the bus.
#define BOARD_CAN_TX        GPIO_NUM_15
#define BOARD_CAN_RX        GPIO_NUM_16

// IO1/IO2 header (J4, SH1.0): plain ESP32-S3 GPIOs, 3.3 V logic, no isolation
// or protection on the board.
#define BOARD_IO1           GPIO_NUM_1
#define BOARD_IO2           GPIO_NUM_2

// RS485: UART -> isolator -> SP3485 transceiver. BOARD_RS485_EN drives DE/RE;
// use it as the UART RTS pin with UART_MODE_RS485_HALF_DUPLEX.
#define BOARD_RS485_TX      GPIO_NUM_17
#define BOARD_RS485_RX      GPIO_NUM_18
#define BOARD_RS485_EN      GPIO_NUM_21

// PCF85063 real-time clock (I2C address 0x51), 10k pull-ups on board.
#define BOARD_RTC_SCL       GPIO_NUM_38
#define BOARD_RTC_SDA       GPIO_NUM_39
#define BOARD_RTC_INT       GPIO_NUM_40
#define BOARD_RTC_I2C_ADDR  0x51

// BOOT button (strapping pin; reads low when pressed).
#define BOARD_BOOT_BUTTON   GPIO_NUM_0

// Not available: GPIO19/20 (USB), GPIO33-37 (octal PSRAM).
// Unassigned: GPIO3-14, 41, 42, 45-48 (3, 45 and 46 are strapping pins).
