// actions.h
//
// The events the assistant and the rules may send: only the actions of the
// configuration, with their parameters checked against their ranges.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_ACTIONS_H
#define VSCPL2DRV_LLM_ACTIONS_H

#include "config.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace vscpllm {

/// An event to send, with its own data
struct OutEvent {
  uint16_t vscpClass = 0;
  uint16_t vscpType  = 0;
  uint8_t guid[16]   = { 0 };
  std::vector<uint8_t> data;
  uint8_t priority   = 3;
  std::string action; ///< The action it came from
};

/// An action asked for (by the model or a rule)
struct ActionCall {
  std::string name;
  std::map<std::string, double> params;
};

/// "living room light" matches "Living room light"; nullptr when there is no
/// such action
const Action*
findAction(const std::vector<Action>& actions, const std::string& name);

/// The event of an action. Throws ConfigError when the action does not
/// exist, a parameter is unknown, missing or out of its range.
/// driverGuid: for actions without a GUID of their own.
OutEvent
buildEvent(const std::vector<Action>& actions, const ActionCall& call, const uint8_t* driverGuid);

/// An action call from JSON: {"name": "...", "params": {"level": 50}}
ActionCall
parseCall(const nlohmann::json& j);

nlohmann::json
callToJson(const ActionCall& c);

/// The actions as text for the model
/// The JSON schema of one action call: one choice per action, each with
/// only its own parameters and their ranges, so a server with structured
/// output can not let the model invent a parameter
nlohmann::ordered_json
actionCallSchema(const std::vector<Action>& actions);

std::string
actionsText(const std::vector<Action>& actions, bool allConfirm = false);

nlohmann::json
actionsJson(const std::vector<Action>& actions);

/// "living room light (level 50)"
std::string
callText(const ActionCall& c);

} // namespace vscpllm

#endif
