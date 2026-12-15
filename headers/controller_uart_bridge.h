/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "gamepad/GamepadState.h"
#include "types.h"
#include "config.pb.h"

#include <pico/time.h>

class ControllerUartBridge
{
public:
	void begin(const GpioMappingInfo* pinMappings);
	void update(const GpioMappingInfo* pinMappings, bool usbMounted);
	void send(const GamepadState& state);
	bool consumeControlAckByte(uint8_t value);
	bool isEnabled() const { return enabled; }

private:
	enum class State
	{
		DISABLED,
		WAITING_FOR_USB,
		WAITING_FOR_RUN_ACK,
		WAITING_FOR_SLEEP_ACK,
		RUNNING,
		WAITING_TO_SHUTDOWN,
		HOST_SLEEPING
	};

	void sendControlCommand(uint8_t command);
	void stopUart();

	bool enabled = false;
	State state = State::DISABLED;
	uint8_t requestedCommand = 0;
	uint8_t ackPacket[3] = {};
	uint8_t ackPacketLength = 0;
	absolute_time_t decisionStarted = nil_time;
	absolute_time_t lastCommandTime = nil_time;
	absolute_time_t shutdownTime = nil_time;
	absolute_time_t lastSendTime = nil_time;
	absolute_time_t startHoldTime = nil_time;
	absolute_time_t startHomeHoldTime = nil_time;
	bool bluetoothToggleActive = false;
	bool wifiToggleActive = false;
};
