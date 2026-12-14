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
	void update(const GpioMappingInfo* pinMappings);
	void send(const GamepadState& state);
	bool isEnabled() const { return enabled; }

private:
	bool enabled = false;
	absolute_time_t lastSendTime = nil_time;
	absolute_time_t startHoldTime = nil_time;
	absolute_time_t startHomeHoldTime = nil_time;
	bool bluetoothToggleActive = false;
	bool wifiToggleActive = false;
};
