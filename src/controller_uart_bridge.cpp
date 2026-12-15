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
constexpr int64_t USB_ENUMERATION_TIMEOUT_US = 5000000;
constexpr int64_t CONTROL_RETRY_INTERVAL_US = 100000;
constexpr int64_t UART_SHUTDOWN_GRACE_US = 250000;
constexpr uint8_t PACKET_SYNC = 0xA5;
constexpr uint8_t CONTROL_COMMAND_SYNC = 0xA9;
constexpr uint8_t CONTROL_ACK_SYNC = 0xAA;
constexpr uint8_t CONTROL_COMMAND_RUN = 1;
constexpr uint8_t CONTROL_COMMAND_SLEEP = 2;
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

bool validPinMappings(const GpioMappingInfo* pinMappings)
{
	return pinMappings[UART_TX_PIN].action == GpioAction::NONE &&
		pinMappings[UART_RX_PIN].action == GpioAction::NONE;
}
}

void ControllerUartBridge::begin(const GpioMappingInfo* pinMappings)
{
	if (state != State::DISABLED || !validPinMappings(pinMappings))
		return;

	uart_init(uart1, UART_BAUD_RATE);
	gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
	gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);
	uart_set_format(uart1, 8, 1, UART_PARITY_NONE);
	uart_set_fifo_enabled(uart1, true);

	enabled = true;
	state = State::WAITING_FOR_USB;
	decisionStarted = get_absolute_time();
}

void ControllerUartBridge::sendControlCommand(uint8_t command)
{
	const uint8_t packet[] = {
		CONTROL_COMMAND_SYNC,
		command,
		0
	};
	const uint8_t crc = crc8(packet, 2);
	uart_write_blocking(uart1, packet, 2);
	uart_write_blocking(uart1, &crc, 1);
	requestedCommand = command;
	lastCommandTime = get_absolute_time();
}

void ControllerUartBridge::stopUart()
{
	uart_deinit(uart1);
	gpio_set_function(UART_TX_PIN, GPIO_FUNC_SIO);
	gpio_set_function(UART_RX_PIN, GPIO_FUNC_SIO);
	gpio_set_dir(UART_TX_PIN, GPIO_IN);
	gpio_set_dir(UART_RX_PIN, GPIO_IN);
	gpio_disable_pulls(UART_TX_PIN);
	gpio_disable_pulls(UART_RX_PIN);
	enabled = false;
	lastSendTime = nil_time;
}

void ControllerUartBridge::update(const GpioMappingInfo* pinMappings, bool usbMounted)
{
	if (!enabled)
		return;

	if (!validPinMappings(pinMappings))
	{
		stopUart();
		state = State::DISABLED;
		return;
	}

	const absolute_time_t now = get_absolute_time();
	switch (state)
	{
		case State::WAITING_FOR_USB:
			if (usbMounted)
			{
				state = State::WAITING_FOR_SLEEP_ACK;
				sendControlCommand(CONTROL_COMMAND_SLEEP);
			}
			else if (absolute_time_diff_us(decisionStarted, now) >= USB_ENUMERATION_TIMEOUT_US)
			{
				state = State::WAITING_FOR_RUN_ACK;
				sendControlCommand(CONTROL_COMMAND_RUN);
			}
			break;

		case State::WAITING_FOR_RUN_ACK:
			if (is_nil_time(lastCommandTime) ||
				absolute_time_diff_us(lastCommandTime, now) >= CONTROL_RETRY_INTERVAL_US)
			{
				sendControlCommand(CONTROL_COMMAND_RUN);
			}
			break;

		case State::WAITING_FOR_SLEEP_ACK:
			if (is_nil_time(lastCommandTime) ||
				absolute_time_diff_us(lastCommandTime, now) >= CONTROL_RETRY_INTERVAL_US)
			{
				sendControlCommand(CONTROL_COMMAND_SLEEP);
			}
			break;

		case State::WAITING_TO_SHUTDOWN:
			if (absolute_time_diff_us(shutdownTime, now) >= 0)
			{
				stopUart();
				state = State::HOST_SLEEPING;
			}
			break;

		case State::DISABLED:
		case State::HOST_SLEEPING:
		case State::RUNNING:
			break;
	}
}

bool ControllerUartBridge::consumeControlAckByte(uint8_t value)
{
	if (state != State::WAITING_FOR_RUN_ACK && state != State::WAITING_FOR_SLEEP_ACK)
		return false;

	if (ackPacketLength == 0)
	{
		if (value != CONTROL_ACK_SYNC)
			return false;
		ackPacket[ackPacketLength++] = value;
		return true;
	}

	ackPacket[ackPacketLength++] = value;
	if (ackPacketLength < sizeof(ackPacket))
		return true;

	const bool valid =
		ackPacket[1] == requestedCommand &&
		ackPacket[2] == crc8(ackPacket, 2);
	ackPacketLength = 0;
	if (!valid)
		return true;

	if (requestedCommand == CONTROL_COMMAND_RUN)
	{
		state = State::RUNNING;
		lastSendTime = nil_time;
	}
	else if (requestedCommand == CONTROL_COMMAND_SLEEP)
	{
		shutdownTime = make_timeout_time_us(UART_SHUTDOWN_GRACE_US);
		state = State::WAITING_TO_SHUTDOWN;
	}
	return true;
}

void ControllerUartBridge::send(const GamepadState& state)
{
	if (!enabled || this->state != State::RUNNING)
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
