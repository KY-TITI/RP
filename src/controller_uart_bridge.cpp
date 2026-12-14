/*
 * SPDX-License-Identifier: MIT
 */

#include "controller_uart_bridge.h"

#include <hardware/gpio.h>
#include <hardware/uart.h>

namespace
{
constexpr uint UART_TX_PIN = 4;
constexpr uint UART_RX_PIN = 5;
constexpr uint UART_BAUD_RATE = 1000000;
constexpr int64_t PACKET_INTERVAL_US = 1000;
constexpr int64_t HOTKEY_HOLD_US = 5000000;
constexpr uint8_t PACKET_SYNC = 0xA5;
constexpr uint8_t UART_FUNCTION_BUTTON = 1 << 0;
constexpr uint8_t UART_BLUETOOTH_TOGGLE = 1 << 1;
constexpr uint8_t UART_WIFI_TOGGLE = 1 << 2;

uint8_t crc8(const uint8_t* data, size_t size)
{
	uint8_t crc = 0;
	for (size_t i = 0; i < size; i++)
	{
		crc ^= data[i];
		for (uint8_t bit = 0; bit < 8; bit++)
		{
			crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
		}
	}
	return crc;
}
}

void ControllerUartBridge::update(const GpioMappingInfo* pinMappings)
{
	const bool pinsAvailable =
		pinMappings[UART_TX_PIN].action == GpioAction::NONE &&
		pinMappings[UART_RX_PIN].action == GpioAction::NONE;

	if (pinsAvailable == enabled)
		return;

	if (!pinsAvailable)
	{
		uart_deinit(uart1);
		enabled = false;
		lastSendTime = nil_time;
		return;
	}

	uart_init(uart1, UART_BAUD_RATE);
	gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
	gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);
	uart_set_format(uart1, 8, 1, UART_PARITY_NONE);
	uart_set_fifo_enabled(uart1, true);

	enabled = true;
	lastSendTime = nil_time;
}

void ControllerUartBridge::send(const GamepadState& state)
{
	if (!enabled)
		return;

	const absolute_time_t now = get_absolute_time();
	if (!is_nil_time(lastSendTime) &&
		absolute_time_diff_us(lastSendTime, now) < PACKET_INTERVAL_US)
		return;

	const bool startPressed = (state.buttons & GAMEPAD_MASK_S2) != 0;
	const bool homePressed = (state.buttons & GAMEPAD_MASK_A1) != 0;
	if (!startPressed)
	{
		startHoldTime = nil_time;
		startHomeHoldTime = nil_time;
		bluetoothToggleActive = false;
		wifiToggleActive = false;
	}
	else if (homePressed)
	{
		startHoldTime = nil_time;
		bluetoothToggleActive = false;
		if (is_nil_time(startHomeHoldTime))
			startHomeHoldTime = now;
		if (!wifiToggleActive &&
			absolute_time_diff_us(startHomeHoldTime, now) >= HOTKEY_HOLD_US)
			wifiToggleActive = true;
	}
	else
	{
		startHomeHoldTime = nil_time;
		wifiToggleActive = false;
		if (is_nil_time(startHoldTime))
			startHoldTime = now;
		if (!bluetoothToggleActive &&
			absolute_time_diff_us(startHoldTime, now) >= HOTKEY_HOLD_US)
			bluetoothToggleActive = true;
	}

	uint8_t flags = (state.aux & AUX_MASK_FUNCTION) ? UART_FUNCTION_BUTTON : 0;
	if (bluetoothToggleActive)
		flags |= UART_BLUETOOTH_TOGGLE;
	if (wifiToggleActive)
		flags |= UART_WIFI_TOGGLE;

	uint8_t packet[8] = {
		PACKET_SYNC,
		state.dpad,
		static_cast<uint8_t>(state.buttons),
		static_cast<uint8_t>(state.buttons >> 8),
		static_cast<uint8_t>(state.buttons >> 16),
		static_cast<uint8_t>(state.buttons >> 24),
		flags,
		0
	};
	packet[7] = crc8(packet, 7);

	uart_write_blocking(uart1, packet, sizeof(packet));
	lastSendTime = now;
}
